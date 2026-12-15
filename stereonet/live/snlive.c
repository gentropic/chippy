/* snlive.c: Mistereo drawn live with Direct3D 11 (the start of her tool mode: a pocket stereonet you can plot on).
 *
 * She is rigid parts, built here in code in page units (12 = 1 cm, as sn.js): the hardboard board with clipped corners,
 * the Schmidt net on a card disc (it turns), the clear acetate screen, the ink on it, the brass tack, and the desk that
 * catches her shadow. The net and the ink are drawn on the CPU with the same maths as net.js; the materials follow her
 * Blender ones (blender/render_frames.py), lit by her own studio (bake.py: studio HDRI + key + rim + the strip light the
 * acetate mirrors), prefiltered the GGX way, with an AgX tone curve. Rendered off-screen (8x MSAA) into a per-pixel-alpha
 * layered window, redrawn only when something changes.
 *
 *   snlive.exe                 a window: drag to move; right-click > Close, or Esc
 *   snlive.exe --shot out.bmp  render one frame (360 x 360, straight alpha) and exit
 *   snlive.exe --set key=2 ... override look parameters (LOOK below)
 *   snlive.exe --anim Greeting | --idle   her animations, live (sn-anims.bin + sn-ink.pak from bake_anims.py)
 *   snlive.exe --tool [--out plot.json]   tool mode: a pocket stereonet to plot on (click, drag along the net, turn it); Enter writes
 *                              the plot as JSON (exit 0), Esc closes without (exit 1)
 */
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <shellapi.h>
#include <windowsx.h>
#include <wincodec.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

#define PI 3.14159265358979f
static int FW = 360, FH = 360;   /* her sprite is 180 x 180; live at 2x */

/* ---------------------------------------------------------------- small vector maths (row vectors: v' = v M) */
typedef struct { float x, y, z; } V3;
typedef struct { float m[4][4]; } M4;
static V3 v3(float x, float y, float z) { V3 r = {x, y, z}; return r; }
static V3 sub(V3 a, V3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static V3 add(V3 a, V3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static V3 mulf(V3 a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
static float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 cross(V3 a, V3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static float len(V3 a) { return sqrtf(dot(a, a)); }
static V3 norm(V3 a) { float l = len(a); return l > 1e-9f ? mulf(a, 1 / l) : v3(0, 0, 1); }
static float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static M4 ident(void) { M4 r = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}}; return r; }
static M4 mmul(M4 a, M4 b) { M4 r; int i, j, k; for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) { float s = 0; for (k = 0; k < 4; k++) s += a.m[i][k] * b.m[k][j]; r.m[i][j] = s; } return r; }
static M4 scalem(V3 s) { M4 r = ident(); r.m[0][0] = s.x; r.m[1][1] = s.y; r.m[2][2] = s.z; return r; }
static M4 transm(V3 t) { M4 r = ident(); r.m[3][0] = t.x; r.m[3][1] = t.y; r.m[3][2] = t.z; return r; }
static M4 rotx(float a) { M4 r = ident(); float c = cosf(a), s = sinf(a); r.m[1][1] = c; r.m[1][2] = s; r.m[2][1] = -s; r.m[2][2] = c; return r; }
static M4 roty(float a) { M4 r = ident(); float c = cosf(a), s = sinf(a); r.m[0][0] = c; r.m[0][2] = -s; r.m[2][0] = s; r.m[2][2] = c; return r; }
static M4 rotz(float a) { M4 r = ident(); float c = cosf(a), s = sinf(a); r.m[0][0] = c; r.m[0][1] = s; r.m[1][0] = -s; r.m[1][1] = c; return r; }
static V3 xform(V3 p, const M4 *m) { return v3(p.x * m->m[0][0] + p.y * m->m[1][0] + p.z * m->m[2][0] + m->m[3][0], p.x * m->m[0][1] + p.y * m->m[1][1] + p.z * m->m[2][1] + m->m[3][1],
                                              p.x * m->m[0][2] + p.y * m->m[1][2] + p.z * m->m[2][2] + m->m[3][2]); }
static M4 look_at(V3 eye, V3 at, V3 up) {
    V3 z = norm(sub(eye, at)), x = norm(cross(up, z)), y = cross(z, x);
    M4 r = ident();
    r.m[0][0] = x.x; r.m[1][0] = x.y; r.m[2][0] = x.z; r.m[3][0] = -dot(x, eye);
    r.m[0][1] = y.x; r.m[1][1] = y.y; r.m[2][1] = y.z; r.m[3][1] = -dot(y, eye);
    r.m[0][2] = z.x; r.m[1][2] = z.y; r.m[2][2] = z.z; r.m[3][2] = -dot(z, eye);
    return r;
}
static M4 persp(float fovy, float aspect, float zn, float zf) { M4 r = {{{0}}}; float ys = 1 / tanf(fovy / 2);
    r.m[0][0] = ys / aspect; r.m[1][1] = ys; r.m[2][2] = zf / (zn - zf); r.m[2][3] = -1; r.m[3][2] = zn * zf / (zn - zf); return r; }
static M4 ortho(float w, float h, float zn, float zf) { M4 r = ident(); r.m[0][0] = 2 / w; r.m[1][1] = 2 / h; r.m[2][2] = 1 / (zn - zf); r.m[3][2] = zn / (zn - zf); return r; }
static M4 inv_t3(M4 m) {   /* the normal matrix: inverse transpose of the 3x3 part */
    float a = m.m[0][0], b = m.m[0][1], c = m.m[0][2], d = m.m[1][0], e = m.m[1][1], f = m.m[1][2], g = m.m[2][0], h = m.m[2][1], i = m.m[2][2];
    float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g, det = a * A + b * B + c * C, k = fabsf(det) > 1e-12f ? 1 / det : 0;
    M4 r = ident();
    r.m[0][0] = A * k; r.m[0][1] = B * k; r.m[0][2] = C * k;
    r.m[1][0] = -(b * i - c * h) * k; r.m[1][1] = (a * i - c * g) * k; r.m[1][2] = -(a * h - b * g) * k;
    r.m[2][0] = (b * f - c * e) * k; r.m[2][1] = -(a * f - c * d) * k; r.m[2][2] = (a * e - b * d) * k;
    return r;
}

/* ---------------------------------------------------------------- her sizes and pose (sn.js) */
#define BOARD 120.f
#define THICK 3.6f
#define NETR 48.f
#define SCREEN 108.f
#define CLIP 18.f
#define DISCZ (THICK / 2 + 0.3f)
#define SCREENZ (THICK / 2 + 1.0f)
typedef struct { float lean, roll, yaw, tx, ty, tz, sq, gs, net; } Pose;
static const Pose REST = {0.2f, 0, 0, 0, 0, 0, 0, 1, 0};
static Pose pose;

/* ---------------------------------------------------------------- look parameters (tunable with --set) */
static struct { const char *name; float v; } LOOK[] = {
    {"exposure", 1.0f}, {"key", 2.0f}, {"rim", 0.35f}, {"env", 1.0f}, {"spec", 1.0f}, {"shadow", 0.85f}, {"desk", 0.55f},
    {"contrast", 1.0f}, {"sat", 1.05f}, {"acetate", 1.0f}, {"haze", 0.03f}, {"inkspec", 0.5f}, {"strip", 1.0f},
    /* facing you in tool mode, the acetate mirrors the bright studio straight back: these ease in as she turns */
    {"t_acetate", 0.3f}, {"t_haze", 0.006f}, {"t_facespec", 0.45f}, {NULL, 0}};
static float look(const char *n) { int i; for (i = 0; LOOK[i].name; i++) if (!strcmp(LOOK[i].name, n)) return LOOK[i].v; return 0; }
static void look_set(const char *kv) { char k[64]; float v; int i; if (sscanf(kv, "%63[^=]=%f", k, &v) != 2) return; for (i = 0; LOOK[i].name; i++) if (!strcmp(LOOK[i].name, k)) LOOK[i].v = v; }

/* ---------------------------------------------------------------- the shader */
static const char *HLSL =
"cbuffer Frame : register(b0) {\n"
"  row_major float4x4 viewProj; row_major float4x4 lightVP; float4 camPos;\n"
"  float4 lDir[2]; float4 lCol[2]; float4 k1; float4 k2; float4 sh[9]; float4 lv[2]; float4 strip[4];\n"
"};\n"
"cbuffer Obj : register(b1) { row_major float4x4 world; row_major float4x4 nrm; float4 color; float4 mat; };\n"
"Texture2D shadowTex : register(t0); SamplerComparisonState shadowSmp : register(s0);\n"
"Texture2DArray envLv : register(t1); SamplerState linSmp : register(s1);\n"
"Texture2D netTex : register(t2); Texture2D inkTex : register(t3); SamplerState texSmp : register(s2);\n"
"struct VI { float3 p : POSITION; float3 n : NORMAL; float2 uv : TEXCOORD; };\n"
"struct VO { float4 h : SV_POSITION; float3 w : TEXCOORD0; float3 n : TEXCOORD1; float3 o : TEXCOORD2; float2 uv : TEXCOORD3; };\n"
"VO vs(VI i) { VO o; float4 w = mul(float4(i.p, 1), world); o.w = w.xyz; o.h = mul(w, viewProj); o.n = mul(float4(i.n, 0), nrm).xyz; o.o = i.p; o.uv = i.uv; return o; }\n"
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
"float3 tone(float3 c) { float3 t = agx(c * camPos.w); float l = dot(t, float3(0.2126, 0.7152, 0.0722)); t = l + (t - l) * k2.w; return saturate(0.5 + (t - 0.5) * k2.z); }\n"
"float shadowAt(float3 w, float3 n) {\n"
"  float4 s = mul(float4(w + n * 0.4, 1), lightVP); float2 uv = s.xy * float2(0.5, -0.5) + 0.5; float d = s.z - 0.002;\n"
"  float sum = 0, r = 1.5 / 2048.0; int i, j;\n"
"  [unroll] for (i = -2; i <= 2; i++) [unroll] for (j = -2; j <= 2; j++) sum += shadowTex.SampleCmpLevelZero(shadowSmp, uv + float2(i, j) * r, d);\n"
"  return sum / 25.0; }\n"
/* page directions (y up) -> Blender's (z up) -> the equirect, as Chip's */
"float2 equi(float3 d) { float3 b = float3(d.x, -d.z, d.y); float v = 0.5 - asin(clamp(b.z, -1, 1)) / 3.1415927;\n"
"  return float2(atan2(b.y, -b.x) / 6.2831853 + 0.5, v); }\n"
"float3 env(float3 d, float rough) {\n"
"  float2 uv = equi(d); float r[8] = {lv[0].x, lv[0].y, lv[0].z, lv[0].w, lv[1].x, lv[1].y, lv[1].z, lv[1].w}; float k = 0; int j;\n"
"  [loop] for (j = 0; j < 7; j++) if (rough > r[j]) k = j + saturate((rough - r[j]) / (r[j + 1] - r[j]));\n"
"  float k0 = floor(k); return lerp(envLv.SampleLevel(linSmp, float3(uv, k0), 0).rgb, envLv.SampleLevel(linSmp, float3(uv, min(k0 + 1, 7)), 0).rgb, k - k0) * k1.x; }\n"
"float3 irradiance(float3 d) { float3 b = float3(d.x, -d.z, d.y); float x = b.x, y = b.y, z = b.z;\n"
"  float3 e = 3.141593 * 0.282095 * sh[0].rgb + 2.094395 * 0.488603 * (sh[1].rgb * y + sh[2].rgb * z + sh[3].rgb * x)\n"
"           + 0.785398 * (1.092548 * (sh[4].rgb * x * y + sh[5].rgb * y * z + sh[7].rgb * x * z) + 0.315392 * sh[6].rgb * (3 * z * z - 1) + 0.546274 * sh[8].rgb * (x * x - y * y));\n"
"  return max(e, 0) * k1.x; }\n"
"float2 envBRDF(float r, float nv) { float4 c0 = float4(-1, -0.0275, -0.572, 0.022), c1 = float4(1, 0.0425, 1.04, -0.04); float4 q = r * c0 + c1;\n"
"  float a = min(q.x * q.x, exp2(-9.28 * nv)) * q.x + q.y; return float2(-1.04, 1.04) * a + q.zw; }\n"
"float ggx(float3 N, float3 H, float r) { float a2 = r * r * r * r, nh = saturate(dot(N, H)), d = nh * nh * (a2 - 1) + 1; return a2 / (3.14159 * d * d); }\n"
/* the shared lighting: diffuse base, F0, roughness, metal; key (shadowed) + rim + the studio's irradiance and reflections */
"float3 shade(float3 w, float3 N, float3 V, float3 base, float3 F0, float rough, float metal, float specK) {\n"
"  float nv = saturate(dot(N, V)) + 1e-4, sh0 = lerp(1, shadowAt(w, N), k1.y); float3 c = 0; int l;\n"
"  [unroll] for (l = 0; l < 2; l++) { float3 L = normalize(lDir[l].xyz); float ndl = saturate(dot(N, L)), vis = l == 0 ? sh0 : 1;\n"
"    c += lCol[l].rgb * vis * (1 - metal) * base / 3.14159 * ndl; }   /* diffuse only: their reflections are in the environment */\n"
"  float3 R = reflect(-V, N); float2 ab = envBRDF(rough, nv); float ao = lerp(1, sh0, 0.4);\n"
"  c += (1 - metal) * base * irradiance(N) / 3.14159 * ao;\n"
"  c += env(R, rough) * (F0 * ab.x + ab.y) * specK * lerp(1, ao, 0.5);\n"
"  return c; }\n"
"float4 ps(VO i) : SV_TARGET {\n"
"  float3 N = normalize(i.n), V = normalize(camPos.xyz - i.w); if (dot(N, V) < 0) N = -N;\n"
"  int m = (int)mat.x; float3 base = color.rgb, F0 = 0.04; float rough = mat.y, metal = 0;\n"
"  if (m == 0) {   /* hardboard face: deep brown, a fibre mottle, fine dark flecks, a soft sheen */\n"
"    float n = fbm(i.o * 0.35); base = lerp(float3(0.027, 0.0135, 0.0062), float3(0.045, 0.0235, 0.0108), smoothstep(0.2, 0.8, n));\n"
"    base *= lerp(1.0, 0.8, smoothstep(0.64, 0.76, vnoise(i.o * 9.0))); rough = lerp(0.32, 0.44, n); F0 = 0.036;\n"
"  } else if (m == 2) {   /* the cut edge: compressed fibres, lighter, matte */\n"
"    base = lerp(float3(0.045, 0.024, 0.011), float3(0.1, 0.058, 0.028), fbm(i.o * 2.2));\n"
"  } else if (m == 3) {   /* the printed net on card: the image times a paper fibre */\n"
"    base = netTex.Sample(texSmp, i.uv).rgb * lerp(0.93, 1.0, fbm(i.o * 6.0));\n"
"  } else if (m == 5) {   /* brass */\n"
"    metal = 1; F0 = base; rough = lerp(0.16, 0.34, fbm(i.o * 1.2));\n"
"  }\n"
"  return float4(tone(shade(i.w, N, V, base, F0, rough, metal, k2.x * (m == 0 ? mat.z : 1))), 1); }\n"
/* the strip light (Blender's, where the acetate mirrors it into the camera): a rectangle in space; a reflected ray that
   hits it sees its radiance, the edges softened by the roughness over the distance */
"float3 stripHit(float3 w, float3 R, float rough) {\n"
"  float3 loc = strip[0].xyz, X = strip[1].xyz, Y = strip[2].xyz, Z = strip[3].xyz; float dn = dot(R, Z); if (dn < 1e-4) return 0;   /* Z points from her out to the light */\n"
"  float t = dot(loc - w, Z) / dn; if (t <= 0) return 0; float3 P = w + R * t - loc; float soft = max(0.5, 0.008 * t);   /* smooth edges; the smudges show inside */\n"
"  float cu = saturate((strip[1].w - abs(dot(P, X))) / soft + 0.5), cv = saturate((strip[2].w - abs(dot(P, Y))) / soft + 0.5);\n"
"  return strip[0].w * cu * cv * k1.x * lerp(0.75, 1.0, saturate(1 - rough * 8)); }\n"
/* the acetate: clear and thin; what it adds is its reflection (Fresnel, IOR 1.49), slightly smudged, and a faint haze */
"float4 ps_acetate(VO i) : SV_TARGET {\n"
"  float3 N = normalize(i.n), V = normalize(camPos.xyz - i.w); if (dot(N, V) < 0) N = -N;\n"
"  float nv = saturate(dot(N, V)), F = 0.039 + 0.961 * pow(1 - nv, 5), rough = lerp(0.015, 0.09, smoothstep(0.45, 0.75, fbm(i.o * 0.6)));\n"
"  float3 R = reflect(-V, N), refl = (env(R, rough) + stripHit(i.w, R, rough)) * F * mat.z;\n"
"  float a = saturate(F + mat.w);   /* the haze: a touch of the plastic's own colour */\n"
"  float3 c = tone(refl + float3(0.9, 0.92, 0.95) * mat.w * irradiance(N) / 3.14159);\n"
"  return float4(c, a); }\n"
/* grease pencil on the acetate: the ink image (straight alpha), waxy */
"float4 ps_ink(VO i) : SV_TARGET {\n"
"  float4 t = inkTex.Sample(texSmp, i.uv); if (t.a < 0.004) discard;\n"
"  float3 N = normalize(i.n), V = normalize(camPos.xyz - i.w); if (dot(N, V) < 0) N = -N;\n"
"  float3 c = tone(shade(i.w, N, V, t.rgb, 0.045, 0.38, 0, mat.z));\n"
"  return float4(c * t.a, t.a); }\n"
/* the desk: only her shadow, fading out with distance from her */
"float4 ps_floor(VO i) : SV_TARGET {\n"
"  float s = 1 - shadowAt(i.w, float3(0, 1, 0)); float fade = saturate(1 - length(i.w.xz - float2(10, -10)) / 160);\n"
"  return float4(0, 0, 0, s * k1.z * fade); }\n";

/* ---------------------------------------------------------------- D3D state */
typedef struct { float p[3], n[3], uv[2]; } Vtx;
typedef struct { float viewProj[16], lightVP[16], camPos[4], lDir[2][4], lCol[2][4], k1[4], k2[4], sh[9][4], lv[8], strip[4][4]; } FrameCB;
typedef struct { float world[16], nrm[16], color[4], mat[4]; } ObjCB;
static ID3D11Device *dev;
static ID3D11DeviceContext *ctx;
static ID3D11Texture2D *rtMS, *rtResolve, *rtStage, *dsMS, *shTex, *netT, *inkT;
static ID3D11RenderTargetView *rtv;
static ID3D11DepthStencilView *dsv, *shDsv;
static ID3D11ShaderResourceView *shSrv, *envLv, *netSrv, *inkSrv;
static ID3D11SamplerState *shSmp, *linSmp, *texSmp;
static ID3D11VertexShader *vsMain, *vsShadow;
static ID3D11PixelShader *psMain, *psAcetate, *psInk, *psFloor;
static ID3D11BlendState *bsPremul;
static ID3D11DepthStencilState *dsNoWrite;
static ID3D11InputLayout *layout;
static ID3D11Buffer *cbFrame, *cbObj;
static ID3D11RasterizerState *rsNoCull, *rsShadow;
static FrameCB frameCB;
#define SHADOW 2048
#define RELEASE(x) do { if (x) { IUnknown_Release((IUnknown *)(x)); (x) = NULL; } } while (0)

#ifdef SN_EMBED
#include <setjmp.h>
static jmp_buf *snJump;
static char snErr[256];
static void die(const char *m) { strncpy(snErr, m, sizeof snErr - 1); snErr[sizeof snErr - 1] = 0; if (snJump) longjmp(*snJump, 1); MessageBoxA(NULL, m, "chippy (Mistereo)", MB_ICONERROR); ExitProcess(1); }
#else
static void die(const char *m) { MessageBoxA(NULL, m, "snlive", MB_ICONERROR); ExitProcess(1); }
#endif
static void hr_ok(HRESULT hr, const char *what) { if (FAILED(hr)) { char b[256]; sprintf(b, "%s failed (0x%08lx)", what, (unsigned long)hr); die(b); } }

/* compiled shaders are cached in %LOCALAPPDATA%\chippy\shaders (keyed by source + entry + target), like vglive's */
static unsigned long long fnv(const char *s, unsigned long long h) { while (*s) { h ^= (unsigned char)*s++; h *= 1099511628211ULL; } return h; }
static ID3DBlob *compile(const char *entry, const char *target) {
    ID3DBlob *code = NULL, *err = NULL;
    wchar_t dir[MAX_PATH], cache[MAX_PATH] = L"";
    unsigned long long h = fnv(target, fnv(entry, fnv(HLSL, 1469598103934665603ULL)));
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH)) {
        _snwprintf(cache, MAX_PATH, L"%s\\chippy", dir); CreateDirectoryW(cache, NULL);
        _snwprintf(cache, MAX_PATH, L"%s\\chippy\\shaders", dir); CreateDirectoryW(cache, NULL);
        _snwprintf(cache, MAX_PATH, L"%s\\chippy\\shaders\\%016llx.cso", dir, h);
        {
            HANDLE f = CreateFileW(cache, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
            if (f != INVALID_HANDLE_VALUE) {
                DWORD n = GetFileSize(f, NULL), got = 0;
                if (n && n != INVALID_FILE_SIZE && SUCCEEDED(D3DCreateBlob(n, &code)) && ReadFile(f, ID3D10Blob_GetBufferPointer(code), n, &got, NULL) && got == n) { CloseHandle(f); return code; }
                if (code) { ID3D10Blob_Release(code); code = NULL; }
                CloseHandle(f);
            }
        }
    }
    if (FAILED(D3DCompile(HLSL, strlen(HLSL), "snlive.hlsl", NULL, NULL, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err)))
        die(err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "shader compile failed");
    if (cache[0]) {
        wchar_t tmp[MAX_PATH]; HANDLE f; DWORD w;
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
static ID3D11Buffer *make_buffer(UINT bind, UINT size, const void *data, int dynamic) {
    D3D11_BUFFER_DESC d = {0}; D3D11_SUBRESOURCE_DATA s = {0}; ID3D11Buffer *b;
    d.ByteWidth = size; d.BindFlags = bind; d.Usage = dynamic ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT; d.CPUAccessFlags = dynamic ? D3D11_CPU_ACCESS_WRITE : 0;
    s.pSysMem = data;
    hr_ok(ID3D11Device_CreateBuffer(dev, &d, data ? &s : NULL, &b), "CreateBuffer");
    return b;
}
static void upload(ID3D11Buffer *b, const void *data, UINT size) {
    D3D11_MAPPED_SUBRESOURCE m;
    hr_ok(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "Map");
    memcpy(m.pData, data, size); ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b, 0);
}
static void m4f(const M4 *m, float *o) { memcpy(o, m->m, 64); }

/* ---------------------------------------------------------------- 2D strokes on the CPU (the net, the ink) */
/* An RGBA canvas (straight alpha, sRGB bytes). Lines are antialiased capsules; a polyline's segments skip the start cap
   after the first, so joints don't darken. Colours composite "over". */
typedef struct { BYTE *px; int s; } Canvas;
static void blend_px(Canvas *c, int x, int y, const float *rgb, float a) {
    BYTE *p = c->px + ((size_t)y * c->s + x) * 4;
    float da = p[3] / 255.f, oa = a + da * (1 - a);
    if (oa <= 0) return;
    {   int k;
        for (k = 0; k < 3; k++) p[k] = (BYTE)((rgb[k] * a + p[k] * da * (1 - a)) / oa + 0.5f);
        p[3] = (BYTE)(oa * 255 + 0.5f);
    }
}
static void seg(Canvas *c, float x0, float y0, float x1, float y1, float w, const float *rgb, float alpha, int cap0) {
    float r = w / 2, dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy;
    int xa = (int)floorf(fminf(x0, x1) - r - 1), xb = (int)ceilf(fmaxf(x0, x1) + r + 1), ya = (int)floorf(fminf(y0, y1) - r - 1), yb = (int)ceilf(fmaxf(y0, y1) + r + 1), x, y;
    if (xa < 0) xa = 0; if (ya < 0) ya = 0; if (xb > c->s - 1) xb = c->s - 1; if (yb > c->s - 1) yb = c->s - 1;
    for (y = ya; y <= yb; y++) for (x = xa; x <= xb; x++) {
        float px = x + 0.5f - x0, py = y + 0.5f - y0, t = l2 > 0 ? (px * dx + py * dy) / l2 : 0, d, cov;
        if (!cap0 && t < 0) continue;   /* the previous segment drew this joint */
        t = clampf(t, 0, 1);
        d = sqrtf((px - t * dx) * (px - t * dx) + (py - t * dy) * (py - t * dy));
        cov = clampf(r - d + 0.5f, 0, 1);
        if (cov > 0) blend_px(c, x, y, rgb, cov * alpha);
    }
}
static void disc_px(Canvas *c, float cx, float cy, float r, const float *rgb, float alpha) {
    int x, y;
    for (y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++) for (x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
        float d; if (x < 0 || y < 0 || x >= c->s || y >= c->s) continue;
        d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy));
        if (r - d + 0.5f > 0) blend_px(c, x, y, rgb, clampf(r - d + 0.5f, 0, 1) * alpha);
    }
}
/* net coordinates (unit disc, north up) -> canvas pixels, with the margin outside the primitive */
typedef struct { float c, R; } NetMap;
static void polyline(Canvas *cv, const NetMap *m, const float (*pts)[2], int n, float w, const float *rgb, float alpha, unsigned jitterSeed) {
    int i; unsigned s = jitterSeed; float j = jitterSeed ? cv->s * 0.0006f : 0, px0 = 0, py0 = 0;
    for (i = 0; i < n; i++) {
        float jx = 0, jy = 0, px, py;
        if (jitterSeed) { s = s * 16807u % 2147483647u; jx = ((s % 10000) / 10000.f - 0.5f) * 2 * j; s = s * 16807u % 2147483647u; jy = ((s % 10000) / 10000.f - 0.5f) * 2 * j; }
        px = m->c + pts[i][0] * m->R + jx; py = m->c - pts[i][1] * m->R + jy;
        if (i) seg(cv, px0, py0, px, py, w, rgb, alpha, i == 1);
        px0 = px; py0 = py;
    }
}

/* the stereonet's geometry (net.js): x east, y north, z down; equal-area lower-hemisphere projection */
#define D2R (PI / 180)
static void lineVec(float trend, float plunge, float *v) { v[0] = sinf(trend * D2R) * cosf(plunge * D2R); v[1] = cosf(trend * D2R) * cosf(plunge * D2R); v[2] = sinf(plunge * D2R); }
static void project(float x, float y, float z, float *o) {   /* only clearly upward directions flip: sinf(pi) is -8.7e-8, and a horizontal point must stay put */
    float k; if (z < -1e-5f) { x = -x; y = -y; z = -z; } if (z < 0) z = 0; k = 1 / sqrtf(1 + z); o[0] = x * k; o[1] = y * k; }
static int greatCircle(float dipDir, float dip, float (*out)[2]) {   /* 91 points */
    float st[3], dn[3]; int i;
    lineVec(dipDir - 90, 0, st); lineVec(dipDir, dip, dn);
    for (i = 0; i <= 90; i++) { float t = PI * i / 90, c = cosf(t), s = sinf(t); project(st[0] * c + dn[0] * s, st[1] * c + dn[1] * s, st[2] * c + dn[2] * s, out[i]); }
    return 91;
}
static void hexrgb(const char *h, float *o) { int r, g, b; sscanf(h + 1, "%02x%02x%02x", &r, &g, &b); o[0] = (float)r; o[1] = (float)g; o[2] = (float)b; }

/* the printed net (net.js drawNet: paper #f6f3ea, ink #3a3946, 2-degree lines light, great circles stop at 80 degrees) */
static void draw_net(Canvas *cv) {
    float paper[3], ink[3], pts[181][2]; int s = cv->s, i, a, sg;
    NetMap m; m.c = s / 2.f; m.R = s / 2.f * (1 - 0.02f);
    hexrgb("#f6f3ea", paper); hexrgb("#3a3946", ink);
    for (i = 0; i < s * s; i++) { cv->px[i * 4] = (BYTE)paper[0]; cv->px[i * 4 + 1] = (BYTE)paper[1]; cv->px[i * 4 + 2] = (BYTE)paper[2]; cv->px[i * 4 + 3] = 255; }
    for (sg = 0; sg < 2; sg++) {   /* minor lines first, then the 10s */
        int major = sg;
        for (a = 2; a < 180; a += 2) {   /* great circles through N and S */
            int isMajor = a % 10 == 0, t0 = isMajor ? 0 : 10, n = 0, t;
            float v[3] = {cosf(a * D2R), 0, sinf(a * D2R)};
            if (isMajor != major) continue;
            for (t = t0; t <= 180 - t0; t++) { float tt = PI * t / 180; project(v[0] * sinf(tt), cosf(tt), v[2] * sinf(tt), pts[n++]); }
            polyline(cv, &m, (const float (*)[2])pts, n, s * (major ? 0.0016f : 0.0008f), ink, major ? 1.0f : 0.26f, 0);
        }
        for (a = 2; a < 90; a += 2) {   /* small circles about the N-S axis */
            int isMajor = a % 10 == 0, k, sgn;
            if (isMajor != major) continue;
            for (sgn = -1; sgn <= 1; sgn += 2) {
                for (k = 0; k <= 90; k++) { float ss = PI * k / 90; project(sinf(a * D2R) * cosf(ss), sgn * cosf(a * D2R), sinf(a * D2R) * sinf(ss), pts[k]); }
                polyline(cv, &m, (const float (*)[2])pts, 91, s * (major ? 0.0016f : 0.0008f), ink, major ? 1.0f : 0.26f, 0);
            }
        }
    }
    seg(cv, m.c, m.c - m.R, m.c, m.c + m.R, s * 0.0016f, ink, 1, 1); seg(cv, m.c - m.R, m.c, m.c + m.R, m.c, s * 0.0016f, ink, 1, 1);
    for (i = 0; i <= 180; i++) { float t = 2 * PI * i / 180; pts[i][0] = sinf(t); pts[i][1] = cosf(t); }
    polyline(cv, &m, (const float (*)[2])pts, 181, s * 0.0024f, ink, 1, 0);
    for (a = 0; a < 360; a += 10) { float t = a * D2R, l = a % 90 == 0 ? 0.035f : 0.018f;
        seg(cv, m.c + sinf(t) * m.R, m.c - cosf(t) * m.R, m.c + sinf(t) * m.R * (1 + l), m.c - cosf(t) * m.R * (1 + l), s * 0.0016f, ink, 1, 1); }
}

/* ---------------------------------------------------------------- the plot (tool mode) and the ink on the acetate */
/* Everything plotted lives on the acetate, in geographic directions (its red index is north); the net turns underneath
   as an aid (bring two points onto one great circle, read the plane off it). */
enum { K_LINE, K_PLANE, K_ARC, K_SMALL, K_SARC };
typedef struct { int kind; float a[5]; } Item;   /* line: trend, plunge; plane: dip direction, dip; arc: t1, p1, t2, p2; small: trend, plunge, half-angle;
                                                     small-circle arc: the axis's trend (horizontal), half-angle, from and to angles (rad) */
#define MAXITEMS 512
static Item items[MAXITEMS];
static int nItems, toolMode;
static int pendingN;           /* (unused now: the gestures replaced the two-click tools) */
static float pend[2];
static Item liveItem; static int liveOn;   /* the arc being traced, drawn as it goes */
#define INKS 1024
static BYTE inkPx[INKS * INKS * 4];
static int inkDirty = 1;
static void vec_tp(const float *v, float *trend, float *plunge) {   /* a direction -> trend/plunge (lower hemisphere) */
    float x = v[0], y = v[1], z = v[2], l = sqrtf(x * x + y * y + z * z);
    if (z < 0) { x = -x; y = -y; z = -z; }
    *trend = fmodf(atan2f(x, y) / D2R + 360, 360); *plunge = asinf(clampf(z / l, -1, 1)) / D2R;
}
static void net_to_tp(float u, float v, float *trend, float *plunge) {   /* inverse equal-area: a net point -> trend/plunge */
    float r2 = u * u + v * v, Z, k;
    if (r2 > 1) { float r = sqrtf(r2); u /= r; v /= r; r2 = 1; }
    Z = 1 - r2; k = sqrtf(1 + Z);
    *trend = fmodf(atan2f(u * k, v * k) / D2R + 360, 360); *plunge = asinf(clampf(Z, 0, 1)) / D2R;
}
/* a curve in directions, projected, broken where it crosses to the other side of the net (it wraps, as on paper) */
static void curve(Canvas *cv, const NetMap *m, float (*dirs)[3], int n, float w, const float *rgb, float alpha, unsigned seed) {
    static float pts[400][2];
    int i, k = 0;
    for (i = 0; i < n; i++) {
        float o[2]; project(dirs[i][0], dirs[i][1], dirs[i][2], o);
        if (k && (o[0] - pts[k - 1][0]) * (o[0] - pts[k - 1][0]) + (o[1] - pts[k - 1][1]) * (o[1] - pts[k - 1][1]) > 0.25f) {
            if (k > 1) polyline(cv, m, (const float (*)[2])pts, k, w, rgb, alpha, seed);
            k = 0;
        }
        pts[k][0] = o[0]; pts[k][1] = o[1]; k++;
    }
    if (k > 1) polyline(cv, m, (const float (*)[2])pts, k, w, rgb, alpha, seed);
}
static void ortho_basis(const float *a, float *u, float *w) {   /* two unit vectors perpendicular to a and to each other */
    float h[3] = {0, 0, 1}, l;
    if (fabsf(a[2]) > 0.9f) { h[0] = 1; h[2] = 0; }
    u[0] = a[1] * h[2] - a[2] * h[1]; u[1] = a[2] * h[0] - a[0] * h[2]; u[2] = a[0] * h[1] - a[1] * h[0];
    l = sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]); u[0] /= l; u[1] /= l; u[2] /= l;
    w[0] = a[1] * u[2] - a[2] * u[1]; w[1] = a[2] * u[0] - a[0] * u[2]; w[2] = a[0] * u[1] - a[1] * u[0];
}
static void draw_item(Canvas *cv, const NetMap *m, const Item *it, int idx) {
    float lead[3] = {52, 52, 60}, w = (float)cv->s, dirs[181][3], a[3], b[3], u[3], v[3];
    int i;
    if (it->kind == K_LINE) { float o[2]; lineVec(it->a[0], it->a[1], a); project(a[0], a[1], a[2], o);
        disc_px(cv, m->c + o[0] * m->R, m->c - o[1] * m->R, w * 0.0085f, lead, 0.92f); return; }
    if (it->kind == K_PLANE) { float pts[91][2]; greatCircle(it->a[0], it->a[1], pts); polyline(cv, m, (const float (*)[2])pts, 91, w * 0.0045f, lead, 0.9f, 3 + idx); return; }
    if (it->kind == K_ARC) {   /* the shorter great-circle arc between two lines (slerp) */
        float d, om, so;
        lineVec(it->a[0], it->a[1], a); lineVec(it->a[2], it->a[3], b);
        d = clampf(a[0] * b[0] + a[1] * b[1] + a[2] * b[2], -1, 1); om = acosf(d); so = sinf(om);
        for (i = 0; i <= 90; i++) { float t = i / 90.f, ka = so > 1e-5f ? sinf((1 - t) * om) / so : 1 - t, kb = so > 1e-5f ? sinf(t * om) / so : t;
            dirs[i][0] = a[0] * ka + b[0] * kb; dirs[i][1] = a[1] * ka + b[1] * kb; dirs[i][2] = a[2] * ka + b[2] * kb; }
        curve(cv, m, dirs, 91, w * 0.0045f, lead, 0.9f, 7 + idx); return;
    }
    if (it->kind == K_SARC) {   /* along a small circle about a horizontal axis: cos(h) e0 + sin(h) (cos(psi) e1 + sin(psi) e2) */
        float T = it->a[0] * D2R, h = it->a[1] * D2R, e0[3] = {sinf(T), cosf(T), 0}, e1[3] = {cosf(T), -sinf(T), 0}, e2[3] = {0, 0, 1};
        int k;
        for (i = 0; i <= 90; i++) { float ps = it->a[2] + (it->a[3] - it->a[2]) * i / 90.f, cp = cosf(ps) * sinf(h), sp = sinf(ps) * sinf(h);
            for (k = 0; k < 3; k++) dirs[i][k] = e0[k] * cosf(h) + e1[k] * cp + e2[k] * sp; }
        curve(cv, m, dirs, 91, w * 0.0045f, lead, 0.9f, 13 + idx); return;
    }
    if (it->kind == K_SMALL) {
        float c = cosf(it->a[2] * D2R), s = sinf(it->a[2] * D2R);
        lineVec(it->a[0], it->a[1], a); ortho_basis(a, u, v);
        for (i = 0; i <= 180; i++) { float t = 2 * PI * i / 180, cu = cosf(t) * s, sv = sinf(t) * s;
            dirs[i][0] = a[0] * c + u[0] * cu + v[0] * sv; dirs[i][1] = a[1] * c + u[1] * cu + v[1] * sv; dirs[i][2] = a[2] * c + u[2] * cu + v[2] * sv; }
        curve(cv, m, dirs, 181, w * 0.0035f, lead, 0.85f, 11 + idx); return;
    }
}
static void inkShownInvalidate(void);
static void draw_ink(void) {
    Canvas cv = {inkPx, INKS};
    float red[3] = {200, 40, 40}, lead[3] = {52, 52, 60}, pts[91][2];
    float m = 1 - NETR / (SCREEN / 2), c = INKS / 2.f, R = c * (1 - m), w = (float)INKS;
    NetMap nm = {c, R};
    int i;
    memset(inkPx, 0, sizeof inkPx); inkShownInvalidate();
    seg(&cv, c, c - R * 1.1f, c, c - R * 0.93f, w * 0.004f, red, 0.95f, 1);
    {   /* the N, beside the index line's top */
        float x0 = c + w * 0.018f, x1 = c + w * 0.042f, yb = c - R * 0.95f, yt = yb - w * 0.034f, sw = w * 0.005f;
        seg(&cv, x0, yb, x0, yt, sw, red, 0.95f, 1); seg(&cv, x0, yt, x1, yb, sw, red, 0.95f, 1); seg(&cv, x1, yb, x1, yt, sw, red, 0.95f, 1);
    }
    if (!toolMode) {   /* her signature plane */
        greatCircle(40, 50, pts); polyline(&cv, &nm, (const float (*)[2])pts, 91, w * 0.0045f, lead, 0.9f, 3);
    }
    for (i = 0; i < nItems; i++) draw_item(&cv, &nm, &items[i], i);
    if (liveOn) draw_item(&cv, &nm, &liveItem, nItems);
    if (toolMode && pendingN) {   /* the first click of a two-click tool: a ring */
        float a[3], o[2]; int k; lineVec(pend[0], pend[1], a); project(a[0], a[1], a[2], o);
        for (k = 0; k <= 40; k++) { pts[k][0] = o[0] + 0.03f * cosf(2 * PI * k / 40); pts[k][1] = o[1] + 0.03f * sinf(2 * PI * k / 40); }
        polyline(&cv, &nm, (const float (*)[2])pts, 41, w * 0.003f, red, 0.9f, 0);
    }
    inkDirty = 1;
}

/* ---------------------------------------------------------------- her animations (bake_anims.py: sn-anims.bin + sn-ink.pak) */
/* Her Blender export, played live: each unique frame's pose, the ink it shows and its Zzz; each animation's frames (100 ms
   apart), loop and exit. The pose is interpolated between frames; the ink is the frame's own drawing. */
typedef struct { float p[9]; unsigned ink, nfx; float fx[3][5]; } SnFrame;   /* p: gs lean roll yaw tx ty tz sq net */
typedef struct { char name[40]; int n, *f, loopAt, loopTo, loopP, exitAt; } SnAnim;
static SnFrame *snFrames; static SnAnim snAnims[64]; static int nSnFrames, nSnAnims, snStep = 100;
static HANDLE inkPak = INVALID_HANDLE_VALUE; static DWORD *inkOff; static int nInkCells, inkShown = -2;
static IWICImagingFactory *wicF;
static BYTE *read_all(const wchar_t *path, DWORD *n);
static int find_data(const wchar_t *name, wchar_t *out) {   /* beside the exe, else the repo's stereonet\live\out */
    wchar_t *q; GetModuleFileNameW(NULL, out, MAX_PATH); if ((q = wcsrchr(out, L'\\')) != NULL) *q = 0;
    { wchar_t alt[MAX_PATH], base[MAX_PATH]; wcscpy(base, out);
      _snwprintf(out, MAX_PATH, L"%s\\%s", base, name); if (GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES) return 1;
      _snwprintf(alt, MAX_PATH, L"%s\\..\\..\\stereonet\\live\\out\\%s", base, name); GetFullPathNameW(alt, MAX_PATH, out, NULL); }
    return GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES;
}
static int load_anims(void) {   /* once; 0 if the files aren't there (she can still be the tool) */
    wchar_t path[MAX_PATH]; DWORD n; BYTE *b, *p; unsigned *h; int i;
    if (snFrames) return 1;
    if (!find_data(L"sn-anims.bin", path) || !(b = read_all(path, &n)) || memcmp(b, "SNAN", 4)) return 0;
    h = (unsigned *)(b + 4); snStep = (int)h[1]; nSnFrames = (int)h[2]; nSnAnims = (int)h[3] < 64 ? (int)h[3] : 64; p = b + 24;
    snFrames = (SnFrame *)malloc(sizeof(SnFrame) * nSnFrames);
    for (i = 0; i < nSnFrames; i++) { memcpy(snFrames[i].p, p, 36); memcpy(&snFrames[i].ink, p + 36, 4); memcpy(&snFrames[i].nfx, p + 40, 4); memcpy(snFrames[i].fx, p + 44, 60); p += 104; }
    for (i = 0; i < nSnAnims; i++) {
        SnAnim *a = &snAnims[i]; int len = *p++, k;
        memcpy(a->name, p, len < 39 ? len : 39); a->name[len < 39 ? len : 39] = 0; p += len;
        memcpy(&a->n, p, 4); p += 4; a->f = (int *)malloc(sizeof(int) * (a->n ? a->n : 1));
        for (k = 0; k < a->n; k++) { memcpy(&a->f[k], p, 4); p += 4; }
        memcpy(&a->loopAt, p, 4); memcpy(&a->loopTo, p + 4, 4); memcpy(&a->loopP, p + 8, 4); memcpy(&a->exitAt, p + 12, 4); p += 16;
    }
    free(b);
    if (find_data(L"sn-ink.pak", path) && (inkPak = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL)) != INVALID_HANDLE_VALUE) {
        unsigned hd[6]; DWORD got;
        if (ReadFile(inkPak, hd, 24, &got, NULL) && got == 24 && !memcmp(hd, "SPAK", 4)) {
            nInkCells = (int)hd[5]; inkOff = (DWORD *)malloc(sizeof(DWORD) * (nInkCells + 1));
            ReadFile(inkPak, inkOff, sizeof(DWORD) * (nInkCells + 1), &got, NULL);
        }
    }
    if (!wicF) { CoInitializeEx(NULL, COINIT_APARTMENTTHREADED); CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&wicF); }
    return 1;
}
static void inkShownInvalidate(void) { inkShown = -2; }
static int find_sn_anim(const char *name) { int i; for (i = 0; i < nSnAnims; i++) if (!_stricmp(snAnims[i].name, name)) return i; return -1; }
static void show_ink_cell(int idx) {   /* one of her baked ink drawings onto the acetate (1024 px PNG, straight alpha) */
    static BYTE *buf; static DWORD bufLen;
    DWORD len, got; OVERLAPPED ov = {0};
    IWICStream *st = NULL; IWICBitmapDecoder *dec = NULL; IWICBitmapFrameDecode *fr = NULL; IWICFormatConverter *cv = NULL; UINT w = 0, hh = 0;
    if (idx == inkShown || idx < 0 || idx >= nInkCells || !wicF) return;
    len = inkOff[idx + 1] - inkOff[idx];
    if (len > bufLen) { free(buf); buf = (BYTE *)malloc(len); bufLen = len; }
    ov.Offset = inkOff[idx];
    if (!ReadFile(inkPak, buf, len, &got, &ov) || got != len) return;
    if (SUCCEEDED(IWICImagingFactory_CreateStream(wicF, &st)) && SUCCEEDED(IWICStream_InitializeFromMemory(st, buf, len))
        && SUCCEEDED(IWICImagingFactory_CreateDecoderFromStream(wicF, (IStream *)st, NULL, WICDecodeMetadataCacheOnDemand, &dec))
        && SUCCEEDED(IWICBitmapDecoder_GetFrame(dec, 0, &fr)) && SUCCEEDED(IWICBitmapFrameDecode_GetSize(fr, &w, &hh)) && w == INKS && hh == INKS
        && SUCCEEDED(IWICImagingFactory_CreateFormatConverter(wicF, &cv))
        && SUCCEEDED(IWICFormatConverter_Initialize(cv, (IWICBitmapSource *)fr, &GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom))
        && SUCCEEDED(IWICFormatConverter_CopyPixels(cv, NULL, INKS * 4, INKS * INKS * 4, inkPx))) { inkShown = idx; inkDirty = 1; }
    if (cv) IWICFormatConverter_Release(cv); if (fr) IWICBitmapFrameDecode_Release(fr); if (dec) IWICBitmapDecoder_Release(dec); if (st) IWICStream_Release(st);
}
static void pose_of_frame(int fidx, Pose *q) { const float *p = snFrames[fidx].p; q->gs = p[0]; q->lean = p[1]; q->roll = p[2]; q->yaw = p[3]; q->tx = p[4]; q->ty = p[5]; q->tz = p[6]; q->sq = p[7]; q->net = p[8]; }
/* playing: an animation and the time into it; smooth between its 100 ms frames; its loop is taken at random as the player does */
static int playA = -1; static float playMs; static int playFx;   /* playFx: the current frame (its Zzz) */
static void play_pose(Pose *q) {
    SnAnim *a = &snAnims[playA]; float fpos = playMs / snStep; int f0 = (int)fpos, f1; float t = fpos - f0; Pose p0, p1;
    if (f0 >= a->n - 1) { f0 = a->n - 1; t = 0; }
    f1 = f0 + 1 < a->n ? f0 + 1 : f0;
    pose_of_frame(a->f[f0], &p0); pose_of_frame(a->f[f1], &p1);
    q->gs = p0.gs + (p1.gs - p0.gs) * t; q->lean = p0.lean + (p1.lean - p0.lean) * t; q->roll = p0.roll + (p1.roll - p0.roll) * t;
    q->yaw = p0.yaw + (p1.yaw - p0.yaw) * t; q->tx = p0.tx + (p1.tx - p0.tx) * t; q->ty = p0.ty + (p1.ty - p0.ty) * t; q->tz = p0.tz + (p1.tz - p0.tz) * t;
    q->sq = p0.sq + (p1.sq - p0.sq) * t; q->net = fabsf(p1.net - p0.net) > PI ? p0.net : p0.net + (p1.net - p0.net) * t;   /* a spin's wrap-around: no lerp */
    if (fabsf(p1.yaw - p0.yaw) > PI) q->yaw = p0.yaw;
    show_ink_cell((int)snFrames[a->f[f0]].ink); playFx = a->f[f0];
}
static int play_step(float dtMs) {   /* 1 while it plays, 0 when it's done */
    SnAnim *a; int before, after;
    if (playA < 0) return 0;
    a = &snAnims[playA]; before = (int)(playMs / snStep); playMs += dtMs; after = (int)(playMs / snStep);
    if (a->loopAt >= 0 && before < a->loopAt && after >= a->loopAt && rand() % 100 < a->loopP) playMs = (float)(a->loopTo * snStep) + (playMs - a->loopAt * snStep);
    if (playMs >= (a->n - 1) * snStep) { playMs = (float)((a->n - 1) * snStep); return 0; }
    return 1;
}

/* ---------------------------------------------------------------- her geometry (page units, board-local unless said) */
enum { M_FACE, M_BACK, M_EDGE, M_NET, M_CARD, M_BRASS, M_ACETATE, M_INK, M_FLOOR };
typedef struct { int mat, first, count, part; } Piece;   /* part: 0 board, 1 disc (turns), 2 floor (world) */
#define MAXV 20000
static Vtx verts[MAXV];
static int nv;
static Piece pieces[24];
static int npieces;
static ID3D11Buffer *vb;
static void vtx(V3 p, V3 n, float u, float v) { Vtx *q = &verts[nv++]; q->p[0] = p.x; q->p[1] = p.y; q->p[2] = p.z; q->n[0] = n.x; q->n[1] = n.y; q->n[2] = n.z; q->uv[0] = u; q->uv[1] = v; }
static void tri(V3 a, V3 b, V3 c, V3 n, float sz) {   /* planar UVs over a sz-wide square centred on 0 (v down) */
    vtx(a, n, a.x / sz + 0.5f, 0.5f - a.y / sz); vtx(b, n, b.x / sz + 0.5f, 0.5f - b.y / sz); vtx(c, n, c.x / sz + 0.5f, 0.5f - c.y / sz); }
static void piece_begin(int mat, int part) { Piece *p = &pieces[npieces++]; p->mat = mat; p->part = part; p->first = nv; p->count = 0; }
static void piece_end(void) { pieces[npieces - 1].count = nv - pieces[npieces - 1].first; }
/* a flat prism from a convex outline (n points, counterclockwise): top +z, bottom -z, sides */
static void prism(const float (*o)[2], int n, float z0, float z1, int mTop, int mBot, int mSide, int part, float uvsz, int smoothSides) {
    int i;
    V3 ct = v3(0, 0, z1), cb = v3(0, 0, z0);
    piece_begin(mTop, part);
    for (i = 0; i < n; i++) { int j = (i + 1) % n; tri(ct, v3(o[i][0], o[i][1], z1), v3(o[j][0], o[j][1], z1), v3(0, 0, 1), uvsz); }
    piece_end();
    if (mBot >= 0) { piece_begin(mBot, part);
        for (i = 0; i < n; i++) { int j = (i + 1) % n; tri(cb, v3(o[j][0], o[j][1], z0), v3(o[i][0], o[i][1], z0), v3(0, 0, -1), uvsz); }
        piece_end(); }
    if (mSide >= 0) { piece_begin(mSide, part);
        for (i = 0; i < n; i++) {
            int j = (i + 1) % n;
            V3 a0 = v3(o[i][0], o[i][1], z0), a1 = v3(o[i][0], o[i][1], z1), b0 = v3(o[j][0], o[j][1], z0), b1 = v3(o[j][0], o[j][1], z1);
            V3 nf = norm(v3(o[j][1] - o[i][1], -(o[j][0] - o[i][0]), 0)), na = smoothSides ? norm(v3(o[i][0], o[i][1], 0)) : nf, nb = smoothSides ? norm(v3(o[j][0], o[j][1], 0)) : nf;
            vtx(a0, na, 0, 0); vtx(b0, nb, 0, 0); vtx(b1, nb, 0, 0); vtx(a0, na, 0, 0); vtx(b1, nb, 0, 0); vtx(a1, na, 0, 0);
        }
        piece_end(); }
}
static int clipped(float w, float c, float (*o)[2]) { float x = w / 2; float p[8][2] = {{-x + c, -x}, {x - c, -x}, {x, -x + c}, {x, x - c}, {x - c, x}, {-x + c, x}, {-x, x - c}, {-x, -x + c}};
    memcpy(o, p, sizeof p); return 8; }
static int circle(float r, int n, float (*o)[2]) { int i; for (i = 0; i < n; i++) { o[i][0] = r * cosf(2 * PI * i / n); o[i][1] = r * sinf(2 * PI * i / n); } return n; }
static void build_geometry(void) {
    float o[160][2]; int n, i, j;
    nv = 0; npieces = 0;
    n = clipped(BOARD, CLIP, o); prism((const float (*)[2])o, n, -THICK / 2, THICK / 2, M_FACE, M_BACK, M_EDGE, 0, BOARD, 0);
    {   /* the net card (part 1: it turns); its top carries the net */
        float r = NETR * 1.04f; n = circle(r, 128, o);
        for (i = 0; i < n; i++) { o[i][0] = o[i][0]; o[i][1] = o[i][1]; }
        prism((const float (*)[2])o, n, -0.25f, 0.25f, M_NET, M_CARD, M_CARD, 1, 2 * r, 1);
    }
    {   /* the tack: a brass head and a low dome */
        n = circle(5.8f, 48, o); for (i = 0; i < n; i++) { o[i][0] += 0; }
        { int first = npieces; prism((const float (*)[2])o, n, SCREENZ + 0.35f, SCREENZ + 1.45f, M_BRASS, -1, M_BRASS, 0, 12, 1); (void)first; }
        piece_begin(M_BRASS, 0);
        for (j = 0; j < 8; j++) for (i = 0; i < 48; i++) {   /* a dome of height 0.8 */
            float t0 = (PI / 2) * j / 8, t1 = (PI / 2) * (j + 1) / 8, p0 = 2 * PI * i / 48, p1 = 2 * PI * (i + 1) / 48, R = 5.6f, h = 0.8f, z = SCREENZ + 1.45f;
            V3 a = v3(R * cosf(t0) * cosf(p0), R * cosf(t0) * sinf(p0), z + h * sinf(t0)), b = v3(R * cosf(t0) * cosf(p1), R * cosf(t0) * sinf(p1), z + h * sinf(t0));
            V3 c = v3(R * cosf(t1) * cosf(p1), R * cosf(t1) * sinf(p1), z + h * sinf(t1)), d = v3(R * cosf(t1) * cosf(p0), R * cosf(t1) * sinf(p0), z + h * sinf(t1));
            V3 na = norm(v3(a.x / (R * R), a.y / (R * R), (a.z - z) / (h * h))), nb = norm(v3(b.x / (R * R), b.y / (R * R), (b.z - z) / (h * h)));
            V3 nc = norm(v3(c.x / (R * R), c.y / (R * R), (c.z - z) / (h * h))), nd = norm(v3(d.x / (R * R), d.y / (R * R), (d.z - z) / (h * h)));
            vtx(a, na, 0, 0); vtx(b, nb, 0, 0); vtx(c, nc, 0, 0); vtx(a, na, 0, 0); vtx(c, nc, 0, 0); vtx(d, nd, 0, 0);
        }
        piece_end();
    }
    n = clipped(SCREEN, CLIP * SCREEN / BOARD, o); prism((const float (*)[2])o, n, SCREENZ - 0.15f, SCREENZ + 0.15f, M_ACETATE, -1, -1, 0, SCREEN, 0);
    piece_begin(M_INK, 0);
    { float s = SCREEN / 2, z = SCREENZ + 0.18f; V3 nz = v3(0, 0, 1);
      tri(v3(-s, -s, z), v3(s, -s, z), v3(s, s, z), nz, SCREEN); tri(v3(-s, -s, z), v3(s, s, z), v3(-s, s, z), nz, SCREEN); }
    piece_end();
    piece_begin(M_FLOOR, 2);
    { float s = 300; V3 ny = v3(0, 1, 0); tri(v3(-s, 0, -s), v3(-s, 0, s), v3(s, 0, s), ny, 2 * s); tri(v3(-s, 0, -s), v3(s, 0, s), v3(s, 0, -s), ny, 2 * s); }
    piece_end();
}

/* her pose -> the board's and the disc's world matrices (sn.js setPose: the same transforms, in row-vector order) */
static void pose_mats(const Pose *p, M4 *mBoard, M4 *mDisc) {
    float s = 1 + p->sq * 0.12f, gs = p->gs > 0.001f ? p->gs : 0.001f;
    M4 board = mmul(mmul(scalem(v3(s, 1 / s, 1)), rotx(-p->lean)), transm(v3(0, BOARD / 2 * cosf(p->lean) / s, -BOARD / 2 * sinf(p->lean))));
    M4 root = mmul(mmul(rotz(p->roll), roty(p->yaw)), transm(v3(p->tx, p->ty, p->tz)));
    M4 world = scalem(v3(gs, gs, gs));
    *mBoard = mmul(mmul(board, root), world);
    *mDisc = mmul(mmul(rotz(p->net), transm(v3(0, 0, DISCZ))), *mBoard);
}

/* ---------------------------------------------------------------- textures */
static void make_tex(int s, const BYTE *px, ID3D11Texture2D **tex, ID3D11ShaderResourceView **srv) {
    D3D11_TEXTURE2D_DESC t = {0};
    t.Width = t.Height = s; t.MipLevels = 0; t.ArraySize = 1; t.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; t.SampleDesc.Count = 1;
    t.Usage = D3D11_USAGE_DEFAULT; t.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; t.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    hr_ok(ID3D11Device_CreateTexture2D(dev, &t, NULL, tex), "texture");
    hr_ok(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)*tex, NULL, srv), "texture view");
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)*tex, 0, NULL, px, s * 4, 0);
    ID3D11DeviceContext_GenerateMips(ctx, *srv);
}
static void update_ink(void) {
    if (!inkDirty) return;
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)inkT, 0, NULL, inkPx, INKS * 4, 0);
    ID3D11DeviceContext_GenerateMips(ctx, inkSrv);
    inkDirty = 0;
}

static BYTE *read_all(const wchar_t *path, DWORD *n) {
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL); BYTE *b;
    if (f == INVALID_HANDLE_VALUE) return NULL;
    *n = GetFileSize(f, NULL); b = (BYTE *)malloc(*n ? *n : 1);
    if (!ReadFile(f, b, *n, n, NULL)) { free(b); b = NULL; }
    CloseHandle(f); return b;
}
static wchar_t envPath[MAX_PATH];
static void load_env(void) {   /* out/sn-studio.env (bake.py): 8 reflection levels + the diffuse SH */
    DWORD n; BYTE *b; int i;
    if (!envPath[0]) {   /* beside the exe (a release), else the repo's stereonet\live\out (chippy.exe runs from player\out) */
        wchar_t *q; GetModuleFileNameW(NULL, envPath, MAX_PATH); if ((q = wcsrchr(envPath, L'\\')) != NULL) *q = 0;
        { wchar_t alt[MAX_PATH]; _snwprintf(alt, MAX_PATH, L"%s\\..\\..\\stereonet\\live\\out\\sn-studio.env", envPath);
          wcscat(envPath, L"\\sn-studio.env"); if (GetFileAttributesW(envPath) == INVALID_FILE_ATTRIBUTES) GetFullPathNameW(alt, MAX_PATH, envPath, NULL); }
    }
    if (!(b = read_all(envPath, &n)) || memcmp(b, "CEN2", 4)) die("sn-studio.env not found (run stereonet/live/bake.py)");
    {
        int w = ((int *)b)[1], h = ((int *)b)[2], nl = ((int *)b)[3], l;
        float *rl = (float *)(b + 16), *img = rl + nl, *shc = img + (size_t)nl * w * h * 3;
        float *rgba = (float *)malloc((size_t)w * h * 16 * nl);
        D3D11_TEXTURE2D_DESC t = {0}; D3D11_SUBRESOURCE_DATA sd[8]; ID3D11Texture2D *tex;
        if (nl > 8) die("sn-studio.env: more than 8 levels");
        for (l = 0; l < nl; l++) {
            for (i = 0; i < w * h; i++) { float *o = rgba + ((size_t)l * w * h + i) * 4, *ip = img + ((size_t)l * w * h + i) * 3; o[0] = ip[0]; o[1] = ip[1]; o[2] = ip[2]; o[3] = 1; }
            sd[l].pSysMem = rgba + (size_t)l * w * h * 4; sd[l].SysMemPitch = w * 16; sd[l].SysMemSlicePitch = 0;
            frameCB.lv[l] = rl[l];
        }
        for (l = nl; l < 8; l++) frameCB.lv[l] = 1;
        t.Width = w; t.Height = h; t.MipLevels = 1; t.ArraySize = nl; t.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; t.SampleDesc.Count = 1;
        t.Usage = D3D11_USAGE_IMMUTABLE; t.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        hr_ok(ID3D11Device_CreateTexture2D(dev, &t, sd, &tex), "env levels");
        hr_ok(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)tex, NULL, &envLv), "env view");
        ID3D11Texture2D_Release(tex); free(rgba);
        for (i = 0; i < 9; i++) { frameCB.sh[i][0] = shc[i * 3]; frameCB.sh[i][1] = shc[i * 3 + 1]; frameCB.sh[i][2] = shc[i * 3 + 2]; }
    }
    free(b);
}

/* ---------------------------------------------------------------- device */
static int rtW, rtH, msaa = 1;
static void make_targets(void) {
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
    D3D11_INPUT_ELEMENT_DESC ie[3] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                       {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                       {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    D3D11_RASTERIZER_DESC rd = {0}; D3D11_SAMPLER_DESC sd = {0}; D3D11_DEPTH_STENCIL_VIEW_DESC dd = {0}; D3D11_SHADER_RESOURCE_VIEW_DESC srd = {0};
    ID3DBlob *b; UINT q = 0;
    static BYTE netPx[2048 * 2048 * 4];
    hr_ok(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &fl, 1, D3D11_SDK_VERSION, &dev, NULL, &ctx), "D3D11CreateDevice");
    ID3D11Device_CheckMultisampleQualityLevels(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 8, &q); msaa = q ? 8 : 1;
    make_targets();
    t.Width = t.Height = SHADOW; t.MipLevels = 1; t.ArraySize = 1; t.Format = DXGI_FORMAT_R32_TYPELESS; t.SampleDesc.Count = 1;
    t.Usage = D3D11_USAGE_DEFAULT; t.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    hr_ok(ID3D11Device_CreateTexture2D(dev, &t, NULL, &shTex), "shadow");
    dd.Format = DXGI_FORMAT_D32_FLOAT; dd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    hr_ok(ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)shTex, &dd, &shDsv), "shadow dsv");
    srd.Format = DXGI_FORMAT_R32_FLOAT; srd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; srd.Texture2D.MipLevels = 1;
    hr_ok(ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)shTex, &srd, &shSrv), "shadow srv");
    sd.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT; sd.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_BORDER; sd.BorderColor[0] = 1; sd.MaxLOD = D3D11_FLOAT32_MAX;
    hr_ok(ID3D11Device_CreateSamplerState(dev, &sd, &shSmp), "shadow sampler");
    ZeroMemory(&sd, sizeof sd);
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = D3D11_TEXTURE_ADDRESS_WRAP; sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxLOD = D3D11_FLOAT32_MAX;
    hr_ok(ID3D11Device_CreateSamplerState(dev, &sd, &linSmp), "env sampler");
    sd.Filter = D3D11_FILTER_ANISOTROPIC; sd.MaxAnisotropy = 8; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    hr_ok(ID3D11Device_CreateSamplerState(dev, &sd, &texSmp), "texture sampler");
    b = compile("vs", "vs_5_0");
    hr_ok(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &vsMain), "vs");
    hr_ok(ID3D11Device_CreateInputLayout(dev, ie, 3, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), &layout), "layout");
    ID3D10Blob_Release(b);
    b = compile("vs_shadow", "vs_5_0"); hr_ok(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &vsShadow), "vs_shadow"); ID3D10Blob_Release(b);
    b = compile("ps", "ps_5_0"); hr_ok(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &psMain), "ps"); ID3D10Blob_Release(b);
    b = compile("ps_acetate", "ps_5_0"); hr_ok(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &psAcetate), "ps_acetate"); ID3D10Blob_Release(b);
    b = compile("ps_ink", "ps_5_0"); hr_ok(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &psInk), "ps_ink"); ID3D10Blob_Release(b);
    b = compile("ps_floor", "ps_5_0"); hr_ok(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(b), ID3D10Blob_GetBufferSize(b), NULL, &psFloor), "ps_floor"); ID3D10Blob_Release(b);
    {   /* premultiplied "over"; depth tested, not written (the floor shadow, the acetate, the ink) */
        D3D11_BLEND_DESC bd = {0}; D3D11_DEPTH_STENCIL_DESC dsd = {0};
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp = bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        hr_ok(ID3D11Device_CreateBlendState(dev, &bd, &bsPremul), "blend");
        dsd.DepthEnable = TRUE; dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO; dsd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        hr_ok(ID3D11Device_CreateDepthStencilState(dev, &dsd, &dsNoWrite), "depth");
    }
    rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE; rd.MultisampleEnable = TRUE;
    hr_ok(ID3D11Device_CreateRasterizerState(dev, &rd, &rsNoCull), "rs");
    rd.DepthBias = 300; rd.SlopeScaledDepthBias = 2.0f;
    hr_ok(ID3D11Device_CreateRasterizerState(dev, &rd, &rsShadow), "rs shadow");
    cbFrame = make_buffer(D3D11_BIND_CONSTANT_BUFFER, sizeof(FrameCB), NULL, 1);
    cbObj = make_buffer(D3D11_BIND_CONSTANT_BUFFER, sizeof(ObjCB), NULL, 1);
    build_geometry();
    vb = make_buffer(D3D11_BIND_VERTEX_BUFFER, nv * sizeof(Vtx), verts, 0);
    { Canvas cv = {netPx, 2048}; draw_net(&cv); }
    if (GetEnvironmentVariableA("SNLIVE_DUMP", NULL, 0)) {   /* the CPU canvases, raw RGBA, for checking */
        FILE *f = fopen("net.rgba", "wb"); if (f) { fwrite(netPx, 1, sizeof netPx, f); fclose(f); }
        draw_ink(); f = fopen("ink.rgba", "wb"); if (f) { fwrite(inkPx, 1, sizeof inkPx, f); fclose(f); }
    }
    make_tex(2048, netPx, &netT, &netSrv);
    draw_ink(); make_tex(INKS, inkPx, &inkT, &inkSrv); inkDirty = 0;
    load_env();
}

/* ---------------------------------------------------------------- one frame */
static V3 CAM_EYE = {190, 150, 290}, CAM_AT = {0, 66, 0};
static const V3 CAM_EYE_B = {190, 150, 290};   /* the strip light is placed for angle B, whatever --eye says */   /* angle B (sn.js CAM); --eye / --at override, for checking */
static float VIEW = 235.f;
static float animT = 1;   // the turn into tool mode: 1 = facing you (see tool_view)
static void draw_piece(const Piece *p, const M4 *w) {
    ObjCB o = {0};
    M4 n = inv_t3(*w);
    static const char *HEX[9] = {"#000000", "#000000", "#000000", "#ffffff", "#000000", "#000000", "#ffffff", "#ffffff", "#000000"};
    (void)HEX;
    m4f(w, o.world); m4f(&n, o.nrm);
    o.mat[0] = (float)p->mat;
    {   /* tool mode's damping, eased with her turn */
        float e = toolMode ? animT * animT * (3 - 2 * animT) : 0;
        if (p->mat == M_FACE) o.mat[2] = 1 + (look("t_facespec") - 1) * e;
        if (p->mat == M_ACETATE) { o.mat[2] = look("acetate") * (1 + (look("t_acetate") - 1) * e); o.mat[3] = look("haze") + (look("t_haze") - look("haze")) * e; }
    }
    switch (p->mat) {
    case M_BACK: o.color[0] = 0.09f; o.color[1] = 0.05f; o.color[2] = 0.024f; o.mat[1] = 0.85f; break;
    case M_EDGE: o.mat[1] = 0.9f; break;
    case M_NET: o.mat[1] = 0.72f; break;
    case M_CARD: o.color[0] = 0.82f; o.color[1] = 0.8f; o.color[2] = 0.74f; o.mat[1] = 0.8f; break;
    case M_BRASS: o.color[0] = 0.78f; o.color[1] = 0.53f; o.color[2] = 0.2f; break;
    case M_INK: o.mat[2] = look("inkspec"); break;
    }
    upload(cbObj, &o, sizeof o);
    ID3D11DeviceContext_Draw(ctx, p->count, p->first);
}
static M4 lastBoard, lastVP;   /* the last frame's, for picking */
static void render(BYTE *outBGRA) {
    FrameCB *f = &frameCB;
    float dist = len(sub(CAM_EYE, CAM_AT)), fov = 2 * atanf(VIEW / 2 / dist);
    M4 vp = mmul(look_at(CAM_EYE, CAM_AT, v3(0, 1, 0)), persp(fov, (float)FW / FH, 50, 900));
    /* Blender's key and rim (blender/render_frames.py), as page directions from her */
    V3 L[2] = {norm(v3(-0.22f, 0.3f, 0.18f)), norm(v3(0.2f, 0.18f, -0.3f))}, target = v3(0, 55, -5);
    M4 lvp = mmul(look_at(add(target, mulf(L[0], 300)), target, v3(0, 1, 0)), ortho(300, 300, 1, 700)), mBoard, mDisc, id = ident();
    float clear[4] = {0, 0, 0, 0};
    UINT stride = sizeof(Vtx), off = 0;
    D3D11_VIEWPORT vpt = {0, 0, (FLOAT)FW, (FLOAT)FH, 0, 1}, svp = {0, 0, SHADOW, SHADOW, 0, 1};
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11ShaderResourceView *nullSrv[4] = {NULL, NULL, NULL, NULL}, *srvs[4];
    ID3D11SamplerState *smps[3] = {shSmp, linSmp, texSmp};
    int i, y, pass;
    make_targets(); update_ink();
    pose_mats(&pose, &mBoard, &mDisc);
    lastBoard = mBoard; lastVP = vp;
    m4f(&vp, f->viewProj); m4f(&lvp, f->lightVP);
    f->camPos[0] = CAM_EYE.x; f->camPos[1] = CAM_EYE.y; f->camPos[2] = CAM_EYE.z; f->camPos[3] = look("exposure");
    for (i = 0; i < 2; i++) { float I = look(i ? "rim" : "key"); f->lDir[i][0] = L[i].x; f->lDir[i][1] = L[i].y; f->lDir[i][2] = L[i].z;
        f->lCol[i][0] = (i ? 0.9f : 1.0f) * I; f->lCol[i][1] = (i ? 0.95f : 0.95f) * I; f->lCol[i][2] = (i ? 1.0f : 0.88f) * I; }
    f->k1[0] = look("env"); f->k1[1] = look("shadow"); f->k1[2] = look("desk");
    f->k2[0] = look("spec"); f->k2[2] = look("contrast"); f->k2[3] = look("sat");
    {   /* the strip light, in page units (12 = 1 cm): 0.35 m along the view mirrored about her rest board, nudged up and left,
           0.3 x 0.012 m, tilted 0.6 rad; it faces her */
        float le = REST.lean;
        V3 c = v3(0, BOARD / 2 * cosf(le), -BOARD / 2 * sinf(le)), n = v3(0, sinf(le), cosf(le)), up = v3(0, cosf(le), -sinf(le)), right = v3(1, 0, 0);
        V3 v = norm(sub(CAM_EYE_B, c)), r = sub(mulf(n, 2 * dot(v, n)), v);
        V3 loc = add(add(c, mulf(r, 420)), sub(mulf(up, 72), mulf(right, 48)));
        V3 Z = norm(sub(loc, c)), Y = norm(sub(v3(0, 1, 0), mulf(Z, Z.y))), X = cross(Y, Z), X2 = add(mulf(X, cosf(0.6f)), mulf(Y, sinf(0.6f))), Y2 = sub(mulf(Y, cosf(0.6f)), mulf(X, sinf(0.6f)));
        f->strip[0][0] = loc.x; f->strip[0][1] = loc.y; f->strip[0][2] = loc.z; f->strip[0][3] = 2.0f / (PI * 0.3f * 0.012f) * look("strip");
        f->strip[1][0] = X2.x; f->strip[1][1] = X2.y; f->strip[1][2] = X2.z; f->strip[1][3] = 180;
        f->strip[2][0] = Y2.x; f->strip[2][1] = Y2.y; f->strip[2][2] = Y2.z; f->strip[2][3] = 7.2f;
        f->strip[3][0] = Z.x; f->strip[3][1] = Z.y; f->strip[3][2] = Z.z;
    }
    upload(cbFrame, f, sizeof *f);
    ID3D11DeviceContext_IASetInputLayout(ctx, layout);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &off);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &cbFrame); ID3D11DeviceContext_VSSetConstantBuffers(ctx, 1, 1, &cbObj);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &cbFrame); ID3D11DeviceContext_PSSetConstantBuffers(ctx, 1, 1, &cbObj);
    for (pass = 0; pass < 5; pass++) {   /* 0 shadow map, 1 opaque, 2 desk shadow, 3 acetate, 4 ink */
        if (pass == 0) {
            ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 4, nullSrv);
            ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, NULL, shDsv);
            ID3D11DeviceContext_ClearDepthStencilView(ctx, shDsv, D3D11_CLEAR_DEPTH, 1, 0);
            ID3D11DeviceContext_RSSetViewports(ctx, 1, &svp); ID3D11DeviceContext_RSSetState(ctx, rsShadow);
            ID3D11DeviceContext_VSSetShader(ctx, vsShadow, NULL, 0); ID3D11DeviceContext_PSSetShader(ctx, NULL, NULL, 0);
            ID3D11DeviceContext_OMSetBlendState(ctx, NULL, NULL, 0xffffffff); ID3D11DeviceContext_OMSetDepthStencilState(ctx, NULL, 0);
        } else if (pass == 1) {
            ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, dsv);
            ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, clear); ID3D11DeviceContext_ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 1, 0);
            ID3D11DeviceContext_RSSetViewports(ctx, 1, &vpt); ID3D11DeviceContext_RSSetState(ctx, rsNoCull);
            ID3D11DeviceContext_VSSetShader(ctx, vsMain, NULL, 0); ID3D11DeviceContext_PSSetShader(ctx, psMain, NULL, 0);
            srvs[0] = shSrv; srvs[1] = envLv; srvs[2] = netSrv; srvs[3] = inkSrv;
            ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 4, srvs); ID3D11DeviceContext_PSSetSamplers(ctx, 0, 3, smps);
        } else {
            ID3D11DeviceContext_OMSetBlendState(ctx, bsPremul, NULL, 0xffffffff); ID3D11DeviceContext_OMSetDepthStencilState(ctx, dsNoWrite, 0);
            ID3D11DeviceContext_PSSetShader(ctx, pass == 2 ? psFloor : pass == 3 ? psAcetate : psInk, NULL, 0);
        }
        for (i = 0; i < npieces; i++) {
            const Piece *p = &pieces[i];
            int want = pass == 0 || pass == 1 ? (p->mat <= M_BRASS) : pass == 2 ? p->mat == M_FLOOR : pass == 3 ? p->mat == M_ACETATE : p->mat == M_INK;
            if (!want || (pose.gs <= 0.01f && p->mat != M_FLOOR)) continue;
            draw_piece(p, p->part == 1 ? &mDisc : p->part == 2 ? &id : &mBoard);
        }
    }
    ID3D11DeviceContext_OMSetBlendState(ctx, NULL, NULL, 0xffffffff); ID3D11DeviceContext_OMSetDepthStencilState(ctx, NULL, 0);
    ID3D11DeviceContext_ResolveSubresource(ctx, (ID3D11Resource *)rtResolve, 0, (ID3D11Resource *)rtMS, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)rtStage, (ID3D11Resource *)rtResolve);
    hr_ok(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)rtStage, 0, D3D11_MAP_READ, 0, &m), "Map stage");
    for (y = 0; y < FH; y++) {
        const BYTE *sp = (const BYTE *)m.pData + y * m.RowPitch; BYTE *d = outBGRA + (size_t)y * FW * 4;
        for (i = 0; i < FW; i++) { d[i * 4] = sp[i * 4 + 2]; d[i * 4 + 1] = sp[i * 4 + 1]; d[i * 4 + 2] = sp[i * 4]; d[i * 4 + 3] = sp[i * 4 + 3]; }
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)rtStage, 0);
}

/* ---------------------------------------------------------------- output */
static void save_bmp(const wchar_t *path, const BYTE *pre) {   /* 32-bit bottom-up BMP, straight alpha */
    FILE *f = _wfopen(path, L"wb"); int x, y; BITMAPFILEHEADER fh = {0}; BITMAPINFOHEADER ih = {0};
    if (!f) die("can't write the shot");
    fh.bfType = 0x4d42; fh.bfOffBits = sizeof fh + sizeof ih; fh.bfSize = fh.bfOffBits + FW * FH * 4;
    ih.biSize = sizeof ih; ih.biWidth = FW; ih.biHeight = FH; ih.biPlanes = 1; ih.biBitCount = 32;
    fwrite(&fh, sizeof fh, 1, f); fwrite(&ih, sizeof ih, 1, f);
    for (y = FH - 1; y >= 0; y--) for (x = 0; x < FW; x++) {
        const BYTE *p = pre + ((size_t)y * FW + x) * 4; BYTE o[4]; float a = p[3] / 255.f;
        o[0] = (BYTE)(a > 0 ? clampf(p[0] / a, 0, 255) : 0); o[1] = (BYTE)(a > 0 ? clampf(p[1] / a, 0, 255) : 0); o[2] = (BYTE)(a > 0 ? clampf(p[2] / a, 0, 255) : 0); o[3] = p[3];
        fwrite(o, 4, 1, f);
    }
    fclose(f);
}

/* --line t,p and --plane dd,dip: start with these on the acetate (chippy's stereonet command passes its data this way) */
static int data_arg(wchar_t **argv, int i, int argc) {
    char a[64]; float x, y;
    if (i + 1 >= argc) return 0;
    WideCharToMultiByte(CP_UTF8, 0, argv[i + 1], -1, a, 64, NULL, NULL);
    if (sscanf(a, "%f,%f", &x, &y) != 2) return 0;
    if (!wcscmp(argv[i], L"--line") && nItems < MAXITEMS) { Item *it = &items[nItems++]; memset(it, 0, sizeof *it); it->kind = K_LINE; it->a[0] = x; it->a[1] = y; return 1; }
    if (!wcscmp(argv[i], L"--plane") && nItems < MAXITEMS) { Item *it = &items[nItems++]; memset(it, 0, sizeof *it); it->kind = K_PLANE; it->a[0] = x; it->a[1] = y; return 1; }
    return 0;
}

/* ---------------------------------------------------------------- tool mode: picking, input, readout */
static int framesOwed = 2, submitted, dragTurn, sizeIx = 1;
static float turnFrom, netFrom, hoverU = 9, hoverV = 9;
static int hoverX = -1, hoverY = -1, pickX = -1, pickY = -1;
static wchar_t outPath[MAX_PATH];
static void frame_into(BYTE *buf);
static void save_bmp(const wchar_t *path, const BYTE *pre);
static float uiScale = 1;   /* her scale in the player (1-4): the tool's sizes follow it (2.4x, 3.2x, 4x her 180 px sprite) */
static int SIZES[3] = {468, 576, 720};
static void set_sizes(void) { static const float K[3] = {2.4f, 3.2f, 4.0f}; int i; for (i = 0; i < 3; i++) SIZES[i] = (int)(180 * uiScale * K[i] + 0.5f) & ~1; }
/* the turn into tool mode: k = 0 is her sprite (angle B, at her sprite's size, in the window's bottom-right corner, where
   the sprite was), k = 1 is the tool (she faces you, upright, and fills the window); eased, about half a second */
static int animDir, closing; static DWORD animLast;
static Pose fromPose = {0.2f, 0, 0, 0, 0, 0, 0, 1, 0}; static int fromInk = -1, inkSrc = -1; static float toolNet;   /* the turn's start (her sprite's frame) and the tool's own net turn */
static void tool_view(float k) {
    float S = 180 * uiScale, e = k * k * (3 - 2 * k);
    V3 eyeB = v3(190, 150, 290), atB = v3(0, 66, 0), z = norm(sub(eyeB, atB)), x = norm(cross(v3(0, 1, 0), z)), y = cross(z, x);
    float viewS = 235 * FH / S, upp = viewS / FH, dx = (FW - S) / 2, dy = (FH - S) / 2;
    V3 shift = add(mulf(x, -dx * upp), mulf(y, dy * upp)), eye0 = add(eyeB, shift), at0 = add(atB, shift), eye1 = v3(0, 61, 345), at1 = v3(0, 59, 0);
    CAM_EYE = add(eye0, mulf(sub(eye1, eye0), e)); CAM_AT = add(at0, mulf(sub(at1, at0), e));
    VIEW = expf(logf(viewS) + (logf(128) - logf(viewS)) * e);   /* zoom evenly */
    {   /* her pose: from the sprite's frame to the tool's (upright, the net where the tool has it) */
        Pose a = fromPose, b = REST; b.lean = 0.03f; b.net = toolNet;
        pose.gs = a.gs + (b.gs - a.gs) * e; pose.lean = a.lean + (b.lean - a.lean) * e; pose.roll = a.roll + (b.roll - a.roll) * e;
        pose.yaw = a.yaw + (b.yaw - a.yaw) * e; pose.tx = a.tx + (b.tx - a.tx) * e; pose.ty = a.ty + (b.ty - a.ty) * e; pose.tz = a.tz + (b.tz - a.tz) * e;
        pose.sq = a.sq + (b.sq - a.sq) * e; pose.net = a.net + (b.net - a.net) * e;
    }
    {   /* the ink: her frame's drawing for the first half of the turn, then the tool's */
        int want = e < 0.5f && fromInk >= 0;
        if (want != inkSrc) { inkSrc = want; if (want) { inkShown = -2; show_ink_cell(fromInk); } else draw_ink(); }
    }
}
static void tool_layout(void) {
    set_sizes(); FW = FH = SIZES[sizeIx];
    if (animT >= 1 && !animDir) toolNet = pose.net;
    tool_view(animT);
}
static void anim_step(void) {   /* advance the turn; it asks for frames until it's done */
    if (!animDir && animT >= 1) { toolNet = pose.net; return; }
    DWORD now = GetTickCount(); float dt = animLast ? (now - animLast) / 450.f : 0;
    animLast = now;
    if (!animDir) return;
    animT = clampf(animT + animDir * (dt > 0.1f ? 0.1f : dt), 0, 1);
    if ((animDir > 0 && animT >= 1) || (animDir < 0 && animT <= 0)) animDir = 0;
    tool_view(animT); framesOwed = 2;
}
/* the cursor -> where it meets the acetate, in board-local units (x right, y up); 0 if it misses the board's plane */
static int pick(int mx, int my, float *bx, float *by) {
    float nx = 2 * (mx + 0.5f) / FW - 1, ny = 1 - 2 * (my + 0.5f) / FH, dist = len(sub(CAM_EYE, CAM_AT)), th = tanf(atanf(VIEW / 2 / dist));
    V3 z = norm(sub(CAM_EYE, CAM_AT)), x = norm(cross(v3(0, 1, 0), z)), y = cross(z, x);
    V3 d = norm(add(mulf(z, -1), add(mulf(x, nx * th * FW / FH), mulf(y, ny * th))));
    M4 nb = inv_t3(lastBoard);
    V3 p0 = xform(v3(0, 0, SCREENZ + 0.18f), &lastBoard), n = norm(v3(nb.m[2][0], nb.m[2][1], nb.m[2][2]));
    float dn = dot(d, n), t;
    V3 hit, rel;
    if (fabsf(dn) < 1e-6f) return 0;
    t = dot(sub(p0, CAM_EYE), n) / dn; if (t <= 0) return 0;
    hit = add(CAM_EYE, mulf(d, t)); rel = sub(hit, v3(lastBoard.m[3][0], lastBoard.m[3][1], lastBoard.m[3][2]));
    {   /* board-local: project onto the board's axes (its rows), divided by their lengths squared (it may be scaled) */
        V3 ax = v3(lastBoard.m[0][0], lastBoard.m[0][1], lastBoard.m[0][2]), ay = v3(lastBoard.m[1][0], lastBoard.m[1][1], lastBoard.m[1][2]);
        *bx = dot(rel, ax) / dot(ax, ax); *by = dot(rel, ay) / dot(ay, ay);
    }
    return 1;
}
enum { Z_OUT, Z_NET, Z_RIM, Z_BOARD };
static int zone(int mx, int my, float *u, float *v) {
    float bx, by, r;
    if (!pick(mx, my, &bx, &by)) return Z_OUT;
    *u = bx / NETR; *v = by / NETR; r = sqrtf(*u * *u + *v * *v);
    if (r <= 1.0f) return Z_NET;
    if (r <= 1.13f) return Z_RIM;
    return fabsf(bx) <= BOARD / 2 && fabsf(by) <= BOARD / 2 ? Z_BOARD : Z_OUT;
}
static void add_item(int kind, float a0, float a1, float a2, float a3, float a4) {
    Item *it; if (nItems >= MAXITEMS) return;
    it = &items[nItems++]; it->kind = kind; it->a[0] = a0; it->a[1] = a1; it->a[2] = a2; it->a[3] = a3; it->a[4] = a4;
    draw_ink(); framesOwed = 2;
}
static void plane_of_two(float t1, float p1, float t2, float p2, float *dd, float *dip) {
    float a[3], b[3], n[3], tr, pl;
    lineVec(t1, p1, a); lineVec(t2, p2, b);
    n[0] = a[1] * b[2] - a[2] * b[1]; n[1] = a[2] * b[0] - a[0] * b[2]; n[2] = a[0] * b[1] - a[1] * b[0];
    vec_tp(n, &tr, &pl); *dd = fmodf(tr + 180, 360); *dip = 90 - pl;   /* the plane whose pole is n */
}
static float angle_between(float t1, float p1, float t2, float p2) { float a[3], b[3]; lineVec(t1, p1, a); lineVec(t2, p2, b); return acosf(clampf(a[0] * b[0] + a[1] * b[1] + a[2] * b[2], -1, 1)) / D2R; }
/* The net turns under the acetate (pose.net, counterclockwise). Its frame: a point fixed on the net at p' shows on the
   acetate at R(net) p'. Its great circles all pass through its N and S; its small circles go round its N-S axis. */
static void geo_to_net(const float *g, float *n) { float c = cosf(-pose.net), s2 = sinf(-pose.net); n[0] = g[0] * c - g[1] * s2; n[1] = g[0] * s2 + g[1] * c; n[2] = g[2]; }
static void net_to_geo(const float *n, float *g) { float c = cosf(pose.net), s2 = sinf(pose.net); g[0] = n[0] * c - n[1] * s2; g[1] = n[0] * s2 + n[1] * c; g[2] = n[2]; }
static void uv_dir(float u, float v, float *d) { float tr, pl; net_to_tp(u, v, &tr, &pl); lineVec(tr, pl, d); }   /* an acetate point -> its direction */
/* the net's great circle through a direction: the plane holding the net's N-S axis and it; its (dip direction, dip) */
static void net_gc_plane(const float *d, float *dd, float *dip) {
    float n[3], c[3], g[3], tr, pl;
    geo_to_net(d, n);
    c[0] = 1 * n[2] - 0 * n[1]; c[1] = 0 * n[0] - 0 * n[2]; c[2] = 0 * n[1] - 1 * n[0];   /* N' x d' = (0,1,0) x d' */
    if (c[0] * c[0] + c[2] * c[2] < 1e-10f) c[0] = 1;
    net_to_geo(c, g); vec_tp(g, &tr, &pl); *dd = fmodf(tr + 180, 360); *dip = 90 - pl;
}
/* A click is a point (Ctrl: the net's whole great circle through it; Ctrl+Shift: its whole small circle). A drag past a
   few pixels traces from the press point, and the modifiers act live while you drag: nothing, an arc along the net's great
   circle; Shift, along its small circle; Ctrl, the whole great circle; Ctrl+Shift, the whole small circle. Press or release
   them mid-drag and it changes; what you hold when you let go is what's inked. Alt+drag turns the net from anywhere on it. */
static int pressed, tracing, pressX, pressY, liveMods = -1;
static float pressU, pressV, lastU, lastV, tw[3], tphi0, tpsi0, talpha;
static int mkFlags;   /* the mouse message's MK_ flags, when the window passes them (posted test input carries them; real input sets both) */
static int mods(void) {   /* bit 0 Shift, bit 1 Ctrl */
    return ((GetKeyState(VK_SHIFT) & 0x8000) || (mkFlags & MK_SHIFT) ? 1 : 0) | ((GetKeyState(VK_CONTROL) & 0x8000) || (mkFlags & MK_CONTROL) ? 2 : 0);
}
static void trace_begin(void) {   /* the press point on the net: its great circle (the meridian) and its small circle */
    float d[3], n[3], l;
    uv_dir(pressU, pressV, d); geo_to_net(d, n);
    tw[0] = n[0]; tw[1] = 0; tw[2] = n[2]; l = sqrtf(tw[0] * tw[0] + tw[2] * tw[2]);   /* meridian: cos(phi) N' + sin(phi) w */
    if (l < 1e-5f) { tw[0] = 1; tw[2] = 0; l = 1; }
    tw[0] /= l; tw[2] /= l;
    tphi0 = atan2f(n[0] * tw[0] + n[2] * tw[2], n[1]);
    talpha = acosf(clampf(n[1], -1, 1)); tpsi0 = atan2f(n[2], n[0]);                    /* small circle: angle a from N', psi around */
    tracing = 1;
}
static void whole_item(int shift, float u, float v, Item *it) {   /* the net's whole great circle (or small circle) through a point */
    float tr, pl, d[3], n[3];
    net_to_tp(u, v, &tr, &pl); lineVec(tr, pl, d);
    memset(it, 0, sizeof *it);
    if (!shift) { it->kind = K_PLANE; net_gc_plane(d, &it->a[0], &it->a[1]); }
    else {   /* about the nearer end of the net's N-S axis (half-angle up to 90) */
        float half, ax = fmodf(-pose.net / D2R + 720, 360);
        geo_to_net(d, n); half = acosf(clampf(n[1], -1, 1)) / D2R;
        if (half > 90) { half = 180 - half; ax = fmodf(ax + 180, 360); }
        it->kind = K_SMALL; it->a[0] = ax; it->a[1] = 0; it->a[2] = half;
    }
}
static void trace_update(float u, float v) {   /* the live item from the press point, the cursor and the modifiers now */
    float d[3], n[3]; int m = mods();
    lastU = u; lastV = v; liveMods = m; liveOn = 1;
    if (m & 2) { whole_item(m & 1, pressU, pressV, &liveItem); draw_ink(); framesOwed = 2; return; }
    uv_dir(u, v, d); geo_to_net(d, n);
    if (!(m & 1)) {
        float a[3], b[3], g0[3], g1[3], tr, pl, phi = clampf(atan2f(n[0] * tw[0] + n[2] * tw[2], n[1]), 0, PI);   /* within the lower half: N to S */
        a[0] = tw[0] * sinf(tphi0); a[1] = cosf(tphi0); a[2] = tw[2] * sinf(tphi0);
        b[0] = tw[0] * sinf(phi); b[1] = cosf(phi); b[2] = tw[2] * sinf(phi);
        net_to_geo(a, g0); net_to_geo(b, g1);
        liveItem.kind = K_ARC;
        vec_tp(g0, &tr, &pl); liveItem.a[0] = tr; liveItem.a[1] = pl;
        vec_tp(g1, &tr, &pl); liveItem.a[2] = tr; liveItem.a[3] = pl;
    } else {
        liveItem.kind = K_SARC;
        liveItem.a[0] = fmodf(-pose.net / D2R + 720, 360);   /* the net's N, as a geographic trend */
        liveItem.a[1] = talpha / D2R; liveItem.a[2] = tpsi0; liveItem.a[3] = clampf(atan2f(n[2], n[0]), 0, PI);
    }
    draw_ink(); framesOwed = 2;
}
static void trace_poll(void) { if (tracing && mods() != liveMods) trace_update(lastU, lastV); }   /* a modifier pressed or let go mid-drag */
static void turn_net(float deg) { pose.net += deg * D2R; framesOwed = 2; }
static int tool_hit(int x, int y) { float u, v; int z; if (animDir || animT < 1) return 0; z = zone(x, y, &u, &v); return z == Z_NET || z == Z_RIM || dragTurn || pressed; }
static void tool_down(HWND h, int x, int y) {
    float u, v; int z;
    if (animDir || animT < 1) return;
    z = zone(x, y, &u, &v);
    if (GetEnvironmentVariableA("SNLIVE_LOG", NULL, 0)) { FILE *f = fopen("snlive.log", "a"); if (f) { fprintf(f, "down %d,%d zone %d net %.3f,%.3f\n", x, y, z, u, v); fclose(f); } }
    if (z == Z_RIM) { dragTurn = 1; turnFrom = atan2f(v, u); netFrom = pose.net; SetCapture(h); }
    else if (z == Z_NET) {
        if (GetKeyState(VK_MENU) & 0x8000) {   /* Alt+drag: turn the net from wherever you hold it, as with a finger on it */
            dragTurn = 1; turnFrom = atan2f(v, u); netFrom = pose.net; SetCapture(h); return;
        }
        pressed = 1; tracing = 0; pressX = x; pressY = y; pressU = u; pressV = v; SetCapture(h);
    }
}
static void tool_move(int x, int y) {
    float u, v; int z = zone(x, y, &u, &v);
    if (dragTurn) { pose.net = netFrom + (atan2f(v, u) - turnFrom); framesOwed = 2; }
    if (pressed) {
        if (!tracing && (abs(x - pressX) > 4 || abs(y - pressY) > 4)) trace_begin();
        if (tracing) { float r = sqrtf(u * u + v * v); if (r > 1) { u /= r; v /= r; } trace_update(u, v); }
    }
    if (x != hoverX || y != hoverY) { hoverX = x; hoverY = y; if (z == Z_NET) { hoverU = u; hoverV = v; } else hoverU = 9; framesOwed = 2; }
}
static void tool_up(void) {
    if (dragTurn) { dragTurn = 0; ReleaseCapture(); return; }
    if (!pressed) return;
    pressed = 0; ReleaseCapture();
    if (tracing) {   /* keep what's traced, as the modifiers say now */
        if (mods() != liveMods) trace_update(lastU, lastV);
        tracing = 0; liveOn = 0;
        if (liveItem.kind == K_PLANE || liveItem.kind == K_SMALL
            || (liveItem.kind == K_ARC && (fabsf(liveItem.a[0] - liveItem.a[2]) > 0.05f || fabsf(liveItem.a[1] - liveItem.a[3]) > 0.05f))
            || (liveItem.kind == K_SARC && fabsf(liveItem.a[3] - liveItem.a[2]) > 0.002f))
            add_item(liveItem.kind, liveItem.a[0], liveItem.a[1], liveItem.a[2], liveItem.a[3], 0);
        else { draw_ink(); framesOwed = 2; }
        return;
    }
    {   /* a click: a point, or (Ctrl) the whole circle through it */
        int m = mods();
        if (m & 2) { Item it; whole_item(m & 1, pressU, pressV, &it); add_item(it.kind, it.a[0], it.a[1], it.a[2], it.a[3], 0); }
        else { float tr, pl; net_to_tp(pressU, pressV, &tr, &pl); add_item(K_LINE, tr, pl, 0, 0, 0); }
    }
}
static void sn_wheel_(int delta, int shift) { turn_net((float)delta / 120 * (shift ? 10 : 1)); }
static int submit(void) {   /* the plot as JSON, to --out (else snlive-plot.json in the working folder) */
    FILE *f = _wfopen(outPath[0] ? outPath : L"snlive-plot.json", L"w"); int i, first;
    static const char *KN[5] = {"lines", "planes", "arcs", "small_circles", "small_circle_arcs"};
    if (!f) return 0;
    fprintf(f, "{\n  \"net\": \"schmidt (equal-area, lower hemisphere)\",\n  \"net_turn_deg\": %.1f", fmodf(-pose.net / D2R + 720, 360));
    for (int k = 0; k < 5; k++) {
        fprintf(f, ",\n  \"%s\": [", KN[k]); first = 1;
        for (i = 0; i < nItems; i++) { const Item *it = &items[i]; if (it->kind != k) continue;
            fprintf(f, "%s\n    ", first ? "" : ","); first = 0;
            if (k == K_LINE) fprintf(f, "{\"trend\": %.1f, \"plunge\": %.1f}", it->a[0], it->a[1]);
            if (k == K_PLANE) fprintf(f, "{\"dip_direction\": %.1f, \"dip\": %.1f}", it->a[0], it->a[1]);
            if (k == K_ARC) fprintf(f, "{\"from\": {\"trend\": %.1f, \"plunge\": %.1f}, \"to\": {\"trend\": %.1f, \"plunge\": %.1f}, \"angle\": %.1f}", it->a[0], it->a[1], it->a[2], it->a[3], angle_between(it->a[0], it->a[1], it->a[2], it->a[3]));
            if (k == K_SMALL) fprintf(f, "{\"axis\": {\"trend\": %.1f, \"plunge\": %.1f}, \"half_angle\": %.1f}", it->a[0], it->a[1], it->a[2]);
            if (k == K_SARC) fprintf(f, "{\"axis\": {\"trend\": %.1f, \"plunge\": 0.0}, \"half_angle\": %.1f, \"turned\": %.1f}", it->a[0], it->a[1], (it->a[3] - it->a[2]) / D2R);
        }
        fprintf(f, "%s]", first ? "" : "\n  ");
    }
    fprintf(f, "\n}\n"); fclose(f);
    {   /* testing: SNLIVE_SHOT=<file.bmp> saves the plot as drawn */
        wchar_t sp[MAX_PATH];
        if (GetEnvironmentVariableW(L"SNLIVE_SHOT", sp, MAX_PATH)) { BYTE *px = (BYTE *)calloc((size_t)FW * FH, 4); hoverU = 9; framesOwed = 1; frame_into(px); save_bmp(sp, px); free(px); }
    }
    submitted = 1; return 1;
}
enum { TOOL_GOING, TOOL_SUBMITTED, TOOL_CLOSED };
static int tool_menu(HWND h) {
    HMENU m = CreatePopupMenu(), sz = CreatePopupMenu(); POINT pt; int cmd, i;
    AppendMenuW(m, MF_STRING | (nItems ? 0 : MF_GRAYED), 20, L"&Undo\tCtrl+Z");
    AppendMenuW(m, MF_STRING | (nItems ? 0 : MF_GRAYED), 21, L"C&lear the acetate");
    AppendMenuW(m, MF_STRING | (pose.net != 0 ? 0 : MF_GRAYED), 22, L"Turn the net back to &north\tN");
    set_sizes();
    for (i = 0; i < 3; i++) { wchar_t lab[32]; _snwprintf(lab, 31, L"%s (%d px)", i == 0 ? L"&Small" : i == 1 ? L"&Medium" : L"&Large", SIZES[i]); AppendMenuW(sz, MF_STRING | (sizeIx == i ? MF_CHECKED : 0), 30 + i, lab); }
    AppendMenuW(m, MF_POPUP, (UINT_PTR)sz, L"Si&ze");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"Click: a point · drag: trace along the net's great circle (Shift: its small circle)");
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"Ctrl-click: the whole great circle (Shift: the whole small circle) · Alt+drag, wheel or arrows: turn the net");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, 40, L"Su&bmit\tEnter");
    AppendMenuW(m, MF_STRING, 41, L"&Close\tEsc");
    GetCursorPos(&pt); SetForegroundWindow(h);
    cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, NULL); DestroyMenu(m);
    if (cmd == 20 && nItems) { nItems--; draw_ink(); }
    else if (cmd == 21) { nItems = 0; draw_ink(); }
    else if (cmd == 22) pose.net = 0;
    else if (cmd >= 30 && cmd < 33) { RECT r; sizeIx = cmd - 30; tool_layout(); GetWindowRect(h, &r);
        SetWindowPos(h, NULL, r.right - FW, r.bottom - FH, FW, FH, SWP_NOZORDER | SWP_NOACTIVATE); }
    else if (cmd == 40 && submit()) return TOOL_SUBMITTED;
    else if (cmd == 41) return TOOL_CLOSED;
    framesOwed = 2;
    return TOOL_GOING;
}
static int tool_key(WPARAM wp) {
    int shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    if (wp == VK_ESCAPE) { if (tracing) { tracing = 0; pressed = 0; liveOn = 0; ReleaseCapture(); draw_ink(); framesOwed = 2; return TOOL_GOING; } return TOOL_CLOSED; }
    if (wp == VK_RETURN && submit()) return TOOL_SUBMITTED;
    if (wp == VK_LEFT) turn_net(shift ? 10.f : 1.f);
    if (wp == VK_RIGHT) turn_net(shift ? -10.f : -1.f);
    if (wp == 'Z' && (GetKeyState(VK_CONTROL) & 0x8000) && nItems) { nItems--; draw_ink(); }
    if (wp == 'N') pose.net = 0;
    framesOwed = 2;
    return TOOL_GOING;
}
/* the readout: a dark pill with white text, bottom-left (as vglive's) */
static void readout(BYTE *px, const wchar_t *txt) {
    enum { TW = 640, TH = 60 };
    static BYTE *tb; static HDC tdc; static HFONT font;
    RECT r = {0, 0, TW, TH}; const wchar_t *ln[3]; int x, y, pw = 0, lines = 0, lh = 17, ph, oy, i, ox = 10;
    if (!tdc) { BITMAPINFO bi = {0}; HBITMAP b;
        bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = TW; bi.bmiHeader.biHeight = -TH; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        tdc = CreateCompatibleDC(NULL); b = CreateDIBSection(tdc, &bi, DIB_RGB_COLORS, (void **)&tb, NULL, 0); SelectObject(tdc, b);
        font = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI"); }
    for (ln[lines++] = txt; lines < 3 && (ln[lines] = wcschr(ln[lines - 1], L'\n')) != NULL; lines++) ln[lines]++;
    ph = lines * lh + 8; oy = FH - ph - 10;
    SelectObject(tdc, font); FillRect(tdc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH)); SetTextColor(tdc, RGB(255, 255, 255)); SetBkMode(tdc, TRANSPARENT);
    for (i = 0; i < lines; i++) { const wchar_t *e = wcschr(ln[i], L'\n'); int n = e ? (int)(e - ln[i]) : (int)wcslen(ln[i]); SIZE ext;
        GetTextExtentPoint32W(tdc, ln[i], n, &ext); TextOutW(tdc, 11, 4 + i * lh, ln[i], n); if (ext.cx + 22 > pw) pw = ext.cx + 22; }
    GdiFlush();
    if (pw > FW - ox - 10) pw = FW - ox - 10;
    for (y = 0; y < ph; y++) for (x = 0; x < pw; x++) {
        BYTE *d = px + ((size_t)(oy + y) * FW + ox + x) * 4, *t = tb + (y * TW + x) * 4;
        float cxr = x < 11 ? 11.f - x : x > pw - 12 ? x - (pw - 12.f) : 0, cyr = y < 11 ? 11.f - y : y > ph - 12 ? y - (ph - 12.f) : 0;
        float edge = 1 - clampf(sqrtf(cxr * cxr + cyr * cyr) - 10, 0, 1), bg = 0.6f * edge, ta = t[1] / 255.f * edge, a = ta + bg * (1 - ta), c = 255 * ta;
        d[0] = (BYTE)(c + d[0] * (1 - a)); d[1] = (BYTE)(c + d[1] * (1 - a)); d[2] = (BYTE)(c + d[2] * (1 - a)); d[3] = (BYTE)(255 * a + d[3] * (1 - a));
    }
}
/* the Zzz (IdleSnooze): the frame's 2D effects, drawn over the render (like the sprites' pack.py) */
static void draw_z(BYTE *px, float x, float y, float sizePx, float a) {
    enum { ZS = 96 };
    static BYTE *zb; static HDC zdc; static HFONT zf; static int zfs;
    int fs = (int)(sizePx * 1.6f), xx, yy;
    if (fs < 6 || a <= 0.02f) return; if (fs > ZS - 4) fs = ZS - 4;
    if (!zdc) { BITMAPINFO bi = {0}; HBITMAP b; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = ZS; bi.bmiHeader.biHeight = -ZS; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        zdc = CreateCompatibleDC(NULL); b = CreateDIBSection(zdc, &bi, DIB_RGB_COLORS, (void **)&zb, NULL, 0); SelectObject(zdc, b); }
    if (fs != zfs) { if (zf) DeleteObject(zf); zf = CreateFontW(-fs, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Arial"); zfs = fs; }
    { RECT r = {0, 0, ZS, ZS}; FillRect(zdc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH)); }
    SelectObject(zdc, zf); SetTextColor(zdc, RGB(255, 255, 255)); SetBkMode(zdc, TRANSPARENT); SetTextAlign(zdc, TA_CENTER | TA_BASELINE);
    TextOutW(zdc, ZS / 2, ZS / 2 + fs / 3, L"Z", 1); GdiFlush();
    for (yy = 0; yy < ZS; yy++) for (xx = 0; xx < ZS; xx++) {
        int X = (int)x - ZS / 2 + xx, Y = (int)y - ZS / 2 + yy; float cov; BYTE *d;
        if (X < 0 || Y < 0 || X >= FW || Y >= FH) continue;
        cov = zb[(yy * ZS + xx) * 4 + 1] / 255.f * a; if (cov <= 0) continue;
        d = px + ((size_t)Y * FW + X) * 4;
        d[0] = (BYTE)(120 * cov + d[0] * (1 - cov)); d[1] = (BYTE)(86 * cov + d[1] * (1 - cov)); d[2] = (BYTE)(80 * cov + d[2] * (1 - cov)); d[3] = (BYTE)(255 * cov + d[3] * (1 - cov));
    }
}
static void frame_into(BYTE *buf) {
    render(buf);
    if (!toolMode && playA >= 0 && playFx >= 0 && snFrames[playFx].nfx) {
        unsigned k;
        for (k = 0; k < snFrames[playFx].nfx; k++) {   /* world point -> clip -> pixels; its size by the distance */
            const float *e = snFrames[playFx].fx[k]; V3 w = v3(e[0], e[1], e[2]); const M4 *m = &lastVP;
            float cx = w.x * m->m[0][0] + w.y * m->m[1][0] + w.z * m->m[2][0] + m->m[3][0], cy = w.x * m->m[0][1] + w.y * m->m[1][1] + w.z * m->m[2][1] + m->m[3][1];
            float cw = w.x * m->m[0][3] + w.y * m->m[1][3] + w.z * m->m[2][3] + m->m[3][3];
            if (cw <= 0) continue;
            draw_z(buf, (cx / cw * 0.5f + 0.5f) * FW, (0.5f - cy / cw * 0.5f) * FH, e[3] * FH / VIEW, e[4]);
        }
    }
    if (toolMode && animT >= 1 && !animDir) {
        wchar_t txt[260], at[120] = L"";
        float turn = fmodf(-pose.net / D2R + 720, 360);
        if (tracing && liveItem.kind == K_ARC) _snwprintf(at, 119, L"tracing %.0f\u00b0 along the net's great circle", angle_between(liveItem.a[0], liveItem.a[1], liveItem.a[2], liveItem.a[3]));
        else if (tracing && liveItem.kind == K_SARC) _snwprintf(at, 119, L"tracing %.0f\u00b0 along the net's small circle", fabsf(liveItem.a[3] - liveItem.a[2]) / D2R);
        else if (tracing && liveItem.kind == K_PLANE) _snwprintf(at, 119, L"the whole great circle %03.0f/%02.0f (let go of Ctrl for an arc)", liveItem.a[0], liveItem.a[1]);
        else if (tracing) _snwprintf(at, 119, L"the whole small circle, %.0f\u00b0 about the net's axis (let go of Ctrl for an arc)", liveItem.a[2]);
        else if (hoverU < 5) { float tr, pl, d[3], dd, dip; net_to_tp(hoverU, hoverV, &tr, &pl); lineVec(tr, pl, d); net_gc_plane(d, &dd, &dip);
            _snwprintf(at, 119, L"%03.0f/%02.0f  \u00b7  on great circle %03.0f/%02.0f", tr, pl, dd, dip); }
        at[119] = 0;
        _snwprintf(txt, 259, L"%s%snet turned %.0f\u00b0 \u00b7 %d plotted\nclick: point \u00b7 drag: trace \u00b7 Ctrl: whole \u00b7 Shift: small \u00b7 Alt+drag: turn",
                   at, at[0] ? L"\n" : L"", turn, nItems); txt[259] = 0;
        readout(buf, txt);
    }
}

#ifdef SN_EMBED
/* ---------------------------------------------------------------- for chippy.exe: tool mode inside its own window */
static int d3dUp;
const char *sn_begin(HWND h, int argc, wchar_t **argv) {   /* NULL, or what's wrong; options: --out file, --line t,p, --plane dd,dip, --size 0-2 */
    jmp_buf jb; int i;
    (void)h;
    nItems = 0; pendingN = 0; liveOn = 0; pressed = tracing = 0; outPath[0] = 0; fromPose = REST; fromInk = -1; submitted = 0; dragTurn = 0; hoverU = 9;
    for (i = 0; i < argc; i++) {
        if (!wcscmp(argv[i], L"--out") && i + 1 < argc) GetFullPathNameW(argv[++i], MAX_PATH, outPath, NULL);
        else if (!wcscmp(argv[i], L"--size") && i + 1 < argc) { int k = _wtoi(argv[++i]); sizeIx = k < 0 ? 0 : k > 2 ? 2 : k; }
        else if (!wcscmp(argv[i], L"--from") && i + 2 < argc) { char nm[64]; int a, fi = _wtoi(argv[i + 2]);   /* the turn starts from her sprite's frame */
            WideCharToMultiByte(CP_UTF8, 0, argv[i + 1], -1, nm, 64, NULL, NULL); i += 2;
            if (load_anims() && (a = find_sn_anim(nm)) >= 0 && snAnims[a].n) { int f = snAnims[a].f[fi < 0 ? 0 : fi >= snAnims[a].n ? snAnims[a].n - 1 : fi];
                pose_of_frame(f, &fromPose); fromInk = (int)snFrames[f].ink; } }
        else if (!wcscmp(argv[i], L"--scale") && i + 1 < argc) { float k = (float)_wtof(argv[++i]); uiScale = k < 0.5f ? 0.5f : k > 4 ? 4 : k; }
        else if (data_arg(argv, i, argc)) i++;
    }
    toolMode = 1; animT = 0; animDir = 1; animLast = 0; closing = 0; toolNet = 0; inkSrc = -1; tool_layout();
    snJump = &jb;
    if (setjmp(jb)) { snJump = NULL; d3dUp = 0; dev = NULL; ctx = NULL; rtW = rtH = 0; toolMode = 0; return snErr; }
    if (!d3dUp) { init_d3d(); d3dUp = 1; }
    snJump = NULL;
    draw_ink(); framesOwed = 2;
    return NULL;
}
void sn_size(int *w, int *h) { *w = FW; *h = FH; }
const char *sn_frame(BYTE *buf, int cx, int cy, int *drawn) {
    jmp_buf jb;
    (void)cx; (void)cy;
    *drawn = 0;
    anim_step(); trace_poll();
    if (framesOwed <= 0) return NULL;
    framesOwed--; *drawn = 1;
    snJump = &jb;
    if (setjmp(jb)) { snJump = NULL; d3dUp = 0; dev = NULL; ctx = NULL; rtW = rtH = 0; return snErr; }
    frame_into(buf);
    snJump = NULL;
    return NULL;
}
int sn_hit(int x, int y) { return tool_hit(x, y); }
int sn_hot(void) { return dragTurn ? 2 : hoverU < 5 ? 1 : 0; }   /* 1: over the net (a crosshair), 2: turning it */
void sn_down(HWND h, int x, int y) { tool_down(h, x, y); }
void sn_move(int x, int y) { tool_move(x, y); }
void sn_up(void) { tool_up(); }
static int closing_turn(int r) {   /* submitted or closed: turn back into her sprite first; sn_poll reports it after */
    if (r == TOOL_GOING) return r;
    closing = r; animDir = -1; animLast = 0; framesOwed = 2; toolNet = pose.net;
    if (load_anims()) { int a = find_sn_anim("RestPose"); if (a >= 0 && snAnims[a].n) { pose_of_frame(snAnims[a].f[0], &fromPose); fromInk = (int)snFrames[snAnims[a].f[0]].ink; } }
    else { fromPose = REST; fromInk = -1; }
    inkSrc = -1;
    return TOOL_GOING;
}
int sn_menu(HWND h) { return closing ? TOOL_GOING : closing_turn(tool_menu(h)); }
int sn_key(WPARAM wp) { return closing ? TOOL_GOING : closing_turn(tool_key(wp)); }
int sn_poll(void) { if (closing && animT <= 0 && !animDir) { int r = closing; closing = 0; return r; } return 0; }   /* the turn back done: how it ended */
void sn_wheel(int delta, int shift) { sn_wheel_(delta, shift); }
void sn_end(void) { toolMode = 0; dragTurn = 0; pressed = tracing = 0; liveOn = 0; }
#else
static HWND hwnd; static HDC memdc; static HBITMAP dib; static BYTE *dibBits;
static int playMode;  /* standalone: 1 --anim (that one, on a loop), 2 --idle (her idles at random) */
static int playWant = -1; static DWORD playLast, playWaitUntil; static float shotMs;
static const char *IDLES[] = {"Idle1_1", "IdleSideToSide", "IdleEyeBrowRaise", "IdleHeadScratch", "IdleFingerTap", "IdleSpin", "IdleSnooze", NULL};
static void play_pose_or_rest(void) { if (playA >= 0) play_pose(&pose); }
static void present(void) {
    POINT src = {0, 0}; SIZE sz = {FW, FH}; BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    trace_poll();
    if (playMode && !toolMode) {   /* her animations, live */
        DWORD now = GetTickCount(); float dt = playLast ? (float)(now - playLast) : 0; playLast = now;
        if (playA >= 0) { if (!play_step(dt)) { playA = -1; playWaitUntil = now + (playMode == 1 ? 700 : 2000 + rand() % 4000); } play_pose_or_rest(); framesOwed = 1; }
        else if (now >= playWaitUntil) {
            int a = playMode == 1 ? playWant : -1;
            if (playMode == 2) { int n = 0; while (IDLES[n]) n++; a = find_sn_anim(IDLES[rand() % n]); }
            if (a >= 0) { playA = a; playMs = 0; play_pose_or_rest(); framesOwed = 1; }
        }
    }
    if (framesOwed <= 0) return;   /* nothing changed: no frame */
    framesOwed--;
    frame_into(dibBits);
    UpdateLayeredWindow(hwnd, NULL, NULL, &sz, memdc, &src, 0, &bf, ULW_ALPHA);
}
static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_TIMER: present(); return 0;
    case WM_NCHITTEST: {   /* tool mode: the net and its rim are hers; the rest of the board drags the window */
        LRESULT r = DefWindowProcW(h, msg, wp, lp);
        if (r == HTCLIENT && toolMode) { POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; ScreenToClient(h, &pt); if (tool_hit(pt.x, pt.y)) return HTCLIENT; }
        return r == HTCLIENT ? HTCAPTION : r; }
    case WM_SETCURSOR: if (toolMode && LOWORD(lp) == HTCLIENT) { SetCursor(LoadCursor(NULL, dragTurn ? IDC_SIZEALL : IDC_CROSS)); return TRUE; } break;
    case WM_LBUTTONDOWN: if (toolMode) { mkFlags = (int)GET_KEYSTATE_WPARAM(wp); tool_down(h, GET_X_LPARAM(lp), GET_Y_LPARAM(lp)); mkFlags = 0; } return 0;
    case WM_MOUSEMOVE: if (toolMode) { TRACKMOUSEEVENT te = {sizeof te, TME_LEAVE, h, 0}; TrackMouseEvent(&te); mkFlags = (int)GET_KEYSTATE_WPARAM(wp); tool_move(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)); } return 0;
    case WM_MOUSELEAVE: hoverU = 9; framesOwed = 2; return 0;
    case WM_LBUTTONUP: mkFlags = (int)GET_KEYSTATE_WPARAM(wp); tool_up(); mkFlags = 0; return 0;
    case WM_MOUSEWHEEL: if (toolMode) sn_wheel_(GET_WHEEL_DELTA_WPARAM(wp), (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT) != 0); return 0;
    case WM_NCRBUTTONUP: case WM_RBUTTONUP:
        if (toolMode) { if (tool_menu(h) != TOOL_GOING) DestroyWindow(h); return 0; }
        {   HMENU m = CreatePopupMenu(); POINT pt; int cmd;
            AppendMenuW(m, MF_STRING, 1, L"&Close"); GetCursorPos(&pt); SetForegroundWindow(h);
            cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, NULL); DestroyMenu(m);
            if (cmd == 1) DestroyWindow(h); return 0; }
    case WM_KEYDOWN: if (toolMode ? tool_key(wp) != TOOL_GOING : wp == VK_ESCAPE) DestroyWindow(h); return 0;
    case WM_SYSKEYDOWN: case WM_SYSKEYUP: if (toolMode && wp == VK_MENU) return 0; break;   /* Alt is a click modifier here */
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show) {
    int argc, i; wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc), *shot = NULL;
    (void)prev; (void)cmdline; (void)show;
    pose = REST;
    for (i = 1; i < argc; i++) {
        if (!wcscmp(argv[i], L"--shot") && i + 1 < argc) shot = argv[++i];
        else if (!wcscmp(argv[i], L"--env") && i + 1 < argc) GetFullPathNameW(argv[++i], MAX_PATH, envPath, NULL);
        else if (!wcscmp(argv[i], L"--set")) continue;
        else if (!wcscmp(argv[i], L"--tool")) toolMode = 1;
        else if (!wcscmp(argv[i], L"--anim") && i + 1 < argc) { char nm[64]; WideCharToMultiByte(CP_UTF8, 0, argv[++i], -1, nm, 64, NULL, NULL);
            if (!load_anims() || (playWant = find_sn_anim(nm)) < 0) die("--anim: no such animation (or sn-anims.bin missing: run bake_anims.py)"); playMode = 1; }
        else if (!wcscmp(argv[i], L"--t") && i + 1 < argc) shotMs = (float)_wtof(argv[++i]);
        else if (!wcscmp(argv[i], L"--idle")) { if (!load_anims()) die("--idle: sn-anims.bin missing (run bake_anims.py)"); playMode = 2; }
        else if (!wcscmp(argv[i], L"--scale") && i + 1 < argc) { float k = (float)_wtof(argv[++i]); uiScale = k < 0.5f ? 0.5f : k > 4 ? 4 : k; }
        else if (!wcscmp(argv[i], L"--pick") && i + 1 < argc) { char a[64]; WideCharToMultiByte(CP_UTF8, 0, argv[++i], -1, a, 64, NULL, NULL); sscanf(a, "%d,%d", &pickX, &pickY); }
        else if (!wcscmp(argv[i], L"--out") && i + 1 < argc) GetFullPathNameW(argv[++i], MAX_PATH, outPath, NULL);
        else if (data_arg(argv, i, argc)) i++;
        else if (!wcscmp(argv[i], L"--eye") && i + 1 < argc) { char a[128]; WideCharToMultiByte(CP_UTF8, 0, argv[++i], -1, a, 128, NULL, NULL); sscanf(a, "%f,%f,%f", &CAM_EYE.x, &CAM_EYE.y, &CAM_EYE.z); }
        else if (!wcscmp(argv[i], L"--at") && i + 1 < argc) { char a[128]; WideCharToMultiByte(CP_UTF8, 0, argv[++i], -1, a, 128, NULL, NULL); sscanf(a, "%f,%f,%f,%f", &CAM_AT.x, &CAM_AT.y, &CAM_AT.z, &VIEW); }
        else if (!wcscmp(argv[i], L"--pose") && i + 1 < argc) { char a[256]; WideCharToMultiByte(CP_UTF8, 0, argv[++i], -1, a, 256, NULL, NULL);
            sscanf(a, "%f,%f,%f,%f,%f,%f,%f,%f,%f", &pose.lean, &pose.roll, &pose.yaw, &pose.tx, &pose.ty, &pose.tz, &pose.sq, &pose.gs, &pose.net); }
        else if (wcschr(argv[i], L'=')) { char kv[128]; WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, kv, 128, NULL, NULL); look_set(kv); }
    }
    SetProcessDPIAware();
    if (toolMode) tool_layout();
    init_d3d();
    if (toolMode) draw_ink(), inkDirty = 1;
    else if (load_anims()) { int a = find_sn_anim("RestPose"); if (a >= 0 && snAnims[a].n) { pose_of_frame(snAnims[a].f[0], &pose); show_ink_cell((int)snFrames[snAnims[a].f[0]].ink); } }
    if (shot && playWant >= 0) { playA = playWant; playMs = shotMs; play_pose(&pose); }   /* --anim X --t ms --shot: that moment */
    if (shot) { BYTE *px = (BYTE *)calloc((size_t)FW * FH, 4); frame_into(px); save_bmp(shot, px); free(px);
        if (pickX >= 0) {   /* --pick x,y: where that pixel lands (for checking the picking) */
            float u = 9, v = 9, bx = 0, by = 0; int z = zone(pickX, pickY, &u, &v), ok = pick(pickX, pickY, &bx, &by); FILE *f = fopen("pick.txt", "w");
            if (f) { fprintf(f, "pixel %d,%d -> hit %d board %.2f,%.2f net %.3f,%.3f zone %d\n", pickX, pickY, ok, bx, by, u, v, z); fclose(f); } }
        return 0; }
    {
        WNDCLASSW wc = {0}; BITMAPINFO bi = {0}; RECT work; HDC screen = GetDC(NULL); MSG msg;
        wc.lpfnWndProc = wndproc; wc.hInstance = inst; wc.lpszClassName = L"SnLive"; wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        RegisterClassW(&wc);
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"SnLive", L"Mistereo (live)", WS_POPUP,
                               work.right - FW - 40, work.bottom - FH - 40, FW, FH, NULL, NULL, inst, NULL);
        bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = FW; bi.bmiHeader.biHeight = -FH; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        memdc = CreateCompatibleDC(screen); dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, (void **)&dibBits, NULL, 0); SelectObject(memdc, dib);
        ReleaseDC(NULL, screen);
        present(); ShowWindow(hwnd, toolMode ? SW_SHOW : SW_SHOWNOACTIVATE); if (toolMode) SetForegroundWindow(hwnd); SetTimer(hwnd, 1, 16, NULL);
        while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    return toolMode && !submitted ? 1 : 0;   /* tool mode: 0 = submitted, 1 = closed without */
}
#endif
