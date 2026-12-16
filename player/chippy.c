/* chippy.c - native Win32 Microsoft Agent character player (Chippy & friends).
 *
 * Plays the atlas + text manifest produced by acs2sheet.py in a borderless, topmost,
 * per-pixel-alpha layered window (UpdateLayeredWindow + premultiplied 32-bit DIB), with
 * Office-style balloons: speech, "What would you like to do?" search, and multiple choice.
 * Plain C, Win32 + GDI + winmm, no external libraries.
 *
 *   chippy.exe [--char path\to\name.txt] [--scale 1-4] [--mute] [--idle off|normal|lively]
 *              [--say "text"] [--ask] [--search-dir DIR] [--quit] [--new] [--log file] [Animation]
 *              [--choose "Question" "Option" ... [--input] [--no-cancel] [--timeout N]]
 *
 * Other programs drive it through a control pipe, \\.\pipe\chippy-<pid>: one JSON object per
 * line each way (README "Control pipe"). A second chippy.exe with
 * --say / --choose / ... is just a client of that pipe; --choose prints the pick and exits with
 * its index. chippyc.exe is the same program as a console app (waits, for cmd scripts).
 *
 * Mouse: drag to move, click = "What would you like to do?", right-click = menu.
 * Keys:  Space = random animation, 1-4 = size, M = mute, C = next character, Esc = hide & quit.
 *
 * Characters: right-click > Character switches at runtime between the manifests it knows (Clippit,
 * Chip, ...): <exe dir>\<sub>\*.txt, sibling projects' <exe dir>\..\..\<project>\out\*.txt,
 * any --char, and the ones remembered in chippy.ini. The pipe's "character" command does the same.
 */
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#define COBJMACROS
#include <windows.h>
#include <wincodec.h>
#include <shellapi.h>
#include <windowsx.h>
#include <commdlg.h>
#include <mmsystem.h>
#include <sddl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <time.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "windowscodecs.lib")

#define MAXNAME 64
#define MAXBR 8
#define MAIN_CLASS L"ChippyAgentPlayer"

typedef struct { int frame, weight; } Branch;
typedef struct {
    int dur;            /* 1/100 s */
    int x, y;           /* atlas cell origin, -1 = empty frame */
    int sound;          /* -1 = none */
    int exitf;          /* exit-branch frame, <0 = none */
    int nbr;
    Branch br[MAXBR];
} Frame;
typedef struct {
    char name[MAXNAME];
    int transition;     /* 0 = return anim, 1 = exit branches, 2 = none */
    char ret[MAXNAME];
    int nframes, hasExits;
    Frame *f;
} Anim;
typedef struct { char name[MAXNAME]; int n; char (*anims)[MAXNAME]; } State;

static int W, H, nAnims, nSounds, nStates;
static Anim *anims;
static State *states;
static BYTE **sounds;               /* whole RIFF files, for PlaySound(SND_MEMORY) */
static int AW, AH;
/* sprites come from <name>.pak (preferred) or <name>.bmp beside the manifest.
   .pak: "SPAK", u32 version (1), W, H, cols, n, u32 offsets[n + 1] (from the file start), then n PNGs (RGBA, straight
   alpha). Sprite (x, y) in the manifest is cell (y / H) * cols + x / W. Only the index stays in memory; draw_cell reads
   one PNG and WIC decodes it straight to premultiplied BGRA. The file is opened with full sharing, so a packer can
   replace it while it's loaded (we keep reading the old one until the next load). */
static HANDLE pakFile = INVALID_HANDLE_VALUE;
static DWORD *pakOff, pakBufLen;
static BYTE *pakBuf;
static IWICImagingFactory *wic;
/* the .bmp atlas, memory-mapped read-only: switching characters costs nothing up front, and the OS pages in
   only the cells actually shown (file-backed, so a 686 MB @2x sheet costs no private memory). draw_cell
   premultiplies the cell it shows into cellbuf. The .bmp is locked while loaded: repack after switching away. */
static HANDLE atlasFile = INVALID_HANDLE_VALUE, atlasMap;
static const BYTE *atlasBase;        /* the whole file */
static DWORD atlasOff;               /* pixel data offset */
static int atlasBottomUp;
static int nCells, cellCols, cellCur = -1;
static DWORD *cellbuf;               /* premultiplied BGRA, W x H, top-down */
static int density = 1;              /* the manifest's DENSITY: 2 = an @2x set (sprite pixels per screen pixel at scale 1) */
#define SW (W * scale / density)     /* the window, in screen pixels */
#define SH (H * scale / density)

/* balloon defaults = Clippit's own BALLOONINFO; overridden by the manifest's BALLOON line */
static struct {
    int lines, cpl, fh, fw;
    COLORREF fg, bg, border;
    char font[64];
} bal = {2, 28, -13, 400, RGB(0, 0, 0), RGB(255, 255, 225), RGB(0, 0, 0), "MS Sans Serif"};

static HWND hwnd;
static HDC memdc;
static HBITMAP dib;
static DWORD *dibBits;
static int scale = 1, muted = 0, g_dpi = 96;
static FILE *logfile;               /* --log file: one line per frame shown, for timing checks */
static WCHAR iniPath[MAX_PATH];
static char charName[64] = "clippit";
static char charDisplay[64] = "";       /* the manifest's NAME line ("Mr Variogram"); else charName, capitalised */
static char manifestPath[MAX_PATH];    /* the loaded character's manifest (full path) */
static char loadedPath[MAX_PATH];      /* the file actually loaded: manifestPath, or its @2x set */
static void variant_for(const char *full, int sc, char *out);
#define MAXCHARS 16
static struct { char name[64], path[MAX_PATH]; } chars[MAXCHARS];   /* characters we can switch to */
static int nChars;
static int hiddenNow = 0, hideAfter = 0;    /* "hide": Hide animation, then the window goes away */

/* playback state */
static int cur = -1, fi = 0, exiting = 0, pending = -1, quitAfter = 0, holding = 0;
static int framesShown = 0, curIsIdle = 0, shortIdle = 0;
static DWORD lastUser;              /* tick of the last user interaction (idle escalation) */
enum { IDLE_OFF, IDLE_NORMAL, IDLE_LIVELY };
static int idleMode = IDLE_NORMAL;
static const char *idleNames[] = {"off", "normal", "lively"};

#define T_FRAME 1
#define T_IDLE 2
#define T_HOLD 3
#define T_QUITGUARD 4
#define T_SAYWORD 5
#define T_SAYHIDE 6
#define T_FITFRAME 9                /* the live fit's frames (Mr Variogram drawn with Direct3D; see fit_start) */
static int fitLive;                 /* a fit is on screen: this window shows it instead of the sprites */
static int fit_msg(HWND h, UINT msg, WPARAM wp, LPARAM lp, LRESULT *res);
/* the live renderer (..\variogram\live\vglive.c, built with VG_EMBED) */
const char *vg_begin(HWND h, int argc, wchar_t **argv);
void vg_size(int *w, int *h);
const char *vg_frame(BYTE *buf, int cx, int cy, int *drawn);
int vg_hit(int x, int y);
int vg_hot(void);
void vg_down(HWND h, int x, int y);
void vg_move(int x, int y);
void vg_up(void);
int vg_menu(HWND h);
int vg_key(WPARAM wp);
void vg_end(void);
/* Mistereo's tool mode (../stereonet/live/snlive.c, linked in with SN_EMBED): the same shape of API */
const char *sn_begin(HWND h, int argc, wchar_t **argv);
/* Chip's analyser scope (../chip/analyser/scope.c, linked in with SCOPE_EMBED): its own floating window */
typedef void (*ScopeDone)(const char *json);
int scope_open(HINSTANCE hi, int right, int bottom, float scale, ScopeDone done);
int scope_active(void);
void sn_size(int *w, int *h);
const char *sn_frame(BYTE *buf, int cx, int cy, int *drawn);
int sn_hit(int x, int y);
int sn_hot(void);
void sn_down(HWND h, int x, int y);
void sn_move(int x, int y);
void sn_up(void);
int sn_menu(HWND h);
int sn_key(WPARAM wp);
void sn_end(void);
void sn_wheel(int delta, int shift);
int sn_poll(void);
/* a live mode takes over the window (Mr Variogram's fit, Mistereo's stereonet); both answer through the same path */
typedef struct {
    const char *(*begin)(HWND, int, wchar_t **); void (*size)(int *, int *); const char *(*frame)(BYTE *, int, int, int *);
    int (*hit)(int, int); int (*hot)(void); void (*down)(HWND, int, int); void (*move)(int, int); void (*up)(void);
    int (*menu)(HWND); int (*key)(WPARAM); void (*end)(void);
    const char *event, *result;   /* the event it raises, the reply's key for what was submitted */
    void (*wheel)(int, int);      /* the mouse wheel, or NULL */
    int (*poll)(void);            /* how it ended, once an animation it finished first is done (1 submitted, 2 closed), or NULL */
} LiveOps;
static const LiveOps LIVE_FIT = {vg_begin, vg_size, vg_frame, vg_hit, vg_hot, vg_down, vg_move, vg_up, vg_menu, vg_key, vg_end, "fit", "fit", NULL, NULL};
static const LiveOps LIVE_SN = {sn_begin, sn_size, sn_frame, sn_hit, sn_hot, sn_down, sn_move, sn_up, sn_menu, sn_key, sn_end, "stereonet", "plot", sn_wheel, sn_poll};
static const LiveOps *live = &LIVE_FIT;

static void die(const char *msg) { MessageBoxA(NULL, msg, "chippy", MB_ICONERROR); ExitProcess(1); }
static int px(int n) { return MulDiv(n, g_dpi, 96); }

/* ---------------------------------------------------------------- loading */
static BYTE *readfile(const char *path, DWORD *len) {
    FILE *f = fopen(path, "rb");
    long n; BYTE *b;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    b = (BYTE *)malloc(n ? n : 1);
    if (b && fread(b, 1, n, f) != (size_t)n) { free(b); b = NULL; }
    fclose(f);
    if (len) *len = (DWORD)n;
    return b;
}

static int load_pak(const char *path) {   /* 0 if there's no .pak */
    DWORD hdr[6], got, i;
    pakFile = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (pakFile == INVALID_HANDLE_VALUE) return 0;
    if (!ReadFile(pakFile, hdr, sizeof hdr, &got, NULL) || got != sizeof hdr || memcmp(hdr, "SPAK", 4) || hdr[1] != 1) die("not a sprite .pak (or a newer version)");
    if ((int)hdr[2] != W || (int)hdr[3] != H) die("the .pak's sprite size doesn't match its manifest");
    cellCols = hdr[4]; nCells = hdr[5];
    pakOff = (DWORD *)malloc((nCells + 1) * sizeof(DWORD));
    if (!ReadFile(pakFile, pakOff, (nCells + 1) * sizeof(DWORD), &got, NULL) || got != (nCells + 1) * sizeof(DWORD)) die("sprite .pak is truncated");
    for (pakBufLen = 0, i = 0; i < (DWORD)nCells; i++) if (pakOff[i + 1] - pakOff[i] > pakBufLen) pakBufLen = pakOff[i + 1] - pakOff[i];
    pakBuf = (BYTE *)malloc(pakBufLen ? pakBufLen : 1);
    if (!wic) {
        CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
        if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&wic))) die("Windows Imaging Component unavailable");
    }
    cellbuf = (DWORD *)malloc((size_t)W * H * 4); cellCur = -1;
    return 1;
}

static int pak_cell(int idx) {   /* decode cell idx into cellbuf (premultiplied BGRA) */
    DWORD len = pakOff[idx + 1] - pakOff[idx], got = 0;
    OVERLAPPED ov = {0};
    IWICStream *st = NULL; IWICBitmapDecoder *dec = NULL; IWICBitmapFrameDecode *fr = NULL; IWICFormatConverter *cv = NULL;
    UINT w = 0, h = 0;
    int ok = 0;
    ov.Offset = pakOff[idx];
    if (!len || !ReadFile(pakFile, pakBuf, len, &got, &ov) || got != len) return 0;
    if (SUCCEEDED(IWICImagingFactory_CreateStream(wic, &st)) && SUCCEEDED(IWICStream_InitializeFromMemory(st, pakBuf, len))
        && SUCCEEDED(IWICImagingFactory_CreateDecoderFromStream(wic, (IStream *)st, NULL, WICDecodeMetadataCacheOnDemand, &dec))
        && SUCCEEDED(IWICBitmapDecoder_GetFrame(dec, 0, &fr)) && SUCCEEDED(IWICBitmapFrameDecode_GetSize(fr, &w, &h)) && (int)w == W && (int)h == H
        && SUCCEEDED(IWICImagingFactory_CreateFormatConverter(wic, &cv))
        && SUCCEEDED(IWICFormatConverter_Initialize(cv, (IWICBitmapSource *)fr, &GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom))
        && SUCCEEDED(IWICFormatConverter_CopyPixels(cv, NULL, W * 4, (UINT)W * H * 4, (BYTE *)cellbuf)))
        ok = 1;
    if (cv) IWICFormatConverter_Release(cv);
    if (fr) IWICBitmapFrameDecode_Release(fr);
    if (dec) IWICBitmapDecoder_Release(dec);
    if (st) IWICStream_Release(st);
    return ok;
}

static void load_bmp(const char *path) {
    /* map the atlas; nothing is read until a cell is drawn */
    LARGE_INTEGER sz;
    LONG h;
    atlasFile = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (atlasFile == INVALID_HANDLE_VALUE || !GetFileSizeEx(atlasFile, &sz) || sz.QuadPart < 54) die("cannot read the sprites (.pak or .bmp beside the manifest)");
    atlasMap = CreateFileMappingA(atlasFile, NULL, PAGE_READONLY, 0, 0, NULL);
    atlasBase = atlasMap ? (const BYTE *)MapViewOfFile(atlasMap, FILE_MAP_READ, 0, 0, 0) : NULL;
    if (!atlasBase || atlasBase[0] != 'B' || atlasBase[1] != 'M') die("cannot map atlas .bmp");
    atlasOff = *(const DWORD *)(atlasBase + 10);
    AW = *(const LONG *)(atlasBase + 18); h = *(const LONG *)(atlasBase + 22);
    AH = h < 0 ? -h : h; atlasBottomUp = h > 0;
    if (*(const WORD *)(atlasBase + 28) != 32) die("atlas must be a 32-bit BMP");
    if ((long long)atlasOff + (long long)AW * AH * 4 > sz.QuadPart) die("atlas .bmp is truncated");
    cellCols = AW / W; nCells = cellCols * (AH / H);
    cellbuf = (DWORD *)malloc((size_t)W * H * 4); cellCur = -1;
}

static int tokint(void) { char *t = strtok(NULL, " \r\n"); return t ? atoi(t) : 0; }

static void load_manifest(const char *path) {
    FILE *f = fopen(path, "r");
    static char line[8192];
    char dir[MAX_PATH], tmp[MAX_PATH], *p;
    int ai = -1, fr = 0, si = 0, i;
    if (!f) die("cannot open manifest (.txt). Run acs2sheet.py, or pass --char path\\to\\name.txt");
    while (fgets(line, sizeof line, f)) {
        char *tok = strtok(line, " \r\n");
        if (!tok) continue;
        if (!strcmp(tok, "CHAR")) {
            W = tokint(); H = tokint(); nSounds = tokint(); nAnims = tokint();
            anims = (Anim *)calloc(nAnims, sizeof(Anim));
            states = (State *)calloc(64, sizeof(State));
        } else if (!strcmp(tok, "NAME")) {
            p = strtok(NULL, "\r\n");
            if (p) { strncpy(charDisplay, p, sizeof charDisplay - 1); charDisplay[sizeof charDisplay - 1] = 0; }
        } else if (!strcmp(tok, "DENSITY")) {
            density = tokint(); if (density < 1) density = 1;
        } else if (!strcmp(tok, "BALLOON")) {
            int r, g, b;
            bal.lines = tokint(); bal.cpl = tokint();
            r = tokint(); g = tokint(); b = tokint(); bal.fg = RGB(r, g, b);
            r = tokint(); g = tokint(); b = tokint(); bal.bg = RGB(r, g, b);
            r = tokint(); g = tokint(); b = tokint(); bal.border = RGB(r, g, b);
            bal.fh = tokint(); bal.fw = tokint();
            p = strtok(NULL, "\r\n");
            if (p) strncpy(bal.font, p, sizeof bal.font - 1);
        } else if (!strcmp(tok, "STATE") && states && nStates < 64) {
            State *s = &states[nStates++];
            strncpy(s->name, strtok(NULL, " "), MAXNAME - 1);
            s->n = tokint();
            s->anims = calloc(s->n ? s->n : 1, MAXNAME);
            for (i = 0; i < s->n; i++) { char *t = strtok(NULL, " \r\n"); if (t) strncpy(s->anims[i], t, MAXNAME - 1); }
        } else if (!strcmp(tok, "ANIM") && ai + 1 < nAnims) {
            Anim *a = &anims[++ai];
            strncpy(a->name, strtok(NULL, " "), MAXNAME - 1);
            a->transition = tokint();
            strncpy(a->ret, strtok(NULL, " "), MAXNAME - 1);
            if (!strcmp(a->ret, "-")) a->ret[0] = 0;
            a->nframes = tokint();
            a->f = (Frame *)calloc(a->nframes ? a->nframes : 1, sizeof(Frame));
            fr = 0;
        } else if (!strcmp(tok, "F") && ai >= 0 && fr < anims[ai].nframes) {
            Frame *q = &anims[ai].f[fr++];
            int n;
            q->dur = tokint(); q->x = tokint(); q->y = tokint();
            q->sound = tokint(); q->exitf = tokint();
            n = tokint();
            for (i = 0; i < n; i++) {
                char *a = strtok(NULL, " \r\n"), *b = strtok(NULL, " \r\n");
                if (!a || !b) break;
                if (q->nbr < MAXBR) { q->br[q->nbr].frame = atoi(a); q->br[q->nbr].weight = atoi(b); q->nbr++; }
            }
            if (q->exitf >= 0) anims[ai].hasExits = 1;
        }
    }
    fclose(f);
    nAnims = ai + 1;
    if (!nAnims || !W || !H) die("manifest has no animations");

    /* atlas = same base name .bmp, sounds = <dir>\sounds\N.wav */
    strncpy(tmp, path, MAX_PATH - 1); tmp[MAX_PATH - 1] = 0;
    p = strrchr(tmp, '.'); if (p) strcpy(p, ".pak");
    if (!load_pak(tmp)) { p = strrchr(tmp, '.'); strcpy(p, ".bmp"); load_bmp(tmp); }
    strncpy(dir, path, MAX_PATH - 1); dir[MAX_PATH - 1] = 0;
    p = strrchr(dir, '\\'); if (!p) p = strrchr(dir, '/');
    if (p) p[1] = 0; else dir[0] = 0;
    sounds = (BYTE **)calloc(nSounds ? nSounds : 1, sizeof(BYTE *));
    for (si = 0; si < nSounds; si++) {
        _snprintf(tmp, MAX_PATH, "%ssounds\\%d.wav", dir, si);
        sounds[si] = readfile(tmp, NULL);   /* missing sounds are fine */
    }
}

static int find_anim(const char *name) {
    int i;
    for (i = 0; i < nAnims; i++) if (!_stricmp(anims[i].name, name)) return i;
    return -1;
}

/* ---------------------------------------------------------------- settings (.ini) */
static void settings_load(void) {
    WCHAR buf[32];
    GetPrivateProfileStringW(L"chippy", L"idle", L"normal", buf, 32, iniPath);
    idleMode = !_wcsicmp(buf, L"off") ? IDLE_OFF : !_wcsicmp(buf, L"lively") ? IDLE_LIVELY : IDLE_NORMAL;
    muted = GetPrivateProfileIntW(L"chippy", L"mute", 0, iniPath) != 0;
    scale = GetPrivateProfileIntW(L"chippy", L"scale", 0, iniPath);   /* 0 = follow DPI */
}

static void char_add(const char *path);
static void settings_load_chars(char *last, int cap) {   /* [chippy] char = last used; [characters] c0.. = known */
    WCHAR w[MAX_PATH], key[8];
    char a[MAX_PATH];
    int i;
    GetPrivateProfileStringW(L"chippy", L"char", L"", w, MAX_PATH, iniPath);
    WideCharToMultiByte(CP_ACP, 0, w, -1, last, cap, NULL, NULL);
    for (i = 0; i < MAXCHARS; i++) {
        _snwprintf(key, 8, L"c%d", i);
        GetPrivateProfileStringW(L"characters", key, L"", w, MAX_PATH, iniPath);
        if (!w[0]) continue;
        WideCharToMultiByte(CP_ACP, 0, w, -1, a, MAX_PATH, NULL, NULL);
        char_add(a);
    }
}

static void settings_save_char(void);
/* save only what the person just changed: a run's --mute / --idle / --scale overrides must never be persisted
   by changing some other setting */
enum { SAVE_IDLE = 1, SAVE_MUTE = 2, SAVE_SCALE = 4 };
static void settings_save(int what) {
    WCHAR buf[16];
    WCHAR dir[MAX_PATH], *p;
    wcscpy(dir, iniPath); p = wcsrchr(dir, L'\\'); if (p) *p = 0;
    CreateDirectoryW(dir, NULL);
    if (what & SAVE_IDLE) WritePrivateProfileStringW(L"chippy", L"idle", idleMode == IDLE_OFF ? L"off" : idleMode == IDLE_LIVELY ? L"lively" : L"normal", iniPath);
    if (what & SAVE_MUTE) WritePrivateProfileStringW(L"chippy", L"mute", muted ? L"1" : L"0", iniPath);
    if (what & SAVE_SCALE) { _snwprintf(buf, 16, L"%d", scale); WritePrivateProfileStringW(L"chippy", L"scale", buf, iniPath); }
}

/* only the character keys: a switch must not persist this run's --mute / --idle / --scale overrides */
static void settings_save_char(void) {
    WCHAR dir[MAX_PATH], *p;
    wcscpy(dir, iniPath); p = wcsrchr(dir, L'\\'); if (p) *p = 0;
    CreateDirectoryW(dir, NULL);
    if (manifestPath[0]) {
        WCHAR w[MAX_PATH], key[8];
        int i;
        MultiByteToWideChar(CP_ACP, 0, manifestPath, -1, w, MAX_PATH);
        WritePrivateProfileStringW(L"chippy", L"char", w, iniPath);
        WritePrivateProfileStringW(L"characters", NULL, NULL, iniPath);   /* rewrite the list */
        for (i = 0; i < nChars; i++) {
            _snwprintf(key, 8, L"c%d", i);
            MultiByteToWideChar(CP_ACP, 0, chars[i].path, -1, w, MAX_PATH);
            WritePrivateProfileStringW(L"characters", key, w, iniPath);
        }
    }
}

/* ---------------------------------------------------------------- JSON (just enough) */
typedef struct { char *s; int n, cap; } Buf;

static void b_put(Buf *b, const char *s, int n) {
    if (n < 0) n = (int)strlen(s);
    if (b->n + n + 1 > b->cap) {
        int cap = b->cap ? b->cap : 256;
        while (cap < b->n + n + 1) cap *= 2;
        b->s = (char *)realloc(b->s, cap);
        b->cap = cap;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}
static void b_puts(Buf *b, const char *s) { b_put(b, s, -1); }
static void b_printf(Buf *b, const char *fmt, ...) {
    char tmp[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(tmp, sizeof tmp - 1, fmt, ap);
    tmp[sizeof tmp - 1] = 0;
    va_end(ap);
    b_puts(b, tmp);
}
static void b_jstr8(Buf *b, const char *s) {        /* UTF-8 in, JSON string out */
    char esc[8];
    b_put(b, "\"", 1);
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"') b_put(b, "\\\"", 2);
        else if (c == '\\') b_put(b, "\\\\", 2);
        else if (c == '\n') b_put(b, "\\n", 2);
        else if (c == '\r') b_put(b, "\\r", 2);
        else if (c == '\t') b_put(b, "\\t", 2);
        else if (c < 0x20) { _snprintf(esc, sizeof esc, "\\u%04x", c); b_put(b, esc, 6); }
        else b_put(b, (const char *)&c, 1);
    }
    b_put(b, "\"", 1);
}
static void b_jstrw(Buf *b, const WCHAR *w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char *u = (char *)malloc(n > 0 ? n : 1);
    if (n <= 0) u[0] = 0; else WideCharToMultiByte(CP_UTF8, 0, w, -1, u, n, NULL, NULL);
    b_jstr8(b, u);
    free(u);
}

enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ };
typedef struct JV {
    int t, n;
    double num;
    char *str;                /* UTF-8 (J_STR) */
    struct JV *items;         /* J_ARR / J_OBJ values */
    char **keys;              /* J_OBJ */
    const char *raw0, *raw1;  /* the value's source text (to echo an id back verbatim) */
} JV;

static const char *jp_ws(const char *p) { while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++; return p; }

static void utf8_put(Buf *b, unsigned cp) {
    char o[4]; int n;
    if (cp < 0x80) { o[0] = (char)cp; n = 1; }
    else if (cp < 0x800) { o[0] = (char)(0xC0 | cp >> 6); o[1] = (char)(0x80 | (cp & 63)); n = 2; }
    else if (cp < 0x10000) { o[0] = (char)(0xE0 | cp >> 12); o[1] = (char)(0x80 | ((cp >> 6) & 63)); o[2] = (char)(0x80 | (cp & 63)); n = 3; }
    else { o[0] = (char)(0xF0 | cp >> 18); o[1] = (char)(0x80 | ((cp >> 12) & 63)); o[2] = (char)(0x80 | ((cp >> 6) & 63)); o[3] = (char)(0x80 | (cp & 63)); n = 4; }
    b_put(b, o, n);
}

static const char *jp_str(const char *p, char **out) {   /* p at the opening quote */
    Buf b = {0};
    b_put(&b, "", 0);
    for (p++; *p && *p != '"'; p++) {
        if (*p != '\\') { b_put(&b, p, 1); continue; }
        p++;
        switch (*p) {
        case 'n': b_put(&b, "\n", 1); break;
        case 't': b_put(&b, "\t", 1); break;
        case 'r': b_put(&b, "\r", 1); break;
        case 'b': b_put(&b, "\b", 1); break;
        case 'f': b_put(&b, "\f", 1); break;
        case 'u': {
            unsigned cp = 0; int i;
            for (i = 1; i <= 4; i++) { char c = p[i]; cp = cp * 16 + (c >= 'a' ? c - 'a' + 10 : c >= 'A' ? c - 'A' + 10 : c - '0'); }
            p += 4;
            if (cp >= 0xD800 && cp < 0xDC00 && p[1] == '\\' && p[2] == 'u') {
                unsigned lo = 0;
                for (i = 3; i <= 6; i++) { char c = p[i]; lo = lo * 16 + (c >= 'a' ? c - 'a' + 10 : c >= 'A' ? c - 'A' + 10 : c - '0'); }
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                p += 6;
            }
            utf8_put(&b, cp);
            break;
        }
        case 0: free(b.s); return NULL;
        default: b_put(&b, p, 1);
        }
    }
    if (*p != '"') { free(b.s); return NULL; }
    *out = b.s;
    return p + 1;
}

static const char *jp_val(const char *p, JV *v, int depth) {
    memset(v, 0, sizeof *v);
    p = jp_ws(p);
    v->raw0 = p;
    if (depth > 16) return NULL;
    if (*p == '"') { v->t = J_STR; p = jp_str(p, &v->str); }
    else if (*p == '{' || *p == '[') {
        int obj = *p == '{', cap = 0;
        v->t = obj ? J_OBJ : J_ARR;
        p = jp_ws(p + 1);
        if (*p == (obj ? '}' : ']')) p++;
        else for (;;) {
            if (v->n == cap) {
                cap = cap ? cap * 2 : 8;
                v->items = (JV *)realloc(v->items, cap * sizeof(JV));
                if (obj) v->keys = (char **)realloc(v->keys, cap * sizeof(char *));
            }
            if (obj) {
                p = jp_ws(p);
                if (*p != '"' || !(p = jp_str(p, &v->keys[v->n]))) return NULL;
                p = jp_ws(p);
                if (*p++ != ':') { free(v->keys[v->n]); return NULL; }
            }
            if (!(p = jp_val(p, &v->items[v->n], depth + 1))) { if (obj) free(v->keys[v->n]); return NULL; }
            v->n++;
            p = jp_ws(p);
            if (*p == ',') { p++; continue; }
            if (*p == (obj ? '}' : ']')) { p++; break; }
            return NULL;
        }
    }
    else if (!strncmp(p, "true", 4)) { v->t = J_BOOL; v->num = 1; p += 4; }
    else if (!strncmp(p, "false", 5)) { v->t = J_BOOL; p += 5; }
    else if (!strncmp(p, "null", 4)) { v->t = J_NULL; p += 4; }
    else if (*p == '-' || (*p >= '0' && *p <= '9')) { char *e; v->t = J_NUM; v->num = strtod(p, &e); p = e; }
    else return NULL;
    if (p) v->raw1 = p;
    return p;
}

static void jv_free(JV *v) {
    int i;
    free(v->str);
    for (i = 0; i < v->n; i++) { jv_free(&v->items[i]); if (v->keys) free(v->keys[i]); }
    free(v->items); free(v->keys);
}

static JV *jget(JV *o, const char *key) {
    int i;
    if (!o || o->t != J_OBJ) return NULL;
    for (i = 0; i < o->n; i++) if (!strcmp(o->keys[i], key)) return &o->items[i];
    return NULL;
}
static int jstrw(JV *v, WCHAR *out, int cap) {        /* a J_STR as UTF-16; 0 if absent */
    if (!v || v->t != J_STR) { out[0] = 0; return 0; }
    if (!MultiByteToWideChar(CP_UTF8, 0, v->str, -1, out, cap)) out[cap - 1] = 0;
    return 1;
}
static double jnum(JV *v, double dflt) { return v && (v->t == J_NUM || v->t == J_BOOL) ? v->num : dflt; }

/* ---------------------------------------------------------------- the control pipe (server side) */
/* \\.\pipe\chippy-<pid>: overlapped, serviced on the UI thread between
 * messages; local clients only; owner + SYSTEM only; one JSON object per line each way. */
#define MAXSLOTS 8
enum { S_FREE, S_LISTEN, S_CONN };
enum { EV_ALL = 127 };
static const char *evNames[] = {"clicked", "search", "choice", "dismissed", "animation_done", "said", "tip", "fit", NULL};
typedef struct {
    HANDLE h, ev;
    OVERLAPPED ov;
    int state;
    unsigned subs;            /* subscribed events */
    char rbuf[4096];
    Buf line;
} Slot;
static Slot slots[MAXSLOTS];
static WCHAR pipeName[64], instFile[MAX_PATH];
static SECURITY_ATTRIBUTES pipeSA;
static int pipeCreated;

typedef struct { int slot; char id[64]; } Pending;   /* a deferred reply: slot -1 = nobody waiting */

static void pipe_command(int slot, const char *line);

static void slot_send(int i, const char *data, int n) {
    OVERLAPPED wo;
    DWORD done;
    if (slots[i].state != S_CONN) return;
    ZeroMemory(&wo, sizeof wo);
    wo.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!WriteFile(slots[i].h, data, n, NULL, &wo) && GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(wo.hEvent, 2000) != WAIT_OBJECT_0) CancelIoEx(slots[i].h, &wo);  /* client not reading */
    }
    GetOverlappedResult(slots[i].h, &wo, &done, TRUE);
    CloseHandle(wo.hEvent);
}

static void reply_line(int slot, const char *id, int ok, const char *payload) {
    Buf b = {0};
    b_printf(&b, "{\"id\":%s,\"ok\":%s,", id && *id ? id : "null", ok ? "true" : "false");
    if (ok) { b_puts(&b, "\"result\":"); b_puts(&b, payload && *payload ? payload : "{}"); }
    else { b_puts(&b, "\"error\":"); b_jstr8(&b, payload); }
    b_puts(&b, "}\n");
    slot_send(slot, b.s, b.n);
    free(b.s);
}

static void pending_ok(Pending *p, const char *result) {
    if (p->slot >= 0 && p->slot < MAXSLOTS && slots[p->slot].state == S_CONN) reply_line(p->slot, p->id, 1, result);
    p->slot = -1;
}

/* fields: a JSON fragment like "\"index\":1" (no braces), or "" */
static void emit_event(const char *name, const char *fields) {
    int i, bit = 0;
    Buf b = {0};
    for (i = 0; evNames[i]; i++) if (!strcmp(evNames[i], name)) bit = 1 << i;
    b_puts(&b, "{\"event\":"); b_jstr8(&b, name);
    if (fields && *fields) { b_puts(&b, ","); b_puts(&b, fields); }
    b_puts(&b, "}\n");
    for (i = 0; i < MAXSLOTS; i++) if (slots[i].state == S_CONN && (slots[i].subs & bit)) slot_send(i, b.s, b.n);
    free(b.s);
}

static void pipe_listen(void);
static void slot_dropped(int i);

static void slot_close(int i) {
    Slot *s = &slots[i];
    if (s->state == S_FREE) return;
    if (s->state == S_CONN) slot_dropped(i);
    CancelIoEx(s->h, NULL);
    DisconnectNamedPipe(s->h);
    CloseHandle(s->h);
    s->h = NULL;
    s->state = S_FREE;
    s->subs = 0;
    free(s->line.s); s->line.s = NULL; s->line.n = s->line.cap = 0;
    ResetEvent(s->ev);
}

static void slot_read(int i) {
    Slot *s = &slots[i];
    ResetEvent(s->ev);
    ZeroMemory(&s->ov, sizeof s->ov);
    s->ov.hEvent = s->ev;
    if (!ReadFile(s->h, s->rbuf, sizeof s->rbuf, NULL, &s->ov) && GetLastError() != ERROR_IO_PENDING)
        slot_close(i);
    /* completed at once: the event is set and the next wait services it */
}

static void pipe_listen(void) {
    int i;
    for (i = 0; i < MAXSLOTS; i++) if (slots[i].state == S_LISTEN) return;   /* one listener at a time */
    for (i = 0; i < MAXSLOTS && slots[i].state != S_FREE; i++) ;
    if (i == MAXSLOTS) return;                                               /* full: next after a close */
    {
        Slot *s = &slots[i];
        DWORD open = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (pipeCreated ? 0 : FILE_FLAG_FIRST_PIPE_INSTANCE);
        s->h = CreateNamedPipeW(pipeName, open, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                PIPE_UNLIMITED_INSTANCES, 65536, 65536, 0, &pipeSA);
        if (s->h == INVALID_HANDLE_VALUE) { s->h = NULL; return; }
        pipeCreated = 1;
        if (!s->ev) s->ev = CreateEventW(NULL, TRUE, FALSE, NULL);
        ResetEvent(s->ev);
        ZeroMemory(&s->ov, sizeof s->ov);
        s->ov.hEvent = s->ev;
        s->state = S_LISTEN;
        if (!ConnectNamedPipe(s->h, &s->ov)) {
            DWORD e = GetLastError();
            if (e == ERROR_PIPE_CONNECTED) SetEvent(s->ev);   /* connected before we asked: service it */
            else if (e != ERROR_IO_PENDING) { CloseHandle(s->h); s->h = NULL; s->state = S_FREE; }
        }
    }
}

static void pipe_service(int i) {
    Slot *s = &slots[i];
    DWORD n = 0;
    if (s->state == S_LISTEN) {
        DWORD dummy;
        if (!GetOverlappedResult(s->h, &s->ov, &dummy, FALSE) && GetLastError() != ERROR_PIPE_CONNECTED) {
            CloseHandle(s->h); s->h = NULL; s->state = S_FREE; ResetEvent(s->ev);
        } else {
            s->state = S_CONN;
            slot_read(i);
        }
        pipe_listen();
        return;
    }
    if (s->state != S_CONN) { ResetEvent(s->ev); return; }
    if (!GetOverlappedResult(s->h, &s->ov, &n, FALSE)) { slot_close(i); pipe_listen(); return; }
    {
        char *p, *nl;
        b_put(&s->line, s->rbuf, (int)n);
        if (s->line.n > (1 << 20)) { slot_close(i); pipe_listen(); return; }   /* no newline in 1 MB: not a client */
        p = s->line.s;
        while ((nl = memchr(p, '\n', s->line.n - (p - s->line.s))) != NULL) {
            *nl = 0;
            if (nl > p && nl[-1] == '\r') nl[-1] = 0;
            if (*p) pipe_command(i, p);
            if (s->state != S_CONN) return;          /* quit / closed meanwhile */
            p = nl + 1;
        }
        memmove(s->line.s, p, s->line.n - (p - s->line.s));
        s->line.n -= (int)(p - s->line.s);
        s->line.s[s->line.n] = 0;
    }
    slot_read(i);
}

static int pipe_events(HANDLE *evs, int *map) {
    int i, n = 0;
    for (i = 0; i < MAXSLOTS; i++) if (slots[i].state != S_FREE) { evs[n] = slots[i].ev; map[n++] = i; }
    return n;
}

static void pipe_init(void) {
    WCHAR dir[MAX_PATH], la[MAX_PATH];
    PSECURITY_DESCRIPTOR sd = NULL;
    FILE *f;
    _snwprintf(pipeName, 64, L"\\\\.\\pipe\\chippy-%lu", GetCurrentProcessId());
    ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;GA;;;OW)(A;;GA;;;SY)", SDDL_REVISION_1, &sd, NULL);
    pipeSA.nLength = sizeof pipeSA;
    pipeSA.lpSecurityDescriptor = sd;
    pipeSA.bInheritHandle = FALSE;
    pipe_listen();
    /* discovery file: %LOCALAPPDATA%\chippy\instances\<pid>.json (pipes can also be enumerated) */
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH)) {
        _snwprintf(dir, MAX_PATH, L"%s\\chippy", la); CreateDirectoryW(dir, NULL);
        _snwprintf(dir, MAX_PATH, L"%s\\chippy\\instances", la); CreateDirectoryW(dir, NULL);
        _snwprintf(instFile, MAX_PATH, L"%s\\%lu.json", dir, GetCurrentProcessId());
        f = _wfopen(instFile, L"w");
        if (f) {
            Buf b = {0};
            b_printf(&b, "{\"pid\":%lu,\"pipe\":", GetCurrentProcessId()); b_jstrw(&b, pipeName); b_puts(&b, "}\n");
            fputs(b.s, f); fclose(f); free(b.s);
        }
    }
}

static void pipe_shutdown(void) {
    int i;
    for (i = 0; i < MAXSLOTS; i++) slot_close(i);
    if (instFile[0]) DeleteFileW(instFile);
}

/* ---------------------------------------------------------------- the control pipe (client side) */
/* used by "chippy.exe --say ..." etc. to drive the running Chippy */
static HANDLE pipe_connect_any(void) {
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW(L"\\\\.\\pipe\\*", &fd), h = INVALID_HANDLE_VALUE;
    WCHAR full[MAX_PATH];
    if (f == INVALID_HANDLE_VALUE) return NULL;
    do {
        if (wcsncmp(fd.cFileName, L"chippy-", 7)) continue;
        if (_wtoi(fd.cFileName + 7) == (int)GetCurrentProcessId()) continue;
        _snwprintf(full, MAX_PATH, L"\\\\.\\pipe\\%s", fd.cFileName);
        if (!WaitNamedPipeW(full, 2000)) continue;
        h = CreateFileW(full, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    } while (h == INVALID_HANDLE_VALUE && FindNextFileW(f, &fd));
    FindClose(f);
    return h == INVALID_HANDLE_VALUE ? NULL : h;
}

/* sends one request line, returns the reply line (malloc'd) with the matching id, or NULL */
static char *pipe_call(HANDLE h, const char *req, int id) {
    DWORD n;
    Buf in = {0};
    char want[32], buf[4096];
    if (!WriteFile(h, req, (DWORD)strlen(req), &n, NULL)) return NULL;
    _snprintf(want, sizeof want, "\"id\":%d,", id);
    for (;;) {
        char *nl;
        while (in.s && (nl = strchr(in.s, '\n')) != NULL) {
            *nl = 0;
            if (strstr(in.s, want)) { char *r = _strdup(in.s); free(in.s); return r; }
            memmove(in.s, nl + 1, strlen(nl + 1) + 1);
            in.n = (int)strlen(in.s);
        }
        if (!ReadFile(h, buf, sizeof buf, &n, NULL) || !n) { free(in.s); return NULL; }
        b_put(&in, buf, (int)n);
    }
}

/* ---------------------------------------------------------------- sprite drawing */
static void make_dib(void) {
    BITMAPINFO bi;
    HDC screen = GetDC(NULL);
    if (dib) DeleteObject(dib);
    if (!memdc) memdc = CreateCompatibleDC(screen);
    ZeroMemory(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = SW;
    bi.bmiHeader.biHeight = -SH;   /* top-down */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, (void **)&dibBits, NULL, 0);
    SelectObject(memdc, dib);
    ReleaseDC(NULL, screen);
}

static void draw_cell(int cx, int cy) {
    if (fitLive) return;   /* the window shows the fit; the sprites wait */
    int w = SW, h = SH, k = scale / density, x, y, idx = cx < 0 ? -1 : (cy / H) * cellCols + cx / W;
    POINT src = {0, 0};
    SIZE sz;
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    if (k < 1) k = 1;
    if (idx >= nCells) idx = -1;
    if (idx >= 0 && idx != cellCur) {
        if (pakFile != INVALID_HANDLE_VALUE) { if (!pak_cell(idx)) idx = -1; }
        else {
            int cx0 = (idx % cellCols) * W, cy0 = (idx / cellCols) * H;
            for (y = 0; y < H; y++) {   /* bottom-up BMP: atlas row ay lives at file row AH-1-ay */
                int ay = cy0 + y, fy = atlasBottomUp ? AH - 1 - ay : ay;
                const BYTE *s = atlasBase + atlasOff + ((size_t)fy * AW + cx0) * 4;
                DWORD *d = cellbuf + (size_t)y * W;
                for (x = 0; x < W; x++, s += 4) {
                    DWORD a = s[3];
                    d[x] = (a << 24) | ((s[2] * a / 255) << 16) | ((s[1] * a / 255) << 8) | (s[0] * a / 255);
                }
            }
        }
        cellCur = idx;
    }
    for (y = 0; y < h; y++) {
        DWORD *d = dibBits + (size_t)y * w;
        if (idx < 0) { memset(d, 0, (size_t)w * 4); continue; }
        {
            const DWORD *s = cellbuf + (size_t)(y / k) * W;
            for (x = 0; x < w; x++) d[x] = s[x / k];
        }
    }
    sz.cx = w; sz.cy = h;
    UpdateLayeredWindow(hwnd, NULL, NULL, &sz, memdc, &src, 0, &bf, ULW_ALPHA);
}

/* ---------------------------------------------------------------- playback */
static void show_frame(void);
static void anim_done(void);
static void schedule_idle(void);
static void say_hide(void);
static void ask_hide(void);
static void choose_dismiss(void);
static void huge_suspend(void);
static void huge_resume(void);
static void tip_close(int how);

static void play(int a) {
    KillTimer(hwnd, T_IDLE);
    KillTimer(hwnd, T_HOLD);
    holding = 0;
    if (a < 0) return;
    cur = a; fi = 0; exiting = 0; framesShown = 0;
    show_frame();
}

/* request an animation (user/speech/IPC): interrupt the current one via its exit branches */
static void request(int a) {
    if (a < 0) return;
    lastUser = GetTickCount();
    curIsIdle = 0;
    if (cur < 0) { play(a); return; }
    pending = a;
    exiting = 1;
    if (holding) { holding = 0; KillTimer(hwnd, T_HOLD); }
    if (!anims[cur].hasExits) { KillTimer(hwnd, T_FRAME); anim_done(); }
}

static void show_frame(void) {
    Frame *q = &anims[cur].f[fi];
    int ms = q->dur * 10;
    framesShown++;
    if (logfile) { fprintf(logfile, "%lu %s %d %d\n", (unsigned long)timeGetTime(), anims[cur].name, fi, ms); fflush(logfile); }
    draw_cell(q->x, q->y);
    if (q->sound >= 0 && q->sound < nSounds && sounds[q->sound] && !muted)
        PlaySoundA((LPCSTR)sounds[q->sound], NULL, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    SetTimer(hwnd, T_FRAME, ms > 0 ? ms : 1, NULL);
}

static int next_frame(void) {
    Frame *q = &anims[cur].f[fi];
    int i, r, acc = 0;
    if (exiting) return q->exitf >= 0 ? q->exitf : fi + 1;
    if (q->nbr) {
        r = rand() % 100;
        for (i = 0; i < q->nbr; i++) { acc += q->br[i].weight; if (r < acc) return q->br[i].frame; }
    }
    return fi + 1;
}

static void step(void) {
    int n;
    KillTimer(hwnd, T_FRAME);
    if (cur < 0) return;
    n = next_frame();
    if (n >= anims[cur].nframes || n < 0) {
        /* transition type 1: hold the last frame until interrupted (or 5 s), then exit */
        if (anims[cur].transition == 1 && !exiting) {
            holding = 1;
            SetTimer(hwnd, T_HOLD, pending >= 0 ? 1 : 5000, NULL);
            return;
        }
        anim_done();
        return;
    }
    fi = n;
    show_frame();
}

static void schedule_idle(void) {
    int ms;
    KillTimer(hwnd, T_IDLE);
    if (idleMode == IDLE_OFF || hiddenNow) return;
    if (shortIdle) ms = 1000 + rand() % 2000;          /* last idle branched straight to its end: retry soon */
    else if (idleMode == IDLE_LIVELY) ms = 5000 + rand() % 5000;
    else ms = 10000 + rand() % 20000;
    shortIdle = 0;
    SetTimer(hwnd, T_IDLE, ms, NULL);
}

static void anim_done(void) {
    Anim *a = &anims[cur];
    int rest = find_anim("RestPose");
    if (quitAfter && !_stricmp(a->name, "Hide")) { PostQuitMessage(0); return; }
    if (_stricmp(a->name, "RestPose")) {
        Buf e = {0};
        b_puts(&e, "\"name\":"); b_jstr8(&e, a->name);
        emit_event("animation_done", e.s);
        free(e.s);
    }
    if (hideAfter && !_stricmp(a->name, "Hide")) {
        hideAfter = 0; hiddenNow = 1; pending = -1; cur = -1;
        say_hide(); ask_hide(); choose_dismiss();
        ShowWindow(hwnd, SW_HIDE);
        return;
    }
    /* Agent idles often branch (e.g. 85 %) straight to their last frame, so most rolls show nothing */
    if (curIsIdle && framesShown < 4) shortIdle = 1;
    curIsIdle = 0;
    if (pending >= 0) { int p = pending; pending = -1; play(p); return; }
    if (a->transition == 0 && a->ret[0] && find_anim(a->ret) >= 0 && find_anim(a->ret) != cur) {
        play(find_anim(a->ret)); return;
    }
    if (rest >= 0 && cur != rest) { play(rest); return; }
    if (rest < 0) draw_cell(a->f[a->nframes - 1].x, a->f[a->nframes - 1].y);
    cur = -1;
    schedule_idle();
}

static int pick_idle(void) {
    /* like Agent: IDLINGLEVEL1 at first, 2 after a minute of being ignored, 3 (sleepy) after 3 min */
    char want[16];
    DWORD ignored = GetTickCount() - lastUser;
    int lvl = ignored < 60000 ? 1 : ignored < 180000 ? 2 : 3, i, tries;
    for (tries = 0; tries < 3; tries++, lvl = lvl > 1 ? lvl - 1 : 1) {
        _snprintf(want, sizeof want, "IDLINGLEVEL%d", lvl);
        for (i = 0; i < nStates; i++)
            if (!_stricmp(states[i].name, want) && states[i].n) {
                int a = find_anim(states[i].anims[rand() % states[i].n]);
                if (a >= 0) return a;
            }
    }
    for (tries = 0; tries < 50; tries++) {      /* fallback: anything named Idle* */
        i = rand() % nAnims;
        if (!_strnicmp(anims[i].name, "Idle", 4)) return i;
    }
    return -1;
}

static int random_anim(void) {
    static const char *skip[] = {"RestPose", "Show", "Hide", "GoodBye", NULL};
    int tries, i, a;
    for (tries = 0; tries < 100; tries++) {
        a = rand() % nAnims;
        for (i = 0; skip[i] && _stricmp(anims[a].name, skip[i]); i++) ;
        if (!skip[i] && _strnicmp(anims[a].name, "Idle", 4)) return a;
    }
    return 0;
}

static void hide_and_quit(void) {
    int h = find_anim("Hide");
    SetTimer(hwnd, T_QUITGUARD, 8000, NULL);   /* never hang around if something goes odd */
    if (h < 0) { PostQuitMessage(0); return; }
    quitAfter = 1;                              /* honoured when Hide itself finishes */
    if (cur != h) request(h);
}

/* ---------------------------------------------------------------- balloon geometry (shared) */
/* Look matched against Office 2000 screenshots (see README "Fidelity"): Tahoma 8 pt, 1 px black
 * border, ~6 px corners, ~6 px padding, a narrow tail with a vertical right edge and a slanted left
 * edge sitting in the left third of the bottom edge, width = the character's chars-per-line. */
static HFONT balFont, balBold;
static HBRUSH bgBrush, borderBrush;
static int lineH, avgW;

static void balloon_init(void) {
    HDC dc;
    TEXTMETRICW tm;
    int h = MulDiv(-11, g_dpi, 96);             /* Tahoma 8 pt, the Office 97-XP balloon font */
    balFont = CreateFontW(h, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                          CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Tahoma");
    balBold = CreateFontW(h, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                          CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Tahoma");
    bgBrush = CreateSolidBrush(bal.bg);
    borderBrush = CreateSolidBrush(bal.border);
    dc = GetDC(NULL);
    SelectObject(dc, balFont);
    GetTextMetricsW(dc, &tm);
    ReleaseDC(NULL, dc);
    lineH = tm.tmHeight;
    avgW = tm.tmAveCharWidth;
}

typedef struct {
    int x, y, w, h;     /* window rect (screen) */
    int bodyTop, bodyH; /* body rounded-rect within the window */
    int tipX, below;    /* tail tip x (window coords); balloon below Chippy (tail up) */
} BalloonGeom;

#define TAIL px(15)
#define TAILW px(10)
#define RADIUS px(12)    /* ellipse size for the corners, i.e. ~6 px radius */
#define PAD px(7)

/* the Office balloon is about chars-per-line wide (Clippit: 28 x Tahoma 8 pt ~ 140 px) */
static int balloon_width(void) { int w = bal.cpl * avgW + 2 * PAD; return w < px(130) ? px(130) : w; }

/* place a w x bodyH balloon above (or below) Chippy, tail pointing at his head */
static void balloon_place(int w, int bodyH, BalloonGeom *g) {
    RECT r, work;
    MONITORINFO mi;
    int tipSX, tipSY;
    GetWindowRect(hwnd, &r);
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    work = mi.rcWork;
    g->w = w; g->bodyH = bodyH; g->h = bodyH + TAIL;
    tipSX = r.left + (r.right - r.left) * 45 / 100;
    tipSY = r.top + (r.bottom - r.top) / 14;
    g->below = tipSY - g->h < work.top;
    if (g->below) { tipSY = r.bottom - (r.bottom - r.top) / 8; g->y = tipSY; g->bodyTop = TAIL; }
    else { g->y = tipSY - g->h; g->bodyTop = 0; }
    g->x = tipSX - w * 2 / 5;                   /* tail in the left part, like the originals */
    if (g->x + w > work.right) g->x = work.right - w;
    if (g->x < work.left) g->x = work.left;
    g->tipX = tipSX - g->x;
    if (g->tipX < RADIUS + TAILW) g->tipX = RADIUS + TAILW;
    if (g->tipX > w - RADIUS) g->tipX = w - RADIUS;
}

static HRGN balloon_rgn(const BalloonGeom *g) {
    HRGN body = CreateRoundRectRgn(0, g->bodyTop, g->w + 1, g->bodyTop + g->bodyH + 1, RADIUS, RADIUS);
    POINT t[3];
    HRGN tail;
    /* vertical right edge at tipX, slanted left edge */
    int by = g->below ? g->bodyTop + 2 : g->bodyTop + g->bodyH - 2;
    t[0].x = g->tipX - TAILW; t[0].y = by;
    t[1].x = g->tipX + 1;     t[1].y = by;
    t[2].x = g->tipX + 1;     t[2].y = g->below ? 0 : g->h;
    tail = CreatePolygonRgn(t, 3, WINDING);
    CombineRgn(body, body, tail, RGN_OR);
    DeleteObject(tail);
    return body;
}

static void balloon_shape(HDC dc, HRGN rgn) {
    FillRgn(dc, rgn, bgBrush);
    FrameRgn(dc, rgn, borderBrush, px(1), px(1));
}

/* glossy blue bullet, drawn 4x oversampled onto the balloon colour and box-filtered down */
static void draw_bullet(HDC dc, int cx, int cy, int d, int hot) {
    int S = 4, D = d * S, x, y, i;
    BITMAPINFO bi;
    DWORD *big, *smallpx;
    HDC bdc = CreateCompatibleDC(dc), sdc;
    HBITMAP bb, sb;
    HBRUSH bgb = CreateSolidBrush(bal.bg);
    RECT all = {0, 0, D, D};
    ZeroMemory(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = D; bi.bmiHeader.biHeight = -D;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    bb = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&big, NULL, 0);
    SelectObject(bdc, bb);
    FillRect(bdc, &all, bgb);
    SelectObject(bdc, GetStockObject(NULL_PEN));
    /* rim -> body -> highlight: concentric discs whose centre drifts up-left */
    for (i = 0; i <= 10; i++) {
        double t = i / 10.0;
        int r0 = hot ? 0x10 : 0x00, g0 = hot ? 0x40 : 0x18, b0 = hot ? 0xA0 : 0x70;        /* dark rim */
        int r1 = hot ? 0x90 : 0x40, g1 = hot ? 0xF0 : 0xC0, b1 = 0xFF;                       /* cyan core */
        int R = (int)(r0 + (r1 - r0) * t * t), G = (int)(g0 + (g1 - g0) * t * t), B = (int)(b0 + (b1 - b0) * t);
        int rad = (int)(D / 2.0 * (1.0 - 0.8 * t));
        int ccx = (int)(D / 2.0 - D * 0.14 * t), ccy = (int)(D / 2.0 - D * 0.16 * t);
        HBRUSH br = CreateSolidBrush(RGB(R, G, B));
        SelectObject(bdc, br);
        Ellipse(bdc, ccx - rad, ccy - rad, ccx + rad + 1, ccy + rad + 1);
        SelectObject(bdc, GetStockObject(NULL_BRUSH));
        DeleteObject(br);
    }
    GdiFlush();
    bi.bmiHeader.biWidth = d; bi.bmiHeader.biHeight = -d;
    sdc = CreateCompatibleDC(dc);
    sb = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&smallpx, NULL, 0);
    SelectObject(sdc, sb);
    for (y = 0; y < d; y++)
        for (x = 0; x < d; x++) {
            int sr = 0, sg = 0, sbl = 0, u, v;
            for (v = 0; v < S; v++)
                for (u = 0; u < S; u++) {
                    DWORD p = big[(y * S + v) * D + x * S + u];
                    sr += (p >> 16) & 255; sg += (p >> 8) & 255; sbl += p & 255;
                }
            smallpx[y * d + x] = ((sr / (S * S)) << 16) | ((sg / (S * S)) << 8) | (sbl / (S * S));
        }
    BitBlt(dc, cx - d / 2, cy - d / 2, d, d, sdc, 0, 0, SRCCOPY);
    DeleteDC(sdc); DeleteObject(sb); DeleteDC(bdc); DeleteObject(bb); DeleteObject(bgb);
}

/* ---------------------------------------------------------------- bullet rows (choices, results) */
#define MAXROWS 24
typedef struct {
    int n, hot;                       /* hot = hovered / keyboard-selected row, -1 none */
    WCHAR text[MAXROWS][300];
    RECT row[MAXROWS], txt[MAXROWS];
    int focus;                        /* draw a focus rectangle on the hot row (keyboard use) */
} Rows;

/* lays rows out from y (window coords), returns the y after the last row */
static int rows_layout(Rows *r, HDC dc, int x, int y, int w) {
    int i, bx = px(18);               /* hanging indent: bullet column, then text */
    SelectObject(dc, balFont);
    for (i = 0; i < r->n; i++) {
        RECT t = {x + bx, y, x + w, y};
        DrawTextW(dc, r->text[i], -1, &t, DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL | DT_CALCRECT);
        t.right = x + w;
        r->txt[i] = t;
        r->row[i].left = x - px(2); r->row[i].right = x + w + px(2);
        r->row[i].top = y - px(2); r->row[i].bottom = t.bottom + px(2);
        y = t.bottom + px(6);
    }
    return y - px(6);
}

static void rows_paint(Rows *r, HDC dc) {
    int i;
    SelectObject(dc, balFont);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, bal.fg);
    for (i = 0; i < r->n; i++) {
        RECT t = r->txt[i];
        draw_bullet(dc, r->row[i].left + px(2) + px(5), t.top + lineH / 2, px(9) | 1, i == r->hot);
        DrawTextW(dc, r->text[i], -1, &t, DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
        if (i == r->hot && r->focus) {
            RECT f = t; InflateRect(&f, px(2), px(1));
            DrawFocusRect(dc, &f);
        }
    }
}

static int rows_hit(Rows *r, int x, int y) {
    POINT pt = {x, y};
    int i;
    for (i = 0; i < r->n; i++) if (PtInRect(&r->row[i], pt)) return i;
    return -1;
}

/* ---------------------------------------------------------------- speech balloon (layered) */
/* Agent-style: the text is wrapped to the character's chars-per-line and shown a balloonful
 * (BALLOONINFO lines, Clippit: 2) at a time; each page is revealed word by word, then the next
 * one follows after a reading pause (or at once on a click / Space). A small triangle in the
 * corner says there's more. The pipe's `say` replies, and `said` fires, after the last page. */
#define T_SAYPAGE 8
#define MAXLINES 400
static HWND sayWnd, askWnd;
static HDC sayDC;
static HBITMAP sayBmp;
static DWORD *sayBits;
static WCHAR sayText[8192];
static int sayLen, sayShown, sayActive;
static int lineStart[MAXLINES], lineLen[MAXLINES], nLines, page, pageLines = 0;   /* 0 = BALLOONINFO's */
static int sayTextW;
static BalloonGeom sayG;
static Pending sayPending = {-1, ""};

static int sayFit, sayFitNext;          /* menu examples: one balloon tall enough for the whole text (up to 10 lines) */
static int lines_per_page(void) { int n = sayFit ? 10 : pageLines > 0 ? pageLines : bal.lines; return n < 1 ? 2 : n; }
static int npages(void) { int l = lines_per_page(); return (nLines + l - 1) / l; }
static int page_end(int p) {         /* char index just past the page's last line */
    int last = (p + 1) * lines_per_page() - 1;
    if (last >= nLines) last = nLines - 1;
    return lineStart[last] + lineLen[last];
}

/* greedy word wrap into lineStart/lineLen (a word longer than a line is broken) */
static void say_wrap(HDC dc, int maxw) {
    int i = 0;
    SIZE sz;
    nLines = 0;
    while (i < sayLen && nLines < MAXLINES) {
        int start = i, lastBreak = -1, j = i;
        if (sayText[i] == L'\n') { lineStart[nLines] = i; lineLen[nLines++] = 0; i++; continue; }
        while (j < sayLen && sayText[j] != L'\n') {
            GetTextExtentPoint32W(dc, sayText + start, j - start + 1, &sz);
            if (sz.cx > maxw) break;
            if (sayText[j] == L' ') lastBreak = j;
            j++;
        }
        if (j < sayLen && sayText[j] != L'\n') {               /* overflowed: break at the last space */
            if (lastBreak > start) j = lastBreak;
            else if (j == start) j = start + 1;
        }
        lineStart[nLines] = start; lineLen[nLines++] = j - start;
        i = j;
        while (i < sayLen && sayText[i] == L' ') i++;           /* the break's spaces */
        if (i < sayLen && sayText[i] == L'\n') i++;
    }
    if (!nLines) { lineStart[0] = 0; lineLen[0] = 0; nLines = 1; }
}

static void say_render(void) {
    BITMAPINFO bi;
    HRGN rgn;
    RECT all = {0, 0, sayG.w, sayG.h};
    HBRUSH key = CreateSolidBrush(RGB(255, 0, 255));
    POINT src = {0, 0}, dst = {sayG.x, sayG.y};
    SIZE sz = {sayG.w, sayG.h};
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    int i, n = sayG.w * sayG.h, l = lines_per_page(), first = page * l;
    HDC screen = GetDC(NULL);
    if (!sayDC) sayDC = CreateCompatibleDC(screen);
    if (sayBmp) DeleteObject(sayBmp);
    ZeroMemory(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = sayG.w; bi.bmiHeader.biHeight = -sayG.h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    sayBmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, (void **)&sayBits, NULL, 0);
    ReleaseDC(NULL, screen);
    SelectObject(sayDC, sayBmp);
    FillRect(sayDC, &all, key);
    DeleteObject(key);
    rgn = balloon_rgn(&sayG);
    balloon_shape(sayDC, rgn);
    DeleteObject(rgn);
    SelectObject(sayDC, balFont);
    SetBkMode(sayDC, TRANSPARENT);
    SetTextColor(sayDC, bal.fg);
    for (i = 0; i < l && first + i < nLines; i++) {
        int s = lineStart[first + i], len = lineLen[first + i];
        if (sayShown < s + len) len = sayShown - s;
        if (len > 0) TextOutW(sayDC, PAD, sayG.bodyTop + PAD + i * lineH, sayText + s, len);
    }
    if (page < npages() - 1 && sayShown >= page_end(page)) {   /* "more" marker, bottom-right */
        POINT t[3];
        HBRUSH fb = CreateSolidBrush(bal.fg);
        int x = sayG.w - PAD - px(1), y = sayG.bodyTop + sayG.bodyH - px(2), a = px(3);   /* in the bottom padding */
        t[0].x = x - a; t[0].y = y - a; t[1].x = x + a; t[1].y = y - a; t[2].x = x; t[2].y = y;
        SelectObject(sayDC, fb); SelectObject(sayDC, GetStockObject(NULL_PEN));
        Polygon(sayDC, t, 3);
        DeleteObject(fb);
    }
    GdiFlush();
    /* GDI leaves alpha at 0: colour-key the outside, everything inside the balloon is opaque */
    for (i = 0; i < n; i++)
        sayBits[i] = (sayBits[i] & 0xFFFFFF) == 0xFF00FF ? 0 : (sayBits[i] | 0xFF000000);
    UpdateLayeredWindow(sayWnd, NULL, &dst, &sz, sayDC, &src, 0, &bf, ULW_ALPHA);
}

/* finished (last page read, clicked away) or interrupted: reply to the asker, tell subscribers */
static void say_finish(const char *how) {
    Buf r = {0};
    Pending p = sayPending;
    if (!sayActive) return;
    sayActive = 0;
    sayPending.slot = -1;
    KillTimer(hwnd, T_SAYWORD); KillTimer(hwnd, T_SAYHIDE); KillTimer(hwnd, T_SAYPAGE);
    if (sayWnd) ShowWindow(sayWnd, SW_HIDE);
    b_printf(&r, "\"pages\":%d,\"how\":\"%s\"", npages(), how);
    emit_event("said", r.s);
    { Buf res = {0}; b_printf(&res, "{%s}", r.s); pending_ok(&p, res.s); free(res.s); }
    free(r.s);
    if (strcmp(how, "interrupted")) huge_resume();
}

static void say_hide(void) { say_finish("interrupted"); }

static void say_layout(void) {
    HDC dc = GetDC(NULL);
    int maxw = balloon_width() - 2 * PAD, i, w = 0, rows;
    SIZE sz;
    SelectObject(dc, balFont);
    say_wrap(dc, maxw);
    if (sayFit && nLines > 3) say_wrap(dc, maxw = maxw * 8 / 5);   /* a long fitted text: a wider balloon, not a tower */
    for (i = 0; i < nLines; i++) {
        GetTextExtentPoint32W(dc, sayText + lineStart[i], lineLen[i], &sz);
        if (sz.cx > w) w = sz.cx;
    }
    ReleaseDC(NULL, dc);
    sayTextW = w < px(40) ? px(40) : w;
    rows = nLines < lines_per_page() ? nLines : lines_per_page();
    balloon_place(sayTextW + 2 * PAD, rows * lineH + 2 * PAD, &sayG);
}

static void say_reposition(void) {
    if (sayWnd && IsWindowVisible(sayWnd) && sayActive) {
        int rows = nLines < lines_per_page() ? nLines : lines_per_page();
        balloon_place(sayTextW + 2 * PAD, rows * lineH + 2 * PAD, &sayG);
        say_render();
    }
}

/* turn the two characters \n into a line break (CLI / protocol text has no other way) */
static void unescape(WCHAR *dst, const WCHAR *src, int cap) {
    int i = 0;
    while (*src && i < cap - 1) {
        if (src[0] == L'\\' && src[1] == L'n') { dst[i++] = L'\n'; src += 2; }
        else dst[i++] = *src++;
    }
    dst[i] = 0;
}

static void choose_dismiss(void);
static void tip_close(int how);
static void huge_suspend(void);
static void huge_resume(void);

static void say_ex(const WCHAR *text, int withAnim, const Pending *pending) {
    if (!text || !*text) { if (pending) { Pending p = *pending; pending_ok(&p, "{\"pages\":0}"); } return; }
    ask_hide();
    choose_dismiss();
    tip_close(0);
    huge_suspend();
    say_finish("interrupted");
    unescape(sayText, text, 8192);
    sayLen = (int)wcslen(sayText);
    sayShown = 0; page = 0; sayActive = 1;
    sayFit = sayFitNext; sayFitNext = 0;
    if (pending) sayPending = *pending;
    say_layout();
    say_render();
    ShowWindow(sayWnd, SW_SHOWNOACTIVATE);
    SetWindowPos(sayWnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetTimer(hwnd, T_SAYWORD, 1, NULL);
    if (withAnim) {
        int a = find_anim("Explain");
        if (a < 0) a = find_anim("GetAttention");
        if (a >= 0) request(a);
    }
}

static void say(const WCHAR *text, int withAnim) { say_ex(text, withAnim, NULL); }

static void say_page_done(void) {
    int chars = page_end(page) - lineStart[page * lines_per_page()];
    KillTimer(hwnd, T_SAYWORD);
    if (page < npages() - 1) SetTimer(hwnd, T_SAYPAGE, 1500 + 55 * chars, NULL);   /* reading pause */
    else SetTimer(hwnd, T_SAYHIDE, 2500 + 60 * chars, NULL);
}

static void say_word(void) {
    /* reveal the next word, like Agent's word-by-word balloon */
    int end = page_end(page);
    while (sayShown < end && iswspace(sayText[sayShown])) sayShown++;
    while (sayShown < end && !iswspace(sayText[sayShown])) sayShown++;
    say_render();
    if (sayShown >= end) say_page_done();
    else SetTimer(hwnd, T_SAYWORD, 130, NULL);
}

static void say_next_page(void) {
    KillTimer(hwnd, T_SAYPAGE);
    if (page >= npages() - 1) { say_finish("done"); return; }
    page++;
    sayShown = lineStart[page * lines_per_page()];
    SetTimer(hwnd, T_SAYWORD, 1, NULL);
}

/* click / Space: finish revealing this page, else turn it, else close */
static void say_skip(void) {
    if (!sayActive) return;
    if (sayShown < page_end(page)) { sayShown = page_end(page); say_render(); say_page_done(); }
    else if (page < npages() - 1) say_next_page();
    else say_finish("clicked");
}

static LRESULT CALLBACK say_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_LBUTTONDOWN) { say_skip(); return 0; }
    if (msg == WM_RBUTTONDOWN) { say_finish("dismissed"); return 0; }
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(h, msg, wp, lp);
}

/* ---------------------------------------------------------------- shared painting for region balloons */
typedef void (*PaintFn)(HDC dc);

/* double-buffered: balloon shape + content, then one BitBlt (no flicker on hover) */
static void paint_region_balloon(HWND h, const BalloonGeom *g, PaintFn content) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps), mdc = CreateCompatibleDC(dc);
    HBITMAP bm = CreateCompatibleBitmap(dc, g->w, g->h);
    HRGN rgn = balloon_rgn(g);
    RECT all = {0, 0, g->w, g->h};
    SelectObject(mdc, bm);
    FillRect(mdc, &all, bgBrush);
    balloon_shape(mdc, rgn);
    DeleteObject(rgn);
    content(mdc);
    BitBlt(dc, 0, 0, g->w, g->h, mdc, 0, 0, SRCCOPY);
    DeleteDC(mdc); DeleteObject(bm);
    EndPaint(h, &ps);
}

static void track_leave(HWND h) {
    TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
    TrackMouseEvent(&t);
}

static void context_menu(int x, int y);

/* ---------------------------------------------------------------- "What would you like to do?" */
/* Office 2000 layout: bold title, white 2-line question box (pre-filled, selected), flat
 * [Options] [Search] buttons, results as blue-bullet lines underneath. */
#define ID_EDIT 101
#define ID_OPTIONS 103
#define MAXRES 8
static HWND askEdit, askSearch, askOptions;
static BalloonGeom askG;
static int askContentH, askW;
static Rows askRows;
static RECT askTitleRc;
static WCHAR searchDir[MAX_PATH];
static WCHAR resPath[MAXRES][MAX_PATH];
static int nRes;
static DWORD askToggleTick;
static WCHAR askTitle[512] = L"What would you like to do?";
static Pending askPending = {-1, ""};
static const WCHAR *askPrompt = L"Type your question here, and then click Search.";

static int ask_layout(int apply) {
    /* lays out title, children and result rows inside the body; returns the body height */
    HDC dc = GetDC(NULL);
    int y, w = askW, bw = (w - 2 * PAD - px(16)) / 2, bh = lineH + px(9), editH = lineH * 2 + px(6);
    int top = apply ? askG.bodyTop : 0;
    RECT tr = {PAD, 0, w - PAD, 0};
    SelectObject(dc, balBold);
    DrawTextW(dc, askTitle, -1, &tr, DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
    y = PAD;
    askTitleRc.left = PAD; askTitleRc.right = w - PAD; askTitleRc.top = top + y; askTitleRc.bottom = top + y + tr.bottom;
    y += tr.bottom + px(7);
    if (apply) MoveWindow(askEdit, PAD, top + y, w - 2 * PAD, editH, FALSE);
    y += editH + px(7);
    if (apply) {
        MoveWindow(askOptions, PAD, top + y, bw, bh, FALSE);
        MoveWindow(askSearch, w - PAD - bw, top + y, bw, bh, FALSE);
    }
    y += bh;
    if (askRows.n) y = rows_layout(&askRows, dc, PAD, top + y + px(10), w - 2 * PAD) - top;
    ReleaseDC(NULL, dc);
    return y + PAD;
}

static void ask_apply_geometry(void) {
    HRGN rgn;
    balloon_place(askW, askContentH, &askG);
    ask_layout(1);
    SetWindowPos(askWnd, HWND_TOPMOST, askG.x, askG.y, askG.w, askG.h, SWP_NOACTIVATE);
    rgn = balloon_rgn(&askG);
    SetWindowRgn(askWnd, rgn, TRUE);       /* window owns the region now */
    InvalidateRect(askWnd, NULL, TRUE);
}

static void ask_hide(void) {
    if (askWnd && IsWindowVisible(askWnd)) {
        ShowWindow(askWnd, SW_HIDE);
        emit_event("dismissed", "\"balloon\":\"ask\"");
    }
    if (askPending.slot >= 0) {            /* a client asked: tell it nobody answered */
        Pending p = askPending;
        askPending.slot = -1;
        pending_ok(&p, "{\"text\":null,\"dismissed\":true}");
    }
    huge_resume();
}

/* prompt NULL = the person's own "What would you like to do?"; pending = a client waiting for the text */
static void ask_open(const WCHAR *prompt, const Pending *pending) {
    say_hide();
    choose_dismiss();
    tip_close(0);
    ask_hide();
    huge_suspend();
    wcsncpy(askTitle, prompt && *prompt ? prompt : L"What would you like to do?", 511);
    if (pending) askPending = *pending;
    askW = balloon_width(); if (askW < px(170)) askW = px(170);
    askRows.n = 0; askRows.hot = -1; nRes = 0;
    SetWindowTextW(askEdit, askPrompt);
    askContentH = ask_layout(0);
    ask_apply_geometry();
    ShowWindow(askWnd, SW_SHOW);
    SetForegroundWindow(askWnd);
    SetFocus(askEdit);
    SendMessageW(askEdit, EM_SETSEL, 0, -1);
    lastUser = GetTickCount();
}

static void ask_show(void) { ask_open(NULL, NULL); }

static void ask_toggle(void) {
    DWORD now = GetTickCount();
    if (now - askToggleTick < GetDoubleClickTime()) return;   /* a double-click shouldn't flicker it */
    askToggleTick = now;
    if (askWnd && IsWindowVisible(askWnd)) ask_hide(); else ask_show();
}

static void add_result(const WCHAR *label, const WCHAR *path) {
    if (nRes >= MAXRES) return;
    wcsncpy(askRows.text[askRows.n], label, 299); askRows.text[askRows.n][299] = 0;
    askRows.n++;
    wcsncpy(resPath[nRes], path ? path : L"", MAX_PATH - 1);
    nRes++;
}

static int name_matches(const WCHAR *name, WCHAR words[][64], int nw) {
    WCHAR low[MAX_PATH];
    int i;
    wcsncpy(low, name, MAX_PATH - 1); low[MAX_PATH - 1] = 0;
    _wcslwr(low);
    for (i = 0; i < nw; i++) if (!wcsstr(low, words[i])) return 0;
    return nw > 0;
}

static void walk(const WCHAR *dir, int depth, WCHAR words[][64], int nw, int *budget) {
    WCHAR pat[MAX_PATH], full[MAX_PATH], label[MAX_PATH + 64];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    if (depth > 8 || nRes >= MAXRES || *budget <= 0) return;
    _snwprintf(pat, MAX_PATH, L"%s\\*", dir);
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (--*budget <= 0) break;
        _snwprintf(full, MAX_PATH, L"%s\\%s", dir, fd.cFileName);
        if (name_matches(fd.cFileName, words, nw)) {
            _snwprintf(label, MAX_PATH + 64, L"%s%s", fd.cFileName,
                       (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? L"\\" : L"");
            add_result(label, full);
        }
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
            && fd.cFileName[0] != L'.')
            walk(full, depth + 1, words, nw, budget);
    } while (nRes < MAXRES && FindNextFileW(h, &fd));
    FindClose(h);
}

/* The search hook. Today: file-name match under --search-dir, or an echo stub.
 * Later: replace the body with a WinHTTP call to a local search service and add_result() each hit. */
static void do_search(const WCHAR *q) {
    WCHAR words[8][64], buf[512], *ctx = NULL, *t;
    int nw = 0, budget = 200000;
    askRows.n = 0; askRows.hot = -1; nRes = 0;
    if (!wcscmp(q, askPrompt)) return;
    wcsncpy(buf, q, 511); buf[511] = 0;
    _wcslwr(buf);
    for (t = wcstok(buf, L" \t\r\n", &ctx); t && nw < 8; t = wcstok(NULL, L" \t\r\n", &ctx)) {
        wcsncpy(words[nw], t, 63); words[nw][63] = 0; nw++;
    }
    if (nw) {
        int a = find_anim("Searching"); if (a >= 0) request(a);
        if (searchDir[0]) {
            HCURSOR old = SetCursor(LoadCursor(NULL, IDC_WAIT));
            walk(searchDir, 0, words, nw, &budget);
            SetCursor(old);
            if (!nRes) {
                _snwprintf(buf, 512, L"No file names under the search folder match \"%s\".", q);
                add_result(buf, NULL);
            }
        } else {
            _snwprintf(buf, 512, L"You asked: \"%s\"", q);
            add_result(buf, NULL);
            add_result(L"Search is a stub: start with --search-dir DIR to match file names, or wire do_search() to a search service", NULL);
        }
    }
    askContentH = ask_layout(0);
    ask_apply_geometry();
}

static void open_result(int i) {
    WCHAR args[MAX_PATH + 16];
    DWORD attr;
    if (i < 0 || i >= nRes || !resPath[i][0]) return;
    attr = GetFileAttributesW(resPath[i]);
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
        ShellExecuteW(NULL, L"open", resPath[i], NULL, NULL, SW_SHOWNORMAL);
    } else {
        /* reveal, never execute: a result list must not run whatever .exe matched */
        _snwprintf(args, MAX_PATH + 16, L"/select,\"%s\"", resPath[i]);
        ShellExecuteW(NULL, L"open", L"explorer.exe", args, NULL, SW_SHOWNORMAL);
    }
}

static void ask_paint_content(HDC dc) {
    SelectObject(dc, balBold);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, bal.fg);
    DrawTextW(dc, askTitle, -1, &askTitleRc, DT_WORDBREAK | DT_NOPREFIX);
    rows_paint(&askRows, dc);
}

static LRESULT CALLBACK ask_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT:
        paint_region_balloon(h, &askG, ask_paint_content);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_CTLCOLORBTN:
    case WM_CTLCOLORSTATIC:
        SetBkColor((HDC)wp, bal.bg);
        return (LRESULT)bgBrush;
    case WM_MOUSEMOVE: {
        int hit = rows_hit(&askRows, (short)LOWORD(lp), (short)HIWORD(lp));
        track_leave(h);
        if (hit != askRows.hot) { askRows.hot = hit; askRows.focus = 0; InvalidateRect(h, NULL, FALSE); }
        return 0;
    }
    case WM_MOUSELEAVE:
        if (askRows.hot >= 0) { askRows.hot = -1; InvalidateRect(h, NULL, FALSE); }
        return 0;
    case WM_SETCURSOR:
        if (askRows.hot >= 0 && resPath[askRows.hot][0]) { SetCursor(LoadCursor(NULL, IDC_HAND)); return TRUE; }
        break;
    case WM_LBUTTONUP: {
        int hit = rows_hit(&askRows, (short)LOWORD(lp), (short)HIWORD(lp));
        if (hit >= 0) open_result(hit);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            WCHAR q[512];
            Buf b = {0};
            GetWindowTextW(askEdit, q, 512);
            if (!wcscmp(q, askPrompt)) q[0] = 0;
            b_puts(&b, "\"text\":"); b_jstrw(&b, q);
            emit_event("search", b.s);
            if (askPending.slot >= 0) {        /* a client asked: hand it the text, it answers */
                Pending p = askPending;
                Buf r = {0};
                askPending.slot = -1;
                b_printf(&r, "{%s}", b.s);
                pending_ok(&p, r.s);
                free(r.s);
                ShowWindow(askWnd, SW_HIDE);
                { int a = find_anim("Thinking"); if (a >= 0) request(a); }
            } else {
                do_search(q);
                SetFocus(askEdit);
            }
            free(b.s);
        } else if (LOWORD(wp) == IDCANCEL) ask_hide();
        else if (LOWORD(wp) == ID_OPTIONS) {
            RECT r; GetWindowRect(askOptions, &r);
            context_menu(r.left, r.bottom);
        }
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* ---------------------------------------------------------------- multiple-choice balloon */
/* "It looks like you're writing a letter. Would you like help?" + blue-bullet options.
 * The answer goes back to the asking pipe client as {index, text, input?} (index 0 = dismissed,
 * Cancel or timeout), plus a "choice" / "dismissed" event to subscribers. */
#define T_CHOOSE 7
static HWND chWnd, chEdit;
static Pending chPending = {-1, ""};
static BalloonGeom chG;
static Rows chRows;
static WCHAR chQ[2048];
static RECT chQRc;
static int chActive, chHasInput, chCancelRow = -1, chContentH;
static const WCHAR *chReplies[8];        /* a menu example's question: what he says back for each option */
static int chMenu;
static void say(const WCHAR *text, int withAnim);

static int choose_layout(int apply) {
    HDC dc = GetDC(NULL);
    int w = chG.w, y, top = apply ? chG.bodyTop : 0;
    RECT q = {PAD, 0, w - PAD, 0};
    SelectObject(dc, balFont);
    DrawTextW(dc, chQ, -1, &q, DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL | DT_CALCRECT);
    chQRc.left = PAD; chQRc.right = w - PAD; chQRc.top = top + PAD; chQRc.bottom = top + PAD + q.bottom;
    y = PAD + q.bottom + px(9);
    if (chHasInput) {
        if (apply) MoveWindow(chEdit, PAD, top + y, w - 2 * PAD, lineH + px(6), FALSE);
        y += lineH + px(6) + px(9);
    }
    y = rows_layout(&chRows, dc, PAD, top + y, w - 2 * PAD) - top;
    ReleaseDC(NULL, dc);
    return y + PAD;
}

static void choose_apply_geometry(void) {
    HRGN rgn;
    balloon_place(chG.w, chContentH, &chG);
    choose_layout(1);
    SetWindowPos(chWnd, HWND_TOPMOST, chG.x, chG.y, chG.w, chG.h, SWP_NOACTIVATE);
    rgn = balloon_rgn(&chG);
    SetWindowRgn(chWnd, rgn, TRUE);
    InvalidateRect(chWnd, NULL, TRUE);
}

static void choose_finish(int row) {
    WCHAR input[512] = L"";
    int index = 0;
    const WCHAR *text = L"";
    Buf ev = {0}, res = {0};
    Pending p = chPending;
    if (!chActive) return;
    chActive = 0;
    chPending.slot = -1;
    KillTimer(hwnd, T_CHOOSE);
    if (chHasInput) GetWindowTextW(chEdit, input, 512);
    if (row >= 0 && row < chRows.n) {
        text = chRows.text[row];
        if (row != chCancelRow) index = row + 1;
    }
    ShowWindow(chWnd, SW_HIDE);
    b_printf(&ev, "\"index\":%d,\"text\":", index); b_jstrw(&ev, text);
    if (chHasInput) { b_puts(&ev, ",\"input\":"); b_jstrw(&ev, input); }
    b_printf(&res, "{%s}", ev.s);
    pending_ok(&p, res.s);
    if (row >= 0) emit_event("choice", ev.s); else emit_event("dismissed", "\"balloon\":\"choose\"");
    free(ev.s); free(res.s);
    if (index > 0) { int a = find_anim("Congratulate"); if (a >= 0) request(a); }
    huge_resume();
    if (chMenu) {
        chMenu = 0;
        if (index > 0 && index <= 8 && chReplies[index - 1]) { sayFitNext = 1; say(chReplies[index - 1], 0); }
    }
}

static void choose_dismiss(void) { choose_finish(-1); }

/* fields: question, options... ; flags bit0 = text input, bit1 = no Cancel line */
static void choose_show(const Pending *pending, int flags, int timeoutSec, const WCHAR *question, WCHAR **opts, int nopts) {
    int i;
    choose_dismiss();                     /* one question at a time: the old asker gets 0 */
    chMenu = 0;
    say_hide();
    ask_hide();
    tip_close(0);
    huge_suspend();
    if (pending) chPending = *pending;
    unescape(chQ, question, 2048);
    chRows.n = 0; chRows.hot = -1; chRows.focus = 0;
    for (i = 0; i < nopts && chRows.n < MAXROWS - 1; i++) {
        unescape(chRows.text[chRows.n], opts[i], 300);
        chRows.n++;
    }
    chCancelRow = -1;
    if (!(flags & 2)) { chCancelRow = chRows.n; wcscpy(chRows.text[chRows.n++], L"Cancel"); }
    chHasInput = flags & 1;
    SetWindowTextW(chEdit, L"");
    ShowWindow(chEdit, chHasInput ? SW_SHOW : SW_HIDE);
    chG.w = balloon_width();
    chContentH = choose_layout(0);
    choose_apply_geometry();
    chActive = 1;
    ShowWindow(chWnd, SW_SHOW);
    SetForegroundWindow(chWnd);
    SetFocus(chHasInput ? chEdit : chWnd);
    if (timeoutSec > 0) SetTimer(hwnd, T_CHOOSE, timeoutSec * 1000, NULL);
    { int a = find_anim("GetAttention"); if (a >= 0) request(a); }
}

/* arrow keys / Enter / Esc, for the balloon and its text box (called from the message loop) */
static int choose_key(MSG *m) {
    if (!chActive || m->message != WM_KEYDOWN || (m->hwnd != chWnd && m->hwnd != chEdit)) return 0;
    if (m->wParam == VK_DOWN || m->wParam == VK_UP) {
        int n = chRows.n;
        if (chRows.hot < 0) chRows.hot = m->wParam == VK_DOWN ? 0 : n - 1;
        else chRows.hot = (chRows.hot + (m->wParam == VK_DOWN ? 1 : n - 1)) % n;
        chRows.focus = 1;
        InvalidateRect(chWnd, NULL, FALSE);
        return 1;
    }
    if (m->wParam == VK_RETURN) {
        if (chRows.hot >= 0) choose_finish(chRows.hot);
        else if (chHasInput) choose_finish(0);         /* typed an answer: Enter = first option */
        return 1;
    }
    if (m->wParam == VK_ESCAPE) { choose_dismiss(); return 1; }
    return 0;
}

static void choose_paint_content(HDC dc) {
    SelectObject(dc, balFont);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, bal.fg);
    DrawTextW(dc, chQ, -1, &chQRc, DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
    rows_paint(&chRows, dc);
}

static LRESULT CALLBACK choose_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT:
        paint_region_balloon(h, &chG, choose_paint_content);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE: {
        int hit = rows_hit(&chRows, (short)LOWORD(lp), (short)HIWORD(lp));
        track_leave(h);
        if (hit != chRows.hot && (hit >= 0 || !chRows.focus)) { chRows.hot = hit; chRows.focus = 0; InvalidateRect(h, NULL, FALSE); }
        return 0;
    }
    case WM_MOUSELEAVE:
        if (chRows.hot >= 0 && !chRows.focus) { chRows.hot = -1; InvalidateRect(h, NULL, FALSE); }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT pt; GetCursorPos(&pt); ScreenToClient(h, &pt);
            if (rows_hit(&chRows, pt.x, pt.y) >= 0) { SetCursor(LoadCursor(NULL, IDC_HAND)); return TRUE; }
        }
        break;
    case WM_LBUTTONUP: {
        int hit = rows_hit(&chRows, (short)LOWORD(lp), (short)HIWORD(lp));
        if (hit >= 0) choose_finish(hit);
        return 0;
    }
    case WM_RBUTTONUP:
        choose_dismiss();
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void balloons_create(HINSTANCE inst) {
    WNDCLASSW wc;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = say_proc; wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW); wc.lpszClassName = L"ChippySayBalloon";
    RegisterClassW(&wc);
    sayWnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                             wc.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, hwnd, NULL, inst, NULL);

    wc.lpfnWndProc = ask_proc; wc.lpszClassName = L"ChippyAskBalloon";
    RegisterClassW(&wc);
    askWnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, L"Chippy",
                             WS_POPUP | WS_CLIPCHILDREN, 0, 0, px(200), px(200), hwnd, NULL, inst, NULL);
    askEdit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL,
                              0, 0, 10, 10, askWnd, (HMENU)ID_EDIT, inst, NULL);
    askOptions = CreateWindowExW(0, L"BUTTON", L"&Options", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON | BS_FLAT,
                                 0, 0, 10, 10, askWnd, (HMENU)ID_OPTIONS, inst, NULL);
    askSearch = CreateWindowExW(0, L"BUTTON", L"&Search", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON | BS_FLAT,
                                0, 0, 10, 10, askWnd, (HMENU)IDOK, inst, NULL);
    SendMessageW(askEdit, WM_SETFONT, (WPARAM)balFont, 0);
    SendMessageW(askOptions, WM_SETFONT, (WPARAM)balFont, 0);
    SendMessageW(askSearch, WM_SETFONT, (WPARAM)balFont, 0);
    SendMessageW(askEdit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(px(2), px(2)));

    wc.lpfnWndProc = choose_proc; wc.lpszClassName = L"ChippyChooseBalloon";
    RegisterClassW(&wc);
    chWnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, L"Chippy",
                            WS_POPUP | WS_CLIPCHILDREN, 0, 0, px(200), px(200), hwnd, NULL, inst, NULL);
    chEdit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,
                             0, 0, 10, 10, chWnd, NULL, inst, NULL);
    SendMessageW(chEdit, WM_SETFONT, (WPARAM)balFont, 0);
}

/* ---------------------------------------------------------------- oversampled GDI icons */
/* draws fn at S x the size onto the balloon colour, then box-filters down: smooth edges in GDI */
typedef void (*SSFn)(HDC dc, int D);
static void ss_draw(HDC dc, int x, int y, int d, SSFn fn) {
    int S = 4, D = d * S, i, j;
    BITMAPINFO bi;
    DWORD *big, *smallpx;
    HDC bdc = CreateCompatibleDC(dc), sdc = CreateCompatibleDC(dc);
    HBITMAP bb, sb;
    HBRUSH bgb = CreateSolidBrush(bal.bg);
    RECT all = {0, 0, D, D};
    ZeroMemory(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = D; bi.bmiHeader.biHeight = -D;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    bb = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&big, NULL, 0);
    SelectObject(bdc, bb);
    FillRect(bdc, &all, bgb);
    fn(bdc, D);
    GdiFlush();
    bi.bmiHeader.biWidth = d; bi.bmiHeader.biHeight = -d;
    sb = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&smallpx, NULL, 0);
    SelectObject(sdc, sb);
    for (j = 0; j < d; j++)
        for (i = 0; i < d; i++) {
            int r = 0, g = 0, b = 0, u, v;
            for (v = 0; v < S; v++)
                for (u = 0; u < S; u++) {
                    DWORD p = big[(j * S + v) * D + i * S + u];
                    r += (p >> 16) & 255; g += (p >> 8) & 255; b += p & 255;
                }
            smallpx[j * d + i] = ((r / (S * S)) << 16) | ((g / (S * S)) << 8) | (b / (S * S));
        }
    BitBlt(dc, x, y, d, d, sdc, 0, 0, SRCCOPY);
    DeleteDC(sdc); DeleteObject(sb); DeleteDC(bdc); DeleteObject(bb); DeleteObject(bgb);
}

static void fill_ellipse(HDC dc, COLORREF c, int l, int t, int r, int b) {
    HBRUSH br = CreateSolidBrush(c);
    SelectObject(dc, br); SelectObject(dc, GetStockObject(NULL_PEN));
    Ellipse(dc, l, t, r, b);
    SelectObject(dc, GetStockObject(NULL_BRUSH));
    DeleteObject(br);
}

/* the Office tip light bulb: glowing yellow glass, grey screw base */
static void bulb_fn(HDC dc, int D) {
    int cx = D / 2, cy = D * 40 / 100, r = D * 36 / 100, i;
    POINT neck[4];
    HBRUSH b;
    RECT base;
    /* glass outline, then a radial glow drifting up-left */
    fill_ellipse(dc, RGB(150, 110, 0), cx - r - D / 40, cy - r - D / 40, cx + r + D / 40, cy + r + D / 40);
    neck[0].x = cx - r * 55 / 100 - D / 40; neck[0].y = cy + r * 60 / 100;
    neck[1].x = cx + r * 55 / 100 + D / 40; neck[1].y = cy + r * 60 / 100;
    neck[2].x = cx + D * 19 / 100;           neck[2].y = D * 74 / 100;
    neck[3].x = cx - D * 19 / 100;           neck[3].y = D * 74 / 100;
    b = CreateSolidBrush(RGB(150, 110, 0)); SelectObject(dc, b); SelectObject(dc, GetStockObject(NULL_PEN));
    Polygon(dc, neck, 4); DeleteObject(b);
    neck[0].x += D / 40; neck[1].x -= D / 40; neck[2].x -= D / 40; neck[3].x += D / 40; neck[2].y -= D / 60; neck[3].y -= D / 60;
    b = CreateSolidBrush(RGB(245, 200, 20)); SelectObject(dc, b); Polygon(dc, neck, 4); DeleteObject(b);
    for (i = 0; i <= 8; i++) {
        double t = i / 8.0;
        int rr = (int)(r * (1.0 - 0.75 * t)), ox = (int)(-r * 0.25 * t), oy = (int)(-r * 0.25 * t);
        fill_ellipse(dc, RGB(245 + (int)(10 * t), 200 + (int)(55 * t), 20 + (int)(220 * t * t)),
                     cx + ox - rr, cy + oy - rr, cx + ox + rr, cy + oy + rr);
    }
    /* screw base: grey bands */
    for (i = 0; i < 3; i++) {
        base.left = cx - D * 18 / 100; base.right = cx + D * 18 / 100;
        base.top = D * 74 / 100 + i * D * 7 / 100; base.bottom = base.top + D * 6 / 100;
        b = CreateSolidBrush(i % 2 ? RGB(110, 110, 110) : RGB(170, 170, 170));
        FillRect(dc, &base, b); DeleteObject(b);
    }
    fill_ellipse(dc, RGB(90, 90, 90), cx - D * 8 / 100, D * 92 / 100 - D / 30, cx + D * 8 / 100, D * 99 / 100);
}

/* ---------------------------------------------------------------- tip balloon */
/* The Office tip: light bulb, (bold title,) text, "Don't show me this tip again", OK.
 * Tip ids the person ticked away are remembered in chippy.ini [tips] and never shown again. */
#define ID_TIPCHECK 201
static HWND tipWnd, tipCheck, tipOk;
static BalloonGeom tipG;
static int tipContentH, tipActive, tipW;
static WCHAR tipText[2048], tipTitle[256], tipId[128];
static RECT tipTextRc, tipTitleRc;
static Pending tipPending = {-1, ""};
static void huge_resume(void);

static void tip_id_clean(WCHAR *id) {
    for (; *id; id++) if (wcschr(L"=[];\r\n\t", *id)) *id = L'_';
}
static int tip_suppressed(const WCHAR *id) { return id[0] && GetPrivateProfileIntW(L"tips", id, 0, iniPath) != 0; }

static int tip_layout(int apply) {
    HDC dc = GetDC(NULL);
    int top = apply ? tipG.bodyTop : 0, icon = px(26), tx = PAD + icon + px(8), y = PAD, w = tipW;
    int bw = px(72), bh = lineH + px(9);
    RECT r;
    if (tipTitle[0]) {
        r.left = tx; r.right = w - PAD; r.top = 0; r.bottom = 0;
        SelectObject(dc, balBold);
        DrawTextW(dc, tipTitle, -1, &r, DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
        tipTitleRc.left = tx; tipTitleRc.right = w - PAD; tipTitleRc.top = top + y; tipTitleRc.bottom = top + y + r.bottom;
        y += r.bottom + px(5);
    }
    r.left = tx; r.right = w - PAD; r.top = 0; r.bottom = 0;
    SelectObject(dc, balFont);
    DrawTextW(dc, tipText, -1, &r, DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL | DT_CALCRECT);
    tipTextRc.left = tx; tipTextRc.right = w - PAD; tipTextRc.top = top + y; tipTextRc.bottom = top + y + r.bottom;
    y += r.bottom;
    if (y < PAD + icon) y = PAD + icon;
    y += px(9);
    if (tipId[0]) {
        if (apply) MoveWindow(tipCheck, PAD, top + y, w - 2 * PAD, lineH + px(4), FALSE);
        y += lineH + px(4) + px(7);
    }
    if (apply) MoveWindow(tipOk, w - PAD - bw, top + y, bw, bh, FALSE);
    y += bh;
    ReleaseDC(NULL, dc);
    return y + PAD;
}

static void tip_apply_geometry(void) {
    balloon_place(tipW, tipContentH, &tipG);
    tip_layout(1);
    SetWindowPos(tipWnd, HWND_TOPMOST, tipG.x, tipG.y, tipG.w, tipG.h, SWP_NOACTIVATE);
    SetWindowRgn(tipWnd, balloon_rgn(&tipG), TRUE);
    InvalidateRect(tipWnd, NULL, TRUE);
}

/* how: 0 interrupted, 1 OK, 2 dismissed (Esc / right-click / closed) */
static void tip_close(int how) {
    Buf ev = {0}, res = {0};
    Pending p = tipPending;
    int dont;
    if (!tipActive) return;
    tipActive = 0;
    tipPending.slot = -1;
    dont = tipId[0] && SendMessageW(tipCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
    if (dont) {
        WCHAR dir[MAX_PATH], *q;
        wcscpy(dir, iniPath); q = wcsrchr(dir, L'\\'); if (q) { *q = 0; CreateDirectoryW(dir, NULL); }
        WritePrivateProfileStringW(L"tips", tipId, L"1", iniPath);
    }
    ShowWindow(tipWnd, SW_HIDE);
    b_puts(&ev, "\"tip_id\":"); b_jstrw(&ev, tipId);
    b_printf(&ev, ",\"closed\":\"%s\",\"dont_show\":%s", how == 1 ? "ok" : how == 2 ? "dismissed" : "interrupted", dont ? "true" : "false");
    emit_event("tip", ev.s);
    b_printf(&res, "{\"shown\":true,%s}", ev.s);
    pending_ok(&p, res.s);
    free(ev.s); free(res.s);
    if (how) huge_resume();
}

static void tip_show(const WCHAR *text, const WCHAR *title, const WCHAR *id, const Pending *pending) {
    WCHAR cid[128];
    wcsncpy(cid, id ? id : L"", 127); cid[127] = 0;
    tip_id_clean(cid);
    if (tip_suppressed(cid)) {
        if (pending) { Pending p = *pending; pending_ok(&p, "{\"shown\":false,\"suppressed\":true}"); }
        return;
    }
    tip_close(0);
    say_finish("interrupted");
    ask_hide();
    choose_dismiss();
    huge_suspend();
    unescape(tipText, text, 2048);
    unescape(tipTitle, title ? title : L"", 256);
    wcscpy(tipId, cid);
    if (pending) tipPending = *pending;
    SendMessageW(tipCheck, BM_SETCHECK, BST_UNCHECKED, 0);
    ShowWindow(tipCheck, tipId[0] ? SW_SHOW : SW_HIDE);
    tipW = balloon_width() + px(34);
    tipContentH = tip_layout(0);
    tip_apply_geometry();
    tipActive = 1;
    ShowWindow(tipWnd, SW_SHOW);
    SetForegroundWindow(tipWnd);
    SetFocus(tipOk);
    { int a = find_anim("Alert"); if (a < 0) a = find_anim("GetAttention"); if (a >= 0) request(a); }
}

static void tip_paint_content(HDC dc) {
    ss_draw(dc, PAD - px(2), tipG.bodyTop + PAD - px(1), px(26), bulb_fn);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, bal.fg);
    if (tipTitle[0]) { SelectObject(dc, balBold); DrawTextW(dc, tipTitle, -1, &tipTitleRc, DT_WORDBREAK | DT_NOPREFIX); }
    SelectObject(dc, balFont);
    DrawTextW(dc, tipText, -1, &tipTextRc, DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
}

static LRESULT CALLBACK tip_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: paint_region_balloon(h, &tipG, tip_paint_content); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
        SetBkColor((HDC)wp, bal.bg); SetTextColor((HDC)wp, bal.fg);
        return (LRESULT)bgBrush;
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) tip_close(1);
        else if (LOWORD(wp) == IDCANCEL) tip_close(2);
        return 0;
    case WM_RBUTTONUP: tip_close(2); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* ---------------------------------------------------------------- the huge balloon ("code mode") */
/* Deliberately unrealistic: a terminal-sized (cols x rows) yellow balloon with the tail, for long
 * agent output. A read-only multi-line EDIT does the work: scrolling, mouse wheel, selection,
 * Ctrl+C / Ctrl+A, the Copy context menu. Text can be streamed in (append). Resizable from the
 * edges away from the tail; it re-anchors over Chippy when the resize ends. */
static HWND hugeWnd, hugeEdit;
static BalloonGeom hugeG;
static HFONT monoFont;
static int hugeCols = 100, hugeRows = 30, hugeMono = 1, hugeDefault = 0, hugeSuspended = 0, hugeUserW, hugeUserH;
#define HUGE_TOP px(16)

static void huge_fonts(void) {
    if (!monoFont)
        monoFont = CreateFontW(MulDiv(-12, g_dpi, 96), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                               CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    SendMessageW(hugeEdit, WM_SETFONT, (WPARAM)(hugeMono ? monoFont : balFont), TRUE);
}

static void huge_tip_x(void) {   /* re-aim the tail at Chippy for the current window position */
    RECT r;
    int tipSX;
    GetWindowRect(hwnd, &r);
    tipSX = r.left + (r.right - r.left) * 45 / 100;
    hugeG.tipX = tipSX - hugeG.x;
    if (hugeG.tipX < RADIUS + TAILW) hugeG.tipX = RADIUS + TAILW;
    if (hugeG.tipX > hugeG.w - RADIUS) hugeG.tipX = hugeG.w - RADIUS;
}

static void huge_layout_children(void) {
    MoveWindow(hugeEdit, PAD, hugeG.bodyTop + HUGE_TOP, hugeG.w - 2 * PAD, hugeG.bodyH - HUGE_TOP - PAD, TRUE);
    SetWindowRgn(hugeWnd, balloon_rgn(&hugeG), TRUE);
    InvalidateRect(hugeWnd, NULL, TRUE);
}

static void huge_apply(void) {
    int w, bodyH;
    RECT work;
    MONITORINFO mi;
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    work = mi.rcWork;
    if (hugeUserW) { w = hugeUserW; bodyH = hugeUserH; }
    else {
        HDC dc = GetDC(NULL);
        TEXTMETRICW tm;
        SelectObject(dc, hugeMono ? monoFont : balFont);
        GetTextMetricsW(dc, &tm);
        ReleaseDC(NULL, dc);
        w = hugeCols * tm.tmAveCharWidth + GetSystemMetrics(SM_CXVSCROLL) + 2 * PAD + px(10);
        bodyH = hugeRows * tm.tmHeight + HUGE_TOP + PAD + px(6);
    }
    if (w > work.right - work.left - px(16)) w = work.right - work.left - px(16);
    if (bodyH > work.bottom - work.top - TAIL - px(16)) bodyH = work.bottom - work.top - TAIL - px(16);
    balloon_place(w, bodyH, &hugeG);
    SetWindowPos(hugeWnd, HWND_TOPMOST, hugeG.x, hugeG.y, hugeG.w, hugeG.h, SWP_NOACTIVATE);
    huge_layout_children();
}

static int huge_visible(void) { return hugeWnd && IsWindowVisible(hugeWnd); }

static void huge_show(void) {
    hugeSuspended = 0;
    if (!huge_visible()) {
        huge_apply();
        ShowWindow(hugeWnd, SW_SHOWNOACTIVATE);
    }
}

static void huge_hide(void) {
    hugeSuspended = 0;
    if (huge_visible()) { ShowWindow(hugeWnd, SW_HIDE); emit_event("dismissed", "\"balloon\":\"huge\""); }
}
static void huge_suspend(void) { if (huge_visible()) { ShowWindow(hugeWnd, SW_HIDE); hugeSuspended = 1; } }
static void huge_resume(void) { if (hugeSuspended) huge_show(); }

/* set or append text (\n -> \r\n for the EDIT); keeps the reader's place unless at the bottom */
/* without WS_VSCROLL the EDIT control ignores the mouse wheel: scroll it ourselves (3 lines a notch, or the
   user's setting), everything else goes to the control's own procedure */
static WNDPROC hugeEditProc;
static int huge_visible_lines_of(HWND e);
static LRESULT CALLBACK huge_edit_sub(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_MOUSEWHEEL) {
        static int acc;
        UINT per = 3; SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &per, 0);
        acc += GET_WHEEL_DELTA_WPARAM(w);
        if (per == WHEEL_PAGESCROLL) per = (UINT)huge_visible_lines_of(h);
        while (acc >= WHEEL_DELTA) { SendMessageW(h, EM_LINESCROLL, 0, -(LPARAM)per); acc -= WHEEL_DELTA; }
        while (acc <= -WHEEL_DELTA) { SendMessageW(h, EM_LINESCROLL, 0, (LPARAM)per); acc += WHEEL_DELTA; }
        return 0;
    }
    return CallWindowProcW(hugeEditProc, h, m, w, l);
}

/* lines that fit in the huge balloon's text box (no scrollbar to ask, so from its height and font) */
static int huge_visible_lines_of(HWND e) {
    RECT rc; TEXTMETRICW tm; HDC dc = GetDC(e);
    HFONT old = (HFONT)SelectObject(dc, (HFONT)SendMessageW(e, WM_GETFONT, 0, 0));
    GetTextMetricsW(dc, &tm); SelectObject(dc, old); ReleaseDC(e, dc);
    GetClientRect(e, &rc);
    return tm.tmHeight > 0 ? (rc.bottom - rc.top) / tm.tmHeight : 1;
}
static int huge_visible_lines(void) { return huge_visible_lines_of(hugeEdit); }

static int huge_text(const WCHAR *t, int append) {
    int n = (int)wcslen(t), i, k = 0, len;
    WCHAR *buf = (WCHAR *)malloc((2 * n + 1) * sizeof(WCHAR));
    SCROLLINFO si;
    int atBottom, first;
    for (i = 0; i < n; i++) {
        if (t[i] == L'\n' && (i == 0 || t[i - 1] != L'\r')) buf[k++] = L'\r';
        buf[k++] = t[i];
    }
    buf[k] = 0;
    (void)si;
    first = (int)SendMessageW(hugeEdit, EM_GETFIRSTVISIBLELINE, 0, 0);
    atBottom = !append || first + huge_visible_lines() >= (int)SendMessageW(hugeEdit, EM_GETLINECOUNT, 0, 0) - 1;
    if (!append) SetWindowTextW(hugeEdit, buf);
    else {
        DWORD s0, s1;
        SendMessageW(hugeEdit, EM_GETSEL, (WPARAM)&s0, (LPARAM)&s1);
        len = GetWindowTextLengthW(hugeEdit);
        SendMessageW(hugeEdit, EM_SETSEL, len, len);
        SendMessageW(hugeEdit, EM_REPLACESEL, FALSE, (LPARAM)buf);
        if (!atBottom) {
            SendMessageW(hugeEdit, EM_SETSEL, s0, s1);
            SendMessageW(hugeEdit, EM_LINESCROLL, 0, first - (int)SendMessageW(hugeEdit, EM_GETFIRSTVISIBLELINE, 0, 0));
        }
    }
    if (atBottom) SendMessageW(hugeEdit, EM_LINESCROLL, 0, (LPARAM)SendMessageW(hugeEdit, EM_GETLINECOUNT, 0, 0));
    free(buf);
    return GetWindowTextLengthW(hugeEdit);
}

static void huge_paint_content(HDC dc) {
    RECT x = {hugeG.w - PAD - px(12), hugeG.bodyTop + px(2), hugeG.w - PAD + px(2), hugeG.bodyTop + HUGE_TOP};
    SelectObject(dc, balBold);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, bal.fg);
    DrawTextW(dc, L"\x00D7", 1, &x, DT_CENTER | DT_VCENTER | DT_SINGLELINE);      /* close */
}

static LRESULT CALLBACK huge_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: paint_region_balloon(h, &hugeG, huge_paint_content); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_CTLCOLORSTATIC:                       /* a read-only EDIT asks with this one */
    case WM_CTLCOLOREDIT:
        SetBkColor((HDC)wp, bal.bg); SetTextColor((HDC)wp, bal.fg);
        return (LRESULT)bgBrush;
    case WM_NCHITTEST: {
        POINT pt = {(short)LOWORD(lp), (short)HIWORD(lp)};
        int e = px(6), top, bottom;
        ScreenToClient(h, &pt);
        top = hugeG.bodyTop; bottom = hugeG.bodyTop + hugeG.bodyH;
        if (pt.y >= top && pt.y < bottom) {
            int l = pt.x < e, r = pt.x >= hugeG.w - e;
            int t = !hugeG.below && pt.y < top + e, b = hugeG.below && pt.y >= bottom - e;  /* not the tail's side */
            if (t && l) return HTTOPLEFT;
            if (t && r) return HTTOPRIGHT;
            if (b && l) return HTBOTTOMLEFT;
            if (b && r) return HTBOTTOMRIGHT;
            if (t) return HTTOP;
            if (b) return HTBOTTOM;
            if (l) return HTLEFT;
            if (r) return HTRIGHT;
        }
        return HTCLIENT;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        mm->ptMinTrackSize.x = px(220); mm->ptMinTrackSize.y = px(120) + TAIL;
        return 0;
    }
    case WM_SIZE:
        if (huge_visible() && hugeG.w) {        /* live resize: reshape in place */
            RECT r;
            GetWindowRect(h, &r);
            hugeG.x = r.left; hugeG.y = r.top; hugeG.w = r.right - r.left; hugeG.h = r.bottom - r.top;
            hugeG.bodyH = hugeG.h - TAIL;
            hugeG.bodyTop = hugeG.below ? TAIL : 0;
            huge_tip_x();
            huge_layout_children();
        }
        return 0;
    case WM_EXITSIZEMOVE:
        hugeUserW = hugeG.w; hugeUserH = hugeG.bodyH;
        huge_apply();                             /* re-anchor over Chippy */
        return 0;
    case WM_LBUTTONUP: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        if (x >= hugeG.w - PAD - px(14) && y >= hugeG.bodyTop && y < hugeG.bodyTop + HUGE_TOP) huge_hide();
        return 0;
    }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* Ctrl+A / Esc in the huge balloon's text (called from the message loop) */
static int huge_key(MSG *m) {
    if (m->hwnd != hugeEdit || m->message != WM_KEYDOWN) return 0;
    if (m->wParam == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)) { SendMessageW(hugeEdit, EM_SETSEL, 0, -1); return 1; }
    if (m->wParam == VK_ESCAPE) { huge_hide(); return 1; }
    return 0;
}

static void tiphuge_create(HINSTANCE inst) {
    WNDCLASSW wc;
    ZeroMemory(&wc, sizeof wc);
    wc.hInstance = inst; wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpfnWndProc = tip_proc; wc.lpszClassName = L"ChippyTipBalloon";
    RegisterClassW(&wc);
    tipWnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, L"Chippy",
                             WS_POPUP | WS_CLIPCHILDREN, 0, 0, px(200), px(100), hwnd, NULL, inst, NULL);
    tipCheck = CreateWindowExW(0, L"BUTTON", L"&Don't show me this tip again", WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX,
                               0, 0, 10, 10, tipWnd, (HMENU)ID_TIPCHECK, inst, NULL);
    tipOk = CreateWindowExW(0, L"BUTTON", L"OK", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON | BS_FLAT,
                            0, 0, 10, 10, tipWnd, (HMENU)IDOK, inst, NULL);
    SendMessageW(tipCheck, WM_SETFONT, (WPARAM)balFont, 0);
    SendMessageW(tipOk, WM_SETFONT, (WPARAM)balFont, 0);

    wc.lpfnWndProc = huge_proc; wc.lpszClassName = L"ChippyHugeBalloon";
    RegisterClassW(&wc);
    hugeWnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, L"Chippy",
                              WS_POPUP | WS_CLIPCHILDREN, 0, 0, px(400), px(300), hwnd, NULL, inst, NULL);
    /* no scrollbar on purpose: the mouse wheel, PgUp/PgDn and the arrow keys still scroll */
    hugeEdit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_NOHIDESEL,
                               0, 0, 10, 10, hugeWnd, NULL, inst, NULL);
    SendMessageW(hugeEdit, EM_SETLIMITTEXT, 64 * 1024 * 1024, 0);
    hugeEditProc = (WNDPROC)SetWindowLongPtrW(hugeEdit, GWLP_WNDPROC, (LONG_PTR)huge_edit_sub);
    huge_fonts();
}

/* ---------------------------------------------------------------- UI */
#define ID_QUIT 1
#define ID_MUTE 2
#define ID_ASK 3
#define ID_RANDOM 4
#define ID_STEREONET 5   /* Mistereo only: use her as a pocket stereonet */
#define ID_ANALYSER 6    /* Chip only: his analyser, a scope over the screen */
#define ID_SCALE 10      /* 11..14 */
#define ID_IDLE 20       /* 20..22 */
#define ID_SAY 30        /* 30..49 */
#define ID_CHAROPEN 59
#define ID_CHAR 60       /* 60..75 */
#define ID_ANIM 1000

/* the "Say something" menu: one of each balloon. %s = the character's name */
enum { EX_SAY, EX_ASK, EX_TIP };
typedef struct { int kind; const WCHAR *label, *text, *opts[4], *replies[4]; } Example;
static const Example examples[] = {
    {EX_ASK, L"It looks like you're looking for a drill hole...", L"It looks like you're looking for a drill hole. Would you like help?",
     {L"Get help finding the drill hole", L"Just look for it without help", L"Don't show me this tip again"},
     {L"Try the collar table. It's always in the collar table.", L"Good luck! I'll be right here if you need me.", L"Okay. I'll show it again tomorrow."}},
    {EX_ASK, L"It looks like you're logging core...", L"It looks like you're logging core. Shall I guess the lithology?",
     {L"Yes, guess", L"No, I know what it is"},
     {L"Hmm... altered something. Probably.", L"Fine. I'll just watch, then."}},
    {EX_SAY, L"It looks like you're writing a letter.", L"It looks like you're writing a letter. I'll be over here if you need me."},
    {EX_SAY, L"Hi! I'm %s...", L"Hi! I'm %s, your desk assistant. Drag me anywhere, click me to ask a question, or right-click me for animations, characters and sizes."},
    {EX_TIP, L"Did you know?", L"Right-click me to pick an animation, press C to switch characters, or press Space and I'll do something."},
    {0, NULL}
};

static void char_display(WCHAR *out, int cap) {
    char n[64];
    strncpy(n, charDisplay[0] ? charDisplay : charName, 63); n[63] = 0;
    if (!charDisplay[0] && n[0] >= 'a' && n[0] <= 'z') n[0] -= 32;
    MultiByteToWideChar(CP_UTF8, 0, n, -1, out, cap);
}

static void run_example(int i) {
    const Example *e = &examples[i];
    WCHAR name[64], text[512], *opts[4];
    int n = 0;
    char_display(name, 64);
    _snwprintf(text, 511, e->text, name); text[511] = 0;
    if (e->kind == EX_TIP) { tip_show(text, L"Did you know?", NULL, NULL); return; }
    if (e->kind == EX_SAY) { sayFitNext = 1; say(text, 1); return; }
    while (n < 4 && e->opts[n]) { opts[n] = (WCHAR *)e->opts[n]; chReplies[n] = e->replies[n]; n++; }
    while (n < 8) chReplies[n++] = NULL;
    for (n = 0; n < 4 && e->opts[n]; n++) ;
    choose_show(NULL, 0, 0, text, opts, n);
    chMenu = 1;
}

static int cmp_anim(const void *a, const void *b) {
    return _stricmp(anims[*(const int *)a].name, anims[*(const int *)b].name);
}

static void reposition_balloons(void) {
    say_reposition();
    if (askWnd && IsWindowVisible(askWnd)) ask_apply_geometry();
    if (chActive) choose_apply_geometry();
    if (tipActive) tip_apply_geometry();
    if (huge_visible()) huge_apply();
}

static void chippy_hide(void) {
    int h = find_anim("Hide");
    if (hiddenNow) return;
    hideAfter = 1;
    if (h >= 0) request(h);
    else { hideAfter = 0; hiddenNow = 1; cur = -1; ShowWindow(hwnd, SW_HIDE); }
}

static void chippy_show(void) {
    int s = find_anim("Show");
    if (!hiddenNow) return;
    hiddenNow = 0;
    KillTimer(hwnd, T_FRAME);
    cur = -1;
    draw_cell(-1, -1);
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    if (s >= 0) play(s); else { int r = find_anim("RestPose"); if (r >= 0) play(r); }
}

static int switch_character(const char *path);
static int quietSwitch;   /* a reload for a scale change: not the person picking a character */
static void set_scale(int s) {
    RECT r;
    char want[MAX_PATH], logical[MAX_PATH];
    if (s < 1 || s > 4 || s == scale) return;
    variant_for(manifestPath, s, want);
    if (_stricmp(want, loadedPath)) {   /* the @2x set comes in (or goes): reload the character at the new scale */
        strcpy(logical, manifestPath); scale = s; manifestPath[0] = 0; quietSwitch = 1; switch_character(logical); quietSwitch = 0; return;
    }
    GetWindowRect(hwnd, &r);
    scale = s;
    /* keep the bottom-right corner (where Chippy lives) anchored */
    SetWindowPos(hwnd, NULL, r.right - SW, r.bottom - SH, SW, SH, SWP_NOZORDER | SWP_NOACTIVATE);
    make_dib();
    if (cur >= 0) draw_cell(anims[cur].f[fi].x, anims[cur].f[fi].y);
    else { int r2 = find_anim("RestPose"); if (r2 >= 0) draw_cell(anims[r2].f[0].x, anims[r2].f[0].y); }
    reposition_balloons();
}

static void set_idle(int mode) {
    idleMode = mode;
    if (cur < 0) schedule_idle();          /* re-arm (or cancel) the idle timer now */
}

/* ---------------------------------------------------------------- characters (switch at runtime) */
static int file_exists(const char *p);
static char balDefault[sizeof bal];

/* a usable manifest: first token CHAR, and its atlas (.bmp, same base name) exists */
static int manifest_ok(const char *path) {
    char line[64], bmp[MAX_PATH], *dot;
    FILE *f = fopen(path, "r");
    int ok;
    if (!f) return 0;
    ok = fgets(line, sizeof line, f) && !strncmp(line, "CHAR ", 5);
    fclose(f);
    strncpy(bmp, path, MAX_PATH - 1); bmp[MAX_PATH - 1] = 0;
    if ((dot = strrchr(bmp, '.')) == NULL) return 0;
    strcpy(dot, ".pak");
    if (ok && file_exists(bmp)) return 1;
    strcpy(dot, ".bmp");
    return ok && file_exists(bmp);
}

static void base_name(const char *path, char *out, int cap) {
    const char *b = strrchr(path, '\\'), *b2 = strrchr(path, '/');
    char *dot;
    if (b2 > b) b = b2;
    strncpy(out, b ? b + 1 : path, cap - 1); out[cap - 1] = 0;
    if ((dot = strrchr(out, '.')) != NULL) *dot = 0;
}

static void char_add(const char *path) {
    char full[MAX_PATH];
    int i;
    if (!GetFullPathNameA(path, MAX_PATH, full, NULL) || !manifest_ok(full)) return;
    if (strstr(full, "@2x.")) return;   /* a hi-dpi set of another character, not a character */
    for (i = 0; i < nChars; i++) if (!_stricmp(chars[i].path, full)) return;
    if (nChars >= MAXCHARS) return;
    strcpy(chars[nChars].path, full);
    base_name(full, chars[nChars].name, sizeof chars[nChars].name);
    nChars++;
}

static void add_matching(const char *dir, const char *pattern) {   /* every manifest dir\pattern */
    char q[MAX_PATH], f[MAX_PATH];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    _snprintf(q, MAX_PATH, "%s%s", dir, pattern);
    h = FindFirstFileA(q, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        _snprintf(f, MAX_PATH, "%s%.*s%s", dir, (int)(strrchr(pattern, '\\') ? strrchr(pattern, '\\') - pattern + 1 : 0), pattern, fd.cFileName);
        char_add(f);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

static void chars_discover(void) {   /* <exe>\<sub>\*.txt and <exe>\..\..\<project>\out\*.txt */
    char exedir[MAX_PATH], up[MAX_PATH], q[MAX_PATH], *p;
    WIN32_FIND_DATAA fd;
    HANDLE h;
    int pass;
    GetModuleFileNameA(NULL, exedir, MAX_PATH);
    p = strrchr(exedir, '\\'); if (p) p[1] = 0;
    _snprintf(up, MAX_PATH, "%s..\\..\\", exedir);
    for (pass = 0; pass < 2; pass++) {
        const char *base = pass ? up : exedir;
        _snprintf(q, MAX_PATH, "%s*", base);
        h = FindFirstFileA(q, &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            char pat[MAX_PATH];
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.') continue;
            _snprintf(pat, MAX_PATH, pass ? "%s\\out\\*.txt" : "%s\\*.txt", fd.cFileName);
            add_matching(base, pat);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
}

static void unload_character(void) {
    int i;
    PlaySoundA(NULL, NULL, 0);             /* SND_MEMORY plays straight from our buffers */
    for (i = 0; i < nAnims; i++) free(anims[i].f);
    free(anims); anims = NULL;
    for (i = 0; i < nStates; i++) free(states[i].anims);
    free(states); states = NULL;
    for (i = 0; i < nSounds; i++) free(sounds[i]);
    free(sounds); sounds = NULL;
    if (atlasBase) UnmapViewOfFile(atlasBase);
    if (atlasMap) CloseHandle(atlasMap);
    if (atlasFile != INVALID_HANDLE_VALUE) CloseHandle(atlasFile);
    atlasBase = NULL; atlasMap = NULL; atlasFile = INVALID_HANDLE_VALUE;
    if (pakFile != INVALID_HANDLE_VALUE) CloseHandle(pakFile);
    pakFile = INVALID_HANDLE_VALUE; free(pakOff); pakOff = NULL; free(pakBuf); pakBuf = NULL; pakBufLen = 0;
    free(cellbuf); cellbuf = NULL;
    nCells = 0; cellCur = -1;
    nAnims = nStates = nSounds = 0;
}

static void variant_for(const char *full, int sc, char *out) {   /* <name>@2x.txt beside it, used when the scale is even */
    char v[MAX_PATH], *dot;
    strncpy(out, full, MAX_PATH - 1); out[MAX_PATH - 1] = 0;
    if (sc % 2) return;
    strncpy(v, full, MAX_PATH - 1); v[MAX_PATH - 1] = 0;
    if ((dot = strrchr(v, '.')) == NULL || strlen(v) + 4 >= MAX_PATH) return;
    memmove(dot + 3, dot, strlen(dot) + 1); memcpy(dot, "@2x", 3);
    if (manifest_ok(v)) strcpy(out, v);
}

static void load_character(const char *full) {   /* load + remember; the window is the caller's */
    variant_for(full, scale, loadedPath);
    density = 1; charDisplay[0] = 0;
    load_manifest(loadedPath);
    strncpy(manifestPath, full, MAX_PATH - 1);
    base_name(full, charName, sizeof charName);
    char_add(full);
}

/* swap the character under a running window: keeps the bottom-right corner, size, idle mode, balloons */
static int switch_character(const char *path) {
    char full[MAX_PATH];
    RECT r;
    int s;
    char want[MAX_PATH];
    if (!GetFullPathNameA(path, MAX_PATH, full, NULL) || !manifest_ok(full)) return 0;
    variant_for(full, scale, want);
    if (!_stricmp(full, manifestPath) && !_stricmp(want, loadedPath)) return 1;
    KillTimer(hwnd, T_FRAME); KillTimer(hwnd, T_IDLE); KillTimer(hwnd, T_HOLD);
    say_hide();
    GetWindowRect(hwnd, &r);
    unload_character();
    memcpy(&bal, balDefault, sizeof bal);
    load_character(full);
    DeleteObject(bgBrush); DeleteObject(borderBrush);
    bgBrush = CreateSolidBrush(bal.bg); borderBrush = CreateSolidBrush(bal.border);
    SetWindowPos(hwnd, NULL, r.right - SW, r.bottom - SH, SW, SH, SWP_NOZORDER | SWP_NOACTIVATE);
    make_dib();
    cur = -1; pending = -1; exiting = 0; holding = 0; curIsIdle = 0; hideAfter = 0;
    draw_cell(-1, -1);
    if (!hiddenNow) {
        s = find_anim("Show");
        if (s < 0) s = find_anim("RestPose");
        play(s >= 0 ? s : 0);
    }
    reposition_balloons();
    if (!quietSwitch) settings_save_char();
    return 1;
}

static int find_char(const char *nameOrPath) {
    int i;
    for (i = 0; i < nChars; i++) if (!_stricmp(chars[i].name, nameOrPath) || !_stricmp(chars[i].path, nameOrPath)) return i;
    return -1;
}

static void next_character(void) {
    int i = find_char(manifestPath);
    if (nChars > 1) switch_character(chars[(i + 1) % nChars].path);
}

static void open_character_dialog(void) {
    char file[MAX_PATH] = "";
    OPENFILENAMEA ofn;
    ZeroMemory(&ofn, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = "Character manifest (*.txt)\0*.txt\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = "Open a character (the .txt from acs2sheet.py or Chip's export)";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameA(&ofn) && !switch_character(file))
        MessageBoxA(hwnd, "That isn't a character manifest (its first line must be CHAR, with a .pak or .bmp of sprites beside it).", "chippy", MB_ICONINFORMATION);
}

static const char *stereonet_start(JV *req, const Pending *pending);
static const char *analyser_start(JV *req, const Pending *pending);
static void context_menu(int x, int y) {
    HMENU m = CreatePopupMenu(), sub = CreatePopupMenu(), sc = CreatePopupMenu(), id = CreatePopupMenu(), sy = CreatePopupMenu(), cm = CreatePopupMenu();
    int *order = (int *)malloc(nAnims * sizeof(int)), i, cmd;
    for (i = 0; i < nAnims; i++) order[i] = i;
    qsort(order, nAnims, sizeof(int), cmp_anim);
    for (i = 0; i < nAnims; i++)
        AppendMenuA(sub, MF_STRING | (i && i % 25 == 0 ? MF_MENUBARBREAK : 0), ID_ANIM + order[i], anims[order[i]].name);
    for (i = 1; i <= 4; i++) {
        char t[8]; _snprintf(t, sizeof t, "%dx", i);
        AppendMenuA(sc, MF_STRING | (i == scale ? MF_CHECKED : 0), ID_SCALE + i, t);
    }
    AppendMenuA(id, MF_STRING | (idleMode == IDLE_OFF ? MF_CHECKED : 0), ID_IDLE + IDLE_OFF, "&Off (rest pose only)");
    AppendMenuA(id, MF_STRING | (idleMode == IDLE_NORMAL ? MF_CHECKED : 0), ID_IDLE + IDLE_NORMAL, "&Normal (every 10-30 s)");
    AppendMenuA(id, MF_STRING | (idleMode == IDLE_LIVELY ? MF_CHECKED : 0), ID_IDLE + IDLE_LIVELY, "&Lively (every 5-10 s)");
    for (i = 0; examples[i].label; i++) {
        WCHAR name[64], lab[160];
        char_display(name, 64);
        _snwprintf(lab, 159, examples[i].label, name); lab[159] = 0;
        AppendMenuW(sy, MF_STRING, ID_SAY + i, lab);
    }
    AppendMenuA(m, MF_STRING, ID_ASK, "&What would you like to do?");
    AppendMenuA(m, MF_POPUP, (UINT_PTR)sy, "Say &something");
    AppendMenuA(m, MF_POPUP, (UINT_PTR)sub, "&Animate");
    AppendMenuA(m, MF_STRING, ID_RANDOM, "Do something! (&Space)");
    if (!_stricmp(charName, "stereonet")) AppendMenuA(m, MF_STRING, ID_STEREONET, "Use me as a &stereonet (plot on me)");
    if (!_stricmp(charName, "chip")) AppendMenuA(m, MF_STRING, ID_ANALYSER, "Use my &analyser (a scope on your screen)");
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    {   /* our own characters first, then a separator, then the rest (e.g. converted .ACS ones) */
        static const char *own[] = { "chip", "variogram", "stereonet" };
        int k, pass, any = 0;
        for (pass = 0; pass < 2; pass++) {
            int added = 0;
            for (i = 0; i < nChars; i++) {
                int mine = 0;
                for (k = 0; k < 3; k++) if (!_stricmp(chars[i].name, own[k])) mine = 1;
                if (mine != (pass == 0)) continue;
                if (pass == 1 && !added && any) AppendMenuA(cm, MF_SEPARATOR, 0, NULL);
                AppendMenuA(cm, MF_STRING | (!_stricmp(chars[i].path, manifestPath) ? MF_CHECKED : 0), ID_CHAR + i, chars[i].name);
                added = 1; any = 1;
            }
        }
    }
    AppendMenuA(cm, MF_SEPARATOR, 0, NULL);
    AppendMenuA(cm, MF_STRING, ID_CHAROPEN, "&Other...");
    AppendMenuA(m, MF_POPUP, (UINT_PTR)cm, "&Character (C)");
    AppendMenuA(m, MF_POPUP, (UINT_PTR)id, "&Idle animations");
    AppendMenuA(m, MF_POPUP, (UINT_PTR)sc, "Si&ze");
    AppendMenuA(m, MF_STRING | (muted ? MF_CHECKED : 0), ID_MUTE, "&Mute");
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING, ID_QUIT, "&Quit");
    SetForegroundWindow(hwnd);
    cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, x, y, 0, hwnd, NULL);
    DestroyMenu(m);
    free(order);
    lastUser = GetTickCount();
    if (cmd == ID_QUIT) hide_and_quit();
    else if (cmd == ID_MUTE) { muted = !muted; if (muted) PlaySoundA(NULL, NULL, 0); settings_save(SAVE_MUTE); }
    else if (cmd == ID_ASK) ask_show();
    else if (cmd == ID_RANDOM) request(random_anim());
    else if (cmd == ID_ANALYSER) { const char *e = analyser_start(NULL, NULL); if (e) { WCHAR w[256]; MultiByteToWideChar(CP_UTF8, 0, e, -1, w, 256); say(w, 1); } }
    else if (cmd == ID_STEREONET) { const char *e = stereonet_start(NULL, NULL); if (e) { WCHAR w[256]; MultiByteToWideChar(CP_UTF8, 0, e, -1, w, 256); say(w, 1); } }
    else if (cmd > ID_SCALE && cmd <= ID_SCALE + 4) { set_scale(cmd - ID_SCALE); settings_save(SAVE_SCALE); }
    else if (cmd >= ID_IDLE && cmd <= ID_IDLE + 2) { set_idle(cmd - ID_IDLE); settings_save(SAVE_IDLE); }
    else if (cmd >= ID_SAY && cmd < ID_SAY + 20) run_example(cmd - ID_SAY);
    else if (cmd >= ID_CHAR && cmd < ID_CHAR + nChars) switch_character(chars[cmd - ID_CHAR].path);
    else if (cmd == ID_CHAROPEN) open_character_dialog();
    else if (cmd >= ID_ANIM && cmd < ID_ANIM + nAnims) request(cmd - ID_ANIM);
}

static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    { LRESULT r; if (fitLive && fit_msg(h, msg, wp, lp, &r)) return r; }
    switch (msg) {
    case WM_TIMER:
        if (wp == T_FRAME) step();
        else if (wp == T_IDLE) {
            int a;
            KillTimer(h, T_IDLE);
            if (idleMode == IDLE_OFF || cur >= 0 || hiddenNow) return 0;
            if (chActive) { schedule_idle(); return 0; }          /* waiting for an answer: no snoozing */
            a = pick_idle();
            if (a >= 0) { play(a); curIsIdle = 1; } else schedule_idle();
        }
        else if (wp == T_HOLD) { KillTimer(h, T_HOLD); holding = 0; exiting = 1; step(); }
        else if (wp == T_QUITGUARD) PostQuitMessage(0);
        else if (wp == T_SAYWORD) say_word();
        else if (wp == T_SAYHIDE) say_finish("done");
        else if (wp == T_SAYPAGE) say_next_page();
        else if (wp == T_CHOOSE) choose_dismiss();               /* timed out: index 0 */
        return 0;
    case WM_LBUTTONDOWN: {
        RECT before, after;
        GetWindowRect(h, &before);
        ReleaseCapture();
        SendMessageW(h, WM_NCLBUTTONDOWN, HTCAPTION, 0);   /* returns when the drag (if any) ends */
        GetWindowRect(h, &after);
        if (before.left == after.left && before.top == after.top) {   /* plain click */
            emit_event("clicked", "");
            ask_toggle();
        }
        lastUser = GetTickCount();
        return 0;
    }
    case WM_MOVE:
        reposition_balloons();
        return 0;
    case WM_NCRBUTTONUP:
    case WM_RBUTTONUP: {
        POINT pt; GetCursorPos(&pt);
        context_menu(pt.x, pt.y);
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) hide_and_quit();
        else if (wp == VK_SPACE) { if (sayActive) say_skip(); else request(random_anim()); }
        else if (wp >= '1' && wp <= '4') { set_scale((int)(wp - '0')); settings_save(SAVE_SCALE); }
        else if (wp == 'M') { muted = !muted; if (muted) PlaySoundA(NULL, NULL, 0); settings_save(SAVE_MUTE); }
        else if (wp == 'C') next_character();
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

/* ---------------------------------------------------------------- pipe commands */
static void position_json(Buf *b) {
    RECT r;
    GetWindowRect(hwnd, &r);
    b_printf(b, "{\"x\":%ld,\"y\":%ld,\"w\":%ld,\"h\":%ld}", r.left, r.top, r.right - r.left, r.bottom - r.top);
}

static const char *balloon_state(void) {
    if (chActive) return "choose";
    if (tipActive) return "tip";
    if (askWnd && IsWindowVisible(askWnd)) return "ask";
    if (sayActive) return "say";
    if (huge_visible()) return "huge";
    return "none";
}

static void move_corner(const char *where) {
    RECT r, work;
    MONITORINFO mi;
    int w, h, x, y, m = px(16);
    GetWindowRect(hwnd, &r);
    w = r.right - r.left; h = r.bottom - r.top;
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    work = mi.rcWork;
    x = strstr(where, "left") ? work.left + m : work.right - w - m;
    y = strstr(where, "top") ? work.top + m : work.bottom - h - m;
    SetWindowPos(hwnd, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}


/* ---------------------------------------------------------------- fit: Mr Variogram's live fit, in this window */
/* {"cmd":"fit", "data":[[lag,gamma,pairs],...] or [{"lag","gamma","pairs"},...] | "csv":"path" | "directions":[3 of those],
   "rotation":[az,dip,rake], "structures":1-3, "lock":{nugget, sills, total_sill}}: this window grows (its bottom-right corner
   stays) and shows Mr Variogram drawn live with the data, autofitted; the person drags to adjust and submits (Enter or
   right-click) or closes (Esc). Then the window shrinks back to the character, and the reply: {"submitted":true,"fit":
   {nugget, structures:[{model,sill,range|ranges}], total_sill, experimental, ...}} or {"submitted":false}. One at a time. */
static Pending fitPending = {-1, ""};
static WCHAR fitOut[MAX_PATH], fitCsv[3][MAX_PATH];
static int fitTempCsv, fitNCsv, fitW, fitH;
static RECT fitPrev;                 /* the character's window, to go back to */
static HDC fitDC;
static HBITMAP fitBmp;
static BYTE *fitBits;

static int fit_write_csv(JV *data, const WCHAR *path) {   /* [[lag, gamma, pairs], ...] or [{lag, gamma, pairs}, ...] -> a CSV */
    FILE *f;
    int i;
    if (!data || data->t != J_ARR || data->n < 3 || !(f = _wfopen(path, L"w"))) return 0;
    fprintf(f, "lag,gamma,pairs\n");
    for (i = 0; i < data->n; i++) {
        JV *row = &data->items[i];
        double lag, gam, pairs;
        if (row->t == J_ARR && row->n >= 2) { lag = jnum(&row->items[0], 0); gam = jnum(&row->items[1], 0); pairs = row->n > 2 ? jnum(&row->items[2], 1) : 1; }
        else { lag = jnum(jget(row, "lag"), 0); gam = jnum(jget(row, "gamma"), 0); pairs = jnum(jget(row, "pairs"), 1); }
        fprintf(f, "%.10g,%.10g,%.10g\n", lag, gam, pairs);
    }
    fclose(f);
    return 1;
}

static const char *fitError;   /* set when the renderer failed mid-fit */
static POINT fitPos; static int fitPosPending;   /* where the live window goes, set with its first frame */
static void fit_end(int submittedOk);
static void live_resize(void);
static const char *live_takeover(const Pending *pending);
static void clipboard_utf8(const char *s);

static void fit_present(void) {
    POINT cur, src = {0, 0};
    RECT r;
    SIZE sz;
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    GetCursorPos(&cur); GetWindowRect(hwnd, &r);
    int drawn;
    if ((fitError = live->frame(fitBits, cur.x - r.left, cur.y - r.top, &drawn)) != NULL) { fit_end(0); return; }   /* the GPU went away: give up this fit */
    if (drawn) { sz.cx = fitW; sz.cy = fitH;   /* the first frame also moves and grows the window: no flash of the old picture */
        UpdateLayeredWindow(hwnd, NULL, fitPosPending ? &fitPos : NULL, &sz, fitDC, &src, 0, &bf, ULW_ALPHA); fitPosPending = 0; }
    if (live->poll) { int d = live->poll(); if (d) fit_end(d == 1); }   /* it finished turning back: now it ends */
}


/* The live window only gets the wheel when it has focus, and Windows often refuses focus to a window raised by a
 * background request (the pipe). While a live mode is up, a low-level mouse hook takes wheel events over the window. */
static HHOOK liveWheelHook;
static LRESULT CALLBACK live_wheel_ll(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && wp == WM_MOUSEWHEEL && fitLive && live && live->wheel) {
        MSLLHOOKSTRUCT *m = (MSLLHOOKSTRUCT *)lp; RECT r; GetWindowRect(hwnd, &r);
        if (PtInRect(&r, m->pt)) { live->wheel((short)HIWORD(m->mouseData), GetAsyncKeyState(VK_SHIFT) < 0); return 1; }
    }
    return CallNextHookEx(liveWheelHook, code, wp, lp);
}

static void fit_end(int submittedOk) {   /* back to the character, then the reply */
    Buf r = {0};
    char *json = NULL, *c;
    int fromMenu = fitPending.slot < 0;
    live->end();
    KillTimer(hwnd, T_FITFRAME);
    if (liveWheelHook) { UnhookWindowsHookEx(liveWheelHook); liveWheelHook = NULL; }
    fitLive = 0;
    if (fitBmp) { DeleteObject(fitBmp); fitBmp = NULL; }
    if (fitDC) { DeleteDC(fitDC); fitDC = NULL; }
    SetWindowPos(hwnd, NULL, fitPrev.left, fitPrev.top, fitPrev.right - fitPrev.left, fitPrev.bottom - fitPrev.top, SWP_NOZORDER | SWP_NOACTIVATE);
    make_dib();
    cur = -1; pending = -1; exiting = 0; holding = 0; curIsIdle = 0;
    { int a = find_anim(submittedOk ? "Congratulate" : "RestPose"); if (a < 0) a = find_anim("RestPose"); draw_cell(-1, -1); if (a >= 0) play(a); }
    if (submittedOk) {
        char path8[MAX_PATH * 3];
        DWORD n = 0;
        WideCharToMultiByte(CP_ACP, 0, fitOut, -1, path8, sizeof path8, NULL, NULL);
        json = (char *)readfile(path8, &n);
        if (json) { json = (char *)realloc(json, n + 1); json[n] = 0; }
    }
    if (json) {
        for (c = json; *c; c++) if (*c == '\r' || *c == '\n') *c = ' ';   /* one line on the pipe */
        b_puts(&r, "{\"submitted\":true,\""); b_puts(&r, live->result); b_puts(&r, "\":"); b_puts(&r, json); b_puts(&r, "}");
        if (fromMenu && live == &LIVE_SN) {   /* nobody asked through the pipe: the plot goes to the clipboard, and she says so */
            clipboard_utf8(json);
            say(L"Copied your plot to the clipboard (JSON).", 0);
        }
        free(json);
    } else if (fitError) { b_puts(&r, "{\"submitted\":false,\"error\":"); b_jstr8(&r, fitError); b_puts(&r, "}"); }
    else b_puts(&r, "{\"submitted\":false}");
    fitError = NULL;
    emit_event(live->event, strstr(r.s, "\"submitted\":true") ? "\"submitted\":true" : "\"submitted\":false");
    pending_ok(&fitPending, r.s);
    fitPending.slot = -1;
    free(r.s);
    DeleteFileW(fitOut);
    if (fitTempCsv) { int i; for (i = 0; i < fitNCsv; i++) DeleteFileW(fitCsv[i]); }
}

static int fit_msg(HWND h, UINT msg, WPARAM wp, LPARAM lp, LRESULT *res) {   /* the window's input while a fit is on screen */
    int done = -1;
    *res = 0;
    switch (msg) {
    case WM_TIMER: if (wp != T_FITFRAME) return 0; fit_present(); return 1;
    case WM_NCHITTEST: {
        POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(h, &pt);
        *res = live->hit(pt.x, pt.y) ? HTCLIENT : HTCAPTION;   /* elsewhere: drag the window */
        return 1;
    }
    case WM_SETCURSOR: { int hot = live->hot(); if (!hot) return 0;
        SetCursor(LoadCursor(NULL, live == &LIVE_SN && hot == 1 ? IDC_CROSS : IDC_SIZEALL)); *res = TRUE; return 1; }
    case WM_LBUTTONDOWN: live->down(h, GET_X_LPARAM(lp), GET_Y_LPARAM(lp)); return 1;
    case WM_MOUSEMOVE: live->move(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)); return 1;
    case WM_LBUTTONUP: live->up(); return 1;
    case WM_MOUSEWHEEL: if (!live->wheel) return 0; live->wheel(GET_WHEEL_DELTA_WPARAM(wp), (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT) != 0); return 1;
    case WM_SYSKEYDOWN: case WM_SYSKEYUP: if (live == &LIVE_SN && wp == VK_MENU) return 1; return 0;   /* Alt-click is hers */
    case WM_LBUTTONDBLCLK: case WM_NCLBUTTONDBLCLK: return 1;
    case WM_RBUTTONUP: case WM_NCRBUTTONUP: done = live->menu(h); break;
    case WM_KEYDOWN: done = live->key(wp); break;
    default: return 0;
    }
    if (done == 1) fit_end(1); else if (done == 2) fit_end(0);   /* both: SUBMITTED = 1, CLOSED = 2 */
    else live_resize();   /* its menu may have changed its size */
    return 1;
}

static const char *fit_start(JV *req, const Pending *pending) {   /* NULL, or an error message */
    JV *data = jget(req, "data"), *csv = jget(req, "csv"), *dirs = jget(req, "directions"), *rot = jget(req, "rotation"), *lock = jget(req, "lock");
    WCHAR tmp[MAX_PATH], cmd[6 * MAX_PATH], extra[96] = L"", locks[256] = L"", **argv;
    const char *err;
    int ns = (int)jnum(jget(req, "structures"), 1), i, argc;
    if (fitLive) return "a fit is already open";
    GetTempPathW(MAX_PATH, tmp);
    _snwprintf(fitOut, MAX_PATH, L"%schippy-fit-%lu.json", tmp, GetCurrentProcessId());
    DeleteFileW(fitOut);
    fitTempCsv = 0; fitNCsv = 1;
    if (dirs && dirs->t == J_ARR) {   /* anisotropy: three directional variograms (major, semi-major, minor), data or paths */
        if (dirs->n != 3) return "directions needs three experimental variograms: major, semi-major, minor";
        fitNCsv = 3;
        for (i = 0; i < 3; i++) {
            JV *it = &dirs->items[i];
            if (it->t == J_STR) {
                WCHAR wpath[MAX_PATH];
                MultiByteToWideChar(CP_UTF8, 0, it->str, -1, wpath, MAX_PATH);
                if (!GetFullPathNameW(wpath, MAX_PATH, fitCsv[i], NULL) || GetFileAttributesW(fitCsv[i]) == INVALID_FILE_ATTRIBUTES) return "directions: no such csv";
            } else {
                _snwprintf(fitCsv[i], MAX_PATH, L"%schippy-fit-%lu-%d.csv", tmp, GetCurrentProcessId(), i);
                if (!fit_write_csv(it, fitCsv[i])) return "directions: each needs a csv path or at least 3 [lag, gamma, pairs] rows";
                fitTempCsv = 1;
            }
        }
        if (rot && rot->t == J_ARR && rot->n == 3)
            _snwprintf(extra, 95, L" --rotation %g,%g,%g", jnum(&rot->items[0], 0), jnum(&rot->items[1], 0), jnum(&rot->items[2], 0));
    } else if (csv && csv->t == J_STR) {
        WCHAR wpath[MAX_PATH];
        MultiByteToWideChar(CP_UTF8, 0, csv->str, -1, wpath, MAX_PATH);
        if (!GetFullPathNameW(wpath, MAX_PATH, fitCsv[0], NULL) || GetFileAttributesW(fitCsv[0]) == INVALID_FILE_ATTRIBUTES) return "csv: no such file";
    } else if (data && data->t == J_ARR && data->n >= 3) {
        _snwprintf(fitCsv[0], MAX_PATH, L"%schippy-fit-%lu.csv", tmp, GetCurrentProcessId());
        if (!fit_write_csv(data, fitCsv[0])) return "couldn't write the temporary csv";
        fitTempCsv = 1;
    } else return "fit needs data (a list of [lag, gamma, pairs], at least 3), csv (a path), or directions (three of those)";
    if (lock && lock->t == J_OBJ) {   /* starting locks: it opens with these fixed and the rest fitted; its menu can undo them */
        JV *ln = jget(lock, "nugget"), *ls = jget(lock, "sills"), *lt = jget(lock, "total_sill");
        int n = 0;
        if (lt && lt->t == J_NUM) n += _snwprintf(locks + n, 255 - n, L" --set-total %g", lt->num);   /* nugget + sills fixed; the free parts share it */
        if (ln && ln->t == J_NUM) n += _snwprintf(locks + n, 255 - n, L" --set-nugget %g --lock nugget", ln->num);
        if (ls && ls->t == J_ARR) for (i = 0; i < ls->n && i < 3; i++)
            if (ls->items[i].t == J_NUM) n += _snwprintf(locks + n, 255 - n, L" --set-sill %d=%g --lock %d", i + 1, ls->items[i].num, i + 1);
        if (n) wcsncat(locks, L" --refit", 255 - n);
    }
    if (fitNCsv == 3)   /* the renderer takes the same options as vglive.exe's command line */
        _snwprintf(cmd, 6 * MAX_PATH, L"fit --aniso \"%s\" \"%s\" \"%s\" --out \"%s\" --structures %d%s%s", fitCsv[0], fitCsv[1], fitCsv[2],
                   fitOut, ns < 1 ? 1 : ns > 3 ? 3 : ns, extra, locks);
    else
        _snwprintf(cmd, 6 * MAX_PATH, L"fit --fit \"%s\" --out \"%s\" --structures %d%s", fitCsv[0], fitOut, ns < 1 ? 1 : ns > 3 ? 3 : ns, locks);
    argv = CommandLineToArgvW(cmd, &argc);
    live = &LIVE_FIT;
    err = vg_begin(hwnd, argc - 1, argv + 1);
    LocalFree(argv);
    if (err) { if (fitTempCsv) for (i = 0; i < fitNCsv; i++) DeleteFileW(fitCsv[i]); return err; }
    return live_takeover(pending);
}

static void fit_dib(void) {   /* the live mode's frame buffer, at its size */
    BITMAPINFO bi;
    HDC screen = GetDC(NULL);
    if (fitBmp) { DeleteObject(fitBmp); fitBmp = NULL; }
    if (fitDC) { DeleteDC(fitDC); fitDC = NULL; }
    ZeroMemory(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = fitW; bi.bmiHeader.biHeight = -fitH;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    fitDC = CreateCompatibleDC(screen);
    fitBmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, (void **)&fitBits, NULL, 0);
    SelectObject(fitDC, fitBmp);
    ReleaseDC(NULL, screen);
}
static void live_resize(void) {   /* the live mode changed its size: a new buffer, the bottom-right corner stays */
    int w, h;
    RECT r;
    live->size(&w, &h);
    if (w == fitW && h == fitH) return;
    fitW = w; fitH = h; fit_dib();
    GetWindowRect(hwnd, &r);
    SetWindowPos(hwnd, NULL, r.right - w < 0 ? 0 : r.right - w, r.bottom - h < 0 ? 0 : r.bottom - h, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}
static const char *live_takeover(const Pending *pending) {
    RECT r;
    /* this window becomes the live mode: balloons closed, the sprites paused, bigger (the bottom-right corner stays) */
    say_hide(); ask_hide(); choose_dismiss(); tip_close(0);
    KillTimer(hwnd, T_FRAME); KillTimer(hwnd, T_IDLE); KillTimer(hwnd, T_HOLD);
    GetWindowRect(hwnd, &fitPrev);
    live->size(&fitW, &fitH);
    fit_dib();
    r = fitPrev;
    { int x = r.right - fitW, y = r.bottom - fitH; if (x < 0) x = 0; if (y < 0) y = 0;
      fitPos.x = x; fitPos.y = y; fitPosPending = 1; }   /* fit_present moves and grows it with the first frame */
    fitLive = 1;
    if (pending) fitPending = *pending; else fitPending.slot = -1;
    fit_present();
    if (!fitLive) return NULL;   /* the first frame failed: fit_end has replied already */
    SetForegroundWindow(hwnd);   /* so Enter and Esc reach it */
    SetTimer(hwnd, T_FITFRAME, 16, NULL);
    if (!liveWheelHook) liveWheelHook = SetWindowsHookExW(WH_MOUSE_LL, live_wheel_ll, GetModuleHandleW(NULL), 0);
    return NULL;
}

static void clipboard_utf8(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    HGLOBAL g;
    if (n <= 0 || !OpenClipboard(hwnd)) return;
    EmptyClipboard();
    if ((g = GlobalAlloc(GMEM_MOVEABLE, n * sizeof(WCHAR))) != NULL) {
        MultiByteToWideChar(CP_UTF8, 0, s, -1, (WCHAR *)GlobalLock(g), n); GlobalUnlock(g);
        if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g);
    }
    CloseClipboard();
}

/* Mistereo's tool mode: this window becomes a pocket stereonet. req: lines [[trend, plunge], ...] or [{trend, plunge}],
   planes [[dip direction, dip], ...] or [{dip_direction, dip}], size small|medium|large (or 0-2). NULL, or what's wrong. */
/* ---------------------------------------------------------------- Chip's analyser
 * Chip hands over his XRF: he vanishes, and the scope appears where he stood (its own window, ../chip/analyser/scope.c).
 * When it closes he comes back; the logged samples go to whoever asked on the pipe, or to the clipboard from the menu. */
static Pending scopePending = {-1, ""};
static void analyser_done(const char *json) {
    Buf r = {0};
    int fromMenu = scopePending.slot < 0;
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    cur = -1; pending = -1; exiting = 0; holding = 0; curIsIdle = 0;
    { int a = find_anim(json ? "Congratulate" : "Show"); if (a < 0) a = find_anim("RestPose"); draw_cell(-1, -1); if (a >= 0) play(a); }
    if (json) {
        b_puts(&r, "{\"submitted\":true,\"analysis\":"); b_puts(&r, json); b_puts(&r, "}");
        if (fromMenu) {
            int n = 0; const char *c = json; while ((c = strstr(c, "\"x\":")) != NULL) { n++; c++; }
            clipboard_utf8(json);
            if (n) { WCHAR w[96]; _snwprintf(w, 96, L"Copied %d sample%s to the clipboard (JSON).", n, n == 1 ? L"" : L"s"); say(w, 0); }
        }
    } else b_puts(&r, "{\"submitted\":false}");
    emit_event("analyser", json ? "\"submitted\":true" : "\"submitted\":false");
    pending_ok(&scopePending, r.s);
    scopePending.slot = -1;
    free(r.s);
}
static const char *analyser_start(JV *req, const Pending *pending) {
    RECT r; (void)req;
    if (_stricmp(charName, "chip")) return "the analyser is Chip's (switch character to chip first)";
    if (scope_active()) return "the analyser is already open";
    if (fitLive) return "close the open tool first";
    GetWindowRect(hwnd, &r);
    if (pending) scopePending = *pending; else scopePending.slot = -1;
    ShowWindow(hwnd, SW_HIDE);   /* he hands it over: the scope takes his place */
    /* its size follows Chippy's scale: 1.5 screen pixels per layout unit per scale step (the scope multiplies by the DPI factor) */
    if (!scope_open(GetModuleHandleW(NULL), r.right, r.bottom, 1.5f * scale / (g_dpi / 96.f), analyser_done)) {
        ShowWindow(hwnd, SW_SHOWNOACTIVATE); scopePending.slot = -1; return "the analyser couldn't open";
    }
    return NULL;
}

static const char *stereonet_start(JV *req, const Pending *pending) {
    static WCHAR cmd[32768];
    WCHAR tmp[MAX_PATH], **argv;
    JV *lines = req ? jget(req, "lines") : NULL, *planes = req ? jget(req, "planes") : NULL, *size = req ? jget(req, "size") : NULL;
    const char *err;
    int n, i, argc, k;
    if (fitLive) return "a live window is already open (a fit or a stereonet)";
    if (_stricmp(charName, "stereonet")) return "the stereonet tool needs Mistereo (switch character to stereonet first)";
    GetTempPathW(MAX_PATH, tmp);
    _snwprintf(fitOut, MAX_PATH, L"%schippy-stereonet-%lu.json", tmp, GetCurrentProcessId());
    DeleteFileW(fitOut);
    n = _snwprintf(cmd, 32767, L"stereonet --out \"%s\"", fitOut);
    k = !size ? 1 : size->t == J_NUM ? (int)size->num : size->t == J_STR ? (!_stricmp(size->str, "small") ? 0 : !_stricmp(size->str, "large") ? 2 : 1) : 1;
    n += _snwprintf(cmd + n, 32767 - n, L" --size %d --scale %d", k < 0 ? 0 : k > 2 ? 2 : k, scale);   /* her current size: the tool grows from it */
    if (cur >= 0) {   /* the frame she's showing: the turn into the tool starts from it */
        WCHAR an[64]; MultiByteToWideChar(CP_UTF8, 0, anims[cur].name, -1, an, 64);
        n += _snwprintf(cmd + n, 32767 - n, L" --from \"%s\" %d", an, fi);
    }
    for (k = 0; k < 2; k++) {
        JV *arr = k ? planes : lines;
        if (!arr) continue;
        if (arr->t != J_ARR) return k ? "planes must be a list" : "lines must be a list";
        for (i = 0; i < arr->n && n < 32000; i++) {
            JV *it = &arr->items[i];
            double a, b;
            if (it->t == J_ARR && it->n >= 2) { a = jnum(&it->items[0], -999); b = jnum(&it->items[1], -999); }
            else if (it->t == J_OBJ) { a = jnum(jget(it, k ? "dip_direction" : "trend"), -999); b = jnum(jget(it, k ? "dip" : "plunge"), -999); }
            else return k ? "each plane: [dip direction, dip] or {dip_direction, dip}" : "each line: [trend, plunge] or {trend, plunge}";
            if (a < -360 || b < 0 || b > 90) return k ? "a plane's dip must be 0-90" : "a line's plunge must be 0-90";
            n += _snwprintf(cmd + n, 32767 - n, L" --%s %g,%g", k ? L"plane" : L"line", a, b);
        }
    }
    argv = CommandLineToArgvW(cmd, &argc);
    live = &LIVE_SN;
    err = sn_begin(hwnd, argc - 1, argv + 1);
    LocalFree(argv);
    if (err) return err;
    fitTempCsv = 0; fitNCsv = 0;
    return live_takeover(pending);
}

static void pipe_command(int slot, const char *line) {
    JV req;
    JV *c;
    char id[64] = "null", cmd[32] = "";
    Buf res = {0};
    const char *err = NULL;
    if (!jp_val(line, &req, 0) || req.t != J_OBJ) {
        reply_line(slot, "null", 0, "not a JSON object");
        jv_free(&req);
        return;
    }
    if ((c = jget(&req, "id")) != NULL && c->raw1 - c->raw0 < 63) {
        memcpy(id, c->raw0, c->raw1 - c->raw0); id[c->raw1 - c->raw0] = 0;
    }
    if ((c = jget(&req, "cmd")) != NULL && c->t == J_STR) strncpy(cmd, c->str, sizeof cmd - 1);

    if (!strcmp(cmd, "status") || !strcmp(cmd, "hello")) {
        int i;
        b_printf(&res, "{\"pid\":%lu,\"pipe\":", GetCurrentProcessId()); b_jstrw(&res, pipeName);
        b_puts(&res, ",\"character\":"); b_jstr8(&res, charName);
        b_puts(&res, ",\"characters\":[");
        for (i = 0; i < nChars; i++) { if (i) b_puts(&res, ","); b_jstr8(&res, chars[i].name); }
        b_puts(&res, "]");
        b_puts(&res, ",\"animations\":[");
        for (i = 0; i < nAnims; i++) { if (i) b_puts(&res, ","); b_jstr8(&res, anims[i].name); }
        b_printf(&res, "],\"idle\":\"%s\",\"visible\":%s,\"position\":", idleNames[idleMode], hiddenNow ? "false" : "true");
        position_json(&res);
        b_puts(&res, ",\"playing\":");
        if (cur >= 0) b_jstr8(&res, anims[cur].name); else b_puts(&res, "null");
        b_printf(&res, ",\"balloon\":\"%s\",\"scale\":%d,\"density\":%d,\"muted\":%s", balloon_state(), scale, density, muted ? "true" : "false");
        b_printf(&res, ",\"balloon_settings\":{\"mode\":\"%s\",\"cols\":%d,\"rows\":%d,\"mono\":%s,\"lines\":%d},\"huge_length\":%d}",
                 hugeDefault ? "huge" : "classic", hugeCols, hugeRows, hugeMono ? "true" : "false", lines_per_page(), GetWindowTextLengthW(hugeEdit));
    } else if (!strcmp(cmd, "say") || !strcmp(cmd, "stream")) {
        static WCHAR text[65536];
        char anim[MAXNAME] = "";
        JV *a = jget(&req, "animation"), *md = jget(&req, "mode"), *mono = jget(&req, "mono"), *wt = jget(&req, "wait");
        int stream = !strcmp(cmd, "stream");
        int huge = stream || (md && md->t == J_STR ? !_stricmp(md->str, "huge") : hugeDefault);
        if (!jstrw(jget(&req, "text"), text, 65536) || (!text[0] && !stream && !jnum(jget(&req, "append"), 0))) err = "say needs text";
        else if (a && a->t == J_STR && find_anim(a->str) < 0) err = "no such animation";
        else if (huge) {
            int len;
            if (mono && mono->t == J_BOOL && (int)mono->num != hugeMono) { hugeMono = (int)mono->num; huge_fonts(); hugeUserW = 0; if (huge_visible()) huge_apply(); }
            say_finish("interrupted"); ask_hide(); choose_dismiss(); tip_close(0);
            len = huge_text(text, stream || jnum(jget(&req, "append"), 0));
            huge_show();
            if (a && a->t == J_STR) request(find_anim(a->str));
            b_printf(&res, "{\"mode\":\"huge\",\"length\":%d}", len);
        } else {
            Pending p;
            int wait = !(wt && wt->t == J_BOOL && !wt->num);
            if (a && a->t == J_STR) strncpy(anim, a->str, MAXNAME - 1);
            p.slot = slot; strcpy(p.id, id);
            say_ex(text, !anim[0], wait ? &p : NULL);
            if (anim[0]) request(find_anim(anim));
            if (wait) { jv_free(&req); return; }     /* replies after the last page */
            b_printf(&res, "{\"shown\":true,\"pages\":%d}", npages());
        }
    } else if (!strcmp(cmd, "tip")) {
        WCHAR text[2048], title[256], tid[128];
        Pending p;
        if (!jstrw(jget(&req, "text"), text, 2048) || !text[0]) err = "tip needs text";
        else {
            jstrw(jget(&req, "title"), title, 256);
            /* tip_id, not id: "id" is the request's own (the reply echoes it) */
            if (!jstrw(jget(&req, "tip_id"), tid, 128)) { JV *n = jget(&req, "tip_id"); if (n && n->t == J_NUM) _snwprintf(tid, 128, L"%g", n->num); }
            p.slot = slot; strcpy(p.id, id);
            tip_show(text, title, tid, &p);
            jv_free(&req);
            return;                                  /* replies when OK / closed (or at once if suppressed) */
        }
    } else if (!strcmp(cmd, "balloon")) {
        JV *md = jget(&req, "mode"), *cols = jget(&req, "cols"), *rows = jget(&req, "rows"), *mono = jget(&req, "mono"), *ln = jget(&req, "lines");
        if (md && md->t == J_STR) hugeDefault = !_stricmp(md->str, "huge");
        if (cols && cols->t == J_NUM && cols->num >= 20) { hugeCols = (int)cols->num; hugeUserW = 0; }
        if (rows && rows->t == J_NUM && rows->num >= 3) { hugeRows = (int)rows->num; hugeUserW = 0; }
        if (mono && mono->t == J_BOOL) { hugeMono = (int)mono->num; huge_fonts(); hugeUserW = 0; }
        if (ln && ln->t == J_NUM) pageLines = (int)ln->num;
        if (huge_visible()) huge_apply();
        b_printf(&res, "{\"mode\":\"%s\",\"cols\":%d,\"rows\":%d,\"mono\":%s,\"lines\":%d}",
                 hugeDefault ? "huge" : "classic", hugeCols, hugeRows, hugeMono ? "true" : "false", lines_per_page());
    } else if (!strcmp(cmd, "close")) {
        say_finish("closed"); ask_hide(); choose_dismiss(); tip_close(2); huge_hide();
        b_puts(&res, "{}");
    } else if (!strcmp(cmd, "choose")) {
        static WCHAR q[2048], optbuf[MAXROWS][300];
        WCHAR *opts[MAXROWS];
        JV *o = jget(&req, "options"), *cancel = jget(&req, "cancel");
        int i, n = 0, flags = 0;
        if (!jstrw(jget(&req, "question"), q, 2048)) err = "choose needs question";
        else if (!o || o->t != J_ARR || !o->n) err = "choose needs options (a list of strings)";
        else {
            Pending p;
            for (i = 0; i < o->n && n < MAXROWS - 1; i++)
                if (jstrw(&o->items[i], optbuf[n], 300)) { opts[n] = optbuf[n]; n++; }
            if (jnum(jget(&req, "input"), 0)) flags |= 1;
            if (cancel && cancel->t == J_BOOL && !cancel->num) flags |= 2;
            p.slot = slot; strcpy(p.id, id);
            choose_show(&p, flags, (int)jnum(jget(&req, "timeout"), 0), q, opts, n);
            jv_free(&req);
            return;                                  /* replies when the person picks / dismisses */
        }
    } else if (!strcmp(cmd, "ask")) {
        WCHAR prompt[512];
        Pending p;
        JV *wt = jget(&req, "wait");
        if (wt && wt->t == J_BOOL && !wt->num) {     /* just open the person's own search balloon */
            ask_show();
            reply_line(slot, id, 1, "{\"opened\":true}");
            jv_free(&req);
            return;
        }
        jstrw(jget(&req, "prompt"), prompt, 512);
        p.slot = slot; strcpy(p.id, id);
        ask_open(prompt[0] ? prompt : NULL, &p);
        jv_free(&req);
        return;                                      /* replies with {text} on Search, or dismissed */
    } else if (!strcmp(cmd, "animate")) {
        JV *nm = jget(&req, "name");
        int a = nm && nm->t == J_STR ? find_anim(nm->str) : -1;
        if (a < 0) err = "no such animation (status lists them)";
        else { request(a); b_puts(&res, "{\"name\":"); b_jstr8(&res, anims[a].name); b_puts(&res, "}"); }
    } else if (!strcmp(cmd, "stop")) {
        int r = find_anim("RestPose");
        if (r >= 0) request(r);
        b_puts(&res, "{}");
    } else if (!strcmp(cmd, "idle")) {
        JV *m = jget(&req, "mode");
        if (!m || m->t != J_STR) err = "idle needs mode: off, normal or lively";
        else {
            set_idle(!_stricmp(m->str, "off") ? IDLE_OFF : !_stricmp(m->str, "lively") ? IDLE_LIVELY : IDLE_NORMAL);
            b_printf(&res, "{\"idle\":\"%s\"}", idleNames[idleMode]);
        }
    } else if (!strcmp(cmd, "move")) {
        JV *x = jget(&req, "x"), *y = jget(&req, "y");
        if (!x || !y) err = "move needs x and y (screen pixels)";
        else { SetWindowPos(hwnd, NULL, (int)x->num, (int)y->num, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); position_json(&res); }
    } else if (!strcmp(cmd, "character")) {
        JV *nm = jget(&req, "name");
        int i, k = -1;
        if (nm && nm->t == J_STR && nm->str[0]) {
            k = find_char(nm->str);
            if (k < 0) { chars_discover(); k = find_char(nm->str); }   /* a character built since we started: look again */
            if (!switch_character(k >= 0 ? chars[k].path : nm->str)) err = "no such character (a name from \"characters\", or a manifest .txt path)";
        }
        if (!err) {
            b_puts(&res, "{\"character\":"); b_jstr8(&res, charName);
            b_puts(&res, ",\"path\":"); b_jstr8(&res, manifestPath);
            b_puts(&res, ",\"characters\":[");
            for (i = 0; i < nChars; i++) {
                if (i) b_puts(&res, ",");
                b_puts(&res, "{\"name\":"); b_jstr8(&res, chars[i].name);
                b_puts(&res, ",\"path\":"); b_jstr8(&res, chars[i].path); b_puts(&res, "}");
            }
            b_puts(&res, "]}");
        }
    } else if (!strcmp(cmd, "fit")) {
        Pending p;
        p.slot = slot; strcpy(p.id, id);
        if ((err = fit_start(&req, &p)) == NULL) { jv_free(&req); return; }   /* replies when the window closes */
    } else if (!strcmp(cmd, "analyser") || !strcmp(cmd, "analyzer")) {
        Pending p;
        p.slot = slot; strcpy(p.id, id);
        if ((err = analyser_start(&req, &p)) == NULL) { jv_free(&req); return; }   /* replies when the scope closes */
    } else if (!strcmp(cmd, "stereonet")) {
        Pending p;
        p.slot = slot; strcpy(p.id, id);
        if ((err = stereonet_start(&req, &p)) == NULL) { jv_free(&req); return; }   /* replies when the window closes */
    } else if (!strcmp(cmd, "example")) {   /* the "Say something" menu's entries, by index */
        int i = (int)jnum(jget(&req, "index"), -1), n = 0;
        while (examples[n].label) n++;
        if (i < 0 || i >= n) err = "example needs index (0 = the menu's first entry)";
        else { run_example(i); b_printf(&res, "{\"index\":%d}", i); }
    } else if (!strcmp(cmd, "corner")) {
        JV *w = jget(&req, "where");
        move_corner(w && w->t == J_STR ? w->str : "bottom-right");
        position_json(&res);
    } else if (!strcmp(cmd, "hide")) {
        chippy_hide();
        b_puts(&res, "{\"visible\":false}");
    } else if (!strcmp(cmd, "show")) {
        chippy_show();
        b_puts(&res, "{\"visible\":true}");
    } else if (!strcmp(cmd, "subscribe")) {
        JV *e = jget(&req, "events");
        int i, j;
        unsigned mask = 0;
        if (!e) mask = EV_ALL;
        else if (e->t == J_STR) { for (j = 0; evNames[j]; j++) if (!strcmp(e->str, evNames[j])) mask |= 1 << j; }
        else if (e->t == J_ARR) for (i = 0; i < e->n; i++) if (e->items[i].t == J_STR)
            for (j = 0; evNames[j]; j++) if (!strcmp(e->items[i].str, evNames[j])) mask |= 1 << j;
        slots[slot].subs = mask;
        b_puts(&res, "{\"events\":[");
        for (i = 0, j = 0; evNames[i]; i++) if (mask & (1 << i)) { if (j++) b_puts(&res, ","); b_jstr8(&res, evNames[i]); }
        b_puts(&res, "]}");
    } else if (!strcmp(cmd, "quit")) {
        reply_line(slot, id, 1, "{}");
        hide_and_quit();
        jv_free(&req);
        return;
    } else err = cmd[0] ? "unknown cmd" : "missing cmd";

    if (err) reply_line(slot, id, 0, err); else reply_line(slot, id, 1, res.s);
    free(res.s);
    jv_free(&req);
}

/* a client went away: whatever it was waiting for is moot, close it without replying */
static void slot_dropped(int i) {
    if (chActive && chPending.slot == i) { chPending.slot = -1; choose_dismiss(); }
    if (askPending.slot == i) { askPending.slot = -1; if (askWnd && IsWindowVisible(askWnd)) ShowWindow(askWnd, SW_HIDE); }
    if (sayPending.slot == i) sayPending.slot = -1;     /* the balloon keeps talking, nobody to tell */
    if (tipPending.slot == i) tipPending.slot = -1;
    if (fitPending.slot == i) fitPending.slot = -1;          /* the window stays open; nobody to tell */
    if (scopePending.slot == i) scopePending.slot = -1;
}

static int file_exists(const char *p) { return GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES; }

/* ---------------------------------------------------------------- command line as a pipe client */
static void out_text(const char *s) {
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD n;
    if (!h || h == INVALID_HANDLE_VALUE) {      /* a GUI exe from a console: borrow the parent's */
        if (AttachConsole(ATTACH_PARENT_PROCESS))
            h = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    }
    if (!h || h == INVALID_HANDLE_VALUE) return;
    if (GetFileType(h) == FILE_TYPE_CHAR) {
        WCHAR w[4096];
        int k = MultiByteToWideChar(CP_UTF8, 0, s, -1, w, 4096);
        if (k > 0) WriteConsoleW(h, w, k - 1, &n, NULL);
    } else WriteFile(h, s, (DWORD)strlen(s), &n, NULL);
}

static HANDLE spawn_player(const char *manifest) {
    WCHAR exe[MAX_PATH], cmd[3 * MAX_PATH], *p;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    HANDLE h = NULL;
    DWORD t0 = GetTickCount();
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    p = wcsrchr(exe, L'\\');
    if (p) wcscpy(p + 1, L"chippy.exe");      /* chippyc.exe starts its GUI sibling */
    _snwprintf(cmd, 3 * MAX_PATH, L"\"%s\" --new", exe);
    if (manifest[0]) {
        WCHAR mw[MAX_PATH];
        MultiByteToWideChar(CP_ACP, 0, manifest, -1, mw, MAX_PATH);
        wcscat(cmd, L" --char \""); wcscat(cmd, mw); wcscat(cmd, L"\"");
    }
    if (searchDir[0]) { wcscat(cmd, L" --search-dir \""); wcscat(cmd, searchDir); wcscat(cmd, L"\""); }
    ZeroMemory(&si, sizeof si); si.cb = sizeof si;
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, DETACHED_PROCESS, NULL, NULL, &si, &pi)) return NULL;
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    while (!(h = pipe_connect_any()) && GetTickCount() - t0 < 15000) Sleep(150);
    return h;
}

/* runs the command-line requests against a running Chippy; returns the exit code */
static int run_remote(HANDLE h, int wantQuit, int userIdle, const WCHAR *startW, const WCHAR *sayArg, int wantAsk,
                      const WCHAR *chooseQ, WCHAR **opts, int nopts, int chInput, int chNoCancel, int chTimeout, int greet) {
    int id = 0, code = 0, i;
    char *r;
    Buf b;
#define SEND() do { b_puts(&b, "}\n"); r = pipe_call(h, b.s, id); free(b.s); } while (0)
    if (userIdle >= 0) {
        b.s = NULL; b.n = b.cap = 0;
        b_printf(&b, "{\"id\":%d,\"cmd\":\"idle\",\"mode\":\"%s\"", ++id, idleNames[userIdle]); SEND(); free(r);
    }
    if (startW[0] && !sayArg) {
        b.s = NULL; b.n = b.cap = 0;
        b_printf(&b, "{\"id\":%d,\"cmd\":\"animate\",\"name\":", ++id); b_jstrw(&b, startW); SEND();
        if (r && strstr(r, "\"ok\":false")) { out_text(r); out_text("\n"); code = 1; }
        free(r);
    }
    if (sayArg || greet) {
        b.s = NULL; b.n = b.cap = 0;
        b_printf(&b, "{\"id\":%d,\"cmd\":\"say\",\"text\":", ++id);
        b_jstrw(&b, sayArg ? sayArg : L"I'm already here! (Use --new for a second one.)");
        if (startW[0]) { b_puts(&b, ",\"animation\":"); b_jstrw(&b, startW); }
        b_puts(&b, ",\"wait\":false");
        SEND(); free(r);
    }
    if (wantAsk) {
        b.s = NULL; b.n = b.cap = 0;
        b_printf(&b, "{\"id\":%d,\"cmd\":\"ask\",\"wait\":false", ++id); SEND(); free(r);
    }
    if (chooseQ) {
        b.s = NULL; b.n = b.cap = 0;
        b_printf(&b, "{\"id\":%d,\"cmd\":\"choose\",\"question\":", ++id); b_jstrw(&b, chooseQ);
        b_puts(&b, ",\"options\":[");
        for (i = 0; i < nopts; i++) { if (i) b_puts(&b, ","); b_jstrw(&b, opts[i]); }
        b_printf(&b, "],\"input\":%s,\"cancel\":%s,\"timeout\":%d", chInput ? "true" : "false", chNoCancel ? "false" : "true", chTimeout);
        SEND();
        if (!r) out_text("0\t\n");
        else {
            JV v, *res;
            if (jp_val(r, &v, 0) && (res = jget(&v, "result")) != NULL) {
                JV *t = jget(res, "text"), *in = jget(res, "input");
                Buf o = {0};
                code = (int)jnum(jget(res, "index"), 0);
                b_printf(&o, "%d\t%s", code, t && t->t == J_STR ? t->str : "");
                if (in && in->t == J_STR) { b_puts(&o, "\t"); b_puts(&o, in->str); }
                b_puts(&o, "\n");
                out_text(o.s);
                free(o.s);
            } else { out_text(r); out_text("\n"); }
            jv_free(&v);
            free(r);
        }
    }
    if (wantQuit) {
        b.s = NULL; b.n = b.cap = 0;
        b_printf(&b, "{\"id\":%d,\"cmd\":\"quit\"", ++id); SEND(); free(r);
    }
#undef SEND
    return code;
}

/* ---------------------------------------------------------------- --send and --mcp: pipe commands as JSON */
/* Both take the pipe's own command objects ({"cmd":"say","text":"..."}; see the README's table), run them in
   order against the running Chippy (started if none), and stop at the first error. Two extra local commands:
   {"cmd":"wait","seconds":N} and {"cmd":"launch"}. One result line per command: "ok {result}" / "error msg". */
static HANDLE xPipe;
static int xId;
static const char *xManifest = "";

static void line_of(Buf *b, const char *a, const char *z) {   /* raw JSON text on one line (pipe framing) */
    for (; a < z; a++) b_put(b, (*a == '\r' || *a == '\n') ? " " : a, 1);
}

static int exec_one(JV *c, Buf *out) {
    JV *cmd = jget(c, "cmd");
    Buf req = {0};
    char *r = NULL;
    int tries, ok = 0;
    if (!c || c->t != J_OBJ || !cmd || cmd->t != J_STR) { b_puts(out, "error each command is an object with \"cmd\"\n"); return 0; }
    if (!strcmp(cmd->str, "wait")) { Sleep((DWORD)(jnum(jget(c, "seconds"), 1) * 1000)); b_puts(out, "ok {}\n"); return 1; }
    for (tries = 0; tries < 2 && !r; tries++) {
        if (!xPipe) xPipe = pipe_connect_any();
        if (!xPipe) xPipe = spawn_player(xManifest);
        if (!xPipe) { b_puts(out, "error Chippy isn't running and couldn't be started\n"); return 0; }
        if (!strcmp(cmd->str, "launch")) { b_puts(out, "ok {}\n"); return 1; }
        free(req.s); req.s = NULL; req.n = req.cap = 0;
        b_printf(&req, "{\"id\":%d", ++xId);
        if (c->n) { b_puts(&req, ","); line_of(&req, c->raw0 + 1, c->raw1); } else b_puts(&req, "}");
        b_puts(&req, "\n");
        r = pipe_call(xPipe, req.s, xId);
        if (!r) { CloseHandle(xPipe); xPipe = NULL; }      /* that Chippy went away: find (or start) another, once */
    }
    free(req.s);
    if (!r) { b_puts(out, "error lost the connection to Chippy\n"); return 0; }
    {
        JV v, *res, *e;
        if (jp_val(r, &v, 0)) {
            ok = jnum(jget(&v, "ok"), 0) != 0;
            if (ok && (res = jget(&v, "result")) != NULL) { b_puts(out, "ok "); line_of(out, res->raw0, res->raw1); b_puts(out, "\n"); }
            else if (ok) b_puts(out, "ok {}\n");
            else { e = jget(&v, "error"); b_puts(out, "error "); b_puts(out, e && e->t == J_STR ? e->str : "failed"); b_puts(out, "\n"); }
        } else { b_puts(out, "error bad reply\n"); }
        jv_free(&v);
    }
    free(r);
    return ok;
}

static int exec_cmds(JV *v, Buf *out) {   /* an object, or an array of them; 1 if all succeeded */
    int i;
    if (v && v->t == J_OBJ) return exec_one(v, out);
    if (!v || v->t != J_ARR || !v->n) { b_puts(out, "error expected a command object or a non-empty list of them\n"); return 0; }
    for (i = 0; i < v->n; i++) if (!exec_one(&v->items[i], out)) return 0;
    return 1;
}

static void std_write(const char *s, int n) {
    DWORD w;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)n, &w, NULL);
}

static int send_main(const WCHAR *json) {   /* chippyc.exe --send '{"cmd":"tip","text":"hi"}' */
    int n = WideCharToMultiByte(CP_UTF8, 0, json, -1, NULL, 0, NULL, NULL), ok;
    char *u = (char *)malloc(n);
    JV v;
    Buf out = {0};
    WideCharToMultiByte(CP_UTF8, 0, json, -1, u, n, NULL, NULL);
    if (!jp_val(u, &v, 0)) { out_text("error --send needs JSON: an object or a list of them\n"); free(u); return 2; }
    ok = exec_cmds(&v, &out);
    if (out.s) out_text(out.s);
    jv_free(&v); free(out.s); free(u);
    return ok ? 0 : 1;
}

static const char *MCP_TOOL =
    "{\"name\":\"chippy\",\"description\":\"Drive Chippy, the desk assistant on the user's Windows desktop (a character in a speech "
    "balloon: Chip the rock hammer, Mr Variogram, ...). `commands`: a list of command objects, run in order, stopping at the first error. "
    "Returns one line per command: ok {result} / error message.\\n"
    "{cmd:status} -> character, characters, animations, balloon, position, idle, muted\\n"
    "{cmd:say, text, animation?, wait?:true} speech balloon, waits until read (wait:false returns at once); "
    "{cmd:say, text, mode:huge, mono?, append?} or {cmd:stream, text} for long output in the big scrollable balloon\\n"
    "{cmd:tip, text, title?, tip_id?} light-bulb tip, waits for OK\\n"
    "{cmd:choose, question, options:[...], input?:false, timeout?:0, cancel?:true} waits for the person's pick: "
    "{index (1-based; 0 = dismissed/Cancel/timeout), text, input?}\\n"
    "{cmd:ask, prompt?} search balloon, waits for the typed {text} (null if dismissed)\\n"
    "{cmd:animate, name} e.g. GetAttention, Wave, Congratulate, Searching, Thinking, Explain, GetTechy (see status); {cmd:stop}\\n"
    "{cmd:character, name?} switch character (omit name to list); {cmd:idle, mode:off|normal|lively}; "
    "{cmd:corner, where:bottom-right|bottom-left|top-right|top-left}; {cmd:move, x, y}; {cmd:hide}; {cmd:show}; {cmd:close} (all balloons)\\n"
    "{cmd:balloon, mode?:classic|huge, cols?, rows?, mono?, lines?} balloon settings\\n"
    "{cmd:fit, data:[[lag,gamma,pairs],...] | csv:path | directions:[major,semi,minor] (each data or a path; rotation?:[az,dip,rake]), structures?:1} "
    "lock?:{nugget:x, sills:[x|null,...], total_sill:x} starts with those fixed (the person can unlock them), "
    "opens Mr Variogram's variogram-fitting window (three of him for directions: geometric anisotropy; autofit, "
    "the person drags to adjust and submits); waits: {submitted, fit:{nugget, structures:[{model,sill,range}], total_sill}}\\n"
    "{cmd:stereonet, lines?:[[trend,plunge],...], planes?:[[dip_direction,dip],...], size?:small|medium|large} (character stereonet, Mistereo, only) "
    "turns her into a pocket Schmidt net the person plots on (lines, planes, arcs, small circles; turning the net); "
    "waits: {submitted, plot:{lines, planes, arcs, small_circles, net_turn_deg}}\\n"
    "{cmd:wait, seconds} pause; {cmd:launch} start Chippy if none is running (any command does that anyway). "
    "In texts, \\\\n is a line break.\","
    "\"inputSchema\":{\"type\":\"object\",\"properties\":{\"commands\":{\"type\":\"array\",\"items\":{\"type\":\"object\","
    "\"properties\":{\"cmd\":{\"type\":\"string\"}},\"required\":[\"cmd\"]},\"description\":\"command objects, run in order\"}},"
    "\"required\":[\"commands\"]}}";

static void mcp_reply(JV *id, const char *body, int isError) {   /* body: a JSON value for "result", or an error message */
    Buf b = {0};
    b_puts(&b, "{\"jsonrpc\":\"2.0\",\"id\":");
    if (id) line_of(&b, id->raw0, id->raw1); else b_puts(&b, "null");
    if (isError < 0) { b_puts(&b, ",\"error\":{\"code\":-32601,\"message\":"); b_jstr8(&b, body); b_puts(&b, "}}\n"); }
    else { b_puts(&b, ",\"result\":"); b_puts(&b, body); b_puts(&b, "}\n"); }
    std_write(b.s, b.n);
    free(b.s);
}

static void mcp_line(const char *line) {
    JV m, *method, *id, *params;
    if (!jp_val(line, &m, 0)) return;
    method = jget(&m, "method"); id = jget(&m, "id"); params = jget(&m, "params");
    if (!method || method->t != J_STR) { jv_free(&m); return; }
    if (!strcmp(method->str, "initialize")) {
        JV *pv = jget(params, "protocolVersion");
        Buf b = {0};
        b_puts(&b, "{\"protocolVersion\":"); b_jstr8(&b, pv && pv->t == J_STR ? pv->str : "2025-06-18");
        b_puts(&b, ",\"capabilities\":{\"tools\":{}},\"serverInfo\":{\"name\":\"chippy\",\"version\":\"0.4\"}}");
        mcp_reply(id, b.s, 0); free(b.s);
    } else if (!strcmp(method->str, "ping")) mcp_reply(id, "{}", 0);
    else if (!strcmp(method->str, "tools/list")) {
        Buf b = {0};
        b_puts(&b, "{\"tools\":["); b_puts(&b, MCP_TOOL); b_puts(&b, "]}");
        mcp_reply(id, b.s, 0); free(b.s);
    } else if (!strcmp(method->str, "tools/call")) {
        JV *name = jget(params, "name"), *args = jget(params, "arguments");
        Buf out = {0}, b = {0};
        int ok;
        if (!name || name->t != J_STR || strcmp(name->str, "chippy")) { mcp_reply(id, "unknown tool", -1); jv_free(&m); return; }
        ok = exec_cmds(jget(args, "commands"), &out);
        if (out.n && out.s[out.n - 1] == '\n') out.s[--out.n] = 0;
        b_puts(&b, "{\"content\":[{\"type\":\"text\",\"text\":"); b_jstr8(&b, out.s ? out.s : "");
        b_printf(&b, "}],\"isError\":%s}", ok ? "false" : "true");
        mcp_reply(id, b.s, 0); free(b.s); free(out.s);
    } else if (strncmp(method->str, "notifications/", 14) && id) mcp_reply(id, "method not found", -1);
    jv_free(&m);
}

static int mcp_main(void) {   /* chippyc.exe --mcp: MCP over stdio (newline-delimited JSON-RPC 2.0), one tool */
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    Buf acc = {0};
    char buf[8192];
    DWORD n;
    for (;;) {
        char *nl;
        while (acc.s && (nl = strchr(acc.s, '\n')) != NULL) {
            *nl = 0;
            if (nl > acc.s && nl[-1] == '\r') nl[-1] = 0;
            if (acc.s[0]) mcp_line(acc.s);
            memmove(acc.s, nl + 1, strlen(nl + 1) + 1);
            acc.n = (int)strlen(acc.s);
        }
        if (!ReadFile(in, buf, sizeof buf, &n, NULL) || !n) break;
        b_put(&acc, buf, (int)n);
    }
    free(acc.s);
    if (xPipe) CloseHandle(xPipe);
    return 0;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show) {
    char manifest[MAX_PATH] = "", exedir[MAX_PATH], start[MAXNAME] = "", *p;
    WCHAR startW[MAXNAME] = L"", *sayArg = NULL, appdata[MAX_PATH], *chooseQ = NULL, *opts[MAXROWS];
    int i, argc = 0, userScale = 0, userIdle = -1, wantAsk = 0, wantQuit = 0, forceNew = 0;
    int nopts = 0, chInput = 0, chNoCancel = 0, chTimeout = 0, console = 0, wantMcp = 0;
    WCHAR *sendArg = NULL;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    WNDCLASSW wc;
    RECT work;
    MSG m;
    HANDLE remote;
    (void)prev; (void)cmdline; (void)show;
#ifdef CHIPPY_CONSOLE
    console = 1;
#endif

    SetProcessDPIAware();
    srand((unsigned)time(NULL) ^ GetCurrentProcessId());
    for (i = 1; i < argc; i++) {
        WCHAR *a = argv[i];
        if (!wcscmp(a, L"--char") && i + 1 < argc) WideCharToMultiByte(CP_ACP, 0, argv[++i], -1, manifest, MAX_PATH, NULL, NULL);
        else if (!wcscmp(a, L"--scale") && i + 1 < argc) userScale = _wtoi(argv[++i]);
        else if (!wcscmp(a, L"--mute")) muted = 2;
        else if (!wcscmp(a, L"--idle") && i + 1 < argc) {
            WCHAR *v = argv[++i];
            userIdle = !_wcsicmp(v, L"off") ? IDLE_OFF : !_wcsicmp(v, L"lively") ? IDLE_LIVELY : IDLE_NORMAL;
        }
        else if (!wcscmp(a, L"--say") && i + 1 < argc) sayArg = argv[++i];
        else if (!wcscmp(a, L"--ask")) wantAsk = 1;
        else if (!wcscmp(a, L"--choose") && i + 1 < argc) {
            chooseQ = argv[++i];
            while (i + 1 < argc && wcsncmp(argv[i + 1], L"--", 2) && nopts < MAXROWS - 1) opts[nopts++] = argv[++i];
        }
        else if (!wcscmp(a, L"--input")) chInput = 1;
        else if (!wcscmp(a, L"--no-cancel")) chNoCancel = 1;
        else if (!wcscmp(a, L"--timeout") && i + 1 < argc) chTimeout = _wtoi(argv[++i]);
        else if (!wcscmp(a, L"--quit")) wantQuit = 1;
        else if (!wcscmp(a, L"--mcp")) wantMcp = 1;
        else if (!wcscmp(a, L"--send") && i + 1 < argc) sendArg = argv[++i];
        else if (!wcscmp(a, L"--new")) forceNew = 1;
        else if (!wcscmp(a, L"--search-dir") && i + 1 < argc) GetFullPathNameW(argv[++i], MAX_PATH, searchDir, NULL);
        else if (!wcscmp(a, L"--log") && i + 1 < argc) logfile = _wfopen(argv[++i], L"w");
        else if (!wcscmp(a, L"--help") || !wcscmp(a, L"/?")) {
            const char *help =
                "chippy.exe [--char path\\to\\name.txt] [--scale 1-4] [--mute] [--idle off|normal|lively]\n"
                "           [--say \"text\"] [--ask] [--search-dir DIR] [--quit] [--new] [Animation] [--send JSON] [--mcp]\n"
                "           [--choose \"Question\" \"Option 1\" \"Option 2\" ... [--input] [--no-cancel] [--timeout N]]\n\n"
                "A running Chippy is driven through its control pipe (\\\\.\\pipe\\chippy-<pid>).\n"
                "--choose waits for the pick, prints \"index<TAB>text\" and exits with the index (0 = none).\n"
                "--send JSON runs pipe commands (an object or a list; e.g. {\"cmd\":\"tip\",\"text\":\"hi\"}), one\n"
                "  \"ok {result}\" / \"error msg\" line each; exit 1 on an error. --mcp serves the same as an MCP tool\n"
                "  over stdin/stdout:  claude mcp add chippy -- C:\\path\\to\\chippyc.exe --mcp\n\n"
                "Drag to move, click = ask a question, right-click = menu.\n"
                "Space = random animation, 1-4 = size, M = mute, C = next character, Esc = quit.\n"
                "Right-click > Character switches between Clippit, Chip and any other manifest it finds.\n";
            if (console) out_text(help); else MessageBoxA(NULL, help, "chippy", MB_OK);
            return 0;
        } else { wcsncpy(startW, a, MAXNAME - 1); WideCharToMultiByte(CP_ACP, 0, a, -1, start, MAXNAME, NULL, NULL); }
    }

    if (wantMcp || sendArg) { xManifest = manifest; return wantMcp ? mcp_main() : send_main(sendArg); }

    /* a Chippy already running: drive it through its pipe */
    if (!forceNew) {
        int any = wantQuit || userIdle >= 0 || startW[0] || sayArg || wantAsk || chooseQ;
        remote = pipe_connect_any();
        if (!remote && !wantQuit && (chooseQ || console)) remote = spawn_player(manifest);   /* the asker stays separate */
        if (remote) {
            int code = run_remote(remote, wantQuit, userIdle, startW, sayArg, wantAsk, chooseQ, opts, nopts,
                                  chInput, chNoCancel, chTimeout, !any && !console);
            CloseHandle(remote);
            return code;
        }
        if (wantQuit || chooseQ || console) { if (chooseQ) out_text("0\t\n"); return 0; }
    }

    /* settings: %APPDATA%\chippy\chippy.ini (menu choices persist; flags override for this run) */
    if (GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH)) {
        WCHAR old[MAX_PATH], dir[MAX_PATH];
        _snwprintf(iniPath, MAX_PATH, L"%s\\chippy\\chippy.ini", appdata);
        _snwprintf(old, MAX_PATH, L"%s\\clippy\\clippy.ini", appdata);   /* this player was called clippy.exe until 2026-12 */
        _snwprintf(dir, MAX_PATH, L"%s\\chippy", appdata);
        if (GetFileAttributesW(iniPath) == INVALID_FILE_ATTRIBUTES && GetFileAttributesW(old) != INVALID_FILE_ATTRIBUTES) {
            WCHAR keys[4096], *k, val[MAX_PATH];   /* copy the file, then move its [clippy] keys to [chippy] */
            CreateDirectoryW(dir, NULL);
            CopyFileW(old, iniPath, TRUE);
            GetPrivateProfileStringW(L"clippy", NULL, L"", keys, 4096, iniPath);
            for (k = keys; *k; k += wcslen(k) + 1) {
                GetPrivateProfileStringW(L"clippy", k, L"", val, MAX_PATH, iniPath);
                WritePrivateProfileStringW(L"chippy", k, val, iniPath);
            }
            WritePrivateProfileStringW(L"clippy", NULL, NULL, iniPath);
        }
    }
    {
        int cliMute = muted == 2;
        settings_load();
        if (cliMute) muted = 1;
    }
    if (userIdle >= 0) idleMode = userIdle;
    if (userScale >= 1 && userScale <= 4) scale = userScale;
    {
        HDC s = GetDC(NULL);
        g_dpi = GetDeviceCaps(s, LOGPIXELSX);
        ReleaseDC(NULL, s);
    }
    if (scale < 1 || scale > 4) { scale = (g_dpi + 48) / 96; if (scale < 1) scale = 1; if (scale > 4) scale = 4; }

    {   /* remembered characters (and the last one used, unless --char says otherwise) */
        char last[MAX_PATH] = "";
        settings_load_chars(last, MAX_PATH);
        if (!manifest[0] && last[0] && manifest_ok(last)) strcpy(manifest, last);
    }
    if (!manifest[0]) {
        static const char *cands[] = {"clippit\\clippit.txt", "out\\clippit\\clippit.txt", "clippit.txt", NULL};
        GetModuleFileNameA(NULL, exedir, MAX_PATH);
        p = strrchr(exedir, '\\'); if (p) p[1] = 0;
        for (i = 0; cands[i]; i++) {
            _snprintf(manifest, MAX_PATH, "%s%s", exedir, cands[i]);
            if (file_exists(manifest)) break;
        }
        if (!cands[i]) {   /* no Clippit here: the first character discovery finds (<exe>\<sub>\*.txt, ..\..\<project>\out\*.txt) */
            chars_discover();
            if (nChars) strcpy(manifest, chars[0].path);
        }
    }
    memcpy(balDefault, &bal, sizeof bal);
    {
        char full[MAX_PATH];
        if (!GetFullPathNameA(manifest, MAX_PATH, full, NULL)) strcpy(full, manifest);
        load_character(full);              /* dies with a message if it can't */
    }
    chars_discover();
    balloon_init();
    lastUser = GetTickCount();

    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = MAIN_CLASS;
    RegisterClassW(&wc);

    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, MAIN_CLASS, L"Chippy",
                           WS_POPUP, work.right - SW - 24, work.bottom - SH - 24,
                           SW, SH, NULL, NULL, inst, NULL);
    if (!hwnd) die("CreateWindowEx failed");
    make_dib();
    draw_cell(-1, -1);
    balloons_create(inst);
    tiphuge_create(inst);
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    pipe_init();

    {
        int s = find_anim("Show"), a = start[0] ? find_anim(start) : -1;
        if (start[0] && a < 0) {
            char msg[256]; _snprintf(msg, sizeof msg, "No animation named '%s' (right-click for the list).", start);
            MessageBoxA(hwnd, msg, "chippy", MB_ICONINFORMATION);
        }
        if (s >= 0) { play(s); pending = a; }
        else if (a >= 0) play(a);
        else { int r = find_anim("RestPose"); if (r >= 0) play(r); else play(0); }
    }
    if (sayArg) say(sayArg, start[0] == 0);   /* explicit animation wins over Explain */
    if (wantAsk) ask_show();

    /* the message loop also services the pipe: commands run on this thread, between messages */
    for (;;) {
        HANDLE evs[MAXSLOTS];
        int map[MAXSLOTS], n = pipe_events(evs, map);
        DWORD r = MsgWaitForMultipleObjectsEx(n, evs, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (r < WAIT_OBJECT_0 + (DWORD)n) { pipe_service(map[r - WAIT_OBJECT_0]); continue; }
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) goto done;
            if (choose_key(&m) || huge_key(&m)) continue;
            if (tipActive && IsDialogMessageW(tipWnd, &m)) continue;
            if (askWnd && IsWindowVisible(askWnd) && IsDialogMessageW(askWnd, &m)) continue;
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
done:
    pipe_shutdown();
    PlaySoundA(NULL, NULL, 0);
    LocalFree(argv);
    return 0;
}
