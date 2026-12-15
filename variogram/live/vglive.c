/* vglive.c: Mr Variogram rendered live with Direct3D 11 (prototype for a variogram-fitting mode).
 *
 * The rig is the page's (variogram/index.html, rig()) ported to C; the look imitates the Cycles clay renders:
 * wrapped diffuse with a warm subsurface tint, a soft broad highlight, a grazing sheen, a fine procedural bump,
 * Blender's three studio lights (same directions), a soft key-light shadow, contact occlusion from the eyes and
 * dots, and an AgX tone curve. Rendered off-screen with 8x MSAA and read back into a per-pixel-alpha layered
 * window (the same kind of window chippy.exe uses), so it can move into the player later.
 *
 *   vglive.exe                     a window: drag to move; right-click > Close, or Esc, to quit
 *   vglive.exe --fit var.csv       fit mode: the experimental variogram (lag,gamma[,pairs]) as his dots, autofitted;
 *                                  drag his foot (nugget) or the point where he reaches the range (range, sill);
 *                                  right-click for the model, autofit, Submit (writes var.fit.json; or Enter) and Close
 *   vglive.exe --fit var.csv --out result.json --at X,Y   write the result there; open the window at that screen point.
 *                                  Exit code 0 = submitted, 1 = closed without (chippy.exe's `fit` command uses this)
 *   vglive.exe --aniso major.csv semi.csv minor.csv [--rotation az,dip,rake]   anisotropy mode: three Mr Variograms
 *                                  (red, green, blue), one nugget, shared structures and sills, a range per direction
 *   ... --set-nugget 0.2 --set-sill 1=0.5 --lock nugget --lock 1 --refit   fix values, lock them, refit the rest
 *   ... --set-total 1.0 --refit    the total sill (nugget + sills) fixed; the free parts share it
 *   vglive.exe --fit var.csv --structures 2   ... start with that many structures (1-3), autofitted
 *   vglive.exe --shot out.bmp      render one frame (380 x 320, straight alpha) and exit (with --fit: the fit view)
 *   vglive.exe --shot out.bmp --set key=1.2 fill=0.5 ...   override look parameters (see LOOK below)
 */
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <shellapi.h>
#include <windowsx.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "shell32.lib")

#define PI 3.14159265358979f
static int FW = 380, FH = 320;   /* anisotropy mode: three panels wide */
#define NL 120          /* points along the line */
#define NS 28           /* segments around a tube */

/* ---------------------------------------------------------------- small vector maths (row vectors: v' = v M) */
typedef struct { float x, y, z; } V3;
typedef struct { float m[4][4]; } M4;
static V3 v3(float x, float y, float z) { V3 r = {x, y, z}; return r; }
static V3 add(V3 a, V3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static V3 sub(V3 a, V3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static V3 mulf(V3 a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
static float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 cross(V3 a, V3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static float len(V3 a) { return sqrtf(dot(a, a)); }
static V3 norm(V3 a) { float l = len(a); return l > 1e-9f ? mulf(a, 1 / l) : v3(0, 0, 1); }
static float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static float smst(float e0, float e1, float x) { float t = clampf((x - e0) / (e1 - e0), 0, 1); return t * t * (3 - 2 * t); }
static M4 ident(void) { M4 r = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}}; return r; }
static M4 mmul(M4 a, M4 b) {
    M4 r; int i, j, k;
    for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) { float s = 0; for (k = 0; k < 4; k++) s += a.m[i][k] * b.m[k][j]; r.m[i][j] = s; }
    return r;
}
static M4 scalem(V3 s) { M4 r = ident(); r.m[0][0] = s.x; r.m[1][1] = s.y; r.m[2][2] = s.z; return r; }
static M4 transm(V3 t) { M4 r = ident(); r.m[3][0] = t.x; r.m[3][1] = t.y; r.m[3][2] = t.z; return r; }
static M4 basis(V3 x, V3 y, V3 z) {   /* rows = where the local axes go */
    M4 r = ident();
    r.m[0][0] = x.x; r.m[0][1] = x.y; r.m[0][2] = x.z;
    r.m[1][0] = y.x; r.m[1][1] = y.y; r.m[1][2] = y.z;
    r.m[2][0] = z.x; r.m[2][1] = z.y; r.m[2][2] = z.z;
    return r;
}
static M4 align_z(V3 n) {   /* a rotation taking +z to n */
    V3 z = norm(n), up = fabsf(z.y) < 0.99f ? v3(0, 1, 0) : v3(1, 0, 0), x = norm(cross(up, z)), y = cross(z, x);
    return basis(x, y, z);
}
static M4 look_at(V3 eye, V3 at, V3 up) {   /* right-handed: the camera looks down -z */
    V3 z = norm(sub(eye, at)), x = norm(cross(up, z)), y = cross(z, x);
    M4 r = ident();
    r.m[0][0] = x.x; r.m[1][0] = x.y; r.m[2][0] = x.z; r.m[3][0] = -dot(x, eye);
    r.m[0][1] = y.x; r.m[1][1] = y.y; r.m[2][1] = y.z; r.m[3][1] = -dot(y, eye);
    r.m[0][2] = z.x; r.m[1][2] = z.y; r.m[2][2] = z.z; r.m[3][2] = -dot(z, eye);
    return r;
}
static M4 persp(float fovy, float aspect, float zn, float zf) {
    M4 r = {{{0}}};
    float ys = 1 / tanf(fovy / 2);
    r.m[0][0] = ys / aspect; r.m[1][1] = ys; r.m[2][2] = zf / (zn - zf); r.m[2][3] = -1; r.m[3][2] = zn * zf / (zn - zf);
    return r;
}
static M4 ortho(float w, float h, float zn, float zf) {
    M4 r = ident();
    r.m[0][0] = 2 / w; r.m[1][1] = 2 / h; r.m[2][2] = 1 / (zn - zf); r.m[3][2] = zn / (zn - zf);
    return r;
}

/* ---------------------------------------------------------------- the rig (index.html rig(), the rest pose for now) */
typedef struct {
    float tx, ty, rz, sq, sw, nug, sill, rng, mm, len, armA, armC, armZ, eh, hx, hy, hz, lx, ly, es, ps, bl, brow, browL, browR, tilt, dotJ, dotS;
    int nested;   /* fit mode: gamma = nugget + the structures below (page units), not nug/sill/rng/mm */
} Pose;
static const Pose REST = {0, 0, 0, 0, 0, 3, 70, 45, 0, 1.9f, 0, 0, 0, 0.82f, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0.3f, 1};
static const float LR = 2.6f, DOTH[5] = {10, 21, 33, 58, 74}, DOTD[5] = {-11, 9, -10, -14, -7};

static float model(float r, float mm) {
    float sph = r < 1 ? 1.5f * r - 0.5f * r * r * r : 1, ex = 1 - expf(-3 * r), ga = 1 - expf(-3 * r * r);
    int i = (int)clampf(floorf(mm), 0, 1); float f = clampf(mm - i, 0, 1);
    float a = i == 0 ? sph : ex, b = i == 0 ? ex : ga;
    return a + (b - a) * f;
}
#define MAXST 3
static int nStP, stMP[MAXST];
static float stCP[MAXST], stAP[MAXST];   /* the structures in page units: model, partial sill, range (the direction being drawn) */
#define MAXDIR 3                         /* anisotropy mode: major / semi-major / minor */
static int nDir = 1;
static float stAPd[MAXST][MAXDIR];       /* every direction's ranges, page units */
static float ghostA[MAXST][MAXDIR];      /* each structure's ghost (nugget + it alone, in one direction), fading in and out */
static const char *DIRHEX[MAXDIR] = {"#e8603f", "#5aa548", "#4a7bd4"};      /* red (his own), green, blue */
static const char *DOTHEX[MAXDIR] = {"#3f7ee0", "#a45cc8", "#e8a02a"};      /* each direction's data: its line's complement (his own blue, purple, amber) */
static const char *DIRNAME[MAXDIR] = {"major", "semi-major", "minor"};
static float mpage(int m, float r) { return m == 0 ? (r < 1 ? 1.5f * r - 0.5f * r * r * r : 1) : m == 1 ? 1 - expf(-3 * r) : 1 - expf(-3 * r * r); }
static float gammaOf(float h, const Pose *p) {
    if (p->nested) { float g = p->nug; int k; for (k = 0; k < nStP; k++) g += stCP[k] * mpage(stMP[k], h / (stAP[k] > 0.01f ? stAP[k] : 0.01f)); return g; }
    return p->nug + (p->sill - p->nug) * model(h / (p->rng > 1 ? p->rng : 1), p->mm);
}
static V3 at_h(float h, const Pose *p) {
    float x = h, y = gammaOf(h, p), c = cosf(p->rz), s = sinf(p->rz);
    y *= 1 - p->sq; x += p->sw * sinf(PI * clampf(h / p->rng, 0, 1)) * 10;
    return v3(p->tx + x * c - y * s, p->ty + x * s + y * c, 0);
}
static V3 rotz(V3 v, float a) { float c = cosf(a), s = sinf(a); return v3(v.x * c - v.y * s, v.x * s + v.y * c, v.z); }
static V3 roty(V3 v, float a) { float c = cosf(a), s = sinf(a); return v3(v.x * c + v.z * s, v.y, -v.x * s + v.z * c); }

typedef struct { V3 c, r; float yaw, pitch, ps, bl; } Eye;
typedef struct {
    V3 pts[NL]; float rad;
    Eye eyes[2];
    V3 brows[2][3];
    int nDots; V3 dots[64]; float dotR[64];
} Rig;

/* fit mode: the experimental variogram in page units (set by fit_layout), drawn as his dots */
static int fitMode, nExp[3], curDir;      /* curDir: the direction rig() is drawing */
static V3 expPage[3][64];
static float expR[3][64];

static void rig(const Pose *p, float t, Rig *R) {
    float root = p->rng * 1.02f, L = p->rng * p->len, eh;
    V3 A;
    int i, side;
    for (i = 0; i < NL; i++) {
        float h = L * i / (NL - 1);
        if (h <= root || i == 0) { R->pts[i] = at_h(h, p); continue; }
        {
            float u = (h - root) / (L - root), prevH = L * (i - 1) / (NL - 1), w = smst(0, 0.35f, u);
            V3 seg = sub(at_h(h, p), at_h(prevH, p));
            seg = roty(rotz(seg, p->armA * w + p->armC * u), -p->armZ * w);
            R->pts[i] = add(R->pts[i - 1], seg);
        }
    }
    R->rad = LR * (1 + (p->sq > 0 ? p->sq * 0.6f : 0));
    eh = p->eh * p->rng; A = add(at_h(eh, p), v3(0, LR + 5.8f, 0));   /* head rotation (hx, hy, hz) is 0 in the rest pose */
    for (side = 0; side < 2; side++) {
        float sg = side ? 1.f : -1.f, y = 8.6f + p->brow + (side ? p->browR : p->browL) + (p->es - 1) * 5.5f, ti = side ? p->tilt : -p->tilt;
        static const float B[3][2] = {{-3, -0.4f}, {0, 1.0f}, {3, -0.4f}};
        Eye *e = &R->eyes[side];
        e->c = add(A, v3(sg * 4.6f, 0, 0));
        e->r = v3(5.2f * p->es, 6.2f * p->es, 5.2f * p->es);
        e->yaw = clampf(sg * -0.06f + p->lx / 5.2f, -1.1f, 1.1f); e->pitch = clampf(p->ly / 6.2f, -1, 1);
        e->ps = p->ps; e->bl = clampf(p->bl, 0, 1);
        for (i = 0; i < 3; i++) {
            float bx = B[i][0], by = B[i][1];
            R->brows[side][i] = add(A, v3(sg * 4.6f + bx * cosf(ti) - by * sinf(ti), y + bx * sinf(ti) + by * cosf(ti), 1.5f));
        }
    }
    if (fitMode) {
        R->nDots = nExp[curDir];
        for (i = 0; i < R->nDots; i++) { R->dots[i] = expPage[curDir][i]; R->dotR[i] = expR[curDir][i]; }
        return;
    }
    R->nDots = 5;
    for (i = 0; i < 5; i++) {
        float ph = t / 1000 * 2.2f + i * 1.7f;
        Pose r0 = REST;
        V3 c = v3(DOTH[i], gammaOf(DOTH[i], &r0) + DOTD[i], 6);
        c.y += p->dotJ * 1.6f * sinf(ph);
        R->dots[i] = c; R->dotR[i] = 3.3f * p->dotS;
    }
}

/* ---------------------------------------------------------------- look parameters (tunable with --set) */
static struct { const char *name; float v; } LOOK[] = {
    /* fitted to the Cycles rest frame by tune.py (mean colour and luminance spread of body, eye whites and dots) */
    {"exposure", 0.58f}, {"key", 2.088f}, {"fill", 0.395f}, {"rim", 2.348f}, {"amb", 0.496f},
    {"wrap", 0.441f}, {"sss", 0.55f}, {"spec", 0.497f}, {"sheen", 0.236f}, {"bump", 0.2f},
    {"shadow", 0.75f}, {"softness", 2.5f}, {"ao", 0.643f}, {"contrast", 1.361f}, {"sat", 1.172f},
    /* Chip (render_chip): fitted to his Cycles rest frame by chip/live/tune.py (colour and spread of grip, steel, eyes, rock) */
    {"c_exposure", 1.266f}, {"c_key", 1.593f}, {"c_rim", 2.622f}, {"c_env", 0.901f}, {"c_spec", 3.0f}, {"c_contrast", 0.969f}, {"c_sat", 1.213f},
    {"c_shadow", 0.946f}, {"c_envshadow", 0.59f}, {"c_mottle", 0.35f}, {"c_grit", 0.4f},
    {"c_rockalb", 0.5f}, {"c_rockspec", 0.03f}, {"c_dspec", 0.128f}, {"c_whitealb", 1.6f}, {"c_wobble", 0.0f}, {"c_rocksat", 0.6f},
    {"c_roughscale", 0.35f}, {"c_brush", 0.04f}, {"c_brushfreq", 0.8f}, {"c_glossblend", 0.12f}, {"c_mottscale", 0.25f}, {"c_gritscale", 0.8f}, {"c_pits", 0.15f}, {"c_grain", 0.5f}, {"c_grainfreq", 1.6f},
    {NULL, 0}
};
static float look(const char *n) { int i; for (i = 0; LOOK[i].name; i++) if (!strcmp(LOOK[i].name, n)) return LOOK[i].v; return 0; }
static void look_set(const char *kv) {
    char k[64]; const char *eq = strchr(kv, '='); int i;
    if (!eq || eq - kv >= 63) return;
    memcpy(k, kv, eq - kv); k[eq - kv] = 0;
    for (i = 0; LOOK[i].name; i++) if (!strcmp(LOOK[i].name, k)) LOOK[i].v = (float)atof(eq + 1);
}

/* ---------------------------------------------------------------- shaders */
static const char *HLSL =
"cbuffer Frame : register(b0) {\n"
"  row_major float4x4 viewProj; row_major float4x4 lightVP; float4 camPos;\n"
"  float4 lDir[3]; float4 lCol[3]; float4 amb; float4 k1; float4 k2; float4 spheres[8];\n"
"};\n"
"cbuffer Obj : register(b1) { row_major float4x4 world; row_major float4x4 nrm; float4 color; float4 mat; };\n"
"Texture2D shadowTex : register(t0); SamplerComparisonState shadowSmp : register(s0);\n"
"struct VI { float3 p : POSITION; float3 n : NORMAL; };\n"
"struct VO { float4 h : SV_POSITION; float3 w : TEXCOORD0; float3 n : TEXCOORD1; };\n"
"VO vs(VI i) { VO o; float4 w = mul(float4(i.p, 1), world); o.w = w.xyz; o.h = mul(w, viewProj); o.n = mul(float4(i.n, 0), nrm).xyz; return o; }\n"
"float4 vs_shadow(VI i) : SV_POSITION { return mul(mul(float4(i.p, 1), world), lightVP); }\n"
/* value noise for the clay's fine bump */
"float hash(float3 p) { p = frac(p * 0.3183099 + 0.1); p *= 17.0; return frac(p.x * p.y * p.z * (p.x + p.y + p.z)); }\n"
"float vnoise(float3 x) { float3 i = floor(x), f = frac(x); f = f * f * (3 - 2 * f);\n"
"  return lerp(lerp(lerp(hash(i), hash(i + float3(1,0,0)), f.x), lerp(hash(i + float3(0,1,0)), hash(i + float3(1,1,0)), f.x), f.y),\n"
"              lerp(lerp(hash(i + float3(0,0,1)), hash(i + float3(1,0,1)), f.x), lerp(hash(i + float3(0,1,1)), hash(i + float3(1,1,1)), f.x), f.y), f.z); }\n"
"float fbm(float3 x) { return vnoise(x) * 0.6 + vnoise(x * 2.03) * 0.3 + vnoise(x * 4.1) * 0.1; }\n"
/* AgX (the compact polynomial fit), as Blender's default view transform */
"float3 agxContrast(float3 x) { float3 x2 = x * x, x4 = x2 * x2;\n"
"  return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232; }\n"
"float3 agx(float3 v) {\n"
"  const float3x3 m = float3x3(0.842479062253094, 0.0423282422610123, 0.0423756549057051, 0.0784335999999992, 0.878468636469772, 0.0784336,\n"
"                              0.0792237451477643, 0.0791661274605434, 0.879142973793104);\n"
"  v = mul(v, m); v = clamp(log2(max(v, 1e-10)), -12.47393, 4.026069); v = (v + 12.47393) / 16.500999; return agxContrast(v); }\n"
"float3 agxEotf(float3 v) {\n"
"  const float3x3 mi = float3x3(1.19687900512017, -0.0528968517574562, -0.0529716355144438, -0.0980208811401368, 1.15190312990417, -0.0980434501171241,\n"
"                               -0.0990297440797205, -0.0989611768448433, 1.15107367264116);\n"
"  return mul(v, mi); }\n"
"float shadowAt(float3 w, float3 n) {\n"
"  float4 s = mul(float4(w + n * 0.6, 1), lightVP); float2 uv = s.xy * float2(0.5, -0.5) + 0.5; float d = s.z - 0.0015;\n"
"  float sum = 0; float r = k1.w / 2048.0; int i, j;\n"
"  [unroll] for (i = -2; i <= 2; i++) [unroll] for (j = -2; j <= 2; j++) sum += shadowTex.SampleCmpLevelZero(shadowSmp, uv + float2(i, j) * r, d);\n"
"  return sum / 25.0; }\n"
"float occl(float3 p, float3 n) { float o = 1; int i;\n"
"  [unroll] for (i = 0; i < 8; i++) { float3 d = spheres[i].xyz - p; float l = length(d), r = spheres[i].w;\n"
"    if (r > 0 && l > r * 1.02) o *= 1 - saturate(dot(n, d / l)) * saturate(r * r / (l * l)) * k2.x; }\n"
"  return o; }\n"
"float4 ps_floor(VO i) : SV_TARGET {\n"
"  float x = i.w.x, z = i.w.z, fx = color.x, gap = color.y, x0 = color.z, x1 = color.w;\n"
"  float along = smoothstep(x0 - 10, x0 + 2, x) * (1 - smoothstep(x1 - 6, x1 + 14, x));\n"
"  float band = exp(-(z * z) / 72.0) * along * mat.x;\n"
"  float sz = 3 + gap * 0.45, d2 = ((x - fx) * (x - fx) + z * z) / (sz * sz);\n"
"  float blob = exp(-d2) * mat.y / (1 + gap * 0.05);\n"
"  return float4(0, 0, 0, saturate(band + blob)); }\n"
"float4 ps(VO i) : SV_TARGET {\n"
"  float3 N = normalize(i.n), V = normalize(camPos.xyz - i.w);\n"
"  if (dot(N, V) < 0) N = -N;\n"
"  if (mat.w > 0) { float e = 0.35, s = 0.28; float3 q = i.w * s;\n"
"    float3 g = float3(fbm(q + float3(e,0,0)) - fbm(q - float3(e,0,0)), fbm(q + float3(0,e,0)) - fbm(q - float3(0,e,0)), fbm(q + float3(0,0,e)) - fbm(q - float3(0,0,e)));\n"
"    N = normalize(N - (g - N * dot(g, N)) * mat.w * k1.x); }\n"
"  float3 base = color.rgb, sssTint = base * float3(1.0, 0.45, 0.3) * 1.6, c = 0;\n"
"  float rough = mat.x, a2 = pow(rough * rough, 2), wrap = k1.y, sh = 1;\n"
"  [unroll] for (int l = 0; l < 3; l++) {\n"
"    float3 L = normalize(lDir[l].xyz); float ndl = dot(N, L);\n"
"    float diff = saturate((ndl + wrap) / ((1 + wrap) * (1 + wrap)));\n"
"    float sss = saturate((ndl + 0.6) / 1.6) - saturate(ndl); sss = max(sss, 0) * mat.y;\n"
"    float vis = l == 0 ? lerp(1, shadowAt(i.w, N), k1.z) : 1;\n"
"    float3 H = normalize(L + V); float ndh = saturate(dot(N, H)), d = ndh * ndh * (a2 - 1) + 1;\n"
"    float spec = a2 / (3.14159 * d * d) * saturate(ndl) * 0.25 * mat.z * k2.y;\n"
"    c += lCol[l].rgb * vis * (base * diff + sssTint * sss + spec);\n"
"  }\n"
"  float ao = occl(i.w, N);\n"
"  float3 sky = amb.rgb * lerp(0.55, 1.0, N.y * 0.5 + 0.5);\n"
"  c += base * sky * ao;\n"
"  c += pow(1 - saturate(dot(N, V)), 4) * k2.z * sky * 2;\n"
"  c *= ao * 0.35 + 0.65;\n"
"  c *= camPos.w;\n"
"  float3 t = agx(c);\n"
"  float lum = dot(t, float3(0.2126, 0.7152, 0.0722)); t = lum + (t - lum) * k2.w;\n"
"  t = saturate(0.5 + (t - 0.5) * amb.w);\n"
"  return float4(t * color.a, color.a); }\n";

/* ---------------------------------------------------------------- D3D state */
typedef struct { float p[3], n[3]; } Vtx;
typedef struct { float viewProj[16], lightVP[16], camPos[4], lDir[3][4], lCol[3][4], amb[4], k1[4], k2[4], spheres[8][4]; } FrameCB;
typedef struct { float world[16], nrm[16], color[4], mat[4]; } ObjCB;

static ID3D11Device *dev;
static ID3D11DeviceContext *ctx;
static ID3D11Texture2D *rtMS, *rtResolve, *rtStage, *dsMS, *shTex;
static ID3D11RenderTargetView *rtv;
static ID3D11DepthStencilView *dsv, *shDsv;
static ID3D11ShaderResourceView *shSrv;
static ID3D11SamplerState *shSmp;
static ID3D11VertexShader *vsMain, *vsShadow;
static ID3D11PixelShader *psMain, *psFloor;
static ID3D11BlendState *bsAlpha;
static ID3D11DepthStencilState *dsNoWrite;
static ID3D11Buffer *vbFloor;
static ID3D11InputLayout *layout;
static ID3D11Buffer *cbFrame, *cbObj, *vbSphere, *ibSphere, *vbTube, *ibTube;
static ID3D11RasterizerState *rsNoCull, *rsShadow;
static int nSphereIdx, nTubeIdx;
#define SHADOW 2048

#ifdef VG_EMBED
#include <setjmp.h>
/* inside chippy.exe a Direct3D failure must not take the player down: it unwinds to vg_begin / vg_frame, which report it */
static jmp_buf *vgJump;
static char vgErr[256];
static void die(const char *m) {
    strncpy(vgErr, m, sizeof vgErr - 1); vgErr[sizeof vgErr - 1] = 0;
    if (vgJump) longjmp(*vgJump, 1);
    MessageBoxA(NULL, m, "chippy (live renderer)", MB_ICONERROR); ExitProcess(1);
}
#else
static void die(const char *m) { MessageBoxA(NULL, m, "vglive", MB_ICONERROR); ExitProcess(1); }
#endif
static void hr_ok(HRESULT hr, const char *what) { if (FAILED(hr)) { char b[256]; sprintf(b, "%s failed (0x%08lx)", what, (unsigned long)hr); die(b); } }

/* compiled shaders are kept in %LOCALAPPDATA%\chippy\shaders, keyed by a hash of source + entry + target: Chip's shader
   takes seconds to compile, so only the first run (or a changed shader) pays for it */
static unsigned long long fnv(const char *s, unsigned long long h) { while (*s) { h ^= (unsigned char)*s++; h *= 1099511628211ULL; } return h; }
static void shader_cache_path(const char *src, const char *entry, const char *target, wchar_t *out) {
    wchar_t dir[MAX_PATH];
    unsigned long long h = fnv(target, fnv(entry, fnv(src, 1469598103934665603ULL)));
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH)) { out[0] = 0; return; }
    _snwprintf(out, MAX_PATH, L"%s\\chippy", dir); CreateDirectoryW(out, NULL);
    _snwprintf(out, MAX_PATH, L"%s\\chippy\\shaders", dir); CreateDirectoryW(out, NULL);
    _snwprintf(out, MAX_PATH, L"%s\\chippy\\shaders\\%016llx.cso", dir, h);
}
static ID3DBlob *compile_src(const char *src, const char *entry, const char *target) {
    ID3DBlob *code = NULL, *err = NULL;
    wchar_t cache[MAX_PATH];
    shader_cache_path(src, entry, target, cache);
    if (cache[0]) {   /* cached? */
        HANDLE f = CreateFileW(cache, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD n = GetFileSize(f, NULL), got = 0;
            if (n && n != INVALID_FILE_SIZE && SUCCEEDED(D3DCreateBlob(n, &code)) && ReadFile(f, ID3D10Blob_GetBufferPointer(code), n, &got, NULL) && got == n) { CloseHandle(f); return code; }
            if (code) { ID3D10Blob_Release(code); code = NULL; }
            CloseHandle(f);
        }
    }
    if (FAILED(D3DCompile(src, strlen(src), "vglive.hlsl", NULL, NULL, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err))) {
        die(err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "shader compile failed");
    }
    if (cache[0]) {   /* keep it for next time (written whole, then renamed in, so a half-written file is never read) */
        wchar_t tmp[MAX_PATH];
        HANDLE f;
        DWORD w;
        _snwprintf(tmp, MAX_PATH, L"%s.%lu.tmp", cache, GetCurrentProcessId());
        f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            BOOL ok = WriteFile(f, ID3D10Blob_GetBufferPointer(code), (DWORD)ID3D10Blob_GetBufferSize(code), &w, NULL);
            CloseHandle(f);
            if (!ok || !MoveFileExW(tmp, cache, MOVEFILE_REPLACE_EXISTING)) DeleteFileW(tmp);
        }
    }
    return code;
}
static ID3DBlob *compile(const char *entry, const char *target) { return compile_src(HLSL, entry, target); }

static ID3D11Buffer *make_buffer(UINT bind, UINT size, const void *data, int dynamic) {
    D3D11_BUFFER_DESC d = {0};
    D3D11_SUBRESOURCE_DATA s = {0};
    ID3D11Buffer *b;
    d.ByteWidth = size; d.BindFlags = bind;
    d.Usage = dynamic ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT;
    d.CPUAccessFlags = dynamic ? D3D11_CPU_ACCESS_WRITE : 0;
    s.pSysMem = data;
    hr_ok(ID3D11Device_CreateBuffer(dev, &d, data ? &s : NULL, &b), "CreateBuffer");
    return b;
}
static void upload(ID3D11Buffer *b, const void *data, UINT size) {
    D3D11_MAPPED_SUBRESOURCE m;
    hr_ok(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "Map");
    memcpy(m.pData, data, size);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0);
}

static void build_sphere(void) {   /* unit sphere, 64 x 32 */
    enum { SU = 64, SV = 32 };
    static Vtx v[(SU + 1) * (SV + 1)];
    static unsigned short ix[SU * SV * 6];
    int i, j, n = 0, k = 0;
    for (j = 0; j <= SV; j++) for (i = 0; i <= SU; i++) {
        float th = PI * j / SV, ph = 2 * PI * i / SU;
        V3 p = v3(sinf(th) * cosf(ph), cosf(th), sinf(th) * sinf(ph));
        v[n].p[0] = v[n].n[0] = p.x; v[n].p[1] = v[n].n[1] = p.y; v[n].p[2] = v[n].n[2] = p.z; n++;
    }
    for (j = 0; j < SV; j++) for (i = 0; i < SU; i++) {
        unsigned short a = (unsigned short)(j * (SU + 1) + i), b = a + 1, c = a + SU + 1, d = c + 1;
        ix[k++] = a; ix[k++] = c; ix[k++] = b; ix[k++] = b; ix[k++] = c; ix[k++] = d;
    }
    vbSphere = make_buffer(D3D11_BIND_VERTEX_BUFFER, sizeof v, v, 0);
    ibSphere = make_buffer(D3D11_BIND_INDEX_BUFFER, sizeof ix, ix, 0);
    nSphereIdx = k;
}

/* tubes along polylines, parallel-transport frames; written into one dynamic vertex buffer */
#define MAXTUBEV 40000   /* three characters (body + brows) + ghosts; under 65536 for 16-bit indices */
static Vtx tubeV[MAXTUBEV];
static int nTubeV;
static unsigned short tubeIx[MAXTUBEV * 6];
static int tube_add(const V3 *pts, int n, float r) {   /* returns the index count added */
    int i, j, start = nTubeV, k0 = nTubeIdx;
    V3 T = norm(sub(pts[1], pts[0])), U = fabsf(T.z) < 0.9f ? v3(0, 0, 1) : v3(1, 0, 0), Nn = norm(cross(cross(T, U), T)), B;
    for (i = 0; i < n; i++) {
        V3 t2 = norm(sub(pts[i < n - 1 ? i + 1 : i], pts[i > 0 ? i - 1 : i]));
        Nn = norm(sub(Nn, mulf(t2, dot(Nn, t2)))); B = cross(t2, Nn);
        for (j = 0; j <= NS; j++) {
            float a = 2 * PI * j / NS;
            V3 d = add(mulf(Nn, cosf(a)), mulf(B, sinf(a))), p = add(pts[i], mulf(d, r));
            Vtx *v = &tubeV[nTubeV++];
            v->p[0] = p.x; v->p[1] = p.y; v->p[2] = p.z; v->n[0] = d.x; v->n[1] = d.y; v->n[2] = d.z;
        }
    }
    for (i = 0; i < n - 1; i++) for (j = 0; j < NS; j++) {
        unsigned short a = (unsigned short)(start + i * (NS + 1) + j), b = a + 1, c = a + NS + 1, d = c + 1;
        tubeIx[nTubeIdx++] = a; tubeIx[nTubeIdx++] = c; tubeIx[nTubeIdx++] = b;
        tubeIx[nTubeIdx++] = b; tubeIx[nTubeIdx++] = c; tubeIx[nTubeIdx++] = d;
    }
    return nTubeIdx - k0;
}

static int rtW, rtH, msaa = 1;
#define RELEASE(x) do { if (x) { IUnknown_Release((IUnknown *)(x)); (x) = NULL; } } while (0)
static void make_targets(void) {   /* colour (8x MSAA), depth, resolve and read-back copies at FW x FH; again when that changes */
    D3D11_TEXTURE2D_DESC t = {0};
    if (rtW == FW && rtH == FH) return;
    RELEASE(rtv); RELEASE(rtMS); RELEASE(dsv); RELEASE(dsMS); RELEASE(rtResolve); RELEASE(rtStage);
    t.Width = FW; t.Height = FH; t.MipLevels = 1; t.ArraySize = 1; t.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    t.SampleDesc.Count = msaa; t.Usage = D3D11_USAGE_DEFAULT; t.BindFlags = D3D11_BIND_RENDER_TARGET;
    hr_ok(ID3D11Device_CreateTexture2D(dev, &t, NULL, &rtMS), "rtMS");
    hr_ok(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)rtMS, NULL, &rtv), "rtv");
    t.Format = DXGI_FORMAT_D32_FLOAT; t.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    hr_ok(ID3D11Device_CreateTexture2D(dev, &t, NULL, &dsMS), "dsMS");
    hr_ok(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)dsMS, NULL, &dsv), "dsv");
    t.Format = DXGI_FORMAT_R8G8B8A8_UNORM; t.SampleDesc.Count = 1; t.BindFlags = 0;
    hr_ok(ID3D11Device_CreateTexture2D(dev, &t, NULL, &rtResolve), "resolve");
    t.Usage = D3D11_USAGE_STAGING; t.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr_ok(ID3D11Device_CreateTexture2D(dev, &t, NULL, &rtStage), "stage");
    rtW = FW; rtH = FH;
}

static void init_d3d(void) {
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    D3D11_TEXTURE2D_DESC t = {0};
    D3D11_INPUT_ELEMENT_DESC ie[2] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                       {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    D3D11_RASTERIZER_DESC rd = {0};
    D3D11_SAMPLER_DESC sd = {0};
    D3D11_DEPTH_STENCIL_VIEW_DESC dd = {0};
    D3D11_SHADER_RESOURCE_VIEW_DESC srd = {0};
    ID3DBlob *b;
    UINT q = 0;
    if (GetEnvironmentVariableA("VGLIVE_TEST_FAIL", NULL, 0)) die("Direct3D 11 unavailable (VGLIVE_TEST_FAIL is set)");   /* to test the failure path */
    hr_ok(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &fl, 1, D3D11_SDK_VERSION, &dev, NULL, &ctx), "D3D11CreateDevice");
    ID3D11Device_CheckMultisampleQualityLevels(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 8, &q);
    msaa = q ? 8 : 1;
    make_targets();
    /* the key light's shadow map */
    ZeroMemory(&t, sizeof t);
    t.Width = t.Height = SHADOW; t.MipLevels = 1; t.ArraySize = 1; t.Format = DXGI_FORMAT_R32_TYPELESS;
    t.SampleDesc.Count = 1; t.Usage = D3D11_USAGE_DEFAULT; t.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    hr_ok(ID3D11Device_CreateTexture2D(dev, &t, NULL, &shTex), "shadow");
    dd.Format = DXGI_FORMAT_D32_FLOAT; dd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    hr_ok(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)shTex, &dd, &shDsv), "shadow dsv");
    srd.Format = DXGI_FORMAT_R32_FLOAT; srd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; srd.Texture2D.MipLevels = 1;
    hr_ok(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)shTex, &srd, &shSrv), "shadow srv");
    sd.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT; sd.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_BORDER; sd.BorderColor[0] = 1; sd.MaxLOD = D3D11_FLOAT32_MAX;
    hr_ok(ID3D11Device_CreateSamplerState(dev, &sd, &shSmp), "sampler");
    /* shaders */
    b = compile("vs", "vs_5_0");
    hr_ok(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &vsMain), "vs");
    hr_ok(ID3D11Device_CreateInputLayout(dev, ie, 2, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), &layout), "layout");
    ID3D10Blob_Release(b);
    b = compile("vs_shadow", "vs_5_0");
    hr_ok(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &vsShadow), "vs_shadow");
    ID3D10Blob_Release(b);
    b = compile("ps", "ps_5_0");
    hr_ok(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &psMain), "ps");
    ID3D10Blob_Release(b);
    b = compile("ps_floor", "ps_5_0");
    hr_ok(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &psFloor), "ps_floor");
    ID3D10Blob_Release(b);
    {   /* premultiplied "over" for the floor shadow; depth tested, not written */
        D3D11_BLEND_DESC bd = {0};
        D3D11_DEPTH_STENCIL_DESC dsd = {0};
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp = bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        hr_ok(ID3D11Device_CreateBlendState(dev, &bd, &bsAlpha), "blend");
        dsd.DepthEnable = TRUE; dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO; dsd.DepthFunc = D3D11_COMPARISON_LESS;
        hr_ok(ID3D11Device_CreateDepthStencilState(dev, &dsd, &dsNoWrite), "depth");
    }
    {   /* a unit quad on the floor (y = 0), x and z in 0..1; placed by the world matrix */
        static const Vtx q[6] = {{{0, 0, 0}, {0, 1, 0}}, {{0, 0, 1}, {0, 1, 0}}, {{1, 0, 0}, {0, 1, 0}},
                                 {{1, 0, 0}, {0, 1, 0}}, {{0, 0, 1}, {0, 1, 0}}, {{1, 0, 1}, {0, 1, 0}}};
        vbFloor = make_buffer(D3D11_BIND_VERTEX_BUFFER, sizeof q, q, 0);
    }
    rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE; rd.MultisampleEnable = TRUE;
    hr_ok(ID3D11Device_CreateRasterizerState(dev, &rd, &rsNoCull), "rs");
    rd.DepthBias = 200; rd.SlopeScaledDepthBias = 2.0f;
    hr_ok(ID3D11Device_CreateRasterizerState(dev, &rd, &rsShadow), "rs shadow");
    cbFrame = make_buffer(D3D11_BIND_CONSTANT_BUFFER, sizeof(FrameCB), NULL, 1);
    cbObj = make_buffer(D3D11_BIND_CONSTANT_BUFFER, sizeof(ObjCB), NULL, 1);
    build_sphere();
    vbTube = make_buffer(D3D11_BIND_VERTEX_BUFFER, sizeof tubeV, NULL, 1);
    ibTube = make_buffer(D3D11_BIND_INDEX_BUFFER, sizeof tubeIx, NULL, 1);
}

/* ---------------------------------------------------------------- one frame */
#define PANEL 112.0f                /* anisotropy mode: each direction's panel width, page units */
static float camX = 44, camY = 52;   /* where the camera looks; anisotropy mode: the middle panel, a little lower */
static float viewH0 = 122, viewFH0 = 320, eyeDX = 0, eyeDY = 12, eyeZ = 290;   /* Chip mode: his own camera */
#define VIEWH (viewH0 * FH / viewFH0)       /* page units of height in the window: the same scale at any window height */
#define CAM_EYE v3(camX + eyeDX, camY + eyeDY, eyeZ)
#define CAM_AT v3(camX, camY, 0)
typedef struct { M4 world, nrm; float col[3], mat[4]; int tube; int first, count; } Draw;
static Draw draws[256];   /* up to three characters with 64 dots each */
static int nDraws;

static float lin(int c) { float s = c / 255.f; return s <= 0.04045f ? s / 12.92f : powf((s + 0.055f) / 1.055f, 2.4f); }
static void hexcol(const char *h, float *o) { int r, g, b; sscanf(h + 1, "%02x%02x%02x", &r, &g, &b); o[0] = lin(r); o[1] = lin(g); o[2] = lin(b); }

/* materials: roughness, subsurface, specular, bump (the Blender clay() values) */
static void add_sphere(V3 c, V3 r, M4 rot, const char *hex, float rough, float sss, float spec, float bump) {
    Draw *d;
    if (nDraws >= 256) return;
    d = &draws[nDraws++];
    {
    M4 rs = mmul(scalem(r), rot);
    d->world = mmul(rs, transm(c));
    d->nrm = mmul(scalem(v3(1 / r.x, 1 / r.y, 1 / r.z)), rot);
    hexcol(hex, d->col); d->mat[0] = rough; d->mat[1] = sss; d->mat[2] = spec; d->mat[3] = bump; d->tube = 0;
    }
}
static void add_tube(const V3 *pts, int n, float r, const char *hex, float rough, float sss, float spec, float bump) {
    Draw *d;
    if (nDraws >= 256 || nTubeV + n * (NS + 1) > MAXTUBEV) return;
    d = &draws[nDraws++];
    d->first = nTubeIdx; d->count = tube_add(pts, n, r);
    d->world = ident(); d->nrm = ident();
    hexcol(hex, d->col); d->mat[0] = rough; d->mat[1] = sss; d->mat[2] = spec; d->mat[3] = bump; d->tube = 1;
}

static void build_scene(const Rig *R, const char *body, const char *dot) {   /* appends; render() resets */
    int i, s;
    add_tube(R->pts, NL, R->rad, body, 0.55f, 0.25f, 0.35f, 1.0f);
    add_sphere(R->pts[0], v3(R->rad, R->rad, R->rad), ident(), body, 0.55f, 0.25f, 0.35f, 1.0f);
    add_sphere(R->pts[NL - 1], v3(R->rad, R->rad, R->rad), ident(), body, 0.55f, 0.25f, 0.35f, 1.0f);
    for (s = 0; s < 2; s++) {
        const Eye *e = &R->eyes[s];
        V3 d = v3(sinf(e->yaw) * cosf(e->pitch), sinf(e->pitch), cosf(e->yaw) * cosf(e->pitch));
        V3 pos = add(e->c, v3(d.x * e->r.x * 0.93f, d.y * e->r.y * 0.93f, d.z * e->r.z * 0.93f));
        V3 n = norm(v3(d.x / e->r.x, d.y / e->r.y, d.z / e->r.z));
        V3 bp[16];
        add_sphere(e->c, e->r, ident(), "#ece6dc", 0.65f, 0.45f, 0.2f, 0.3f);
        add_sphere(pos, v3(2.3f * e->ps, 3.0f * e->ps, 1.0f), align_z(n), "#1b1719", 0.5f, 0.0f, 0.25f, 0.0f);
        for (i = 0; i < 16; i++) {   /* the brow: a quadratic Bezier (Blender: NURBS order 3, endpoints) */
            float u = i / 15.f, a = (1 - u) * (1 - u), b = 2 * u * (1 - u), c = u * u;
            bp[i] = add(add(mulf(R->brows[s][0], a), mulf(R->brows[s][1], b)), mulf(R->brows[s][2], c));
        }
        add_tube(bp, 16, 0.95f, "#5c4339", 0.75f, 0.1f, 0.08f, 0.3f);
        add_sphere(bp[0], v3(0.95f, 0.95f, 0.95f), ident(), "#5c4339", 0.75f, 0.1f, 0.08f, 0.3f);
        add_sphere(bp[15], v3(0.95f, 0.95f, 0.95f), ident(), "#5c4339", 0.75f, 0.1f, 0.08f, 0.3f);
    }
    for (i = 0; i < R->nDots; i++) add_sphere(R->dots[i], v3(R->dotR[i], R->dotR[i], R->dotR[i]), ident(), dot, 0.55f, 0.2f, 0.35f, 1.0f);
}

static void m4f(const M4 *m, float *o) { memcpy(o, m->m, 64); }

static void render(const Rig *Rs, int nR, BYTE *outBGRA /* premultiplied, FW*FH*4 */) {
    const Rig *R = &Rs[0];
    FrameCB f = {0};
    ObjCB o;
    V3 eye = CAM_EYE, target = CAM_AT;
    float fov = 2 * atanf(VIEWH / 2 / len(sub(eye, target)));
    M4 view = look_at(eye, target, v3(0, 1, 0)), proj = persp(fov, (float)FW / FH, 50, 600), vp = mmul(view, proj);
    /* Blender's lights (render_frames.py): key / fill / rim, from target + offset, here as directions */
    V3 L[3] = {norm(v3(-70, 90, 110)), norm(v3(110, 20, 80)), norm(v3(20, 80, -90))};
    float LC[3][3] = {{1, 0.95f, 0.88f}, {0.85f, 0.9f, 1}, {1, 0.9f, 0.95f}}, LI[3];
    M4 lview = look_at(add(target, mulf(L[0], 300)), target, v3(0, 1, 0)), lvp = mmul(lview, ortho(220.f * FW / 380, 220, 1, 700));
    float clear[4] = {0, 0, 0, 0};
    UINT stride = sizeof(Vtx), off = 0;
    D3D11_VIEWPORT vpt = {0, 0, FW, FH, 0, 1}, svp = {0, 0, SHADOW, SHADOW, 0, 1};
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11ShaderResourceView *nullSrv = NULL;
    int i, y;
    LI[0] = look("key"); LI[1] = look("fill"); LI[2] = look("rim");
    nDraws = 0; nTubeV = 0; nTubeIdx = 0;
    for (i = 0; i < nR; i++) build_scene(&Rs[i], nR > 1 ? DIRHEX[i] : DIRHEX[0], nR > 1 ? DOTHEX[i] : "#3f7ee0");
    upload(vbTube, tubeV, nTubeV * sizeof(Vtx));
    upload(ibTube, tubeIx, nTubeIdx * sizeof(unsigned short));
    m4f(&vp, f.viewProj); m4f(&lvp, f.lightVP);
    f.camPos[0] = eye.x; f.camPos[1] = eye.y; f.camPos[2] = eye.z; f.camPos[3] = look("exposure");
    for (i = 0; i < 3; i++) {
        f.lDir[i][0] = L[i].x; f.lDir[i][1] = L[i].y; f.lDir[i][2] = L[i].z;
        f.lCol[i][0] = LC[i][0] * LI[i]; f.lCol[i][1] = LC[i][1] * LI[i]; f.lCol[i][2] = LC[i][2] * LI[i];
    }
    f.amb[0] = 0.75f * look("amb"); f.amb[1] = 0.72f * look("amb"); f.amb[2] = 0.8f * look("amb"); f.amb[3] = look("contrast");
    f.k1[0] = look("bump"); f.k1[1] = look("wrap"); f.k1[2] = look("shadow"); f.k1[3] = look("softness");
    f.k2[0] = look("ao"); f.k2[1] = look("spec"); f.k2[2] = look("sheen"); f.k2[3] = look("sat");
    for (i = 0; i < 2; i++) { f.spheres[i][0] = R->eyes[i].c.x; f.spheres[i][1] = R->eyes[i].c.y; f.spheres[i][2] = R->eyes[i].c.z; f.spheres[i][3] = R->eyes[i].r.x * 1.05f; }
    for (i = 0; i < 6 && i < R->nDots; i++) { f.spheres[2 + i][0] = R->dots[i].x; f.spheres[2 + i][1] = R->dots[i].y; f.spheres[2 + i][2] = R->dots[i].z; f.spheres[2 + i][3] = R->dotR[i]; }
    upload(cbFrame, &f, sizeof f);

    ID3D11DeviceContext_IASetInputLayout(ctx, layout);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &cbFrame);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 1, 1, &cbObj);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &cbFrame);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 1, 1, &cbObj);

    for (int pass = 0; pass < 2; pass++) {   /* 0: shadow map from the key light, 1: the picture */
        if (pass == 0) {
            ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &nullSrv);
            ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, NULL, shDsv);
            ID3D11DeviceContext_ClearDepthStencilView(ctx, shDsv, D3D11_CLEAR_DEPTH, 1, 0);
            ID3D11DeviceContext_RSSetViewports(ctx, 1, &svp);
            ID3D11DeviceContext_RSSetState(ctx, rsShadow);
            ID3D11DeviceContext_VSSetShader(ctx, vsShadow, NULL, 0);
            ID3D11DeviceContext_PSSetShader(ctx, NULL, NULL, 0);
        } else {
            ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, dsv);
            ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, clear);
            ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 1, 0);
            ID3D11DeviceContext_RSSetViewports(ctx, 1, &vpt);
            ID3D11DeviceContext_RSSetState(ctx, rsNoCull);
            ID3D11DeviceContext_VSSetShader(ctx, vsMain, NULL, 0);
            ID3D11DeviceContext_PSSetShader(ctx, psMain, NULL, 0);
            ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &shSrv);
            ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &shSmp);
        }
        for (i = 0; i < nDraws; i++) {
            Draw *d = &draws[i];
            m4f(&d->world, o.world); m4f(&d->nrm, o.nrm);
            o.color[0] = d->col[0]; o.color[1] = d->col[1]; o.color[2] = d->col[2]; o.color[3] = 1;
            memcpy(o.mat, d->mat, 16);
            upload(cbObj, &o, sizeof o);
            if (d->tube) {
                ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vbTube, &stride, &off);
                ID3D11DeviceContext_IASetIndexBuffer(ctx, ibTube, DXGI_FORMAT_R16_UINT, 0);
                ID3D11DeviceContext_DrawIndexed(ctx, d->count, d->first, 0);
            } else {
                ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vbSphere, &stride, &off);
                ID3D11DeviceContext_IASetIndexBuffer(ctx, ibSphere, DXGI_FORMAT_R16_UINT, 0);
                ID3D11DeviceContext_DrawIndexed(ctx, nSphereIdx, 0, 0);
            }
        }
    }
    if (fitMode) {
        ID3D11DeviceContext_OMSetBlendState(ctx, bsAlpha, NULL, 0xffffffff);
        ID3D11DeviceContext_OMSetDepthStencilState(ctx, dsNoWrite, 0);
        ID3D11DeviceContext_PSSetShader(ctx, psFloor, NULL, 0);
        ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vbFloor, &stride, &off);
        for (i = 0; i < nR; i++) {   /* a floor under each of them */
            float x0 = Rs[i].pts[0].x, x1 = Rs[i].pts[NL - 1].x;
            M4 w = mmul(scalem(v3(x1 - x0 + 40, 1, 60)), transm(v3(x0 - 18, 0, -30)));
            m4f(&w, o.world); m4f(&w, o.nrm);
            o.color[0] = x0; o.color[1] = Rs[i].pts[0].y; o.color[2] = x0; o.color[3] = x1;
            o.mat[0] = 0.22f; o.mat[1] = 0.5f; o.mat[2] = o.mat[3] = 0;
            upload(cbObj, &o, sizeof o);
            ID3D11DeviceContext_Draw(ctx, 6, 0);
        }
        ID3D11DeviceContext_PSSetShader(ctx, psMain, NULL, 0);
        for (int gd = 0; gd < nR; gd++) for (int k = 0; k < nStP; k++) {   /* a structure alone (nugget + it), as a ghost just behind its direction */
            V3 gp[NL];
            float ox = Rs[gd].pts[0].x, L = Rs[gd].pts[NL - 1].x - ox, z = Rs[gd].pts[0].z - 2.2f;
            int i2, first;
            if (ghostA[k][gd] < 0.01f) continue;
            for (i2 = 0; i2 < NL; i2++) {
                float hh = L * i2 / (NL - 1);
                gp[i2] = v3(ox + hh, R->pts[0].y + stCP[k] * mpage(stMP[k], hh / stAPd[k][gd]), z);
            }
            first = nTubeIdx;
            {
                int cnt = tube_add(gp, NL, R->rad * 0.8f);
                M4 id = ident();
                upload(vbTube, tubeV, nTubeV * sizeof(Vtx));
                upload(ibTube, tubeIx, nTubeIdx * sizeof(unsigned short));
                m4f(&id, o.world); m4f(&id, o.nrm);
                hexcol(nR > 1 ? DIRHEX[gd] : DIRHEX[0], o.color); o.color[3] = ghostA[k][gd];
                o.mat[0] = 0.55f; o.mat[1] = 0.25f; o.mat[2] = 0.2f; o.mat[3] = 0;
                upload(cbObj, &o, sizeof o);
                ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vbTube, &stride, &off);
                ID3D11DeviceContext_IASetIndexBuffer(ctx, ibTube, DXGI_FORMAT_R16_UINT, 0);
                ID3D11DeviceContext_DrawIndexed(ctx, cnt, first, 0);
            }
        }
        ID3D11DeviceContext_OMSetBlendState(ctx, NULL, NULL, 0xffffffff);
        ID3D11DeviceContext_OMSetDepthStencilState(ctx, NULL, 0);
    }
    ID3D11DeviceContext_ResolveSubresource(ctx, (ID3D11Resource *)rtResolve, 0, (ID3D11Resource *)rtMS, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)rtStage, (ID3D11Resource *)rtResolve);
    hr_ok(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)rtStage, 0, D3D11_MAP_READ, 0, &m), "Map stage");
    for (y = 0; y < FH; y++) {   /* RGBA (premultiplied by the MSAA resolve of an opaque scene over 0) -> BGRA */
        const BYTE *s = (const BYTE *)m.pData + y * m.RowPitch;
        BYTE *d = outBGRA + y * FW * 4;
        for (i = 0; i < FW; i++) { d[i * 4] = s[i * 4 + 2]; d[i * 4 + 1] = s[i * 4 + 1]; d[i * 4 + 2] = s[i * 4]; d[i * 4 + 3] = s[i * 4 + 3]; }
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)rtStage, 0);
}


/* ---------------------------------------------------------------- Chip: his rest pose from the baked mesh, physically based */
/* chip/live/bake.py makes chip-rest.mesh (his glTF export, in page units, by material) and studio.env (Blender's studio
   HDRI, which his steel reflects). Materials as chip/blender/materials.py: steel (metallic, roughness 0.13-0.24 by a slow
   noise), grip (blue vinyl, a light coat), enamel eyes (glossy coat), rock (the strata colours, mottled, very rough, gritty). */
static const char *HLSL_CHIP =
"cbuffer Frame : register(b0) {\n"
"  row_major float4x4 viewProj; row_major float4x4 lightVP; float4 camPos;\n"
"  float4 lDir[3]; float4 lCol[3]; float4 amb; float4 k1; float4 k2; float4 spheres[8];\n"
"};\n"
"cbuffer Obj : register(b1) { row_major float4x4 world; row_major float4x4 nrm; float4 color; float4 mat; };\n"
"cbuffer Chip : register(b2) { float4 sh[9]; float4 cp[4]; float4 lv[2]; };\n"
"Texture2D shadowTex : register(t0); SamplerComparisonState shadowSmp : register(s0);\n"
"Texture2DArray envLv : register(t1); SamplerState linSmp : register(s1);\n"
"struct VI { float3 p : POSITION; float3 n : NORMAL; float3 c : COLOR; };\n"
"struct VO { float4 h : SV_POSITION; float3 w : TEXCOORD0; float3 n : TEXCOORD1; float3 c : TEXCOORD2; };\n"
"VO vs(VI i) { VO o; float4 w = mul(float4(i.p, 1), world); o.w = w.xyz; o.h = mul(w, viewProj); o.n = mul(float4(i.n, 0), nrm).xyz; o.c = i.c; return o; }\n"
"float4 vs_shadow(VI i) : SV_POSITION { return mul(mul(float4(i.p, 1), world), lightVP); }\n"
"float hash(float3 p) { p = frac(p * 0.3183099 + 0.1); p *= 17.0; return frac(p.x * p.y * p.z * (p.x + p.y + p.z)); }\n"
"float vnoise(float3 x) { float3 i = floor(x), f = frac(x); f = f * f * (3 - 2 * f);\n"
"  return lerp(lerp(lerp(hash(i), hash(i + float3(1,0,0)), f.x), lerp(hash(i + float3(0,1,0)), hash(i + float3(1,1,0)), f.x), f.y),\n"
"              lerp(lerp(hash(i + float3(0,0,1)), hash(i + float3(1,0,1)), f.x), lerp(hash(i + float3(0,1,1)), hash(i + float3(1,1,1)), f.x), f.y), f.z); }\n"
"float fbm(float3 x) { return vnoise(x) * 0.5 + vnoise(x * 2.03) * 0.25 + vnoise(x * 4.1) * 0.15 + vnoise(x * 8.3) * 0.1; }\n"
"float3 agxContrast(float3 x) { float3 x2 = x * x, x4 = x2 * x2;\n"
"  return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232; }\n"
"float3 agx(float3 v) {\n"
"  const float3x3 m = float3x3(0.842479062253094, 0.0423282422610123, 0.0423756549057051, 0.0784335999999992, 0.878468636469772, 0.0784336,\n"
"                              0.0792237451477643, 0.0791661274605434, 0.879142973793104);\n"
"  v = mul(v, m); v = clamp(log2(max(v, 1e-10)), -12.47393, 4.026069); v = (v + 12.47393) / 16.500999; return agxContrast(v); }\n"
"float shadowAt(float3 w, float3 n) {\n"
"  float4 s = mul(float4(w + n * 0.6, 1), lightVP); float2 uv = s.xy * float2(0.5, -0.5) + 0.5; float d = s.z - 0.0015;\n"
"  float sum = 0; float r = k1.w / 2048.0; int i, j;\n"
"  [unroll] for (i = -2; i <= 2; i++) [unroll] for (j = -2; j <= 2; j++) sum += shadowTex.SampleCmpLevelZero(shadowSmp, uv + float2(i, j) * r, d);\n"
"  return sum / 25.0; }\n"
/* page directions (y up) -> Blender's (z up) -> the equirect */
"float2 equi(float3 d) { float3 b = float3(d.x, -d.z, d.y); float v = 0.5 - asin(clamp(b.z, -1, 1)) / 3.1415927;\n"
"  return float2(atan2(b.y, -b.x) / 6.2831853 + 0.5, v); }\n"
"float3 env(float3 d, float rough) {   /* the reflections pre-blurred per roughness (bake.py): blend the two levels around it */\n"
"  float2 uv = equi(d); float r[8] = {lv[0].x, lv[0].y, lv[0].z, lv[0].w, lv[1].x, lv[1].y, lv[1].z, lv[1].w}; float k = 0; int j;\n"
"  [loop] for (j = 0; j < 7; j++) if (rough > r[j]) k = j + saturate((rough - r[j]) / (r[j + 1] - r[j]));\n"
"  float k0 = floor(k); return lerp(envLv.SampleLevel(linSmp, float3(uv, k0), 0).rgb, envLv.SampleLevel(linSmp, float3(uv, min(k0 + 1, 7)), 0).rgb, k - k0) * cp[0].x; }\n"
"float3 irradiance(float3 d) { float3 b = float3(d.x, -d.z, d.y); float x = b.x, y = b.y, z = b.z;\n"
"  float3 e = 3.141593 * 0.282095 * sh[0].rgb + 2.094395 * 0.488603 * (sh[1].rgb * y + sh[2].rgb * z + sh[3].rgb * x)\n"
"           + 0.785398 * (1.092548 * (sh[4].rgb * x * y + sh[5].rgb * y * z + sh[7].rgb * x * z) + 0.315392 * sh[6].rgb * (3 * z * z - 1) + 0.546274 * sh[8].rgb * (x * x - y * y));\n"
"  return max(e, 0) * cp[0].x; }\n"
"float voronoiF1(float3 p) { float3 c = floor(p), f = frac(p); float d = 8; int x, y, z;\n"
"  [loop] for (x = -1; x <= 1; x++) [loop] for (y = -1; y <= 1; y++) [loop] for (z = -1; z <= 1; z++) {\n"
"    float3 o = float3(x, y, z), r = o + float3(hash(c + o), hash(c + o + 17.3), hash(c + o + 41.7)) - f; d = min(d, dot(r, r)); }\n"
"  return sqrt(d); }\n"
"float rockH(float3 p) { return fbm(p * cp[3].y) * 0.5 + voronoiF1(p * 0.6) * cp[3].z; }   /* materials.stone: grit + Voronoi pits (0.6) */\n"
"float smud(float3 p) { return vnoise(p) * 0.7 + vnoise(p * 2.03) * 0.3; }   /* broad octaves only: smudges, not facets */\n"
"float brushH(float3 p) { return fbm(float3(p.x * 0.12, p.y * cp[3].w, p.z * cp[3].w)); }   /* materials.steel's streaks along the head, at a width a pixel can hold */\n"
"float2 envBRDF(float r, float nv) { float4 c0 = float4(-1, -0.0275, -0.572, 0.022), c1 = float4(1, 0.0425, 1.04, -0.04); float4 q = r * c0 + c1;\n"
"  float a = min(q.x * q.x, exp2(-9.28 * nv)) * q.x + q.y; return float2(-1.04, 1.04) * a + q.zw; }\n"
"float ggx(float3 N, float3 H, float r) { float a2 = r * r * r * r, nh = saturate(dot(N, H)), d = nh * nh * (a2 - 1) + 1; return a2 / (3.14159 * d * d); }\n"
"float4 ps(VO i) : SV_TARGET {\n"
"  float3 N = normalize(i.n), V = normalize(camPos.xyz - i.w);\n"
"  int m = (int)mat.x;\n"
"  float3 base = color.rgb; float rough = mat.y, metal = 0, coat = mat.z, coatR = mat.w;\n"
"  if (m == 0 || m == 5 || m == 6) { metal = 1;\n"
"    float2 rr = m == 5 ? float2(0.07, 0.17) : m == 6 ? float2(0.22, 0.36) : float2(0.13, 0.24);   /* materials.steel: polished / satin / between */\n"
"    rough = lerp(rr.x, rr.y, saturate(fbm(i.w * cp[0].y)));   /* Blender: noise (scale 0.35) -> MapRange 0..1 onto the range: this makes the smudges */\n"
"    if (m != 5) { float e = 0.05; float3 g = float3(brushH(i.w + float3(e,0,0)) - brushH(i.w - float3(e,0,0)), brushH(i.w + float3(0,e,0)) - brushH(i.w - float3(0,e,0)),\n"
"                                                   brushH(i.w + float3(0,0,e)) - brushH(i.w - float3(0,0,e))) / (2 * e);\n"
"      N = normalize(N - (g - N * dot(g, N)) * cp[0].z); }\n"
"    { float e = 0.4; float3 q = i.w * cp[0].y;   /* a gentle wobble at the roughness noise's scale: the reflection breaks into smudges */\n"
"      float3 g = float3(smud(q + float3(e,0,0)) - smud(q - float3(e,0,0)), smud(q + float3(0,e,0)) - smud(q - float3(0,e,0)), smud(q + float3(0,0,e)) - smud(q - float3(0,0,e))) / (2 * e);\n"
"      N = normalize(N - (g - N * dot(g, N)) * cp[2].z * (m == 5 ? 0.3 : 1)); } }\n"
"  if (m == 4) {   /* the strata as materials.stone(): colour noise (scale 0.25) multiplied in at 0.35; grit + Voronoi pits as bump */\n"
"    float3 sc = pow(saturate(i.c), 2.2);   /* Blender reads the export's strata colours as sRGB: match what it rendered */\n"
"    float3 q0 = i.w * cp[3].x + 3.1, B = float3(fbm(q0), fbm(q0 + 5.2), fbm(q0 + 9.7));\n"
"    base = sc * (1 - cp[1].z + cp[1].z * B * 2) * cp[2].y;\n"
"    float bl = dot(base, float3(0.2126, 0.7152, 0.0722)); base = bl + (base - bl) * cp[2].w;\n"
"    base *= lerp(1, 0.55 + 0.9 * vnoise(i.w * cp[1].y + 7.7), cp[1].x);   /* the grain, in the colour (a bump this fine only aliases) */\n"
"    float e = 0.12; float3 g = float3(rockH(i.w + float3(e,0,0)) - rockH(i.w - float3(e,0,0)), rockH(i.w + float3(0,e,0)) - rockH(i.w - float3(0,e,0)),\n"
"                                     rockH(i.w + float3(0,0,e)) - rockH(i.w - float3(0,0,e))) / (2 * e);\n"
"    N = normalize(N - (g - N * dot(g, N)) * cp[1].w * saturate(dot(normalize(i.n), V) * 3)); }   /* no grit at grazing angles: no sparkles on the outline */\n"
"  if (dot(N, V) < 0) N = -N;\n"
"  float nv = saturate(dot(N, V)) + 1e-4; float3 F0 = metal > 0 ? base : 0.04;\n"
"  float3 c = 0; float sh0 = lerp(1, shadowAt(i.w, N), k1.z);\n"
"  [unroll] for (int l = 0; l < 2; l++) {\n"
"    float3 L = normalize(lDir[l].xyz), H = normalize(L + V); float ndl = saturate(dot(N, L)), vis = l == 0 ? sh0 : 1;\n"
"    float3 F = F0 + (1 - F0) * pow(1 - saturate(dot(H, V)), 5);\n"
"    float3 spec = min(F * ggx(N, H, max(rough, 0.05)) * 0.25 / max(nv * ndl, 0.05) * ndl, 8);\n"
"    float3 diff = (1 - metal) * base / 3.14159 * ndl;\n"
"    float3 cspec = coat * 0.04 * ggx(N, H, coatR) * 0.25 / max(nv * ndl, 0.05) * ndl;\n"
"    c += lCol[l].rgb * vis * (diff + spec * color.a + cspec);\n"
"  }\n"
"  float3 R = reflect(-V, N); float2 ab = envBRDF(rough, nv);\n"
"  float aoEnv = lerp(1, sh0, cp[2].x);\n"
"  c += (1 - metal) * base * irradiance(N) / 3.14159 * aoEnv;\n"
"  c += env(R, rough) * (F0 * ab.x + ab.y) * color.a * lerp(1, aoEnv, 0.5);\n"
"  if (coat > 0) { float cf = 0.04 + 0.96 * pow(1 - nv, 5); c = c * (1 - coat * cf) + env(R, coatR) * coat * cf; }\n"
"  c *= camPos.w;\n"
"  float3 t = agx(c);\n"
"  float lum = dot(t, float3(0.2126, 0.7152, 0.0722)); t = lum + (t - lum) * k2.w;\n"
"  t = saturate(0.5 + (t - 0.5) * amb.w);\n"
"  return float4(t, 1); }\n";

static int chipMode;
static wchar_t chipDir[MAX_PATH];        /* chip-rest.mesh and studio.env (chip/live/out) */
typedef struct { int mat, ni; ID3D11Buffer *vb, *ib; } CGroup;
static CGroup cgs[32];
static int ncg;
static ID3D11VertexShader *vsChip, *vsChipShadow;
static ID3D11PixelShader *psChip;
static ID3D11InputLayout *layoutChip;
static ID3D11ShaderResourceView *envLv;
static ID3D11SamplerState *linSmp;
static ID3D11Buffer *cbChip;
typedef struct { float sh[9][4]; float cp[4][4]; float lv[8]; } ChipCB;
static ChipCB chipCB;

static BYTE *read_all(const wchar_t *path, DWORD *n) {
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    BYTE *b;
    if (f == INVALID_HANDLE_VALUE) return NULL;
    *n = GetFileSize(f, NULL); b = (BYTE *)malloc(*n ? *n : 1);
    if (!ReadFile(f, b, *n, n, NULL)) { free(b); b = NULL; }
    CloseHandle(f);
    return b;
}

static ID3D11ShaderResourceView *env_texture(const float *rgb, int w, int h) {
    float *rgba = (float *)malloc((size_t)w * h * 16);
    D3D11_TEXTURE2D_DESC t = {0};
    D3D11_SUBRESOURCE_DATA sd = {0};
    ID3D11Texture2D *tex;
    ID3D11ShaderResourceView *v;
    int i;
    for (i = 0; i < w * h; i++) { rgba[i * 4] = rgb[i * 3]; rgba[i * 4 + 1] = rgb[i * 3 + 1]; rgba[i * 4 + 2] = rgb[i * 3 + 2]; rgba[i * 4 + 3] = 1; }
    t.Width = w; t.Height = h; t.MipLevels = 1; t.ArraySize = 1; t.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; t.SampleDesc.Count = 1;
    t.Usage = D3D11_USAGE_IMMUTABLE; t.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    sd.pSysMem = rgba; sd.SysMemPitch = w * 16;
    hr_ok(ID3D11Device_CreateTexture2D(dev, &t, &sd, &tex), "env texture");
    hr_ok(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)tex, NULL, &v), "env view");
    ID3D11Texture2D_Release(tex);
    free(rgba);
    return v;
}

static void chip_load(void) {   /* the mesh, the environment, the shaders; once */
    wchar_t path[MAX_PATH];
    DWORD n;
    BYTE *b, *p;
    int g, i;
    D3D11_INPUT_ELEMENT_DESC ie[3] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                       {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                       {"COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    D3D11_SAMPLER_DESC sd = {0};
    ID3DBlob *bl;
    if (vsChip) return;
    _snwprintf(path, MAX_PATH, L"%s\\chip-rest.mesh", chipDir);
    if (!(b = read_all(path, &n)) || memcmp(b, "CMSH", 4)) die("chip-rest.mesh not found or not a mesh (run chip/live/bake.py)");
    ncg = *(int *)(b + 4); p = b + 8;
    for (g = 0; g < ncg && g < 32; g++) {
        int mat = ((int *)p)[0], nv = ((int *)p)[1], ni = ((int *)p)[2];
        float *pos = (float *)(p + 12), *nr = pos + nv * 3, *col = nr + nv * 3;
        float *v = (float *)malloc((size_t)nv * 36);
        for (i = 0; i < nv; i++) { memcpy(v + i * 9, pos + i * 3, 12); memcpy(v + i * 9 + 3, nr + i * 3, 12); memcpy(v + i * 9 + 6, col + i * 3, 12); }
        cgs[g].mat = mat; cgs[g].ni = ni;
        cgs[g].vb = make_buffer(D3D11_BIND_VERTEX_BUFFER, nv * 36, v, 0);
        cgs[g].ib = make_buffer(D3D11_BIND_INDEX_BUFFER, ni * 4, col + nv * 3, 0);
        free(v);
        p = (BYTE *)(col + nv * 3) + ni * 4;
    }
    free(b);
    _snwprintf(path, MAX_PATH, L"%s\\studio.env", chipDir);
    if (!(b = read_all(path, &n)) || memcmp(b, "CEN2", 4)) die("studio.env not found or old (run chip/live/bake.py)");
    {
        int w = ((int *)b)[1], h = ((int *)b)[2], nl = ((int *)b)[3], l;
        float *rl = (float *)(b + 16), *img = rl + nl, *shc = img + (size_t)nl * w * h * 3;
        float *rgba = (float *)malloc((size_t)w * h * 16 * nl);
        D3D11_TEXTURE2D_DESC t = {0};
        D3D11_SUBRESOURCE_DATA sd2[8];
        ID3D11Texture2D *tex;
        if (nl > 8) die("studio.env: more than 8 roughness levels");
        for (l = 0; l < nl; l++) {
            for (i = 0; i < w * h; i++) { float *o = rgba + ((size_t)l * w * h + i) * 4, *ip = img + ((size_t)l * w * h + i) * 3; o[0] = ip[0]; o[1] = ip[1]; o[2] = ip[2]; o[3] = 1; }
            sd2[l].pSysMem = rgba + (size_t)l * w * h * 4; sd2[l].SysMemPitch = w * 16; sd2[l].SysMemSlicePitch = 0;
            chipCB.lv[l] = rl[l];
        }
        for (l = nl; l < 8; l++) chipCB.lv[l] = 1;
        t.Width = w; t.Height = h; t.MipLevels = 1; t.ArraySize = nl; t.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; t.SampleDesc.Count = 1;
        t.Usage = D3D11_USAGE_IMMUTABLE; t.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        hr_ok(ID3D11Device_CreateTexture2D(dev, &t, sd2, &tex), "env levels");
        hr_ok(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)tex, NULL, &envLv), "env levels view");
        ID3D11Texture2D_Release(tex);
        free(rgba);
        for (i = 0; i < 9; i++) { chipCB.sh[i][0] = shc[i * 3]; chipCB.sh[i][1] = shc[i * 3 + 1]; chipCB.sh[i][2] = shc[i * 3 + 2]; }
    }
    free(b);
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = D3D11_TEXTURE_ADDRESS_WRAP; sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxLOD = D3D11_FLOAT32_MAX;
    hr_ok(ID3D11Device_CreateSamplerState(dev, &sd, &linSmp), "linear sampler");
    bl = compile_src(HLSL_CHIP, "vs", "vs_5_0");
    hr_ok(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(bl), ID3D10Blob_GetBufferSize(bl), NULL, &vsChip), "chip vs");
    hr_ok(ID3D11Device_CreateInputLayout(dev, ie, 3, ID3D10Blob_GetBufferPointer(bl), ID3D10Blob_GetBufferSize(bl), &layoutChip), "chip layout");
    ID3D10Blob_Release(bl);
    bl = compile_src(HLSL_CHIP, "vs_shadow", "vs_5_0");
    hr_ok(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(bl), ID3D10Blob_GetBufferSize(bl), NULL, &vsChipShadow), "chip vs shadow");
    ID3D10Blob_Release(bl);
    bl = compile_src(HLSL_CHIP, "ps", "ps_5_0");
    hr_ok(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(bl), ID3D10Blob_GetBufferSize(bl), NULL, &psChip), "chip ps");
    ID3D10Blob_Release(bl);
    cbChip = make_buffer(D3D11_BIND_CONSTANT_BUFFER, sizeof(ChipCB), NULL, 1);
}

static void render_chip(BYTE *outBGRA) {
    FrameCB f = {0};
    ObjCB o = {0};
    V3 eye = CAM_EYE, target = CAM_AT;
    float fov = 2 * atanf(VIEWH / 2 / len(sub(eye, target)));
    M4 vp = mmul(look_at(eye, target, v3(0, 1, 0)), persp(fov, (float)FW / FH, 50, 700));
    /* Blender (materials.studio): key at target + (-4,-5,5) m, rim at (3,5,3) m; the HDRI does the rest */
    V3 L[2] = {norm(v3(-80, 100, 100)), norm(v3(60, 60, -100))};
    M4 lview = look_at(add(target, mulf(L[0], 300)), target, v3(0, 1, 0)), lvp = mmul(lview, ortho(240, 240, 1, 700)), id = ident();
    float clear[4] = {0, 0, 0, 0};
    UINT stride = 36, off = 0;
    D3D11_VIEWPORT vpt = {0, 0, (FLOAT)FW, (FLOAT)FH, 0, 1}, svp = {0, 0, SHADOW, SHADOW, 0, 1};
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11ShaderResourceView *nullSrv = NULL, *srvs[3];
    ID3D11SamplerState *smps[2];
    int i, y, g;
    static const char *HEX[7] = {"#b8babf", "#2a3f94", "#f4f2ec", "#0c0c10", "#ffffff", "#b8babf", "#b8babf"};
    static const float ROUGH[7] = {0.18f, 0.48f, 0.25f, 0.2f, 0.95f, 0.12f, 0.29f}, COAT[7][2] = {{0, 0.1f}, {0.25f, 0.35f}, {0.4f, 0.08f}, {0.4f, 0.08f}, {0, 0.1f}, {0, 0.1f}, {0, 0.1f}};
    chip_load();
    make_targets();
    m4f(&vp, f.viewProj); m4f(&lvp, f.lightVP);
    f.camPos[0] = eye.x; f.camPos[1] = eye.y; f.camPos[2] = eye.z; f.camPos[3] = look("c_exposure");
    for (i = 0; i < 2; i++) { float I = look(i ? "c_rim" : "c_key"); f.lDir[i][0] = L[i].x; f.lDir[i][1] = L[i].y; f.lDir[i][2] = L[i].z;
        f.lCol[i][0] = (i ? 0.9f : 1.0f) * I; f.lCol[i][1] = (i ? 0.95f : 0.96f) * I; f.lCol[i][2] = (i ? 1.0f : 0.9f) * I; }
    f.amb[3] = look("c_contrast");
    f.k1[2] = look("c_shadow"); f.k1[3] = look("softness");
    f.k2[1] = look("c_spec"); f.k2[3] = look("c_sat");
    upload(cbFrame, &f, sizeof f);
    chipCB.cp[0][0] = look("c_env"); chipCB.cp[0][1] = look("c_roughscale"); chipCB.cp[0][2] = look("c_brush"); chipCB.cp[0][3] = look("c_glossblend");
    chipCB.cp[3][0] = look("c_mottscale"); chipCB.cp[3][1] = look("c_gritscale"); chipCB.cp[3][2] = look("c_pits"); chipCB.cp[3][3] = look("c_brushfreq"); chipCB.cp[1][0] = look("c_grain"); chipCB.cp[1][1] = look("c_grainfreq"); chipCB.cp[1][2] = look("c_mottle"); chipCB.cp[1][3] = look("c_grit");
    chipCB.cp[2][0] = look("c_envshadow"); chipCB.cp[2][1] = look("c_rockalb"); chipCB.cp[2][2] = look("c_wobble"); chipCB.cp[2][3] = look("c_rocksat");
    upload(cbChip, &chipCB, sizeof chipCB);
    ID3D11DeviceContext_IASetInputLayout(ctx, layoutChip);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &cbFrame); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 1, 1, &cbObj);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &cbFrame); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 1, 1, &cbObj);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 2, 1, &cbChip);
    m4f(&id, o.world); m4f(&id, o.nrm);
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 0) {
            ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &nullSrv);
            ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, NULL, shDsv);
            ID3D11DeviceContext_ClearDepthStencilView(ctx, shDsv, D3D11_CLEAR_DEPTH, 1, 0);
            ID3D11DeviceContext_RSSetViewports(ctx, 1, &svp); ID3D11DeviceContext_RSSetState(ctx, rsShadow);
            ID3D11DeviceContext_VSSetShader(ctx, vsChipShadow, NULL, 0); ID3D11DeviceContext_PSSetShader(ctx, NULL, NULL, 0);
        } else {
            ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, dsv);
            ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, clear); ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 1, 0);
            ID3D11DeviceContext_RSSetViewports(ctx, 1, &vpt); ID3D11DeviceContext_RSSetState(ctx, rsNoCull);
            ID3D11DeviceContext_VSSetShader(ctx, vsChip, NULL, 0); ID3D11DeviceContext_PSSetShader(ctx, psChip, NULL, 0);
            srvs[0] = shSrv; srvs[1] = envLv; smps[0] = shSmp; smps[1] = linSmp;
            ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 2, srvs); ID3D11DeviceContext_PSSetSamplers(ctx, 0, 2, smps);
        }
        for (g = 0; g < ncg; g++) {
            int mt = cgs[g].mat < 7 ? cgs[g].mat : 0;
            hexcol(HEX[mt], o.color);
            if (mt == 0 || mt >= 5) { o.color[0] = 0.72f; o.color[1] = 0.73f; o.color[2] = 0.75f; }   /* steel's base colour, linear */
            if (mt == 2) { o.color[0] *= look("c_whitealb"); o.color[1] *= look("c_whitealb"); o.color[2] *= look("c_whitealb"); }
            o.color[3] = mt == 0 || mt >= 5 ? look("c_spec") : mt == 4 ? look("c_rockspec") : look("c_dspec");   /* specular strength by material */
            o.mat[0] = (float)mt; o.mat[1] = ROUGH[mt]; o.mat[2] = COAT[mt][0]; o.mat[3] = COAT[mt][1];
            upload(cbObj, &o, sizeof o);
            ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &cgs[g].vb, &stride, &off);
            ID3D11DeviceContext_IASetIndexBuffer(ctx, cgs[g].ib, DXGI_FORMAT_R32_UINT, 0);
            ID3D11DeviceContext_DrawIndexed(ctx, cgs[g].ni, 0, 0);
        }
    }
    ID3D11DeviceContext_ResolveSubresource(ctx, (ID3D11Resource *)rtResolve, 0, (ID3D11Resource *)rtMS, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)rtStage, (ID3D11Resource *)rtResolve);
    hr_ok(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)rtStage, 0, D3D11_MAP_READ, 0, &m), "Map stage");
    for (y = 0; y < FH; y++) {
        const BYTE *sp = (const BYTE *)m.pData + y * m.RowPitch;
        BYTE *d = outBGRA + y * FW * 4;
        for (i = 0; i < FW; i++) { d[i * 4] = sp[i * 4 + 2]; d[i * 4 + 1] = sp[i * 4 + 1]; d[i * 4 + 2] = sp[i * 4]; d[i * 4 + 3] = sp[i * 4 + 3]; }
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)rtStage, 0);
}

/* ---------------------------------------------------------------- fit mode: an experimental variogram, autofit, drag to adjust */
/* The model: a nugget plus up to three structures (spherical / exponential / Gaussian, each with a partial sill and a
   range). His body is the total; each structure has a joint on his body at its range; hovering or dragging a joint shows
   that structure alone (nugget + it) as a ghost behind him. */
static int nData[MAXDIR], onlyDir = -1;  /* onlyDir: fit one direction alone (the first pass of the anisotropic fit) */
static double dLag[MAXDIR][64], dGam[MAXDIR][64], dPairs[MAXDIR][64];
static double fNug, stC[MAXST], stA[MAXST][MAXDIR], ky, maxLag, kxd[MAXDIR], maxLagD[MAXDIR];   /* sills shared, a range per direction;
                                                     each direction has its own lag scale (kxd) and panel (x offset PANEL * d) */
static wchar_t csvPaths[MAXDIR][MAX_PATH], rotation[64];
static int nSt = 1, stM[MAXST], sel;      /* sel: the structure the menu acts on (last pointed at) */
static int lockC[MAXST], lockNug;         /* locked sills (and nugget): autofit keeps them, dragging changes only the range */
static int lockTotal;                     /* the total sill (nugget + sills) is fixed at lockTotalV; the free parts share it */
static double lockTotalV;
static const char *MODEL_NAME[3] = {"spherical", "exponential", "gaussian"}, *MODEL_ABBR[3] = {"sph", "exp", "gau"};
static wchar_t outPath[MAX_PATH];   /* --out, else <first csv>.fit.json */
static int submitted;
static Pose P;                           /* the live pose */

static double mfun(int m, double r) {
    if (m == 0) return r < 1 ? 1.5 * r - 0.5 * r * r * r : 1;
    if (m == 1) return 1 - exp(-3 * r);
    return 1 - exp(-3 * r * r);
}
static double total_sill(void) { double t = fNug; int k; for (k = 0; k < nSt; k++) t += stC[k]; return t; }
static double gamma_fit(int d, double h) { double g = fNug; int k; for (k = 0; k < nSt; k++) g += stC[k] * mfun(stM[k], h / stA[k][d]); return g; }

static int load_csv(const wchar_t *path, int d) {
    FILE *f = _wfopen(path, L"r");
    char line[512];
    nData[d] = 0;
    if (!f) return 0;
    while (fgets(line, sizeof line, f) && nData[d] < 64) {
        double v[3] = {0, 0, 1};
        int n = 0;
        char *t = strtok(line, ",; \t\r\n");
        while (t && n < 3) { char *e; double x = strtod(t, &e); if (e == t) break; v[n++] = x; t = strtok(NULL, ",; \t\r\n"); }
        if (n < 2 || v[0] <= 0) continue;   /* a header, a blank line, or lag 0 */
        dLag[d][nData[d]] = v[0]; dGam[d][nData[d]] = v[1]; dPairs[d][nData[d]] = n > 2 ? v[2] : 1; nData[d]++;
    }
    fclose(f);
    return nData[d] >= 3;
}

/* weighted least squares with non-negative coefficients (Cressie-style weights from the pair counts and the experimental
   values): for fixed shapes and ranges the model is linear in the nugget and the partial sills, so those come from a small
   normal-equation solve (dropping any that come out negative); the ranges from a log grid */
static double wls(const int *m, double a[MAXST][MAXDIR], int n, double *c /* n + 1: nugget, sills */) {
    double A[5][6], f[4], sse = 0, fixed[4], fixedSum = 0;
    int act[4], i, j, k, it, na, nr, d;
    fixed[0] = lockNug ? fNug : -1;
    for (k = 0; k < n; k++) fixed[k + 1] = lockC[k] ? stC[k] : -1;
    for (j = 0; j <= n; j++) { act[j] = fixed[j] < 0; if (fixed[j] >= 0) fixedSum += fixed[j]; }
    for (it = 0; it < 5; it++) {
        int idx[4];
        for (na = 0, j = 0; j <= n; j++) if (act[j]) idx[na++] = j;
        nr = na + (lockTotal && na ? 1 : 0);   /* with the total locked: one more row, sum(free) = total - locked (Lagrange) */
        memset(A, 0, sizeof A);
        for (d = 0; d < nDir; d++) {
            if (onlyDir >= 0 && d != onlyDir) continue;
            for (i = 0; i < nData[d]; i++) {
                double w = dPairs[d][i] / (dGam[d][i] * dGam[d][i] + 1e-12), gfree = dGam[d][i];
                f[0] = 1; for (k = 0; k < n; k++) f[k + 1] = mfun(m[k], dLag[d][i] / a[k][d]);
                for (j = 0; j <= n; j++) if (fixed[j] >= 0) gfree -= fixed[j] * f[j];   /* locked parts: known, off the right-hand side */
                for (j = 0; j < na; j++) { for (k = 0; k < na; k++) A[j][k] += w * f[idx[j]] * f[idx[k]]; A[j][nr] += w * f[idx[j]] * gfree; }
            }
        }
        if (nr > na) {
            double rest = lockTotalV - fixedSum;
            for (j = 0; j < na; j++) { A[j][na] = 1; A[na][j] = 1; }
            A[na][na] = 0; A[na][nr] = rest;
        }
        for (j = 0; j < nr; j++) {   /* Gauss-Jordan, partial pivoting */
            int pv = j; double t;
            for (k = j + 1; k < nr; k++) if (fabs(A[k][j]) > fabs(A[pv][j])) pv = k;
            for (k = 0; k <= nr; k++) { t = A[j][k]; A[j][k] = A[pv][k]; A[pv][k] = t; }
            if (fabs(A[j][j]) < 1e-30) A[j][j] = 1e-30;
            for (k = 0; k < nr; k++) if (k != j) { double r = A[k][j] / A[j][j]; int l; for (l = j; l <= nr; l++) A[k][l] -= r * A[j][l]; }
        }
        for (j = 0; j <= n; j++) c[j] = fixed[j] >= 0 ? fixed[j] : 0;
        for (j = 0; j < na; j++) c[idx[j]] = A[j][nr] / A[j][j];
        { int neg = 0; for (j = 0; j <= n; j++) if (act[j] && c[j] < 0) { act[j] = 0; c[j] = 0; neg = 1; } if (!neg) break; }
    }
    for (j = 0; j <= n; j++) if (c[j] < 0) c[j] = 0;
    for (d = 0; d < nDir; d++) {
        if (onlyDir >= 0 && d != onlyDir) continue;
        for (i = 0; i < nData[d]; i++) {
            double w = dPairs[d][i] / (dGam[d][i] * dGam[d][i] + 1e-12), r = dGam[d][i] - c[0];
            for (k = 0; k < n; k++) r -= c[k + 1] * mfun(m[k], dLag[d][i] / a[k][d]);
            sse += w * r * r;
        }
    }
    return sse;
}

/* one direction (d), shapes m: the best ranges from a log grid (structure ranges increasing), into a[.][d] */
static double grid_fit(const int *m, double a[MAXST][MAXDIR], int d) {
    static const int G[4] = {0, 400, 60, 26};
    double best = 1e300, grid[400], c[4], t[MAXST][MAXDIR];
    int g = G[nSt], i0, i1, i2, k, save = onlyDir;
    memcpy(t, a, sizeof t);
    onlyDir = nDir > 1 ? d : -1;
    for (k = 0; k < g; k++) grid[k] = maxLagD[d] * 0.03 * pow(100.0, k / (double)(g - 1));
    for (i0 = 0; i0 < g; i0++) for (i1 = nSt > 1 ? i0 + 1 : 0; i1 < (nSt > 1 ? g : 1); i1++) for (i2 = nSt > 2 ? i1 + 1 : 0; i2 < (nSt > 2 ? g : 1); i2++) {
        double e;
        t[0][d] = grid[i0]; t[1][d] = grid[i1]; t[2][d] = grid[i2];
        e = wls(m, t, nSt, c);
        if (e < best) { best = e; for (k = 0; k < nSt; k++) a[k][d] = t[k][d]; }
    }
    onlyDir = save;
    return best;
}

static void autofit(int tryShapes) {   /* tryShapes: every shape combination; else keep each structure's shape */
    double best = 1e300, a[MAXST][MAXDIR], c[4];
    int m[3], combo, ncombo = tryShapes ? (nSt == 1 ? 3 : nSt == 2 ? 9 : 27) : 1, k, d, sweep, gi;
    for (combo = 0; combo < ncombo; combo++) {
        double e;
        for (k = 0; k < nSt; k++) m[k] = tryShapes ? (combo / (k == 0 ? 1 : k == 1 ? 3 : 9)) % 3 : stM[k];
        memset(a, 0, sizeof a);
        for (d = 0; d < nDir; d++) grid_fit(m, a, d);            /* each direction alone */
        onlyDir = -1;
        e = wls(m, a, nSt, c);
        for (sweep = 0; nDir > 1 && sweep < 4; sweep++)          /* then together (shared nugget and sills): each range in turn */
            for (k = 0; k < nSt; k++) for (d = 0; d < nDir; d++) {
                double keep = a[k][d], bestA = keep;
                for (gi = 0; gi < 48; gi++) {
                    double ee;
                    a[k][d] = maxLagD[d] * 0.03 * pow(100.0, gi / 47.0);
                    ee = wls(m, a, nSt, c);
                    if (ee < e) { e = ee; bestA = a[k][d]; }
                }
                a[k][d] = bestA;
            }
        e = wls(m, a, nSt, c);
        if (e < best) {
            best = e; fNug = c[0];
            for (k = 0; k < nSt; k++) { stM[k] = m[k]; stC[k] = c[k + 1]; for (d = 0; d < nDir; d++) stA[k][d] = a[k][d]; }
        }
    }
}

/* data units -> his frame: the total sill lands where his shoulder sits (70) and the longest lag near his hand */
#define DIRX(d) (PANEL * (d))                /* each direction in its own panel */
static void fit_layout(void) {
    double maxG = 0, maxP = 0, ts;
    int i, d;
    maxLag = 0;
    for (d = 0; d < nDir; d++) maxLagD[d] = 0;
    for (d = 0; d < nDir; d++) for (i = 0; i < nData[d]; i++) {
        if (dLag[d][i] > maxLag) maxLag = dLag[d][i];
        if (dLag[d][i] > maxLagD[d]) maxLagD[d] = dLag[d][i];
        if (dGam[d][i] > maxG) maxG = dGam[d][i];
        if (dPairs[d][i] > maxP) maxP = dPairs[d][i];
    }
    nSt = 1; stM[0] = 0;
    autofit(1);
    ts = total_sill();
    for (d = 0; d < nDir; d++) kxd[d] = 84.0 / maxLagD[d];
    ky = 70.0 / (ts > maxG * 0.8 ? ts : maxG * 0.8);
    for (d = 0; d < nDir; d++) {
        nExp[d] = nData[d];
        for (i = 0; i < nData[d]; i++) {
            expPage[d][i] = v3((float)(DIRX(d) + dLag[d][i] * kxd[d]), (float)(dGam[d][i] * ky), -4.5f);   /* just behind his line */
            expR[d][i] = (float)(1.4 + 2.0 * sqrt(dPairs[d][i] / maxP));
        }
    }
}
static void pose_from_fit(int d) {   /* the pose (and the page-unit structures rig() reads) for direction d */
    double amax = 0;
    int k, e;
    P = REST; P.dotJ = 0; P.nested = 1;
    nStP = nSt;
    for (k = 0; k < nSt; k++) {
        stMP[k] = stM[k]; stCP[k] = (float)(stC[k] * ky); stAP[k] = (float)(stA[k][d] * kxd[d]);
        for (e = 0; e < nDir; e++) stAPd[k][e] = (float)(stA[k][e] * kxd[e]);
        if (stA[k][d] > amax) amax = stA[k][d];
    }
    P.nug = (float)(fNug * ky); P.rng = (float)(amax * kxd[d]);   /* eyes and the arm go by the longest range */
    P.len = (float)(maxLagD[d] * 1.06 * kxd[d] / P.rng); if (P.len < 1.06f) P.len = 1.06f;
    curDir = d;
}
static void rig_dir(int d, Pose q, float t, Rig *R) {   /* direction d's Mr Variogram, set back to his own depth */
    int i;
    float x = DIRX(d);
    Pose base;
    pose_from_fit(d);
    base = P; base.lx = q.lx; base.ly = q.ly;
    rig(&base, t, R);   /* the dots already sit in their panel */
    for (i = 0; i < NL; i++) R->pts[i].x += x;
    for (i = 0; i < 2; i++) { int j; R->eyes[i].c.x += x; for (j = 0; j < 3; j++) R->brows[i][j].x += x; }
}

/* screen <-> page: project through the camera; unproject the cursor onto the z = 0 plane */
static int to_screen(V3 p, float *sx, float *sy) {
    V3 eye = CAM_EYE, at = CAM_AT;
    float fov = 2 * atanf(VIEWH / 2 / len(sub(eye, at)));
    M4 vp = mmul(look_at(eye, at, v3(0, 1, 0)), persp(fov, (float)FW / FH, 50, 600));
    float x = p.x * vp.m[0][0] + p.y * vp.m[1][0] + p.z * vp.m[2][0] + vp.m[3][0];
    float y = p.x * vp.m[0][1] + p.y * vp.m[1][1] + p.z * vp.m[2][1] + vp.m[3][1];
    float w = p.x * vp.m[0][3] + p.y * vp.m[1][3] + p.z * vp.m[2][3] + vp.m[3][3];
    if (w <= 0) return 0;
    *sx = (x / w * 0.5f + 0.5f) * FW; *sy = (0.5f - y / w * 0.5f) * FH;
    return 1;
}
static V3 to_page(float sx, float sy) {
    V3 eye = CAM_EYE, at = CAM_AT, z = norm(sub(eye, at)), x = norm(cross(v3(0, 1, 0), z)), y = cross(z, x), d;
    float fov = 2 * atanf(VIEWH / 2 / len(sub(eye, at))), t = tanf(fov / 2), nx = sx / FW * 2 - 1, ny = 1 - sy / FH * 2;
    d = norm(sub(add(mulf(x, nx * t * FW / FH), mulf(y, ny * t)), z));
    return add(eye, mulf(d, -eye.z / d.z));
}

/* handles: 1 = his foot (nugget); 2.. = structure k's joint, at its range on his body (range across, partial sill up/down) */
static int hover, dragging;
static float grabDX, grabDY;   /* where on the handle it was grabbed: a drag keeps that offset, so grabbing doesn't make it jump */
/* handle ids: 1 = the foot (nugget, shared); 2 + d * MAXST + k = structure k's joint on direction d's line */
#define HJ(d, k) (2 + (d) * MAXST + (k))
static V3 handle_pos(int h) {
    V3 p;
    int d = h >= 2 ? (h - 2) / MAXST : 0, k = h >= 2 ? (h - 2) % MAXST : 0;
    pose_from_fit(d);
    p = h == 1 ? at_h(0, &P) : at_h((float)(stA[k][d] * kxd[d]), &P);
    p.x += DIRX(d);
    return p;
}
static int handle_at(float sx, float sy) {
    int h, best = 0, d, k;
    float bd = 16 * 16;
    for (d = 1; d < nDir; d++) {   /* the other panels' feet: the same nugget */
        float hx, hy, dd;
        pose_from_fit(d);
        if (to_screen(add(at_h(0, &P), v3(DIRX(d), 0, 0)), &hx, &hy) && (dd = (hx - sx) * (hx - sx) + (hy - sy) * (hy - sy)) < bd) { bd = dd; best = 1; }
    }
    for (h = 1; h < HJ(nDir - 1, MAXST - 1) + 1; h++) {
        if (h >= 2) { d = (h - 2) / MAXST; k = (h - 2) % MAXST; if (d >= nDir || k >= nSt) continue; }
        float hx, hy, d;
        if (!to_screen(handle_pos(h), &hx, &hy)) continue;
        d = (hx - sx) * (hx - sx) + (hy - sy) * (hy - sy);
        if (d < bd) { bd = d; best = h; }
    }
    return best;
}
static void drag_to(float sx, float sy) {
    V3 q = to_page(sx, sy);
    double g = q.y / ky;
    if (dragging == 1) {
        if (!lockNug) fNug = g < 0 ? 0 : g;
    } else if (dragging >= 2) {   /* range across (this direction only), sill up/down (shared by every direction) */
        int d = (dragging - 2) / MAXST, k = (dragging - 2) % MAXST, j;
        double r = (q.x - DIRX(d)) / kxd[d], rest;
        stA[k][d] = r < maxLagD[d] * 0.02 ? maxLagD[d] * 0.02 : r > maxLagD[d] * 3 ? maxLagD[d] * 3 : r;
        rest = fNug; for (j = 0; j < nSt; j++) if (j != k) rest += stC[j] * mfun(stM[j], stA[k][d] / stA[j][d]);
        if (!lockC[k]) { stC[k] = (g - rest) / mfun(stM[k], 1.0); if (stC[k] < 0) stC[k] = 0; }   /* the total passes through the cursor there */
    }
    if (lockTotal) {   /* the total stays: the other free parts (not the one dragged) give or take the difference, in proportion */
        int k, moved = dragging == 1 ? -1 : (dragging - 2) % MAXST;
        double diff = total_sill() - lockTotalV, others = 0;
        for (k = 0; k < nSt; k++) if (!lockC[k] && k != moved) others += stC[k];
        if (!lockNug && moved != -1) others += fNug;
        if (others > 1e-12 && diff <= others) {
            double sc = (others - diff) / others;
            for (k = 0; k < nSt; k++) if (!lockC[k] && k != moved) stC[k] *= sc;
            if (!lockNug && moved != -1) fNug *= sc;
        } else {   /* the others can't give that much: they go to 0 and the dragged part stops where the total allows */
            for (k = 0; k < nSt; k++) if (!lockC[k] && k != moved) stC[k] = 0;
            if (!lockNug && moved != -1) fNug = 0;
            diff = total_sill() - lockTotalV;
            if (moved == -1) fNug -= diff; else stC[moved] -= diff;
            if (fNug < 0) fNug = 0;
            if (moved >= 0 && stC[moved] < 0) stC[moved] = 0;
        }
    }
}

/* the readout and the handle glow, drawn into the premultiplied frame after the 3D render */
static void glow(BYTE *px, float cx, float cy, float r) {
    int x, y;
    for (y = (int)(cy - r); y <= (int)(cy + r); y++) for (x = (int)(cx - r); x <= (int)(cx + r); x++) {
        float d, a;
        BYTE *p;
        if (x < 0 || y < 0 || x >= FW || y >= FH) continue;
        d = sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy)) / r; if (d >= 1) continue;
        a = 0.45f * (1 - d) * (1 - d); p = px + (y * FW + x) * 4;
        p[0] = (BYTE)(255 * a + p[0] * (1 - a)); p[1] = (BYTE)(255 * a + p[1] * (1 - a)); p[2] = (BYTE)(255 * a + p[2] * (1 - a));
        p[3] = (BYTE)(255 * a + p[3] * (1 - a));
    }
}
static void readout_at(BYTE *px, const wchar_t *txt, float strength, int ox, int oyTop);
static void readout(BYTE *px, const wchar_t *txt, float strength) { readout_at(px, txt, strength, 8, -1); }   /* bottom-left */
static void readout_at(BYTE *px, const wchar_t *txt, float strength, int ox, int oyTop) {   /* a dark pill with white text (\n = next line) */
    enum { TW = 640, TH = 80 };
    static BYTE *tb; static HDC tdc; static HFONT font;
    BITMAPINFO bi = {0};
    RECT r = {0, 0, TW, TH};
    const wchar_t *ln[4];
    int x, y, pw = 0, lines = 0, lh = 16, ph, oy, i;
    if (!tdc) {
        HBITMAP b;
        bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = TW; bi.bmiHeader.biHeight = -TH; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        tdc = CreateCompatibleDC(NULL); b = CreateDIBSection(tdc, &bi, DIB_RGB_COLORS, (void **)&tb, NULL, 0); SelectObject(tdc, b);
        font = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    }
    for (ln[lines++] = txt; lines < 4 && (ln[lines] = wcschr(ln[lines - 1], L'\n')) != NULL; lines++) ln[lines]++;
    ph = lines * lh + 6; oy = oyTop >= 0 ? oyTop : FH - ph - 4;
    SelectObject(tdc, font);
    FillRect(tdc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
    SetTextColor(tdc, RGB(255, 255, 255)); SetBkMode(tdc, TRANSPARENT);
    for (i = 0; i < lines; i++) {
        const wchar_t *e = wcschr(ln[i], L'\n');
        int n = e ? (int)(e - ln[i]) : (int)wcslen(ln[i]);
        SIZE ext;
        GetTextExtentPoint32W(tdc, ln[i], n, &ext); TextOutW(tdc, 10, 3 + i * lh, ln[i], n);
        if (ext.cx + 20 > pw) pw = ext.cx + 20;
    }
    GdiFlush();
    if (pw > FW - ox - 8) pw = FW - ox - 8;
    if (pw > TW) pw = TW;
    for (y = 0; y < ph; y++) for (x = 0; x < pw; x++) {
        BYTE *d = px + ((oy + y) * FW + ox + x) * 4, *t = tb + (y * TW + x) * 4;
        float cxr = x < 11 ? 11.f - x : x > pw - 12 ? x - (pw - 12.f) : 0, cyr = y < 11 ? 11.f - y : y > ph - 12 ? y - (ph - 12.f) : 0;
        float edge = 1 - clampf(sqrtf(cxr * cxr + cyr * cyr) - 10, 0, 1);   /* rounded corners */
        float bg = 0.55f * strength * edge, ta = t[1] / 255.f * strength * edge, a, c = 255 * ta;
        a = ta + bg * (1 - ta);
        d[0] = (BYTE)(c + d[0] * (1 - a)); d[1] = (BYTE)(c + d[1] * (1 - a)); d[2] = (BYTE)(c + d[2] * (1 - a));
        d[3] = (BYTE)(255 * a + d[3] * (1 - a));
    }
}

static void fmt_num(wchar_t *o, double v) { _snwprintf(o, 31, L"%.3g", v); o[31] = 0; }
static void fit_text(wchar_t *o, int cap) {
    wchar_t a[32], b[32];
    int k, n;
    fmt_num(a, fNug);
    fmt_num(b, total_sill());
    n = _snwprintf(o, cap, L"nugget %s%s  \x00b7  total sill %s%s\n", a, lockNug ? L" (locked)" : L"", b, lockTotal ? L" (locked)" : L"");
    for (k = 0; k < nSt && n > 0 && n < cap; k++) {
        wchar_t c[32], d[32];
        fmt_num(c, stC[k]); fmt_num(d, stA[k][0]);
        if (nDir > 1) {
            wchar_t e2[32], e3[32];
            fmt_num(e2, stA[k][1]); fmt_num(e3, stA[k][2]);
            n += _snwprintf(o + n, cap - n, L"%s%hs  \x00b7  sill %s%s  \x00b7  ranges %s / %s / %s", k ? L"\n" : L"", MODEL_NAME[stM[k]], c, lockC[k] ? L" (locked)" : L"", d, e2, e3);
        } else n += _snwprintf(o + n, cap - n, L"%s%hs  \x00b7  sill %s%s  \x00b7  range %s", k ? L"\n" : L"", MODEL_NAME[stM[k]], c, lockC[k] ? L" (locked)" : L"", d);
    }
    o[cap - 1] = 0;
}

static void panel_labels(BYTE *px) {   /* anisotropy mode: which direction each panel is */
    int d;
    for (d = 0; nDir > 1 && d < nDir; d++) {
        float sx, sy;
        wchar_t t[32];
        if (!to_screen(v3(DIRX(d) - 4, 118, 0), &sx, &sy)) continue;
        _snwprintf(t, 31, L"%hs", DIRNAME[d]);
        readout_at(px, t, 0.8f, (int)sx, 6);
    }
}

static int submit(void) {   /* <csv>.fit.json beside the input */
    wchar_t out[MAX_PATH], *dot;
    FILE *f;
    int i;
    if (outPath[0]) wcscpy(out, outPath);
    else {
        wcsncpy(out, csvPaths[0], MAX_PATH - 12); out[MAX_PATH - 12] = 0;
        dot = wcsrchr(out, L'.'); if (dot && !wcschr(dot, L'\\')) *dot = 0;
        wcscat(out, L".fit.json");
    }
    if (!(f = _wfopen(out, L"w"))) return 0;
    fprintf(f, "{\n  \"nugget\": %.6g,\n  \"structures\": [\n", fNug);
    for (i = 0; i < nSt; i++) {
        if (nDir > 1) fprintf(f, "    {\"model\": \"%s\", \"sill\": %.6g, \"ranges\": [%.6g, %.6g, %.6g]}%s\n", MODEL_NAME[stM[i]], stC[i], stA[i][0], stA[i][1], stA[i][2], i < nSt - 1 ? "," : "");
        else fprintf(f, "    {\"model\": \"%s\", \"sill\": %.6g, \"range\": %.6g}%s\n", MODEL_NAME[stM[i]], stC[i], stA[i][0], i < nSt - 1 ? "," : "");
    }
    fprintf(f, "  ],\n  \"total_sill\": %.6g,\n", total_sill());
    if (nDir > 1) {
        char rot[64];
        WideCharToMultiByte(CP_UTF8, 0, rotation, -1, rot, 64, NULL, NULL);
        fprintf(f, "  \"directions\": [\"major\", \"semi-major\", \"minor\"],\n");
        if (rot[0]) { double az = 0, dip = 0, rake = 0; sscanf(rot, "%lf,%lf,%lf", &az, &dip, &rake); fprintf(f, "  \"rotation\": {\"azimuth\": %.6g, \"dip\": %.6g, \"rake\": %.6g},\n", az, dip, rake); }
    }
    fprintf(f, "  \"experimental\": [\n");
    {
        int d;
        for (d = 0; d < nDir; d++) {
            if (nDir > 1) fprintf(f, "    [\n");
            for (i = 0; i < nData[d]; i++) fprintf(f, "%s{\"lag\": %.6g, \"gamma\": %.6g, \"pairs\": %.6g}%s\n", nDir > 1 ? "      " : "    ", dLag[d][i], dGam[d][i], dPairs[d][i], i < nData[d] - 1 ? "," : "");
            if (nDir > 1) fprintf(f, "    ]%s\n", d < nDir - 1 ? "," : "");
        }
    }
    fprintf(f, "  ]\n}\n");
    fclose(f);
    submitted = 1;
    return 1;
}

/* ---------------------------------------------------------------- output */
static void save_bmp(const wchar_t *path, const BYTE *pre) {   /* 32-bit bottom-up BMP, straight alpha */
    FILE *f = _wfopen(path, L"wb");
    BITMAPFILEHEADER fh = {0}; BITMAPINFOHEADER ih = {0};
    int x, y;
    if (!f) die("cannot write the shot");
    fh.bfType = 0x4D42; fh.bfOffBits = sizeof fh + sizeof ih; fh.bfSize = fh.bfOffBits + FW * FH * 4;
    ih.biSize = sizeof ih; ih.biWidth = FW; ih.biHeight = FH; ih.biPlanes = 1; ih.biBitCount = 32; ih.biSizeImage = FW * FH * 4;
    fwrite(&fh, sizeof fh, 1, f); fwrite(&ih, sizeof ih, 1, f);
    for (y = FH - 1; y >= 0; y--) for (x = 0; x < FW; x++) {
        const BYTE *p = pre + (y * FW + x) * 4; BYTE o[4]; int a = p[3];
        o[0] = a ? (BYTE)min(255, p[0] * 255 / a) : 0; o[1] = a ? (BYTE)min(255, p[1] * 255 / a) : 0; o[2] = a ? (BYTE)min(255, p[2] * 255 / a) : 0; o[3] = (BYTE)a;
        fwrite(o, 4, 1, f);
    }
    fclose(f);
}

static HWND hwnd;
static HDC memdc;
static HBITMAP dib;
static BYTE *dibBits;
static DWORD t0;

/* redraw only on change: the cursor (the eyes follow it), hover, a drag, the model's values, a ghost fading; Chip is a
   still pose (drawn once); Mr Variogram's demo pose jiggles, so that one keeps going */
static int ghostsMoving, framesOwed = 2, lastHover = -1;
static double lastSig;
static float eyeSX[MAXDIR], eyeSY[MAXDIR], lastLook[MAXDIR][2];   /* each Mr Variogram's eyes on screen (from the last frame) and where they looked */
#define LOOK_X(d, cx) clampf(((cx) - eyeSX[d]) / 45, -3, 3)       /* the eyes turn toward the cursor, up to a limit */
#define LOOK_Y(d, cy) clampf((eyeSY[d] - (cy)) / 45, -3, 3)
static double fit_sig(void) {
    double g = fNug * 7.1 + nSt * 13 + sel * 0.17 + lockNug * 3.3 + lockTotal * 5.9 + lockTotalV;
    int k, d;
    for (k = 0; k < nSt; k++) { g += stC[k] * (k + 2.3) + stM[k] * (k + 1.7) + lockC[k] * (k + 9.1); for (d = 0; d < nDir; d++) g += stA[k][d] * (k + 1 + d * 0.37); }
    return g;
}
static int need_frame(float cx, float cy) {
    double sig;
    int changed;
    if (chipMode) return framesOwed > 0 ? (framesOwed--, 1) : 0;
    if (!fitMode) return 1;
    sig = fit_sig();
    {   /* the cursor matters only where it changes something: where the eyes point (they stop at their limit), or the hover */
        int d, h = dragging ? dragging : (cx >= 0 && cy >= 0 && cx < FW && cy < FH) ? handle_at(cx, cy) : 0;
        changed = dragging || h != lastHover || sig != lastSig || ghostsMoving || framesOwed > 0;
        for (d = 0; d < nDir; d++) {
            float lx = LOOK_X(d, cx), ly = LOOK_Y(d, cy);
            if (fabsf(lx - lastLook[d][0]) > 0.03f || fabsf(ly - lastLook[d][1]) > 0.03f) { changed = 1; lastLook[d][0] = lx; lastLook[d][1] = ly; }
        }
        lastHover = h;
    }
    lastSig = sig;
    if (framesOwed > 0) framesOwed--;
    return changed;
}

/* one frame into buf (FW x FH, premultiplied BGRA); cx, cy = the cursor in window pixels */
static void frame_into(BYTE *buf, float cx, float cy) {
    static Rig Rs[MAXDIR];
    Pose q = fitMode ? P : REST;
    if (chipMode) { render_chip(buf); return; }
    make_targets();
    if (fitMode) {
        int d;
        if (!dragging) hover = (cx >= 0 && cy >= 0 && cx < FW && cy < FH) ? handle_at(cx, cy) : 0;
        {   /* the pointed-at structure's ghost fades in (in that direction), the others out */
            int k, h = dragging ? dragging : hover, onD = h >= 2 ? (h - 2) / MAXST : -1, onK = h >= 2 ? (h - 2) % MAXST : -1;
            if (onK >= 0) sel = onK;
            ghostsMoving = 0;
            for (k = 0; k < MAXST; k++) for (d = 0; d < MAXDIR; d++) {
                float target = k == onK && d == onD && (nSt > 1 || nDir > 1) ? 0.42f : 0;
                ghostA[k][d] += (target - ghostA[k][d]) * 0.18f;
                if (fabsf(target - ghostA[k][d]) > 0.004f) ghostsMoving = 1; else ghostA[k][d] = target;
            }
        }
        for (d = 0; d < nDir; d++) {   /* each of them watches the cursor */
            float ex, ey;
            Pose qd = q;
            Rig tmp;
            rig_dir(d, q, 0, &tmp);
            if (to_screen(tmp.eyes[0].c, &ex, &ey)) { eyeSX[d] = ex; eyeSY[d] = ey; qd.lx = LOOK_X(d, cx); qd.ly = LOOK_Y(d, cy); }
            rig_dir(d, qd, (float)(GetTickCount() - t0), &Rs[d]);
        }
        render(Rs, nDir, buf);
        {
            wchar_t txt[160];
            float hx, hy;
            if ((hover || dragging) && to_screen(handle_pos(dragging ? dragging : hover), &hx, &hy)) glow(buf, hx, hy, 14);
            fit_text(txt, 160);
            readout(buf, txt, hover || dragging ? 1.0f : 0.6f);
            panel_labels(buf);
        }
    } else {
        rig(&q, (float)(GetTickCount() - t0), &Rs[0]);
        render(Rs, 1, buf);
    }
}

/* fit-mode input: shared by the standalone window and chippy.exe */
enum { FIT_GOING, FIT_SUBMITTED, FIT_CLOSED };
static int fit_hit(float x, float y) { return fitMode && (dragging || handle_at(x, y)); }
static void fit_down(HWND h, float mx, float my) {
    float hx, hy;
    if (!fitMode) return;
    dragging = handle_at(mx, my);
    if (!dragging) return;
    grabDX = grabDY = 0;
    if (to_screen(handle_pos(dragging), &hx, &hy)) { grabDX = mx - hx; grabDY = my - hy; }
    SetCapture(h);
}
static void fit_move(float mx, float my) { if (dragging) drag_to(mx - grabDX, my - grabDY); }
static void fit_up(void) { if (dragging) { dragging = 0; ReleaseCapture(); } }
static int fit_menu(HWND h) {   /* the right-click menu; returns FIT_GOING, or how it ended */
    HMENU m = CreatePopupMenu();
    POINT pt;
    int cmd, r = FIT_GOING;
    GetCursorPos(&pt);
    if (fitMode) {
        wchar_t lab[64];
        if (sel >= nSt) sel = nSt - 1;
        if (nSt > 1) { _snwprintf(lab, 63, L"Structure %d of %d (the one you last pointed at)", sel + 1, nSt); AppendMenuW(m, MF_STRING | MF_GRAYED, 0, lab); }
        AppendMenuW(m, MF_STRING | (stM[sel] == 0 ? MF_CHECKED : 0), 10, L"&Spherical");
        AppendMenuW(m, MF_STRING | (stM[sel] == 1 ? MF_CHECKED : 0), 11, L"&Exponential");
        AppendMenuW(m, MF_STRING | (stM[sel] == 2 ? MF_CHECKED : 0), 12, L"&Gaussian");
        _snwprintf(lab, 63, nSt > 1 ? L"&Lock structure %d's sill" : L"&Lock the sill", sel + 1);
        AppendMenuW(m, MF_STRING | (lockC[sel] ? MF_CHECKED : 0), 50, lab);
        AppendMenuW(m, MF_STRING | (lockNug ? MF_CHECKED : 0), 51, L"Lock the &nugget");
        AppendMenuW(m, MF_STRING | (lockTotal ? MF_CHECKED : 0), 52, L"Lock the &total sill");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING | (nSt >= MAXST ? MF_GRAYED : 0), 40, L"A&dd a structure");
        _snwprintf(lab, 63, L"&Remove structure %d", sel + 1);
        AppendMenuW(m, MF_STRING | (nSt <= 1 ? MF_GRAYED : 0), 41, lab);
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, 20, L"&Autofit (try every model)");
        AppendMenuW(m, MF_STRING, 21, L"Autofit &these models");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, 30, L"Su&bmit");
    }
    AppendMenuW(m, MF_STRING, 1, L"&Close");
    SetForegroundWindow(h);
    cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, NULL);
    if (cmd >= 10 && cmd <= 12) stM[sel] = cmd - 10;   /* keeps the values: compare shapes at the same sill and range */
    else if (cmd == 50) lockC[sel] = !lockC[sel];
    else if (cmd == 51) lockNug = !lockNug;
    else if (cmd == 52) { lockTotal = !lockTotal; lockTotalV = total_sill(); }
    else if (cmd == 40 && nSt < MAXST) {   /* a new structure past the longest range, then refit with the shapes as they are */
        int k, d;
        for (d = 0; d < nDir; d++) { double amax = 0; for (k = 0; k < nSt; k++) if (stA[k][d] > amax) amax = stA[k][d]; stA[nSt][d] = amax * 2; }
        stM[nSt] = 0; stC[nSt] = total_sill() * 0.1; lockC[nSt] = 0; sel = nSt; nSt++;
        autofit(0);
    }
    else if (cmd == 41 && nSt > 1) {
        int k, d;
        for (k = sel; k < nSt - 1; k++) { stM[k] = stM[k + 1]; stC[k] = stC[k + 1]; lockC[k] = lockC[k + 1]; for (d = 0; d < MAXDIR; d++) stA[k][d] = stA[k + 1][d]; }
        lockC[nSt - 1] = 0; nSt--; if (sel >= nSt) sel = nSt - 1;
    }
    else if (cmd == 20) autofit(1);
    else if (cmd == 21) autofit(0);
    else if (cmd == 30) { if (submit()) r = FIT_SUBMITTED; else MessageBoxW(h, L"Couldn't write the .fit.json file.", L"Mr Variogram", MB_ICONERROR); }
    else if (cmd == 1) r = FIT_CLOSED;
    DestroyMenu(m);
    return r;
}
static int fit_key(WPARAM wp) {
    if (wp == VK_ESCAPE) return FIT_CLOSED;
    if (wp == VK_RETURN && fitMode && submit()) return FIT_SUBMITTED;   /* Enter = Submit */
    return FIT_GOING;
}

/* the options (the command line, or chippy.exe's fit): resets the fit state first; NULL, or what's wrong */
static const char *fit_args(int argc, wchar_t **argv, wchar_t **shot, int *atSet, int *atX, int *atY) {
    int i;
    fitMode = 0; nDir = 1; nSt = 1; sel = 0; hover = dragging = 0; submitted = 0; lockNug = lockTotal = 0;
    memset(lockC, 0, sizeof lockC); memset(ghostA, 0, sizeof ghostA); outPath[0] = 0; rotation[0] = 0;
    for (i = 0; i < argc; i++) {
        if (!wcscmp(argv[i], L"--shot") && i + 1 < argc) { if (shot) *shot = argv[i + 1]; i++; }
        else if (!wcscmp(argv[i], L"--out") && i + 1 < argc) GetFullPathNameW(argv[++i], MAX_PATH, outPath, NULL);
        else if (!wcscmp(argv[i], L"--at") && i + 1 < argc) { int ok = swscanf(argv[++i], L"%d,%d", atX, atY) == 2; if (atSet) *atSet = ok; }
        else if (!wcscmp(argv[i], L"--fit") && i + 1 < argc) {
            GetFullPathNameW(argv[++i], MAX_PATH, csvPaths[0], NULL);
            if (!load_csv(csvPaths[0], 0)) return "--fit needs a CSV of lag,gamma[,pairs] with at least 3 rows";
            fitMode = 1; nDir = 1; fit_layout();
        }
        else if (!wcscmp(argv[i], L"--aniso") && i + 3 < argc) {   /* three directional variograms: major, semi-major, minor */
            int d;
            for (d = 0; d < 3; d++) {
                GetFullPathNameW(argv[++i], MAX_PATH, csvPaths[d], NULL);
                if (!load_csv(csvPaths[d], d)) return "--aniso needs three CSVs (major, semi-major, minor) of lag,gamma[,pairs], 3+ rows each";
            }
            fitMode = 1; nDir = 3; fit_layout();
        }
        else if (!wcscmp(argv[i], L"--lock") && i + 1 < argc) {   /* nugget, total, or a structure number (from 1) */
            wchar_t *v = argv[++i];
            if (!wcscmp(v, L"nugget")) lockNug = 1;
            else if (!wcscmp(v, L"total")) { if (!lockTotal) lockTotalV = total_sill(); lockTotal = 1; }
            else { int k = _wtoi(v) - 1; if (k >= 0 && k < MAXST) lockC[k] = 1; }
        }
        else if (!wcscmp(argv[i], L"--refit")) autofit(0);   /* refit with the shapes and locks as they are */
        else if (!wcscmp(argv[i], L"--set-sill") && i + 1 < argc) { int k; double v; if (swscanf(argv[++i], L"%d=%lf", &k, &v) == 2 && k >= 1 && k <= MAXST) stC[k - 1] = v; }
        else if (!wcscmp(argv[i], L"--set-nugget") && i + 1 < argc) fNug = _wtof(argv[++i]);
        else if (!wcscmp(argv[i], L"--set-total") && i + 1 < argc) { lockTotalV = _wtof(argv[++i]); lockTotal = 1; }
        else if (!wcscmp(argv[i], L"--rotation") && i + 1 < argc) { wcsncpy(rotation, argv[++i], 63); rotation[63] = 0; }
        else if (!wcscmp(argv[i], L"--chip")) {   /* Chip, live (prototype): --chip [dir of chip-rest.mesh + studio.env] */
            chipMode = 1;
            if (i + 1 < argc && wcsncmp(argv[i + 1], L"--", 2) && !wcschr(argv[i + 1], L'=')) GetFullPathNameW(argv[++i], MAX_PATH, chipDir, NULL);
            else {   /* the lab / repo layout: <exe>\..\..\..\chip\live\out */
                wchar_t *q;
                GetModuleFileNameW(NULL, chipDir, MAX_PATH);
                if ((q = wcsrchr(chipDir, L'\\')) != NULL) *q = 0;
                wcscat(chipDir, L"\\..\\..\\..\\chip\\live\\out");
            }
        }
        else if (!wcscmp(argv[i], L"--structures") && i + 1 < argc && fitMode) {   /* start with N structures (autofitted) */
            int n = _wtoi(argv[++i]), k;
            if (n < 1) n = 1; if (n > MAXST) n = MAXST;
            for (k = nSt; k < n; k++) { int d; stM[k] = 0; for (d = 0; d < MAXDIR; d++) stA[k][d] = stA[k - 1][d] * 2; stC[k] = 0; }
            nSt = n; autofit(1);
        }
        else if (wcschr(argv[i], L'=')) { char kv[128]; WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, kv, 128, NULL, NULL); look_set(kv); }
    }
    if (nDir > 1) { FW = 960; FH = 380; camX = 44 + PANEL; camY = 52 - (122.f * 380 / 320 - 122) / 2; }   /* three panels, a strip below for the readout */
    else { FW = 380; FH = 320; camX = 44; camY = 52; }
    if (chipMode) {   /* his own camera (chip/out/frames.json): eye (0, 48, 300), target (4, 36, 0), 28.05 degrees; a 160 x 150 sprite, here at 2x */
        FW = 320; FH = 300; camX = 4; camY = 36; eyeDX = -4; eyeDY = 12; eyeZ = 300;
        viewH0 = 2 * tanf(28.0486f * 3.14159265f / 360) * sqrtf(4 * 4 + 12 * 12 + 300 * 300); viewFH0 = 300;
    }
    return NULL;
}

#ifdef VG_EMBED
/* ---------------------------------------------------------------- for chippy.exe: the fit inside its own window */
static int d3dUp;
const char *vg_begin(HWND h, int argc, wchar_t **argv) {   /* NULL, or what's wrong; the arguments are fit_args' */
    const char *e = fit_args(argc, argv, NULL, NULL, NULL, NULL);
    jmp_buf jb;
    if (e) return e;
    if (!fitMode) return "no variogram given";
    hwnd = h; framesOwed = 2; lastHover = -1; memset(lastLook, 0, sizeof lastLook);
    if (!d3dUp) {
        vgJump = &jb;
        if (setjmp(jb)) { vgJump = NULL; fitMode = 0; dev = NULL; ctx = NULL; rtW = rtH = 0; return vgErr; }   /* tried again next time */
        init_d3d(); d3dUp = 1;
        vgJump = NULL;
    }
    t0 = GetTickCount();
    return NULL;
}
void vg_size(int *w, int *h) { *w = FW; *h = FH; }
const char *vg_frame(BYTE *buf, int cx, int cy, int *drawn) {   /* NULL, or the Direct3D error that ended it; *drawn: a new frame */
    jmp_buf jb;
    *drawn = 0;
    if (!need_frame((float)cx, (float)cy)) return NULL;
    *drawn = 1;
    vgJump = &jb;
    if (setjmp(jb)) { vgJump = NULL; d3dUp = 0; dev = NULL; ctx = NULL; rtW = rtH = 0; return vgErr; }
    frame_into(buf, (float)cx, (float)cy);
    vgJump = NULL;
    return NULL;
}
int vg_hit(int x, int y) { return fit_hit((float)x, (float)y); }
int vg_hot(void) { return hover || dragging; }
void vg_down(HWND h, int x, int y) { fit_down(h, (float)x, (float)y); }
void vg_move(int x, int y) { fit_move((float)x, (float)y); }
void vg_up(void) { fit_up(); }
int vg_menu(HWND h) { return fit_menu(h); }
int vg_key(WPARAM wp) { return fit_key(wp); }
void vg_end(void) { fitMode = 0; dragging = hover = 0; }
#else
static void present(void) {
    POINT src = {0, 0}, cur;
    SIZE sz;
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    RECT wr;
    GetCursorPos(&cur); GetWindowRect(hwnd, &wr);
    if (!need_frame((float)(cur.x - wr.left), (float)(cur.y - wr.top))) return;   /* nothing changed: no frame */
    frame_into(dibBits, (float)(cur.x - wr.left), (float)(cur.y - wr.top));
    sz.cx = FW; sz.cy = FH;
    UpdateLayeredWindow(hwnd, NULL, NULL, &sz, memdc, &src, 0, &bf, ULW_ALPHA);
}

static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_TIMER: present(); return 0;
    case WM_NCHITTEST: {
        LRESULT r = DefWindowProcW(h, msg, wp, lp);
        if (r == HTCLIENT) {
            POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(h, &pt);
            if (fit_hit((float)pt.x, (float)pt.y)) return HTCLIENT;
        }
        return r == HTCLIENT ? HTCAPTION : r;
    }
    case WM_SETCURSOR: if (fitMode && (hover || dragging)) { SetCursor(LoadCursor(NULL, IDC_SIZEALL)); return TRUE; } break;
    case WM_LBUTTONDOWN: fit_down(h, (float)GET_X_LPARAM(lp), (float)GET_Y_LPARAM(lp)); return 0;
    case WM_MOUSEMOVE: fit_move((float)GET_X_LPARAM(lp), (float)GET_Y_LPARAM(lp)); return 0;
    case WM_LBUTTONUP: fit_up(); return 0;
    case WM_NCRBUTTONUP: case WM_RBUTTONUP: if (fit_menu(h) != FIT_GOING) DestroyWindow(h); return 0;
    case WM_KEYDOWN: if (fit_key(wp) != FIT_GOING) DestroyWindow(h); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show) {
    int argc, atSet = 0, atX = 0, atY = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc), *shot = NULL;
    const char *err;
    (void)prev; (void)cmdline; (void)show;
    if ((err = fit_args(argc - 1, argv + 1, &shot, &atSet, &atX, &atY)) != NULL) die(err);
    SetProcessDPIAware();
    init_d3d();
    if (shot) {
        BYTE *px = (BYTE *)calloc((size_t)FW * FH, 4);
        static Rig Rs[MAXDIR];
        if (chipMode) render_chip(px);
        else if (fitMode) {
            int d;
            if (nSt > 1 && nDir == 1) { int k; for (k = 0; k < nSt; k++) ghostA[k][0] = 0.42f; }   /* a shot shows every structure's ghost */
            for (d = 0; d < nDir; d++) rig_dir(d, REST, 0, &Rs[d]);
            render(Rs, nDir, px);
        } else if (!chipMode) { rig(&REST, 0, &Rs[0]); render(Rs, 1, px); }
        if (fitMode && !chipMode) { wchar_t txt[160]; fit_text(txt, 160); readout(px, txt, 1.0f); panel_labels(px); }
        save_bmp(shot, px);
        free(px);
        return 0;
    }
    {
        WNDCLASSW wc = {0};
        BITMAPINFO bi = {0};
        RECT work;
        HDC screen = GetDC(NULL);
        wc.lpfnWndProc = wndproc; wc.hInstance = inst; wc.lpszClassName = L"VgLive"; wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        RegisterClassW(&wc);
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"VgLive", L"Mr Variogram (live)", WS_POPUP,
                               atSet ? atX : work.right - FW - 40, atSet ? atY : work.bottom - FH - 40, FW, FH, NULL, NULL, inst, NULL);
        bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = FW; bi.bmiHeader.biHeight = -FH;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        memdc = CreateCompatibleDC(screen);
        dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, (void **)&dibBits, NULL, 0);
        SelectObject(memdc, dib);
        ReleaseDC(NULL, screen);
        t0 = GetTickCount();
        present();
        ShowWindow(hwnd, fitMode ? SW_SHOW : SW_SHOWNOACTIVATE);
        if (fitMode) SetForegroundWindow(hwnd);
        SetTimer(hwnd, 1, 16, NULL);
        {
            MSG m;
            while (GetMessageW(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
        }
    }
    return fitMode && !submitted ? 1 : 0;   /* fit mode: 0 = submitted, 1 = closed without */
}
#endif
