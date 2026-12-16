/* Chip's analyser: the scope. Chip lends his handheld XRF; it becomes a floating instrument you drag over the screen.
 * A round lens on top shows a magnified, live view of what's beneath it (the window hides itself from screen capture),
 * with rangefinder marks: a crosshair, ticks, the ring of the sampled area and a red LED readout. Below the lens, a
 * backlit screen with the values (swatch, hex/RGB, L*a*b*, Munsell + chip notation, names to come) and hardware buttons.
 *
 *   scope.exe [--scale 1.0]
 *   drag the housing to move · scroll over the lens: sampled area · Ctrl+scroll: magnification · arrows: nudge 1 px
 *   click the lens / Space: log a sample · H: hold · C: copy · M / Tab: screen page · Enter: done (JSON of the logged
 *   samples to the clipboard) · Esc: close
 *
 * Munsell comes from munsell.lut (munsell_lut.py: sRGB -> Munsell through colour-science's renotation inversion,
 * adapted D65 -> C), trilinear in the Cartesian chroma plane. Build: build.cmd (MSVC).
 * With SCOPE_EMBED (Chippy links it in, player/build.cmd): no WinMain; scope_open() shows it, and the ScopeDone callback
 * gets the logged samples as JSON on Enter, or NULL when it's closed. */
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#define COBJMACROS
#include <wincodec.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

#define PI 3.14159265f
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x11
#endif

/* ---------------------------------------------------------------- layout (units; K = pixels per unit) */
static float K = 1.75f, userScale = 1.0f;
#define U(v) ((int)lroundf((v) * K))
static const float RL = 80, CUP = 7, MARG = 14, DSP_H = 43, BTN_H = 19;   /* lens radius, rubber eyecup, body margin, display, keys */
static int W, H, cx, cy, rl, rc, py0;     /* window size, lens centre, lens radius, eyecup outer radius, display top (pixels) */
static RECT scr, btn[5];
static const char *BTN[5] = { "HOLD", "LOG", "COPY", "MODE", "\xC3\x97" };

static HWND hwnd; static HDC memDC; static HBITMAP dib; static BYTE *px;
static HDC capDC; static HBITMAP capBmp; static BYTE *cap; static int capN;
static HFONT fSmall, fBig, fHud, fBtn; static int btnTextH;

/* ---------------------------------------------------------------- state */
static float radius = 4, zoom = 4;      /* sampled radius (screen px), magnification */
static int hold, page;
static int visible, holdBefore;   /* visible: shown to screenshots (the view freezes meanwhile, so the lens never reads itself) */                   /* page 0 values, 1 histogram, 2 vectorscope */
typedef struct { int x, y; float r; BYTE rgb[3]; float L, a, b, mH, mV, mC; char *extra; } Sample;   /* extra: the page's data, JSON */
/* the rendered housing (blender/render_housing.py): BGRA premultiplied at the window's size; NULL = draw it in code */
static BYTE *hUp, *hDown, *hLed, *hGlass;
static int pressed = -1;   /* the key held down, shown pressed */
#ifdef SCOPE_EMBED
typedef void (*ScopeDone)(const char *json);
static ScopeDone scopeDone; static int doneCalled;
#endif
static Sample cur; static Sample logged[256]; static int nLogged;
static float histL[32], vsA[512], vsB[512]; static int nVs; static float sdL;
static float lin8[256];
static wchar_t shotPath[MAX_PATH], layoutPath[MAX_PATH];   /* --layout: the geometry at 4 px/unit, for the Blender housing */   /* --shot: write one rendered frame (BGRA, premultiplied) and exit */

/* ---------------------------------------------------------------- colour */
static float s2l(float c) { return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }
static float l2s(float c) { c = c < 0 ? 0 : c > 1 ? 1 : c; return c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1 / 2.4f) - 0.055f; }
static float labf(float t) { return t > 0.008856f ? cbrtf(t) : 7.787f * t + 16.f / 116; }
static void lin_to_lab(float r, float g, float b, float *L, float *A, float *B) {
    float X = (0.4124f * r + 0.3576f * g + 0.1805f * b) / 0.95047f, Y = 0.2126f * r + 0.7152f * g + 0.0722f * b,
          Z = (0.0193f * r + 0.1192f * g + 0.9505f * b) / 1.08883f;
    float fx = labf(X), fy = labf(Y), fz = labf(Z);
    *L = 116 * fy - 16; *A = 500 * (fx - fy); *B = 200 * (fy - fz);
}

/* assets (munsell.lut, housing/*.png): beside the exe, one level up, the repo's chip\analyser (Chippy runs from
   player\out), or a release's chip character folder */
static int find_asset(const wchar_t *rel, wchar_t *out) {
    static const wchar_t *base[] = { L"", L"..\\", L"..\\..\\chip\\analyser\\", L"chip\\analyser\\", L"chip\\" };
    wchar_t dir[MAX_PATH], *q; int i;
    GetModuleFileNameW(NULL, dir, MAX_PATH); if ((q = wcsrchr(dir, L'\\')) != NULL) q[1] = 0;
    for (i = 0; i < 5; i++) { _snwprintf(out, MAX_PATH, L"%s%s%s", dir, base[i], rel); if (GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES) return 1; }
    return 0;
}
static float *mlut; static int mN;
static void load_lut(void) {
    wchar_t p[MAX_PATH], *q; FILE *f; char hdr[4]; unsigned n;
    (void)q; if (mlut || !find_asset(L"munsell.lut", p) || !(f = _wfopen(p, L"rb"))) return;
    if (fread(hdr, 1, 4, f) == 4 && !memcmp(hdr, "MLUT", 4) && fread(&n, 4, 1, f) == 1 && n >= 2 && n <= 129) {
        mN = (int)n; mlut = (float *)malloc(sizeof(float) * 3 * n * n * n);
        if (fread(mlut, sizeof(float) * 3, (size_t)n * n * n, f) != (size_t)n * n * n) { free(mlut); mlut = NULL; mN = 0; }
    }
    fclose(f);
}
static void munsell(float r, float g, float b, float *H_, float *V, float *C) {   /* r, g, b: sRGB 0..1 */
    float v[3] = { 0 }, fr, fg, fb; int i, j, k, di, dj, dk, n1;
    if (!mlut) { *H_ = *V = *C = -1; return; }
    n1 = mN - 1; fr = r * n1; fg = g * n1; fb = b * n1;
    i = (int)fr; j = (int)fg; k = (int)fb; if (i >= n1) i = n1 - 1; if (j >= n1) j = n1 - 1; if (k >= n1) k = n1 - 1;
    fr -= i; fg -= j; fb -= k;
    for (di = 0; di < 2; di++) for (dj = 0; dj < 2; dj++) for (dk = 0; dk < 2; dk++) {
        float w = (di ? fr : 1 - fr) * (dj ? fg : 1 - fg) * (dk ? fb : 1 - fb);
        const float *e = mlut + 3 * (((i + di) * mN + (j + dj)) * mN + (k + dk));
        v[0] += w * e[0]; v[1] += w * e[1]; v[2] += w * e[2]; }
    *C = hypotf(v[0], v[1]); *V = v[2];
    *H_ = atan2f(v[1], v[0]) / (2 * PI) * 100; if (*H_ < 0) *H_ += 100;
    if (!(*C == *C) || !(*V == *V) || !(*H_ == *H_)) *H_ = *V = *C = -1;   /* NaN: no usable table */
}
static const char *FAM[10] = { "R", "YR", "Y", "GY", "G", "BG", "B", "PB", "P", "RP" };
static void munsell_text(float h, float V, float C, char *chip, char *precise) {   /* chip: the nearest chart chip, as logged */
    int fam; float st, s2, c2;
    if (V < 0) { strcpy(chip, "N/A"); precise[0] = 0; return; }
    if (C < 0.6f) { sprintf(chip, "N %.0f/", V); sprintf(precise, "N %.1f/  (C %.1f)", V, C); return; }
    fam = ((int)floorf(h / 10) % 10 + 10) % 10; st = h - floorf(h / 10) * 10; if (st < 0.05f) { st = 10; fam = (fam + 9) % 10; }
    sprintf(precise, "%.1f%s %.1f/%.1f", st, FAM[fam], V, C);
    s2 = roundf(st / 2.5f) * 2.5f; if (s2 < 1) { s2 = 10; fam = (fam + 9) % 10; }
    c2 = C < 1.5f ? 1 : roundf(C / 2) * 2;
    if (s2 == 2.5f || s2 == 7.5f) sprintf(chip, "%.1f%s %.0f/%.0f", s2, FAM[fam], roundf(V), c2);
    else sprintf(chip, "%.0f%s %.0f/%.0f", s2, FAM[fam], roundf(V), c2);
}

/* ---------------------------------------------------------------- the variogram (page 3), by FFT (Marcotte 1996)
 * For values Z inside a mask m (the sampled circle), with corr(a, b)(h) = sum_x a(x) b(x + h):
 *   N(h) = corr(m, m)   2 N(h) gamma(h) = corr(m, Z^2 m) + corr(Z^2 m, m) - 2 corr(Z m, Z m)
 * Five N x N FFTs (three forward, two inverse); N is the next power of two >= 2 x the window. */
#define VG_MAXL 127
static float *fre[5], *fim[5]; static int fN;
static float vgOmni[VG_MAXL + 1], vgMap[(2 * VG_MAXL + 1) * (2 * VG_MAXL + 1)], vgSill, vgRange, vgRatio, vgDir; static int vgL, vgOk;
static void fft1(float *re, float *im, int n, int stride, int inv) {
    int i, j, k, len;
    for (i = 1, j = 0; i < n; i++) { int bit = n >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit;
        if (i < j) { float t = re[i * stride]; re[i * stride] = re[j * stride]; re[j * stride] = t; t = im[i * stride]; im[i * stride] = im[j * stride]; im[j * stride] = t; } }
    for (len = 2; len <= n; len <<= 1) {
        float ang = 2 * PI / len * (inv ? 1 : -1), wr = cosf(ang), wi = sinf(ang);
        for (i = 0; i < n; i += len) { float cr = 1, ci = 0;
            for (k = 0; k < len / 2; k++) {
                int a = (i + k) * stride, b = (i + k + len / 2) * stride;
                float xr = re[b] * cr - im[b] * ci, xi = re[b] * ci + im[b] * cr, t;
                re[b] = re[a] - xr; im[b] = im[a] - xi; re[a] += xr; im[a] += xi;
                t = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = t; } } }
}
static void fft2(float *re, float *im, int n, int inv) {
    int i; for (i = 0; i < n; i++) fft1(re + i * n, im + i * n, n, 1, inv); for (i = 0; i < n; i++) fft1(re + i, im + i, n, n, inv);
}
static void variogram(const float *Z, const unsigned char *M, int side) {   /* side x side window, centred; Z = L*, M = mask */
    int n = 1, i, x, y, L = side / 2; double sum = 0, sum2 = 0, cnt = 0;
    while (n < 2 * side) n <<= 1;
    if (n != fN) { for (i = 0; i < 5; i++) { free(fre[i]); free(fim[i]); fre[i] = (float *)malloc(sizeof(float) * n * n); fim[i] = (float *)malloc(sizeof(float) * n * n); } fN = n; }
    for (i = 0; i < 3; i++) { memset(fre[i], 0, sizeof(float) * n * n); memset(fim[i], 0, sizeof(float) * n * n); }
    for (y = 0; y < side; y++) for (x = 0; x < side; x++) if (M[y * side + x]) {
        float z = Z[y * side + x]; fre[0][y * n + x] = 1; fre[1][y * n + x] = z; fre[2][y * n + x] = z * z; sum += z; sum2 += z * z; cnt++; }
    if (cnt < 9) { vgOk = 0; return; }
    for (i = 0; i < 3; i++) fft2(fre[i], fim[i], n, 0);
    for (i = 0; i < n * n; i++) {   /* [3] = conj(Fm) Fz2m + conj(Fz2m) Fm - 2 |Fzm|^2 ; [4] = |Fm|^2 */
        float mr = fre[0][i], mi = fim[0][i], zr = fre[1][i], zi = fim[1][i], qr = fre[2][i], qi = fim[2][i];
        fre[3][i] = 2 * (mr * qr + mi * qi) - 2 * (zr * zr + zi * zi); fim[3][i] = 0;
        fre[4][i] = mr * mr + mi * mi; fim[4][i] = 0; }
    fft2(fre[3], fim[3], n, 1); fft2(fre[4], fim[4], n, 1);
    vgL = L > VG_MAXL ? VG_MAXL : L;
    { double om[VG_MAXL + 1] = { 0 }, on[VG_MAXL + 1] = { 0 }; int dx, dy, W2 = 2 * vgL + 1;
      for (dy = -vgL; dy <= vgL; dy++) for (dx = -vgL; dx <= vgL; dx++) {
          int ix = (dx + n) % n, iy = (dy + n) % n; float np_ = fre[4][iy * n + ix] / (n * n), g = 0; int r;
          if (np_ > 20) g = fre[3][iy * n + ix] / (n * n) / (2 * np_); else np_ = 0;
          vgMap[(dy + vgL) * W2 + (dx + vgL)] = np_ > 0 ? g : -1;
          r = (int)lroundf(hypotf((float)dx, (float)dy));
          if (np_ > 0 && r >= 1 && r <= vgL) { om[r] += g * np_; on[r] += np_; } }
      vgSill = (float)(sum2 / cnt - (sum / cnt) * (sum / cnt));
      for (i = 0; i <= vgL; i++) vgOmni[i] = on[i] > 0 ? (float)(om[i] / on[i]) : -1;
      vgRange = -1; for (i = 1; i <= vgL; i++) if (vgOmni[i] >= 0.95f * vgSill) { vgRange = (float)i; break; }
      /* anisotropy: the lag where each direction first reaches 95% of the sill; ratio of the longest to the shortest */
      { float best = 0, worst = 1e9f, bestA = 0; int a;
        for (a = 0; a < 180; a += 10) { float ca = cosf(a * PI / 180), sa = sinf(a * PI / 180), rr = (float)vgL; int t;
            for (t = 1; t <= vgL; t++) { int ddx = (int)lroundf(ca * t), ddy = -(int)lroundf(sa * t); float g = vgMap[(ddy + vgL) * W2 + (ddx + vgL)];
                if (g >= 0.95f * vgSill) { rr = (float)t; break; } }
            if (rr > best) { best = rr; bestA = (float)a; } if (rr < worst) worst = rr; }
        vgRatio = worst > 0 ? best / worst : 1; vgDir = bestA; } }
    vgOk = 1;
}

/* ---------------------------------------------------------------- capture + sample */
static void sample_now(void) {
    RECT wr; int sx, sy, need, half, x, y, n = 0; double sr = 0, sg = 0, sb = 0; HDC sdc; float Ls[4096]; int nL = 0;
    GetWindowRect(hwnd, &wr); sx = wr.left + cx; sy = wr.top + cy;
    need = capN; half = capN / 2;   /* always the largest area the lens can show (1x), so a held image still serves any zoom or radius */
    if (!hold) {   /* HOLD freezes the image: no new capture, but the analysis below runs on the frozen one */
        sdc = GetDC(NULL); BitBlt(capDC, 0, 0, need, need, sdc, sx - half, sy - half, SRCCOPY | CAPTUREBLT); ReleaseDC(NULL, sdc);
        GdiFlush(); }
    else { RECT r0 = wr; (void)r0; sx = cur.x; sy = cur.y; }   /* the held sample keeps the position it was taken at */
    memset(histL, 0, sizeof histL); nVs = 0;
    for (y = -(int)radius; y <= (int)radius; y++) for (x = -(int)radius; x <= (int)radius; x++) {
        BYTE *p; float L, A, B;
        if (x * x + y * y > radius * radius + 0.5f) continue;
        p = cap + 4 * ((half + y) * capN + (half + x));
        sr += lin8[p[2]]; sg += lin8[p[1]]; sb += lin8[p[0]]; n++;
        lin_to_lab(lin8[p[2]], lin8[p[1]], lin8[p[0]], &L, &A, &B);
        if (nL < 4096) Ls[nL++] = L;
        histL[(int)(L / 100 * 31.99f) & 31] += 1;
        if (nVs < 512) { vsA[nVs] = A; vsB[nVs] = B; nVs++; }
    }
    if (!n) { BYTE *p = cap + 4 * (half * capN + half); sr = lin8[p[2]]; sg = lin8[p[1]]; sb = lin8[p[0]]; n = 1; }
    sr /= n; sg /= n; sb /= n;
    cur.x = sx; cur.y = sy; cur.r = radius;
    cur.rgb[0] = (BYTE)lroundf(l2s((float)sr) * 255); cur.rgb[1] = (BYTE)lroundf(l2s((float)sg) * 255); cur.rgb[2] = (BYTE)lroundf(l2s((float)sb) * 255);
    lin_to_lab((float)sr, (float)sg, (float)sb, &cur.L, &cur.a, &cur.b);
    munsell(cur.rgb[0] / 255.f, cur.rgb[1] / 255.f, cur.rgb[2] / 255.f, &cur.mH, &cur.mV, &cur.mC);
    if (page == 3) {   /* the variogram of L* inside the ring (the window is capped at 2 x VG_MAXL + 1 px) */
        int R = (int)radius > VG_MAXL ? VG_MAXL : (int)radius, side = 2 * R + 1, xx, yy;
        static float Z[(2 * VG_MAXL + 1) * (2 * VG_MAXL + 1)]; static unsigned char Mk[(2 * VG_MAXL + 1) * (2 * VG_MAXL + 1)];
        if (R >= 3) {
            for (yy = 0; yy < side; yy++) for (xx = 0; xx < side; xx++) {
                int dx = xx - R, dy = yy - R; BYTE *q = cap + 4 * ((half + dy) * capN + (half + dx)); float Y = 0.2126f * lin8[q[2]] + 0.7152f * lin8[q[1]] + 0.0722f * lin8[q[0]];
                Mk[yy * side + xx] = dx * dx + dy * dy <= radius * radius + 0.5f; Z[yy * side + xx] = 116 * labf(Y) - 16; }
            variogram(Z, Mk, side);
        } else vgOk = 0;
    }
    { double m = 0, v = 0; int i; for (i = 0; i < nL; i++) m += Ls[i]; m /= nL ? nL : 1; for (i = 0; i < nL; i++) v += (Ls[i] - m) * (Ls[i] - m); sdL = nL ? (float)sqrt(v / nL) : 0; }
}

/* ---------------------------------------------------------------- drawing into the BGRA buffer */
static void put(int x, int y, float r, float g, float b) {
    BYTE *p; if (x < 0 || y < 0 || x >= W || y >= H) return; p = px + 4 * (y * W + x);
    p[0] = (BYTE)(b < 0 ? 0 : b > 1 ? 255 : b * 255); p[1] = (BYTE)(g < 0 ? 0 : g > 1 ? 255 : g * 255); p[2] = (BYTE)(r < 0 ? 0 : r > 1 ? 255 : r * 255);
}
static void blend(int x, int y, float r, float g, float b, float a) {
    BYTE *p; if (x < 0 || y < 0 || x >= W || y >= H || a <= 0) return; if (a > 1) a = 1; p = px + 4 * (y * W + x);
    p[0] = (BYTE)(p[0] + (b * 255 - p[0]) * a); p[1] = (BYTE)(p[1] + (g * 255 - p[1]) * a); p[2] = (BYTE)(p[2] + (r * 255 - p[2]) * a);
}
static float hash2(int x, int y) { unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u; h = (h ^ (h >> 13)) * 1274126177u; return (float)(h & 0xffff) / 65535.f; }
static float rrect_d(float x, float y, float x0, float y0, float x1, float y1, float rad) {   /* signed distance, <0 inside */
    float qx = fabsf(x - (x0 + x1) / 2) - ((x1 - x0) / 2 - rad), qy = fabsf(y - (y0 + y1) / 2) - ((y1 - y0) / 2 - rad);
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0; return hypotf(ox, oy) + (qx > qy ? (qx < 0 ? qx : 0) : (qy < 0 ? qy : 0)) - rad;
}
static float shape_d(float x, float y) {   /* the body: a tombstone, the round lens housing on top of a rounded block */
    float d1 = hypotf(x - cx, y - cy) - (W / 2.f - 0.5f), d2 = rrect_d(x, y, 0.5f, (float)(cy - U(18)), W - 0.5f, H - 0.5f, (float)U(18));
    /* the block starts a corner radius above the circle's equator, so its rounded top corners hide inside the circle
       and the circle runs straight into the sides (tangent there): no notch */
    return d1 < d2 ? d1 : d2;
}
static void steel(int x, int y, float lit, float *r, float *g, float *b) {   /* Chip's forged steel: grey, brushed, warm-cool */
    float n = hash2(x / 2, y) * 0.06f + hash2(x, y) * 0.03f, v = 0.50f + lit * 0.22f + n;
    *r = v * 0.98f; *g = v * 1.0f; *b = v * 1.03f;
}

static void text(HFONT f, COLORREF c, int x, int y, const char *s, UINT align) {
    wchar_t w[256]; RECT r; MultiByteToWideChar(CP_UTF8, 0, s, -1, w, 256);
    SelectObject(memDC, f); SetTextColor(memDC, c); SetBkMode(memDC, TRANSPARENT);
    r.left = x; r.top = y; r.right = x; r.bottom = y;
    DrawTextW(memDC, w, -1, &r, DT_NOCLIP | DT_SINGLELINE | align);
}

static BYTE *load_layer(const wchar_t *name) {   /* housing/<name>, beside the exe or one level up, scaled to W x H */
    static IWICImagingFactory *wic; wchar_t p[MAX_PATH], *q; IWICBitmapDecoder *dec = NULL; IWICBitmapFrameDecode *fr = NULL;
    IWICFormatConverter *cv = NULL; IWICBitmapScaler *scl = NULL; BYTE *out = NULL; int tries;
    if (!wic) { CoInitialize(NULL); if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&wic))) return NULL; }
    { wchar_t rel[MAX_PATH]; (void)q; (void)tries; _snwprintf(rel, MAX_PATH, L"housing\\%s", name);
      if (find_asset(rel, p)) IWICImagingFactory_CreateDecoderFromFilename(wic, p, NULL, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec); }
    if (!dec) return NULL;
    if (SUCCEEDED(IWICBitmapDecoder_GetFrame(dec, 0, &fr)) && SUCCEEDED(IWICImagingFactory_CreateFormatConverter(wic, &cv)) &&
        SUCCEEDED(IWICFormatConverter_Initialize(cv, (IWICBitmapSource *)fr, &GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, NULL, 0, WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(IWICImagingFactory_CreateBitmapScaler(wic, &scl)) &&
        SUCCEEDED(IWICBitmapScaler_Initialize(scl, (IWICBitmapSource *)cv, W, H, WICBitmapInterpolationModeHighQualityCubic))) {
        out = (BYTE *)malloc((size_t)W * H * 4);
        if (FAILED(IWICBitmapScaler_CopyPixels(scl, NULL, W * 4, W * H * 4, out))) { free(out); out = NULL; }
    }
    if (scl) IWICBitmapScaler_Release(scl); if (cv) IWICFormatConverter_Release(cv); if (fr) IWICBitmapFrameDecode_Release(fr); IWICBitmapDecoder_Release(dec);
    return out;
}
static void load_housing(void) {
    free(hUp); free(hDown); free(hLed); free(hGlass);
    hUp = load_layer(L"housing_up.png"); hDown = load_layer(L"housing_down.png"); hLed = load_layer(L"housing_led.png"); hGlass = load_layer(L"glass.png");
    if (!hUp || !hDown || !hLed) { free(hUp); free(hDown); free(hLed); free(hGlass); hUp = hDown = hLed = hGlass = NULL; }
}
static int in_key(int k, int x, int y) { int m = U(3); return k >= 0 && x >= btn[k].left - m && x < btn[k].right + m && y >= btn[k].top - m && y < btn[k].bottom + m; }

static void render(void) {
    int x, y, half = 0, i;
    char l1[96], l2[96], chip[48], prec[48];
    float lx = -0.6f, ly = -0.8f;   /* light from the top left */
    RECT wr; GetWindowRect(hwnd, &wr);
    half = capN / 2;
    /* body */
    for (y = 0; y < H; y++) for (x = 0; x < W; x++) {
        float fx = x + 0.5f, fy = y + 0.5f, d = hypotf(fx - cx, fy - cy), r, g, b;
        if (d <= rl) {   /* the lens: the magnified screen */
            int sx = half + (int)floorf((fx - cx) / zoom), sy = half + (int)floorf((fy - cy) / zoom); BYTE *p;
            if (sx < 0) sx = 0; if (sy < 0) sy = 0; if (sx >= capN) sx = capN - 1; if (sy >= capN) sy = capN - 1;
            p = cap + 4 * (sy * capN + sx);
            r = p[2] / 255.f; g = p[1] / 255.f; b = p[0] / 255.f;
            { float e = d / rl; float v = 1 - 0.35f * e * e * e * e; r *= v; g *= v; b *= v; }   /* a touch of vignette */
            put(x, y, r, g, b);
        } else if (hUp) { put(x, y, 0, 0, 0); /* under the housing: black behind its soft inner edge */
        } else if (d <= rc) {   /* the rubber eyecup round the lens */
            float t = (d - rl) / (rc - rl), nx = (fx - cx) / d, ny = (fy - cy) / d, l = (nx * lx + ny * ly) * (t < 0.5f ? -1.f : 1.f);
            float v = 0.10f + 0.07f * l * (1 - fabsf(t - 0.5f) * 2) + hash2(x, y) * 0.025f;
            if (t < 0.12f) v = 0.04f;   /* the inner lip, in shadow */
            put(x, y, v, v, v * 1.05f);
        } else {   /* the yellow body: satin plastic, bevelled at the edge */
            float e = -shape_d(fx, fy), gx = shape_d(fx + 1, fy) - shape_d(fx - 1, fy), gy = shape_d(fx, fy + 1) - shape_d(fx, fy - 1), gl = hypotf(gx, gy) + 1e-6f;
            float bev = e < U(4) ? (-(gx * lx + gy * ly) / gl) * (1 - e / U(4)) : 0, top = 1 - fy / H, n = hash2(x, y) * 0.03f + hash2(x / 3, y / 3) * 0.02f;
            float k = 0.92f + 0.10f * top + 0.28f * bev + n;
            r = 0.97f * k; g = 0.75f * k; b = 0.10f * k;
            put(x, y, r, g, b);
        }
    }
    /* the screen: inset, backlit */
    for (y = scr.top - U(3.5f); y < scr.bottom + U(3.5f); y++) for (x = scr.left - U(3.5f); x < scr.right + U(3.5f); x++) {
        float d = rrect_d(x + 0.5f, y + 0.5f, (float)scr.left, (float)scr.top, (float)scr.right, (float)scr.bottom, (float)U(4));
        if (d < -0.5f) { float t = (float)(y - scr.top) / (scr.bottom - scr.top); put(x, y, 0.05f + 0.02f * (1 - t), 0.10f + 0.03f * (1 - t), 0.11f + 0.03f * (1 - t)); }
        else if (d < U(3.5f)) put(x, y, 0.03f, 0.03f, 0.035f);   /* the bezel's dark, behind the housing's edge */
    }
    /* buttons */
    if (!hUp) for (i = 0; i < 5; i++) { RECT b = btn[i]; int lit = (i == 0 && hold && !visible);
        for (y = b.top; y < b.bottom; y++) for (x = b.left; x < b.right; x++) {
            float d = rrect_d(x + 0.5f, y + 0.5f, (float)b.left, (float)b.top, (float)b.right, (float)b.bottom, (float)U(4));
            if (d < 0) { float t = (float)(y - b.top) / (b.bottom - b.top), v = 0.36f + 0.16f * (1 - t) + (d > -U(1.5f) ? (t < 0.5f ? 0.12f : -0.12f) : 0);
                v *= 0.42f; if (lit) put(x, y, 0.95f, 0.30f, 0.12f); else put(x, y, v, v, v * 1.05f); } } }
    /* the lens overlay: crosshair, ticks, the sampled ring (red, as a rangefinder's reticle) */
    { float R = 1.0f, G = 0.16f, B = 0.12f; int gap = U(9), len = rl - U(4);
      for (i = gap; i < len; i++) { float a = 0.85f; blend(cx + i, cy, R, G, B, a); blend(cx - i, cy, R, G, B, a); blend(cx, cy + i, R, G, B, a); blend(cx, cy - i, R, G, B, a); }
      for (i = 1; i * U(10) < len; i++) { int t = (i % 5 == 0) ? U(5) : U(2.5f), o = i * U(10), k;
        for (k = -t; k <= t; k++) { blend(cx + o, cy + k, R, G, B, 0.8f); blend(cx - o, cy + k, R, G, B, 0.8f); blend(cx + k, cy + o, R, G, B, 0.8f); blend(cx + k, cy - o, R, G, B, 0.8f); } }
      if (radius < 1) {   /* a single pixel: its box in the lens */
        int hz = (int)ceilf(zoom / 2) + 1, k; if (hz < 2) hz = 2;
        for (k = -hz; k <= hz; k++) { blend(cx + k, cy - hz, R, G, B, 0.95f); blend(cx + k, cy + hz, R, G, B, 0.95f); blend(cx - hz, cy + k, R, G, B, 0.95f); blend(cx + hz, cy + k, R, G, B, 0.95f); }
      } else { float rr = radius * zoom; int n = (int)(rr * 2 * PI), k;
        if (rr > rl - 1) rr = (float)(rl - 1);   /* never outside the lens */
        for (k = 0; k < n; k++) { float a = (float)k / n * 2 * PI; if ((k / U(4)) % 2) continue; blend(cx + (int)lroundf(cosf(a) * rr), cy + (int)lroundf(sinf(a) * rr), R, G, B, 0.95f); } }
      blend(cx, cy, R, G, B, 1); }
    GdiFlush();
    /* text: the LED readout in the lens, then the screen */
    munsell_text(cur.mH, cur.mV, cur.mC, chip, prec);
    sprintf(l1, "#%02X%02X%02X", cur.rgb[0], cur.rgb[1], cur.rgb[2]);
    text(fHud, RGB(40, 0, 0), cx + 1, cy + rl - U(26) + 1, l1, DT_CENTER); text(fHud, RGB(255, 52, 36), cx, cy + rl - U(26), l1, DT_CENTER);
    if (radius < 1) sprintf(l2, "1 px  \xC3\x97%.0f", zoom); else sprintf(l2, "r%.0f  \xC3\x97%.0f", radius, zoom);
    text(fHud, RGB(40, 0, 0), cx - rl + U(30) + 1, cy - U(16) + 1, l2, DT_LEFT); text(fHud, RGB(255, 52, 36), cx - rl + U(30), cy - U(16), l2, DT_LEFT);
    if (hold && !visible) { text(fHud, RGB(255, 52, 36), cx, cy - rl + U(16), "HOLD", DT_CENTER); }   /* in screenshots: no status, a clean instrument */
    { int x0 = scr.left + U(4), y0 = scr.top + U(2.5f), sw = U(14);
      COLORREF lcd = RGB(190, 232, 214), dim = RGB(110, 160, 145);
      if (page == 0) {   /* two columns on top (chip + notation | hex + RGB), then two full rows */
          int rx = scr.right - U(4), sw2 = U(22), tx = x0 + sw2 + U(4);
          RECT sq = { x0, y0 + U(0.5f), x0 + sw2, y0 + U(0.5f) + sw2 }; HBRUSH br = CreateSolidBrush(RGB(cur.rgb[0], cur.rgb[1], cur.rgb[2]));
          float Lc = hypotf(cur.a, cur.b), Lh = atan2f(cur.b, cur.a) * 180 / PI; if (Lh < 0) Lh += 360;
          FillRect(memDC, &sq, br); DeleteObject(br); FrameRect(memDC, &sq, (HBRUSH)GetStockObject(GRAY_BRUSH));
          text(fBig, RGB(232, 246, 238), tx, y0 - U(1), chip, DT_LEFT);
          sprintf(l2, "#%02X%02X%02X", cur.rgb[0], cur.rgb[1], cur.rgb[2]); text(fSmall, lcd, rx, y0 + U(1), l2, DT_RIGHT);
          text(fSmall, dim, tx, y0 + U(13), prec, DT_LEFT);
          sprintf(l2, "RGB %d %d %d", cur.rgb[0], cur.rgb[1], cur.rgb[2]); text(fSmall, lcd, rx, y0 + U(13), l2, DT_RIGHT);
          sprintf(l2, "Lab %.0f %+.0f %+.0f   LCh %.0f %.0f %.0f\xC2\xB0", cur.L, cur.a, cur.b, cur.L, Lc, Lh); text(fSmall, lcd, x0, y0 + U(24), l2, DT_LEFT);
          text(fSmall, dim, rx, y0 + U(24), sdL < 2 ? "uniform" : sdL < 6 ? "mottled" : "speckled", DT_RIGHT);
          text(fSmall, dim, x0, y0 + U(31.5f), "name \xE2\x80\x94   HLC \xE2\x80\x94   Freetone \xE2\x80\x94", DT_LEFT);
          sprintf(l2, "log %d", nLogged); text(fSmall, dim, rx, y0 + U(31.5f), l2, DT_RIGHT);
      } else if (page == 1) {   /* lightness histogram of the sampled area */
          float mx = 1; int bw = (scr.right - scr.left - U(8)) / 32, hb = U(27);
          for (i = 0; i < 32; i++) if (histL[i] > mx) mx = histL[i];
          for (i = 0; i < 32; i++) { int h = (int)(histL[i] / mx * hb); RECT r = { x0 + i * bw, y0 + U(28) - h, x0 + i * bw + bw - 1, y0 + U(28) };
              HBRUSH br = CreateSolidBrush(lcd); FillRect(memDC, &r, br); DeleteObject(br); }
          text(fSmall, dim, x0, y0 + U(30), "L* histogram", DT_LEFT);
      } else if (page == 3) {   /* the variogram of L*: dots against lag, the sill dashed; a variogram map on the right */
          int mapS = scr.bottom - scr.top - U(6), mx0 = scr.right - U(4) - mapS, my0 = scr.top + U(3);
          int px0 = x0 + U(2), py1 = scr.bottom - U(13), pw = mx0 - U(6) - px0, ph = py1 - (scr.top + U(4)), k;
          if (!vgOk) text(fSmall, dim, x0, y0 + U(12), "variogram: widen the ring (r \xE2\x89\xA5 3 px)", DT_LEFT);
          else {
              float gmax = vgSill * 1.25f; int sy;
              for (k = 1; k <= vgL; k++) if (vgOmni[k] > gmax) gmax = vgOmni[k];
              for (k = 0; k <= pw; k++) SetPixel(memDC, px0 + k, py1, dim);   /* axes */
              for (k = 0; k <= ph; k++) SetPixel(memDC, px0, py1 - k, dim);
              sy = py1 - (int)(vgSill / gmax * ph); for (k = 0; k <= pw; k += 3) SetPixel(memDC, px0 + k, sy, dim);   /* the sill */
              for (k = 1; k <= vgL; k++) if (vgOmni[k] >= 0) {   /* Mr Variogram's dots, in the screen's colour */
                  int dx = px0 + (int)((float)k / vgL * pw), dy = py1 - (int)(vgOmni[k] / gmax * ph), a, b2;
                  for (a = -1; a <= 1; a++) for (b2 = -1; b2 <= 1; b2++) if (a * a + b2 * b2 < 2 || U(1) > 2) SetPixel(memDC, dx + a, dy + b2, lcd); }
              {   /* the map: gamma over every offset, dark (low) to bright (high), the centre marked */
                  int W2 = 2 * vgL + 1, u, v;
                  for (v = 0; v < mapS; v++) for (u = 0; u < mapS; u++) {
                      int gx = u * W2 / mapS, gy = v * W2 / mapS; float g = vgMap[gy * W2 + gx], t;
                      COLORREF c = RGB(20, 30, 32);
                      if (g >= 0) { t = g / gmax; if (t > 1) t = 1; c = RGB((int)(20 + 200 * t * t), (int)(40 + 200 * t), (int)(45 + 170 * t)); }
                      SetPixel(memDC, mx0 + u, my0 + v, c); }
                  for (u = -2; u <= 2; u++) { SetPixel(memDC, mx0 + mapS / 2 + u, my0 + mapS / 2, RGB(255, 60, 40)); SetPixel(memDC, mx0 + mapS / 2, my0 + mapS / 2 + u, RGB(255, 60, 40)); }
              }
              if (vgRange > 0) sprintf(l2, "\xCE\xB3 L*  sill %.1f  range %.0f px  aniso %.1f @ %.0f\xC2\xB0", vgSill, vgRange, vgRatio, vgDir);
              else sprintf(l2, "\xCE\xB3 L*  sill %.1f  range > %d px", vgSill, vgL);
              text(fSmall, lcd, x0, scr.bottom - U(11.5f), l2, DT_LEFT);
          }
      } else {   /* vectorscope: the sampled pixels on the a*b* plane */
          int ccx = (scr.left + scr.right) / 2, ccy = (scr.top + scr.bottom) / 2, rr = U(15), k;
          for (k = 0; k < 180; k++) { float a = k / 180.f * 2 * PI; SetPixel(memDC, ccx + (int)(cosf(a) * rr), ccy + (int)(sinf(a) * rr), dim); }
          for (k = -rr; k <= rr; k += 2) { SetPixel(memDC, ccx + k, ccy, dim); SetPixel(memDC, ccx, ccy + k, dim); }
          for (k = 0; k < nVs; k++) { int vx = ccx + (int)(vsA[k] / 80 * rr), vy = ccy - (int)(vsB[k] / 80 * rr); SetPixel(memDC, vx, vy, lcd); SetPixel(memDC, vx + 1, vy, lcd); }
          text(fSmall, dim, scr.left + U(4), scr.bottom - U(11), "a*b*", DT_LEFT);
      } }
    if (!hUp) for (i = 0; i < 5; i++) text(fBtn, RGB(245, 230, 160), (btn[i].left + btn[i].right) / 2, (btn[i].top + btn[i].bottom) / 2 - btnTextH / 2, BTN[i], DT_CENTER);
    GdiFlush();
    if (hUp) {   /* composite: the live view and screen under the rendered housing, the glass's reflections over it */
        for (y = 0; y < H; y++) for (x = 0; x < W; x++) {
            BYTE *p = px + 4 * (y * W + x), *hs; size_t o = 4 * ((size_t)y * W + x); float la, ha, r, g, b, a;
            int m = U(3), hole = hypotf(x + 0.5f - cx, y + 0.5f - cy) <= rl + m ||   /* a margin round both, so the housing's anti-aliased
                edges always have the live layer (dark) behind them: no sliver of desktop */
                (x >= scr.left - m && x < scr.right + m && y >= scr.top - m && y < scr.bottom + m);
            hs = (pressed >= 0 && in_key(pressed, x, y)) ? hDown : (hold && !visible && in_key(0, x, y)) ? hLed : hUp;
            la = hole ? 1.f : 0.f; ha = hs[o + 3] / 255.f;
            r = hs[o + 2] + (1 - ha) * p[2] * la; g = hs[o + 1] + (1 - ha) * p[1] * la; b = hs[o] + (1 - ha) * p[0] * la; a = ha * 255 + (1 - ha) * la * 255;
            if (hGlass) { float ga = hGlass[o + 3] / 255.f; r = hGlass[o + 2] + (1 - ga) * r; g = hGlass[o + 1] + (1 - ga) * g; b = hGlass[o] + (1 - ga) * b; a = hGlass[o + 3] + (1 - ga) * a; }
            p[0] = (BYTE)(b > 255 ? 255 : b); p[1] = (BYTE)(g > 255 ? 255 : g); p[2] = (BYTE)(r > 255 ? 255 : r); p[3] = (BYTE)(a > 255 ? 255 : a);
        }
    } else
    /* alpha from the shape, then premultiply */
    for (y = 0; y < H; y++) for (x = 0; x < W; x++) {
        float d = shape_d(x + 0.5f, y + 0.5f), a = d < -0.5f ? 1 : d > 0.5f ? 0 : 0.5f - d; BYTE *p = px + 4 * (y * W + x);
        p[3] = (BYTE)(a * 255); if (a < 1) { p[0] = (BYTE)(p[0] * a); p[1] = (BYTE)(p[1] * a); p[2] = (BYTE)(p[2] * a); }
    }
    { POINT src = { 0, 0 }; SIZE sz = { W, H }; BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
      UpdateLayeredWindow(hwnd, NULL, NULL, &sz, memDC, &src, 0, &bf, ULW_ALPHA); }
}

/* ---------------------------------------------------------------- setup */
static HFONT mkfont(float size, int weight, const wchar_t *face) {
    return CreateFontW(-U(size), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH, face);
}
static void layout(void) {
    BITMAPINFO bi = { 0 }; HDC sdc = GetDC(NULL); int i, bw, x0;
    rl = U(RL); rc = U(RL + CUP); W = 2 * U(RL + CUP + MARG); cx = W / 2; cy = W / 2;
    py0 = cy + rc + U(9);
    scr.left = U(MARG); scr.right = W - U(MARG); scr.top = py0; scr.bottom = scr.top + U(DSP_H);
    bw = (scr.right - scr.left - U(3) * 4) / 5; x0 = scr.left;
    for (i = 0; i < 5; i++) { btn[i].left = x0 + i * (bw + U(3)); btn[i].right = btn[i].left + bw; btn[i].top = scr.bottom + U(7); btn[i].bottom = btn[i].top + U(BTN_H); }
    H = btn[0].bottom + U(12);
    if (memDC) { DeleteObject(dib); DeleteDC(memDC); }
    bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    memDC = CreateCompatibleDC(sdc); dib = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, (void **)&px, NULL, 0); SelectObject(memDC, dib);
    capN = 2 * rl + 8; if (capN < 300) capN = 300;
    if (capDC) { DeleteObject(capBmp); DeleteDC(capDC); }
    bi.bmiHeader.biWidth = capN; bi.bmiHeader.biHeight = -capN;
    capDC = CreateCompatibleDC(sdc); capBmp = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, (void **)&cap, NULL, 0); SelectObject(capDC, capBmp);
    ReleaseDC(NULL, sdc);
    if (fSmall) { DeleteObject(fSmall); DeleteObject(fBig); DeleteObject(fHud); DeleteObject(fBtn); }
    fSmall = mkfont(7.6f, FW_NORMAL, L"Consolas"); fBig = mkfont(11.5f, FW_BOLD, L"Consolas"); fHud = mkfont(9.5f, FW_BOLD, L"Consolas");
    {   /* the key labels: the largest size at which the widest one fits its key */
        float sz; for (sz = 9.f; sz > 5.f; sz -= 0.25f) { SIZE e; int k, ok = 1; fBtn = mkfont(sz, FW_BOLD, L"Segoe UI"); SelectObject(memDC, fBtn);
            for (k = 0; k < 5; k++) { wchar_t w[16]; MultiByteToWideChar(CP_UTF8, 0, BTN[k], -1, w, 16); GetTextExtentPoint32W(memDC, w, (int)wcslen(w), &e);
                if (e.cx > (btn[k].right - btn[k].left) - U(5)) ok = 0; btnTextH = e.cy; }
            if (ok) break; DeleteObject(fBtn); }
    }
    load_housing();
}

static int hit_btn(int x, int y) { int i; for (i = 0; i < 5; i++) { POINT p = { x, y }; if (PtInRect(&btn[i], p)) return i; } return -1; }

static void copy_text(const char *s) {
    size_t n = strlen(s) + 1; HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, n * 2); wchar_t *w;
    if (!g || !OpenClipboard(hwnd)) return;
    w = (wchar_t *)GlobalLock(g); MultiByteToWideChar(CP_UTF8, 0, s, -1, w, (int)n); GlobalUnlock(g);
    EmptyClipboard(); SetClipboardData(CF_UNICODETEXT, g); CloseClipboard();
}
static char *page_extra(void) {   /* what the current page shows, as JSON members (",\"...\":..."), or NULL */
    char *o = (char *)malloc(16384), *w = o; int i;
    if (!o) return NULL;
    if (page == 1) {
        w += sprintf(w, ",\"histogram_L\":{\"bins\":32,\"range\":[0,100],\"counts\":[");
        for (i = 0; i < 32; i++) w += sprintf(w, "%s%.0f", i ? "," : "", histL[i]);
        w += sprintf(w, "]}");
    } else if (page == 2 && nVs > 0) {
        double ma = 0, mb = 0, va = 0, vb = 0;
        for (i = 0; i < nVs; i++) { ma += vsA[i]; mb += vsB[i]; } ma /= nVs; mb /= nVs;
        for (i = 0; i < nVs; i++) { va += (vsA[i] - ma) * (vsA[i] - ma); vb += (vsB[i] - mb) * (vsB[i] - mb); }
        w += sprintf(w, ",\"ab\":{\"mean\":[%.2f,%.2f],\"sd\":[%.2f,%.2f],\"pixels\":%d}", ma, mb, sqrt(va / nVs), sqrt(vb / nVs), nVs);
    } else if (page == 3 && vgOk) {
        char rng[16]; if (vgRange > 0) sprintf(rng, "%.0f", vgRange); else strcpy(rng, "null");   /* null: not reached in the window */
        w += sprintf(w, ",\"variogram\":{\"variable\":\"L*\",\"sill\":%.3f,\"range_px\":%s,\"anisotropy\":{\"ratio\":%.2f,\"direction_deg\":%.0f},\"lags\":[",
                     vgSill, rng, vgRatio, vgDir);
        for (i = 1; i <= vgL; i++) if (vgOmni[i] >= 0) w += sprintf(w, "%s[%d,%.3f]", w[-1] == '[' ? "" : ",", i, vgOmni[i]);
        w += sprintf(w, "]}");
    } else { free(o); return NULL; }
    return o;
}
static void log_sample(void) {
    if (nLogged < 256) { logged[nLogged] = cur; logged[nLogged].extra = page_extra(); nLogged++; }
    MessageBeep(MB_OK);
}
static void sample_json(char *o, const Sample *s) {
    char chip[48], prec[48]; munsell_text(s->mH, s->mV, s->mC, chip, prec);
    sprintf(o, "{\"x\":%d,\"y\":%d,\"radius\":%.0f,\"rgb\":[%d,%d,%d],\"hex\":\"#%02X%02X%02X\",\"lab\":[%.2f,%.2f,%.2f],"
               "\"munsell\":{\"chip\":\"%s\",\"notation\":\"%s\",\"hue\":%.2f,\"value\":%.2f,\"chroma\":%.2f}%s}",
            s->x, s->y, s->r, s->rgb[0], s->rgb[1], s->rgb[2], s->rgb[0], s->rgb[1], s->rgb[2], s->L, s->a, s->b, chip, prec, s->mH, s->mV, s->mC,
            s->extra ? s->extra : "");
}
static void copy_current(void) {   /* COPY: the sample, plus what the current page shows */
    static char one[17000]; Sample t = cur; t.extra = page_extra(); sample_json(one, &t); copy_text(one); free(t.extra);
}
static void finish(void) {
    static char buf[256 * 17000 + 64]; static char one[17000]; int i, n = 0;
    n += sprintf(buf + n, "{\"samples\":[");
    for (i = 0; i < nLogged; i++) { sample_json(one, &logged[i]); n += sprintf(buf + n, "%s%s", i ? "," : "", one); }
    sprintf(buf + n, "]}");
#ifdef SCOPE_EMBED
    doneCalled = 1; if (scopeDone) scopeDone(buf);   /* Chippy replies on the pipe, or copies it */
#else
    copy_text(buf); fputs(buf, stdout); fputs("\n", stdout); fflush(stdout);
#endif
    DestroyWindow(hwnd);
}

static float max_radius(void) { return rl / zoom - 1; }   /* the sampled circle never outgrows the lens */
static void wheel(int delta, int ctrl, int shift) {   /* over the lens or anywhere on the body */
    int up = delta > 0;
    if (ctrl) { zoom *= up ? 1.25f : 0.8f; if (zoom < 1) zoom = 1; if (zoom > 16) zoom = 16; }
    else if (shift) radius += up ? 1 : -1;
    else if (up) radius = radius < 1 ? 1 : radius * 1.25f;
    else radius = radius < 1.25f ? 0 : radius * 0.8f;   /* down to a single pixel */
    if (radius < 0) radius = 0; if (radius > max_radius()) radius = max_radius();
    sample_now(); render();
}
static HHOOK mouseHook;
/* Per-monitor DPI awareness for this thread (Chippy itself is DPI-unaware): the scope's window is created per-monitor
   aware so it draws sharp and captures real pixels; Windows then switches the thread's context for its messages, and the
   wheel hook (which isn't a window message) switches it by hand. Returns the previous context, or NULL. */
static HANDLE dpi_pm2(HANDLE ctx) {
    typedef HANDLE (WINAPI *F)(HANDLE); static F f; static int looked;
    if (!looked) { f = (F)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetThreadDpiAwarenessContext"); looked = 1; }
    return f ? f(ctx ? ctx : (HANDLE)-4) : NULL;
}
static LRESULT CALLBACK mouse_ll(int code, WPARAM wp, LPARAM lp) {   /* wheel events reach an unfocused popup unreliably: take them here */
    if (code == HC_ACTION && wp == WM_MOUSEWHEEL && hwnd) {
        MSLLHOOKSTRUCT *m = (MSLLHOOKSTRUCT *)lp; RECT r; HANDLE old = dpi_pm2(NULL); int mine;
        GetWindowRect(hwnd, &r);   /* physical pixels, like the hook's point */
        mine = PtInRect(&r, m->pt) && shape_d((float)(m->pt.x - r.left), (float)(m->pt.y - r.top)) < 0;
        if (mine) wheel((short)HIWORD(m->mouseData), GetAsyncKeyState(VK_CONTROL) < 0, GetAsyncKeyState(VK_SHIFT) < 0);
        if (old) dpi_pm2(old);
        if (mine) return 1;   /* ours: don't scroll what's underneath */
    }
    return CallNextHookEx(mouseHook, code, wp, lp);
}
/* Screenshots: the scope hides itself from screen capture so its lens reads what's beneath it, not itself; that also hides
   it from screenshots. "Show in screenshots" lifts the exclusion and freezes the view meanwhile (the lens keeps the last
   clean capture); turning it off goes back to live. */
static void set_visible(int on) {
    if (on == visible) return;
    visible = on;
    if (on) { holdBefore = hold; hold = 1; SetWindowDisplayAffinity(hwnd, WDA_NONE); }
    else { SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE); hold = holdBefore; }
}
enum { M_HOLD = 1, M_LOG, M_COPY, M_PAGE0, M_PAGE1, M_PAGE2, M_PAGE3, M_ZOOMIN, M_ZOOMOUT, M_SHOT, M_SUBMIT, M_CLOSE };
static void wheel(int delta, int ctrl, int shift);
static void context_menu(HWND h) {
    HMENU m = CreatePopupMenu(), pg = CreatePopupMenu(); POINT pt; int cmd;
    static const wchar_t *PAGES[4] = { L"&Values", L"L* &histogram", L"a*b* v&ectorscope", L"L* va&riogram" };
    int i;
    AppendMenuW(m, MF_STRING | (hold ? MF_CHECKED : 0) | (visible ? MF_GRAYED : 0), M_HOLD, L"&Hold the image\tH");
    AppendMenuW(m, MF_STRING, M_LOG, L"&Log this sample\tSpace");
    AppendMenuW(m, MF_STRING, M_COPY, L"&Copy this sample\tC");
    for (i = 0; i < 4; i++) AppendMenuW(pg, MF_STRING | (page == i ? MF_CHECKED : 0), M_PAGE0 + i, PAGES[i]);
    AppendMenuW(m, MF_POPUP, (UINT_PTR)pg, L"Screen &page");
    AppendMenuW(m, MF_STRING, M_ZOOMIN, L"Magnify &more\tCtrl+wheel");
    AppendMenuW(m, MF_STRING, M_ZOOMOUT, L"Magnify l&ess\tCtrl+wheel");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | (visible ? MF_CHECKED : 0), M_SHOT, L"&Show in screenshots (freezes the view)\tS");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, M_SUBMIT, nLogged ? L"Su&bmit the log\tEnter" : L"Su&bmit (nothing logged yet)\tEnter");
    AppendMenuW(m, MF_STRING, M_CLOSE, L"Cl&ose\tEsc");
    GetCursorPos(&pt); SetForegroundWindow(h);
    cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, NULL);
    DestroyMenu(m);
    switch (cmd) {
    case M_HOLD: hold = !hold; break;
    case M_LOG: log_sample(); break;
    case M_COPY: copy_current(); break;
    case M_PAGE0: case M_PAGE1: case M_PAGE2: case M_PAGE3: page = cmd - M_PAGE0; break;
    case M_ZOOMIN: wheel(120, 1, 0); return;
    case M_ZOOMOUT: wheel(-120, 1, 0); return;
    case M_SHOT: set_visible(!visible); break;
    case M_SUBMIT: finish(); return;
    case M_CLOSE: DestroyWindow(h); return;
    default: return;
    }
    if (IsWindow(h)) { sample_now(); render(); }
}
static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_NCHITTEST: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) }; ScreenToClient(h, &p);
        if (hypotf((float)(p.x - cx), (float)(p.y - cy)) <= rl || hit_btn(p.x, p.y) >= 0) return HTCLIENT;
        return HTCAPTION; }
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp), b = hit_btn(x, y);
        SetForegroundWindow(h);   /* a click gives it the keyboard (H, C, Tab, arrows, Enter, Esc) */
        if (b >= 0) { pressed = b; SetCapture(h); }   /* a key: it goes down now, acts when released over it */
        else if (hypotf((float)(x - cx), (float)(y - cy)) <= rl) log_sample();
        render(); return 0; }
    case WM_LBUTTONUP: {
        int b = pressed, x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        if (b < 0) return 0;
        pressed = -1; ReleaseCapture();
        if (hit_btn(x, y) == b) {
            if (b == 0) { if (!visible) hold = !hold; } else if (b == 1) log_sample(); else if (b == 3) page = (page + 1) % 4;
            else if (b == 2) copy_current();
            else if (b == 4) { DestroyWindow(h); return 0; }
        }
        render(); return 0; }
    case WM_MOUSEWHEEL: wheel(GET_WHEEL_DELTA_WPARAM(wp), GET_KEYSTATE_WPARAM(wp) & MK_CONTROL, GET_KEYSTATE_WPARAM(wp) & MK_SHIFT); return 0;
    case WM_RBUTTONUP: case WM_NCRBUTTONUP: context_menu(h); return 0;
    case WM_CONTEXTMENU: return 0;   /* shown on the button-up above */
    case WM_KEYDOWN: {
        RECT r; GetWindowRect(h, &r);
        if (wp == VK_ESCAPE) DestroyWindow(h);
        else if (wp == VK_RETURN) finish();
        else if (wp == 'H') { if (!visible) hold = !hold; }
        else if (wp == 'S') set_visible(!visible);
        else if (wp == 'C') copy_current();
        else if (wp == 'M' || wp == VK_TAB) page = (page + 1) % 4;
        else if (wp == VK_SPACE) log_sample();
        else if (wp == VK_LEFT || wp == VK_RIGHT || wp == VK_UP || wp == VK_DOWN) {
            int dx = wp == VK_LEFT ? -1 : wp == VK_RIGHT ? 1 : 0, dy = wp == VK_UP ? -1 : wp == VK_DOWN ? 1 : 0;
            SetWindowPos(h, NULL, r.left + dx, r.top + dy, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); }
        if (IsWindow(h)) { sample_now(); render(); }
        return 0; }
    case WM_TIMER: if (!hold) { sample_now(); render(); } return 0;
    case WM_DPICHANGED: K = HIWORD(wp) / 96.f * userScale; layout(); { RECT *r = (RECT *)lp; SetWindowPos(h, NULL, r->left, r->top, W, H, SWP_NOZORDER | SWP_NOACTIVATE); } render(); return 0;
    case WM_DESTROY:
        KillTimer(h, 1); if (mouseHook) { UnhookWindowsHookEx(mouseHook); mouseHook = NULL; }
#ifdef SCOPE_EMBED
        { int i; for (i = 0; i < nLogged; i++) { free(logged[i].extra); logged[i].extra = NULL; } nLogged = 0; }
        hwnd = NULL; if (!doneCalled && scopeDone) scopeDone(NULL);   /* closed without submitting */
#else
        PostQuitMessage(0);
#endif
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

#ifdef SCOPE_EMBED
int scope_active(void) { return hwnd != NULL; }
/* Show the scope with its bottom-right corner at (right, bottom) (screen pixels), kept on the work area. */
int scope_open(HINSTANCE hi, int right, int bottom, float scale, ScopeDone done) {
    static int once; RECT wa; int x, y, i; HANDLE old;
    if (hwnd) return 0;
    old = dpi_pm2(NULL);   /* everything below in real pixels (Chippy's own (right, bottom) are scaled to match) */
    { typedef UINT (WINAPI *G)(void); G g = (G)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForSystem");
      HANDLE was = dpi_pm2(old); UINT logical = g ? g() : 96; HDC s0; UINT phys; dpi_pm2(NULL);
      s0 = GetDC(NULL); phys = GetDeviceCaps(s0, LOGPIXELSX); ReleaseDC(NULL, s0); (void)was;
      if (logical && phys && logical != phys) { right = MulDiv(right, phys, logical); bottom = MulDiv(bottom, phys, logical); } }
    if (!once) { WNDCLASSW wc = { 0 };
        for (i = 0; i < 256; i++) lin8[i] = s2l(i / 255.f);
        load_lut();
        wc.lpfnWndProc = wndproc; wc.hInstance = hi; wc.lpszClassName = L"ChipScope"; wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_CROSS);
        RegisterClassW(&wc); once = 1; }
    scopeDone = done; doneCalled = 0; hold = 0; pressed = -1; nLogged = 0; userScale = scale > 0 ? scale : 1;
    { HDC s = GetDC(NULL); K = GetDeviceCaps(s, LOGPIXELSX) / 96.f * userScale; ReleaseDC(NULL, s); }
    layout();
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    x = right - W; y = bottom - H; if (x < wa.left) x = wa.left; if (y < wa.top) y = wa.top;
    if (x + W > wa.right) x = wa.right - W; if (y + H > wa.bottom) y = wa.bottom - H;
    hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"ChipScope", L"Chip's analyser", WS_POPUP, x, y, W, H, NULL, NULL, hi, NULL);
    if (!hwnd) { if (old) dpi_pm2(old); return 0; }
    SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE);
    sample_now(); render();
    ShowWindow(hwnd, SW_SHOWNOACTIVATE); SetForegroundWindow(hwnd);
    SetTimer(hwnd, 1, 33, NULL);
    mouseHook = SetWindowsHookExW(WH_MOUSE_LL, mouse_ll, hi, 0);
    if (old) dpi_pm2(old);
    return 1;
}
#else
int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, PWSTR cmd, int show) {
    WNDCLASSW wc = { 0 }; MSG msg; RECT wa; int argc, i; LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (i = 1; i < argc; i++) { if (!wcscmp(argv[i], L"--scale") && i + 1 < argc) userScale = (float)_wtof(argv[++i]);
        else if (!wcscmp(argv[i], L"--shot") && i + 1 < argc) wcsncpy(shotPath, argv[++i], MAX_PATH - 1);
        else if (!wcscmp(argv[i], L"--layout") && i + 1 < argc) wcsncpy(layoutPath, argv[++i], MAX_PATH - 1);
        else if (!wcscmp(argv[i], L"--page") && i + 1 < argc) page = _wtoi(argv[++i]) & 3;
        else if (!wcscmp(argv[i], L"--radius") && i + 1 < argc) radius = (float)_wtof(argv[++i]); }
    { HMODULE u = GetModuleHandleW(L"user32.dll"); typedef BOOL (WINAPI *F)(HANDLE); F f = (F)GetProcAddress(u, "SetProcessDpiAwarenessContext");
      if (f) f((HANDLE)-4); }   /* per-monitor v2: the capture and the window are in real pixels */
    for (i = 0; i < 256; i++) lin8[i] = s2l(i / 255.f);
    load_lut();
    { HDC s = GetDC(NULL); K = GetDeviceCaps(s, LOGPIXELSX) / 96.f * userScale; ReleaseDC(NULL, s); }
    if (layoutPath[0]) {   /* the housing is rendered at 4 px per unit; blender/render_housing.py reads this */
        FILE *f = _wfopen(layoutPath, L"wb"); K = 4; layout();
        if (f) { fprintf(f, "{\"px_per_unit\":4,\"W\":%d,\"H\":%d,\"cx\":%d,\"cy\":%d,\"rl\":%d,\"rc\":%d,\"corner\":%d,\"screen\":[%ld,%ld,%ld,%ld],\"keys\":[",
                         W, H, cx, cy, rl, rc, U(18), scr.left, scr.top, scr.right, scr.bottom);
                 for (i = 0; i < 5; i++) fprintf(f, "%s{\"label\":\"%s\",\"rect\":[%ld,%ld,%ld,%ld]}", i ? "," : "", i == 4 ? "\\u00d7" : BTN[i], btn[i].left, btn[i].top, btn[i].right, btn[i].bottom);
                 fprintf(f, "]}\n"); fclose(f); }
        return 0; }
    layout();
    wc.lpfnWndProc = wndproc; wc.hInstance = hi; wc.lpszClassName = L"ChipScope"; wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_CROSS);
    RegisterClassW(&wc);
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"ChipScope", L"Chip's analyser", WS_POPUP,
                           wa.right - W - 40, wa.bottom - H - 40, W, H, NULL, NULL, hi, NULL);
    SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE);   /* the lens sees what's behind it, never itself */
    sample_now(); render();
    if (shotPath[0]) {   /* for checking the look: the window hides from screen capture, so it saves its own frame */
        FILE *f = _wfopen(shotPath, L"wb"); BITMAPFILEHEADER fh = { 0 }; BITMAPINFOHEADER ih = { 0 };
        ih.biSize = sizeof ih; ih.biWidth = W; ih.biHeight = -H; ih.biPlanes = 1; ih.biBitCount = 32;
        fh.bfType = 0x4D42; fh.bfOffBits = sizeof fh + sizeof ih; fh.bfSize = fh.bfOffBits + W * H * 4;
        if (f) { fwrite(&fh, sizeof fh, 1, f); fwrite(&ih, sizeof ih, 1, f); fwrite(px, 4, (size_t)W * H, f); fclose(f); }
        return 0; }
    ShowWindow(hwnd, SW_SHOWNOACTIVATE); SetForegroundWindow(hwnd);
    SetTimer(hwnd, 1, 33, NULL);
    mouseHook = SetWindowsHookExW(WH_MOUSE_LL, mouse_ll, hi, 0);
    while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
#endif
