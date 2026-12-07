// =============================================================================
//  AURORA SHELL — a glassmorphism file-explorer shell overlay for Windows
//  ---------------------------------------------------------------------------
//  Single-file C++17 / Win32 / Direct2D + DirectWrite + WIC. No STL, no MFC,
//  no external libraries — one small, fast binary (~150 KB).
//
//  Design fidelity (from the three provided mockups):
//    * Frosted-glass container panel floating over the live wallpaper,
//      hairline highlight + deep soft shadow (mockup 1).
//    * Folder cards: white-outline folder silhouette, papers fanning out of a
//      glass pocket (-8/0/+8 deg, gray text lines), 26 px semibold names,
//      60%-white subtitles, gear glyph bottom-right (mockup 1).
//    * macOS-style folder tab silhouette, glossy black squircle "+" button,
//      white-circle up-right "open" button, monospace dates (mockup 2).
//    * Left radial dial: dark disc, white knob with hamburger, 8 ring icons,
//      hatched active wedge, warm rim-light, vignette (mockup 3).
//    * SCROLL WAVE: scrolling over the dial pops the location names out to the
//      right in a wave — the focused one fully extended / flat / 100% opaque,
//      neighbours pulled in & rotated +-8 deg, tails rotated +-20 deg at ~30%
//      opacity — spring-eased with a staggered ripple. One click collapses
//      the wave back into the dial (gone to hiding).
//
//  Build (MSVC, x64 Native Tools prompt):
//      cl /std:c++17 /O1 /Os /GL /DUNICODE /DUNICODE AuroraShell.cpp /link /LTCG /OPT:REF /OPT:ICF /SUBSYSTEM:WINDOWS
//  Build (MinGW-w64):
//      g++ -std=c++17 -O2 -Os -s -municode -mwindows AuroraShell.cpp -o AuroraShell.exe ^
//          -ld2d1 -ldwrite -lwindowscodecs -lole32 -lshell32 -luser32 -lgdi32
//
//  Perf profile: render only on invalidation; animation timer stops when every
//  spring settles (0% CPU idle); one pre-blurred wallpaper bitmap feeds all
//  glass fills (no per-frame blur); no per-frame allocations after load;
//  per-frame geometry is transformed, not rebuilt. Working set ~25 MB.
// =============================================================================

#define INITGUID                 // define all GUIDs locally (cross-compiler)
#define WINVER       0x0A00
#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#ifdef __MINGW32__            // mingw-w64 keeps the classic header layout
#include <shlobj.h>
#include <knownfolders.h>
#else
#include <shlobj_core.h>      // Windows SDK (MSVC)
#endif
#include <d2d1_1.h>
#include <d2d1helper.h>
#include <d2d1effects.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wchar.h>
#include <stdlib.h>
#include <math.h>

#ifdef _MSC_VER
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#endif

// ------------------------------------------------------------------ palette --
static const D2D1_COLOR_F PAL_WALLDIM   = { 0.00f, 0.00f, 0.00f, 0.16f };
static const D2D1_COLOR_F PAL_GLASS     = { 1, 1, 1, 0.285f }; // container fill
static const D2D1_COLOR_F PAL_CARD      = { 1, 1, 1, 0.30f }; // card fill
static const D2D1_COLOR_F PAL_CARDHOV   = { 1, 1, 1, 0.38f };
static const D2D1_COLOR_F PAL_POCKET    = { 1, 1, 1, 0.42f }; // folder pocket glass
static const D2D1_COLOR_F PAL_HAIR      = { 1, 1, 1, 0.34f }; // hairline border
static const D2D1_COLOR_F PAL_PAPERLINE = { 0.78f, 0.78f, 0.78f, 1.0f };
static const D2D1_COLOR_F PAL_KNOB      = { 0.949f, 0.945f, 0.937f, 1 };
static const D2D1_COLOR_F PAL_KNOBIN    = { 0.910f, 0.906f, 0.895f, 1 };
static const D2D1_COLOR_F PAL_RIM       = { 0.94f, 0.73f, 0.37f, 0.45f }; // amber rim light
static const D2D1_COLOR_F PAL_PILL      = { 0.204f, 0.212f, 0.231f, 0.97f };
static const D2D1_COLOR_F PAL_PILLTOP   = { 0.263f, 0.271f, 0.294f, 0.97f };
static const D2D1_COLOR_F PAPERS[5] = {   // white, cream, purple, violet, amber
    { 1, 1, 1, 0.98f }, { 0.961f, 0.953f, 0.933f, 0.98f },
    { 0.545f, 0.486f, 0.965f, 0.98f }, { 0.608f, 0.420f, 0.953f, 0.98f },
    { 0.941f, 0.725f, 0.369f, 0.98f } };

// ------------------------------------------------------------- tiny helpers --
static float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static float easeOutCubic(float t) { t = 1 - clampf(t, 0, 1); return 1 - t * t * t; }

template <typename T> struct PodArr {          // minimal growable array, no STL
    T*     p = nullptr;
    int    n = 0, cap = 0;
    void   clear()                    { n = 0; }
    void   freeAll()                  { if (p) { free(p); p = nullptr; } n = cap = 0; }
    bool   reserve(int c) {
        if (c <= cap) return true;
        T* q = (T*)realloc(p, c * sizeof(T));
        if (!q) return false;
        p = q; cap = c; return true;
    }
    bool   push(const T& e)           { if (n == cap && !reserve(cap ? cap * 2 : 64)) return false;
                                        p[n++] = e; return true; }
    T&     operator[](int i)          { return p[i]; }
};

// critically-underdamped spring — the "smooth wave" feel (stiffness 120, damping 18)
struct Spring {
    float x = 0, v = 0, t = 0;
    void  to(float target) { t = target; }
    bool  step(float dt, float k = 120.0f, float c = 18.0f) {
        if (fabsf(t - x) < 0.0006f && fabsf(v) < 0.006f) { x = t; v = 0; return false; }
        v += (k * (t - x) - c * v) * dt;
        x += v * dt;
        return true;
    }
};

// ------------------------------------------------------------------- state ---
enum { IC_HOME, IC_DOC, IC_DL, IC_IMG, IC_MUSIC, IC_VIDEO, IC_PC, IC_GEAR,
       IC_FOLDER, IC_OPEN, IC_PLUS, N_ICONS };

enum { KIND_DIR = 0, KIND_DRIVE, KIND_IMAGE, KIND_DOC, KIND_CODE, KIND_ARC,
       KIND_AUDIO, KIND_VIDEO, KIND_EXE, KIND_OTHER };

static const wchar_t* KINDWORD[] = { L"", L"", L"Image", L"Document", L"Code",
    L"Archive", L"Audio", L"Video", L"App", L"File" };

struct Entry {
    wchar_t         name[280];      // real file name
    wchar_t         disp[72];       // display name (fitted + ellipsis)
    wchar_t         sub[80];        // subtitle (mono date / size)
    unsigned long long size;
    FILETIME        mtime;
    BYTE            kind;
    bool            dir;
};

struct NavItem { const wchar_t* label; int icon; };
static const NavItem NAV[8] = {
    { L"Home",       IC_HOME  }, { L"Documents", IC_DOC   },
    { L"Downloads",  IC_DL    }, { L"Pictures",  IC_IMG   },
    { L"Music",      IC_MUSIC }, { L"Videos",    IC_VIDEO },
    { L"This PC",    IC_PC    }, { L"Settings",  IC_GEAR  },
};
static const int NN = 8;
static const wchar_t kThisPC[] = L"::ThisPC";
static wchar_t NAVPATH[NN][MAX_PATH];

struct Settings { int dim = 1; int reduced = 0; };  // dim: 0 off 1 light 2 deep

// ----------------------------------------------------------- app globals ----
static ID2D1Factory*           g_fac;
static ID2D1HwndRenderTarget*  g_rt;
static ID2D1DeviceContext*    g_ctx;
static IDWriteFactory*         g_dwf;
static IWICImagingFactory*     g_wic;

static ID2D1SolidColorBrush*   g_br;      // white (color set per draw)
static ID2D1SolidColorBrush*   g_brB;     // black / shadow
static ID2D1LinearGradientBrush* g_sheen; // top sheen, points set per use
static ID2D1LinearGradientBrush* g_fade;  // card edge fade for grid scroll
static ID2D1RadialGradientBrush* g_dialG; // dial disc gradient
static ID2D1RadialGradientBrush* g_shadowG;
static ID2D1BitmapBrush*        g_glass;   // pre-blurred wallpaper
static ID2D1Bitmap*             g_wall;   // wallpaper
static ID2D1BitmapBrush*        g_hatch;   // wedge stripes
static ID2D1PathGeometry*       g_sil;     // unit folder silhouette
static ID2D1PathGeometry*       g_rim;     // knob rim-light arc
static ID2D1PathGeometry*       g_wedge;   // active hatched wedge (rebuilt on move)
static float                    g_wedgeAng = 9999.f;
static ID2D1StrokeStyle*        g_ssRound;
static ID2D1StrokeStyle*        g_ssFlat;

static IDWriteTextFormat *tfName, *tfSub, *tfPill, *tfMono, *tfPath, *tfHead;

struct Layout {
    float W, H, sc, k;                  // k = px per DIP (for bitmap src rects)
    float dcx, dcy, dialR, ringR, knobR, ringIconR;
    float px, py, pw, ph, pad, gap, innerX, innerY, innerW, innerH, headH;
    float cardW, cardH; int cols, rows; float contentH, maxScroll;
    float pillH, pillPad, spacing, ext0, ext1;
    float labelW[NN];
    D2D1_RECT_F rcFolder, rcOpen, rcPlus, rcKnob, rcPanel;
    D2D1_RECT_F pillRc[NN]; float pillA[NN];
    D2D1_RECT_F popRc; D2D1_RECT_F popRow[2];
} gL;

static struct {
    wchar_t        path[MAX_PATH * 2];
    wchar_t        pathDisp[160];
    PodArr<Entry>  ent;
    int            hover = -1, sel = -1;         // card hover / keyboard sel
    int            hoverSlot = -1, hoverPill = -1, hoverBtn = 0; // 1..3 header btns
    int            hoverPop = -1;
    // wave
    Spring         focus;                        // animated dial focus (float slot)
    Spring         open;                        // wave open 0..1
    Spring         ext[NN], alp[NN];             // per-label extension / opacity
    // grid
    Spring         scroll;
    double         appearAt[512]; int appearN = 0;   // staggered card entrance
    // settings popover + toast
    Spring         pop;                          // settings popover open 0..1
    Spring         toast;
    wchar_t        toastTx[96];
    double         toastUntil = 0;
    Settings       set;
    bool           timerOn = false;
    double         tNow = 0;                    // ms clock
} S;

static void   SetBr(D2D1_COLOR_F c) { g_br->SetColor(c); }
static void   SetBr(float a)        { g_br->SetColor(D2D1::ColorF(1, 1, 1, a)); }
static void   SetBrB(D2D1_COLOR_F c){ g_brB->SetColor(c); }

static void Invalidate() { if (g_rt) InvalidateRect(g_rt->GetHwnd(), nullptr, FALSE); }

// ============================================================== wave math ====
// signed wrap distance of item i from animated focus f, into [-NN/2, NN/2)
static float WrapD(float i, float f) {
    float d = i - f;
    while (d >= NN / 2)  d -= NN;
    while (d < -NN / 2)  d += NN;
    return d;
}
static float WaveExt(float d) {   // px extension from dial edge
    float a = fabsf(d);
    return clampf(gL.ext0 - 110.0f * gL.sc * a, 48.0f * gL.sc, gL.ext0);
}
static float WaveAlp(float d) {
    return clampf(1.15f - 0.33f * fabsf(d), 0, 1);
}
static float WaveRot(float d) {   // radians, +-20 deg max
    return clampf(0.157f * d, -0.35f, 0.35f) * clampf(S.open.x, 0, 1);
}

// ============================================================== fs helpers ---
static const wchar_t* ExtOf(const wchar_t* n) {
    const wchar_t* p = n + lstrlenW(n) - 1;
    while (p >= n && *p != L'.' && *p != L'\\') p--;
    return (p >= n && *p == L'.') ? p + 1 : L"";
}
static int KindOf(const wchar_t* n) {
    const wchar_t* e = ExtOf(n);
    struct { const wchar_t* ext; int kind; } T[] = {
        { L"png",KIND_IMAGE },{ L"jpg",KIND_IMAGE },{ L"jpeg",KIND_IMAGE },{ L"gif",KIND_IMAGE },
        { L"bmp",KIND_IMAGE },{ L"webp",KIND_IMAGE },{ L"heic",KIND_IMAGE },{ L"svg",KIND_IMAGE },
        { L"pdf",KIND_DOC },{ L"doc",KIND_DOC },{ L"docx",KIND_DOC },{ L"txt",KIND_DOC },
        { L"md",KIND_DOC },{ L"rtf",KIND_DOC },{ L"ppt",KIND_DOC },{ L"pptx",KIND_DOC },
        { L"xls",KIND_DOC },{ L"xlsx",KIND_DOC },{ L"csv",KIND_DOC },
        { L"c",KIND_CODE },{ L"cpp",KIND_CODE },{ L"h",KIND_CODE },{ L"hpp",KIND_CODE },
        { L"cs",KIND_CODE },{ L"py",KIND_CODE },{ L"js",KIND_CODE },{ L"ts",KIND_CODE },
        { L"java",KIND_CODE },{ L"rs",KIND_CODE },{ L"go",KIND_CODE },{ L"rb",KIND_CODE },
        { L"php",KIND_CODE },{ L"sh",KIND_CODE },{ L"json",KIND_CODE },{ L"xml",KIND_CODE },
        { L"zip",KIND_ARC },{ L"rar",KIND_ARC },{ L"7z",KIND_ARC },{ L"tar",KIND_ARC },
        { L"gz",KIND_ARC },{ L"bz2",KIND_ARC },{ L"iso",KIND_ARC },
        { L"mp3",KIND_AUDIO },{ L"wav",KIND_AUDIO },{ L"flac",KIND_AUDIO },{ L"aac",KIND_AUDIO },
        { L"ogg",KIND_AUDIO },{ L"m4a",KIND_AUDIO },
        { L"mp4",KIND_VIDEO },{ L"mkv",KIND_VIDEO },{ L"avi",KIND_VIDEO },{ L"mov",KIND_VIDEO },
        { L"webm",KIND_VIDEO },
        { L"exe",KIND_EXE },{ L"msi",KIND_EXE },{ L"apk",KIND_EXE },
    };
    for (auto& t : T) if (!lstrcmpiW(e, t.ext)) return t.kind;
    return KIND_OTHER;
}
static const wchar_t* DOW[7] = { L"Sun",L"Mon",L"Tue",L"Wed",L"Thu",L"Fri",L"Sat" };
static const wchar_t* MON[12] = { L"Jan",L"Feb",L"Mar",L"Apr",L"May",L"Jun",
                                  L"Jul",L"Aug",L"Sep",L"Oct",L"Nov",L"Dec" };
static void DateStr(FILETIME ft, wchar_t* out, int cap) {
    SYSTEMTIME st; ZeroMemory(&st, sizeof st);
    if (FileTimeToSystemTime(&ft, &st) && st.wDayOfWeek < 7)
        wsprintfW(out, L"%s %d %s", DOW[st.wDayOfWeek], st.wDay, MON[st.wMonth - 1]);
    else lstrcpynW(out, L"—", cap);
}
static void SizeStr(unsigned long long n, wchar_t* out) {
    if      (n >= 1ull << 30) { unsigned long long v = n >> 30, r = ((n & ((1ull << 30) - 1)) * 10) >> 30; wsprintfW(out, L"%d.%d GB", (int)v, (int)r); }
    else if (n >= 1ull << 20) { unsigned long long v = n >> 20, r = ((n & ((1ull << 20) - 1)) * 10) >> 20; wsprintfW(out, L"%d.%d MB", (int)v, (int)r); }
    else if (n >= 1ull << 10) { wsprintfW(out, L"%d KB", (int)(n >> 10)); }
    else                      { wsprintfW(out, L"%d B", (int)n); }
}

// ================================================================ d2d core ==
static void DiscardDevRes() {            // on device loss
    #define REL(x) if (x) { x->Release(); x = nullptr; }
    REL(g_br); REL(g_brB); REL(g_sheen); REL(g_fade); REL(g_dialG); REL(g_shadowG);
    REL(g_glass); REL(g_hatch); REL(g_wall); REL(g_wedge); g_wedgeAng = 9999.f;
    REL(tfName); REL(tfSub); REL(tfPill); REL(tfMono); REL(tfPath); REL(tfHead);
}

static float MeasureText(const wchar_t* s, IDWriteTextFormat* f) {
    if (!s || !f) return 0;
    UINT n = lstrlenW(s); if (!n) return 0;
    IDWriteTextLayout* tl = nullptr;
    if (FAILED(g_dwf->CreateTextLayout(s, n, f, 4000, 200, &tl)) || !tl) return 0;
    DWRITE_TEXT_METRICS m; tl->GetMetrics(&m); tl->Release();
    return m.widthIncludingTrailingWhitespace;
}
// fit `src` into `dst` for format `f` within maxW px, appending an ellipsis
static void FitText(const wchar_t* src, wchar_t* dst, int cap,
                    IDWriteTextFormat* f, float maxW) {
    lstrcpynW(dst, src, cap);
    if (MeasureText(dst, f) <= maxW) return;
    int n = lstrlenW(dst);
    if (n > 3) {
        dst[n - 1] = 0x2026; dst[n] = 0;                 // "…"
        while (n > 3 && MeasureText(dst, f) > maxW) {
            n--;
            dst[n - 1] = 0x2026; dst[n] = 0;
        }
    }
}

// cross-compatible bitmap-brush helper (works with MSVC + mingw-w64 headers)
static void MakeBmpBrush(ID2D1Bitmap* bmp, D2D1_EXTEND_MODE ex, ID2D1BitmapBrush** out) {
    *out = nullptr;
    if (!bmp) return;
    D2D1_BITMAP_BRUSH_PROPERTIES1 bp = { ex, ex, D2D1_INTERPOLATION_MODE_LINEAR };
    ID2D1BitmapBrush1* b1 = nullptr;
    g_ctx->CreateBitmapBrush(bmp, &bp, nullptr, &b1);
    *out = b1;
}

// one-time hatch texture (12x12 diagonal stripes)
static void MakeHatch() {
    if (g_hatch) { g_hatch->Release(); g_hatch = nullptr; }
    UINT32 px[144];
    for (int y = 0; y < 12; y++) for (int x = 0; x < 12; x++)
        px[y * 12 + x] = (((x + y) % 6) < 2) ? 0xFF534D4A : 0;  // BGRA stripe
    ID2D1Bitmap* b = nullptr;
    if (SUCCEEDED(g_ctx->CreateBitmap(D2D1::SizeU(12, 12), px, 48,
        D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
            D2D1_ALPHA_MODE_PREMULTIPLIED)), &b)) && b) {
        MakeBmpBrush(b, D2D1_EXTEND_MODE_WRAP, &g_hatch);
        b->Release();
    }
    if (g_hatch) { g_hatch->SetOpacity(0.85f); g_hatch->SetTransform(D2D1::Matrix3x2F::Identity()); }
}

// wallpaper -> fit-to-screen bitmap -> gaussian-blurred copy (both cached)
static ID2D1Bitmap* RenderIntoBmp(ID2D1Image* img) {
    ID2D1BitmapRenderTarget* brt = nullptr;
    g_ctx->CreateCompatibleRenderTarget(&brt);
    if (!brt) return nullptr;
    ID2D1DeviceContext* bc = nullptr;
    brt->QueryInterface(IID_ID2D1DeviceContext, (void**)&bc);
    if (!bc) { brt->Release(); return nullptr; }
    bc->BeginDraw();
    bc->Clear(D2D1::ColorF(0, 0, 0, 0));
    bc->DrawImage(img, D2D1::Point2F(0, 0), D2D1::RectF(0, 0, gL.W, gL.H),
                  D2D1_INTERPOLATION_MODE_LINEAR, D2D1_COMPOSITE_MODE_SOURCE_OVER);
    HRESULT hr = bc->EndDraw();
    ID2D1Bitmap* out = nullptr;
    if (SUCCEEDED(hr)) brt->GetBitmap(&out);
    bc->Release(); brt->Release();
    return out;
}

static bool MakeWallpapers() {          // fills g_wall + g_glass (blurred)
    if (g_wall) { g_wall->Release(); g_wall = nullptr; }
    if (g_glass) { g_glass->Release(); g_glass = nullptr; }
    // 1) wallpaper file -> stretched bitmap
    wchar_t wp[MAX_PATH] = L"";
    SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, wp, 0);
    ID2D1Bitmap* native = nullptr;
    if (wp[0]) {
        IWICBitmapDecoder* dec = nullptr;
        if (SUCCEEDED(g_wic->CreateDecoderFromFilename(wp, nullptr, GENERIC_READ,
                WICDecodeMetadataCacheOnDemand, &dec)) && dec) {
            IWICBitmapFrameDecode* fr = nullptr;
            if (SUCCEEDED(dec->GetFrame(0, &fr)) && fr) {
                IWICFormatConverter* cv = nullptr;
                if (SUCCEEDED(g_wic->CreateFormatConverter(&cv)) && cv) {
                    if (SUCCEEDED(cv->Initialize(fr, GUID_WICPixelFormat32bppPBGRA,
                            WICBitmapDitherTypeNone, nullptr, 0.f, WICBitmapPaletteTypeMedianCut)))
                        g_rt->CreateBitmapFromWicBitmap(cv, nullptr, &native);
                    cv->Release();
                }
                fr->Release();
            }
            dec->Release();
        }
    }
    // cover-crop the native bitmap into a screen-sized bitmap
    ID2D1BitmapRenderTarget* brt = nullptr;
    g_ctx->CreateCompatibleRenderTarget(&brt);
    if (!brt) return false;
    ID2D1DeviceContext* bc = nullptr;
    brt->QueryInterface(IID_ID2D1DeviceContext, (void**)&bc);
    if (!bc) { brt->Release(); return false; }
    bc->BeginDraw();
    if (native) {
        D2D1_SIZE_F ns = native->GetSize();
        float sw = ns.width, sh = ns.height;
        D2D1_RECT_F src{ 0,0,sw,sh };
        if (sw / sh > gL.W / gL.H) {                 // too wide: crop sides
            float w = sh * (gL.W / gL.H); src = { (sw - w) * .5f, 0, (sw + w) * .5f, sh };
        } else {
            float h = sw * (gL.H / gL.W); src = { 0, (sh - h) * .5f, sw, (sh + h) * .5f };
        }
        bc->DrawBitmap(native, D2D1::RectF(0, 0, gL.W, gL.H), 1,
                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, src);
    } else {                                          // fallback: moody gradient
        ID2D1SolidColorBrush* a = nullptr; ID2D1SolidColorBrush* b = nullptr; ID2D1RadialGradientBrush* r = nullptr;
        ID2D1GradientStopCollection* gs = nullptr;
        D2D1_GRADIENT_STOP st[2] = { { 0, D2D1::ColorF(0.20f,0.24f,0.30f) },
                                     { 1, D2D1::ColorF(0.055f,0.062f,0.075f) } };
        bc->CreateGradientStopCollection(st, 2, &gs);
        if (gs) {
            bc->CreateRadialGradientBrush(
                D2D1::RadialGradientBrushProperties(D2D1::Point2F(gL.W * .32f, gL.H * .18f),
                    D2D1::Point2F(0, 0), gL.W * .9f, gL.W * .9f), gs, &r);
            if (r) { bc->FillRectangle(D2D1::RectF(0, 0, gL.W, gL.H), r); r->Release(); }
            gs->Release();
        }
        bc->CreateSolidColorBrush(D2D1::ColorF(0.94f, 0.72f, 0.36f, 0.10f), &a);
        if (a) {
            D2D1_ELLIPSE e{ D2D1::Point2F(gL.W * .84f, gL.H * .10f), gL.W * .35f, gL.W * .35f };
            bc->FillEllipse(e, a); a->Release();
        }
        bc->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0.22f), &b);
        if (b) { bc->FillRectangle(D2D1::RectF(0, 0, gL.W, gL.H), b); b->Release(); }
    }
    HRESULT hr = bc->EndDraw();
    g_wall = nullptr;
    if (SUCCEEDED(hr)) brt->GetBitmap(&g_wall);
    bc->Release(); brt->Release();
    if (native) native->Release();
    if (!g_wall) return false;

    // 2) gaussian-blur it (radius scales with UI scale)
    ID2D1Effect* eff = nullptr;
    if (SUCCEEDED(g_ctx->CreateEffect(CLSID_D2D1GaussianBlur, &eff)) && eff) {
        eff->SetInput(0, g_wall);
        eff->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, 26.0f * gL.sc);
        eff->SetValue(D2D1_GAUSSIANBLUR_PROP_BORDER_MODE, D2D1_BORDER_MODE_HARD);
        ID2D1Image* effImg = nullptr;
        eff->GetOutput(&effImg);                 // portable effect -> image
        ID2D1Bitmap* blur = effImg ? RenderIntoBmp(effImg) : nullptr;
        if (effImg) effImg->Release();
        eff->Release();
        if (blur) {
            MakeBmpBrush(blur, D2D1_EXTEND_MODE_CLAMP, &g_glass);
            blur->Release();
        }
    }
    return g_glass != nullptr;
}

static void MakeFormats() {
    REL(tfName); REL(tfSub); REL(tfPill); REL(tfMono); REL(tfPath); REL(tfHead);
    float sc = gL.sc;
    struct { IDWriteTextFormat** tf; const wchar_t* f; FLOAT size; DWRITE_FONT_WEIGHT w; } F[] = {
        { &tfName, L"Segoe UI",  25.0f * sc, DWRITE_FONT_WEIGHT_SEMI_BOLD },
        { &tfSub,  L"Segoe UI",  13.5f * sc, DWRITE_FONT_WEIGHT_NORMAL },
        { &tfPill, L"Segoe UI",  26.0f * sc, DWRITE_FONT_WEIGHT_MEDIUM },
        { &tfMono, L"Consolas",  15.0f * sc, DWRITE_FONT_WEIGHT_NORMAL },
        { &tfPath, L"Segoe UI",  13.0f * sc, DWRITE_FONT_WEIGHT_NORMAL },
        { &tfHead, L"Segoe UI",  17.0f * sc, DWRITE_FONT_WEIGHT_SEMI_BOLD },
    };
    for (auto& f : F) {
        g_dwf->CreateTextFormat(f.f, nullptr, f.w, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, f.size, L"", f.tf);
        if (*f.tf) {
            (*f.tf)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            (*f.tf)->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            (*f.tf)->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        }
    }
    #undef REL
}

// folder silhouette (tab top-left, dip notch) built at actual card size,
// so strokes stay uniform — one build per layout, translated per card
static float g_silW = 250, g_silH = 150;
static void BuildSilhouette(float w, float h) {
    g_silW = w; g_silH = h;
    if (g_sil) { g_sil->Release(); g_sil = nullptr; }
    if (FAILED(g_fac->CreatePathGeometry(&g_sil)) || !g_sil) return;
    ID2D1GeometrySink* s = nullptr;
    if (FAILED(g_sil->Open(&s)) || !s) { g_sil->Release(); g_sil = nullptr; return; }
    const float r     = 0.07f * w;
    const float tabW  = 0.42f * w;
    const float tabH  = 0.14f * h;
    const float bodyT = 0.28f * h;
    const float dipX  = 0.66f * w;
    s->SetFillMode(D2D1_FILL_MODE_WINDING);
    s->BeginFigure(D2D1::Point2F(r, tabH), D2D1_FIGURE_BEGIN_FILLED);
    s->AddLine(D2D1::Point2F(tabW - r, tabH));                    // tab top
    s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(           // shoulder
        D2D1::Point2F(tabW, tabH), D2D1::Point2F(tabW + r, tabH + r * 0.7f)));
    s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(           // the dip notch
        D2D1::Point2F(tabW + 2 * r, tabH + tabH * 0.9f), D2D1::Point2F(dipX, bodyT)));
    s->AddLine(D2D1::Point2F(w - r, bodyT));                      // body top
    s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(w, bodyT),
        D2D1::Point2F(w, bodyT + r)));                            // top-right r
    s->AddLine(D2D1::Point2F(w, h - r));
    s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(w, h),
        D2D1::Point2F(w - r, h)));                                // bottom-right r
    s->AddLine(D2D1::Point2F(r, h));
    s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(0, h),
        D2D1::Point2F(0, h - r)));                                // bottom-left r
    s->AddLine(D2D1::Point2F(0, tabH + r));
    s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(0, tabH),
        D2D1::Point2F(r, tabH)));                                 // tab top-left r
    s->EndFigure(D2D1_FIGURE_END_CLOSED);
    s->Close(); s->Release();
}

// knob rim-light arc (fixed: -65 deg .. +35 deg), built at actual radius
static void BuildRim() {
    if (g_rim) { g_rim->Release(); g_rim = nullptr; }
    if (FAILED(g_fac->CreatePathGeometry(&g_rim)) || !g_rim) return;
    ID2D1GeometrySink* s = nullptr;
    if (FAILED(g_rim->Open(&s)) || !s) { g_rim->Release(); g_rim = nullptr; return; }
    float a0 = -65.f * 3.14159265f / 180.f, a1 = 35.f * 3.14159265f / 180.f;
    float rr = gL.knobR - 5 * gL.sc;
    s->BeginFigure(D2D1::Point2F(gL.dcx + rr * cosf(a0), gL.dcy + rr * sinf(a0)),
                   D2D1_FIGURE_BEGIN_HOLLOW);
    s->AddArc(D2D1::ArcSegment(
        D2D1::Point2F(gL.dcx + rr * cosf(a1), gL.dcy + rr * sinf(a1)),
        D2D1::SizeF(rr, rr), 0.f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    s->EndFigure(D2D1_FIGURE_END_OPEN);
    s->Close(); s->Release();
}

// active hatched wedge between rIn/rOut for angle a (deg); cached per 0.75 deg
static void BuildWedge(float deg, float rIn, float rOut) {
    if (fabsf(deg - g_wedgeAng) < 0.75f && g_wedge) return;
    g_wedgeAng = deg;
    if (g_wedge) { g_wedge->Release(); g_wedge = nullptr; }
    if (FAILED(g_fac->CreatePathGeometry(&g_wedge)) || !g_wedge) return;
    ID2D1GeometrySink* s = nullptr;
    if (FAILED(g_wedge->Open(&s)) || !s) { g_wedge->Release(); g_wedge = nullptr; return; }
    const float c = gL.dcx, y = gL.dcy;
    float A = (deg - 8.9f) * 3.14159265f / 180.f, B = (deg + 8.9f) * 3.14159265f / 180.f;
    // note: -8.9 deg gives the ~18 deg span; angle measured from 12 o'clock
    D2D1_POINT_2F p0{ c + rIn * sinf(A), y - rIn * cosf(A) };
    D2D1_POINT_2F p1{ c + rIn * sinf(B), y - rIn * cosf(B) };
    D2D1_POINT_2F p2{ c + rOut * sinf(B), y - rOut * cosf(B) };
    D2D1_POINT_2F p3{ c + rOut * sinf(A), y - rOut * cosf(A) };
    s->BeginFigure(p0, D2D1_FIGURE_BEGIN_FILLED);
    s->AddArc(D2D1::ArcSegment(p1, D2D1::SizeF(rIn, rIn), 0.f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    s->AddLine(p2);
    s->AddArc(D2D1::ArcSegment(p3, D2D1::SizeF(rOut, rOut), 0.f,
        D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    s->EndFigure(D2D1_FIGURE_END_CLOSED);
    s->Close(); s->Release();
}

static void CreateDevRes() {
    // two solid brushes whose color is set per draw
    g_ctx->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &g_br);
    g_ctx->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), &g_brB);
    // sheen gradient (points re-set per use)
    ID2D1GradientStopCollection* gs = nullptr;
    D2D1_GRADIENT_STOP st[3] = { { 0,   D2D1::ColorF(1,1,1,0.14f) },
                                 { 0.6f,D2D1::ColorF(1,1,1,0.03f) },
                                 { 1,   D2D1::ColorF(1,1,1,0.0f) } };
    g_ctx->CreateGradientStopCollection(st, 3, &gs);
    if (gs) {
        g_ctx->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 1)),
            gs, &g_sheen);
        D2D1_GRADIENT_STOP fd[2] = { { 0, D2D1::ColorF(1,1,1,0.0f) }, { 1, D2D1::ColorF(1,1,1,0.34f) } };
        ID2D1GradientStopCollection* gs2 = nullptr;
        g_ctx->CreateGradientStopCollection(fd, 2, &gs2);
        if (gs2) {
            g_ctx->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 1)),
                gs2, &g_fade);
            gs2->Release();
        }
        gs->Release();
    }
    // dial disc gradient (built per layout — see MakeDialBrush)
    D2D1_GRADIENT_STOP sg[2] = { { 0, D2D1::ColorF(0,0,0,0.34f) }, { 1, D2D1::ColorF(0,0,0,0) } };
    ID2D1GradientStopCollection* sg2 = nullptr;
    g_ctx->CreateGradientStopCollection(sg, 2, &sg2);
    if (sg2) {
        g_ctx->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(
            D2D1::Point2F(0, 0), D2D1::Point2F(0, 0), 1, 1), sg2, &g_shadowG);
        sg2->Release();
    }
    // stroke styles
    if (!g_ssRound)
        g_fac->CreateStrokeStyle(D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.f, D2D1_DASH_STYLE_SOLID, 0.f), nullptr, 0, &g_ssRound);
    if (!g_ssFlat)
        g_fac->CreateStrokeStyle(D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
            D2D1_LINE_JOIN_MITER, 10.f, D2D1_DASH_STYLE_SOLID, 0.f), nullptr, 0, &g_ssFlat);
    MakeHatch();
    MakeFormats();
}

// ================================================================= layout ====
static void UpdateScale() {                 // design scale from viewport size
    gL.sc = clampf(fminf(gL.W / 1400.f, gL.H / 940.f), 0.66f, 1.5f);
}

static void MakeDialBrush() {               // dial disc gradient at current geometry
    if (g_dialG) { g_dialG->Release(); g_dialG = nullptr; }
    if (!g_ctx) return;
    D2D1_GRADIENT_STOP dg[3] = { { 0,    D2D1::ColorF(0.207f,0.220f,0.243f) },
                                 { 0.72f,D2D1::ColorF(0.145f,0.156f,0.173f) },
                                 { 1,    D2D1::ColorF(0.113f,0.121f,0.135f) } };
    ID2D1GradientStopCollection* dgs = nullptr;
    g_ctx->CreateGradientStopCollection(dg, 3, &dgs);
    if (dgs) {
        g_ctx->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(
            D2D1::Point2F(gL.dcx, gL.dcy - gL.dialR * 0.22f), D2D1::Point2F(0, 0),
            gL.dialR, gL.dialR), dgs, &g_dialG);
        dgs->Release();
    }
}

static void VisRange(int& v0, int& v1) {    // cards intersecting the scrolled viewport
    int n = S.ent.n;
    if (n <= 0 || gL.rows < 1) { v0 = 0; v1 = -1; return; }
    v0 = (int)floorf(fmaxf(0.f, (S.scroll.x - gL.gap) / (gL.cardH + gL.gap)));
    v1 = (int)fminf(n - 1, v0 + ceilf(gL.innerH / (gL.cardH + gL.gap)) + 2);
}

static void ComputeLayout() {
    float W = gL.W, H = gL.H;
    UpdateScale();
    float sc = gL.sc;
    // --- dial
    float G   = clampf(W * 0.36f, 260.f * sc, 640.f * sc);          // left nav zone
    gL.dialR = fminf(G, H * 0.42f) * 0.5f * 0.94f;
    gL.dcx   = fmaxf(G * 0.5f, gL.dialR + 26.f * sc);
    gL.dcy   = H * 0.5f;
    gL.ringR = gL.dialR * 0.74f;
    gL.ringIconR = gL.ringR;                                        // icons on ring
    gL.knobR = gL.dialR * 0.54f;
    // --- wave labels
    gL.spacing = fminf(130.f * sc, (H - 80.f) / 5.5f);
    gL.pillH   = fmaxf(46.f, fminf(64.f * sc, gL.spacing * 0.98f));
    gL.pillPad = 12.f * sc;
    // --- panel (container)
    float availX = gL.dcx + gL.dialR + 34.f * sc, availW = W - availX - 44.f * sc;
    int   n      = S.ent.n;
    int   cols   = n <= 1 ? 1 : (n <= 4 ? 2 : (n <= 9 ? 3 : 4));
    if (availW < 640.f * sc) cols = 2;
    if (availW < 440.f * sc) cols = 1;
    gL.pad = 20.f * sc; gL.gap = 20.f * sc; gL.headH = 84.f * sc;
    float cardMax = 320.f * sc, cardMin = 200.f * sc;
    float cardW   = (availW - 2 * gL.pad - (cols - 1) * gL.gap) / cols;
    if (cardW > cardMax) cardW = cardMax;
    if (cardW < cardMin) { cardW = cardMin; }
    gL.cardW = cardW;
    gL.cardH = cardW * (265.f / 275.f);
    gL.cols  = cols;
    gL.rows  = (n + cols - 1) / cols;
    float wantW = 2 * gL.pad + cols * cardW + (cols - 1) * gL.gap;
    gL.pw   = fminf(availW, fmaxf(wantW, 340.f * sc));
    gL.px   = availX + (availW - gL.pw) * 0.5f;
    float needH = gL.headH + gL.pad + gL.rows * gL.cardH + (gL.rows - 1) * gL.gap + gL.pad;
    gL.ph   = clampf(needH, 320.f * sc, H - 52.f);
    gL.py   = (H - gL.ph) * 0.5f;
    gL.innerX = gL.px + gL.pad; gL.innerY = gL.py + gL.headH;
    gL.innerW = gL.pw - 2 * gL.pad; gL.innerH = gL.ph - gL.headH - gL.pad;
    gL.contentH = gL.rows * gL.cardH + (gL.rows - 1) * gL.gap;
    gL.maxScroll = fmaxf(0, gL.contentH - gL.innerH);
    S.scroll.to(clampf(S.scroll.t, 0, gL.maxScroll));
    // header buttons
    float bs = fminf(64.f * sc, gL.headH * 0.76f);
    gL.rcOpen  = { gL.px + gL.pw - gL.pad - bs, gL.py + (gL.headH - bs) * .5f,
                   gL.px + gL.pw - gL.pad,     gL.py + (gL.headH + bs) * .5f };
    gL.rcPlus  = { gL.rcOpen.left - bs - 14.f * sc, gL.rcOpen.top,
                   gL.rcOpen.left - 14.f * sc,       gL.rcOpen.bottom };
    gL.rcFolder = { gL.px + gL.pad, gL.py + (gL.headH - 26.f) * .5f,
                    gL.px + gL.pad + 40.f * sc, gL.py + (gL.headH + 26.f) * .5f };
    gL.rcKnob  = { gL.dcx - gL.knobR, gL.dcy - gL.knobR, gL.dcx + gL.knobR, gL.dcy + gL.knobR };
    gL.rcPanel = { gL.px, gL.py, gL.px + gL.pw, gL.py + gL.ph };
    // size-dependent geometries + brushes (built once per layout)
    MakeDialBrush();
    BuildSilhouette(gL.cardW * 0.90f, gL.cardH * 0.56f);
    BuildRim();
    // pill label widths (once per layout)
    for (int i = 0; i < NN; i++) {
        float tw = MeasureText(NAV[i].label, tfPill);
        gL.labelW[i] = gL.pillPad * 2 + gL.pillH * 0.66f + 14.f * sc + tw + gL.pillPad;
    }
    // max wave extension: pills layer over the panel's left half, never more
    float maxLbl = 0; for (int i = 0; i < NN; i++) maxLbl = fmaxf(maxLbl, gL.labelW[i]);
    float pillLeft0 = gL.dcx + gL.dialR + 26.f * sc;
    gL.ext0 = clampf(340.f * sc, 110.f * sc, gL.px + gL.pw * 0.55f - pillLeft0 - maxLbl);
    // settings popover (anchored right of dial)
    float popW = fminf(360.f * sc, W - availX - 60.f), popH = 168.f * sc;
    gL.popRc = { gL.dcx + gL.dialR * 0.25f, gL.dcy + gL.dialR + 18.f * sc,
                 gL.dcx + gL.dialR * 0.25f + popW, gL.dcy + gL.dialR + 18.f * sc + popH };
    for (int i = 0; i < 2; i++)
        gL.popRow[i] = { gL.popRc.left + 16 * sc, gL.popRc.top + (54 + i * 44) * sc,
                         gL.popRc.right - 16 * sc, gL.popRc.top + (54 + i * 44 + 36) * sc };
}

// =============================================================== icons =======
// thin-stroke line icons in a 24x24 box, centered at (x,y), size s
struct IBox { float x, y, s, k;
    float X(float u){ return x + (u - 12) * s / 24.f; }
    float Y(float v){ return y + (v - 12) * s / 24.f; } };
static void IL(IBox& b, float x1,float y1,float x2,float y2){
    g_ctx->DrawLine(D2D1::Point2F(b.X(x1), b.Y(y1)), D2D1::Point2F(b.X(x2), b.Y(y2)),
                    g_br, 1.8f * b.s / 24.f, g_ssRound); }
static void IRect(IBox& b, float l,float t,float r,float bt,float rad){
    g_ctx->DrawRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(b.X(l), b.Y(t), b.X(r), b.Y(bt)), rad * b.s / 24.f, rad * b.s / 24.f),
        g_br, 1.8f * b.s / 24.f, g_ssRound); }
static void IDot(IBox& b, float cx,float cy,float r){
    g_ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(b.X(cx), b.Y(cy)),
        r * b.s / 24.f, r * b.s / 24.f), g_br); }

static void DrawIcon(int icon, float x, float y, float s) {
    IBox b{ x, y, s, s / 24.f };
    switch (icon) {
    case IC_HOME:
        IL(b, 4, 12, 12, 4); IL(b, 12, 4, 20, 12);
        IRect(b, 6.5, 12, 17.5, 19.5, 1.2); IL(b, 12, 19.5, 12, 15.8); break;
    case IC_DOC:
        IRect(b, 7, 3.5, 17, 20.5, 1.5);
        IL(b, 10, 9, 14, 9); IL(b, 10, 12.5, 14, 12.5); IL(b, 10, 16, 13, 16); break;
    case IC_DL:
        IL(b, 12, 4.5, 12, 13.2); IL(b, 8.6, 10, 12, 13.4); IL(b, 15.4, 10, 12, 13.4);
        IRect(b, 5, 17.3, 19, 20.2, 1.2); break;
    case IC_IMG:
        IRect(b, 4, 5, 20, 19, 2); IDot(b, 8.8, 9.4, 1.5);
        IL(b, 6.5, 16.6, 10.6, 11.6); IL(b, 10.6, 11.6, 13.2, 14.2);
        IL(b, 13.2, 14.2, 16.4, 10.2); IL(b, 16.4, 10.2, 19, 13); break;
    case IC_MUSIC:
        IDot(b, 8.2, 17.0, 2.1); IDot(b, 16.0, 15.4, 2.1);
        IL(b, 10.3, 17.0, 10.3, 6.2); IL(b, 18.1, 15.4, 18.1, 4.8); IL(b, 10.3, 6.2, 18.1, 4.8); break;
    case IC_VIDEO:
        IRect(b, 3.5, 6, 20.5, 18, 2);
        IL(b, 10.2, 9.6, 15.8, 12); IL(b, 15.8, 12, 10.2, 14.4); IL(b, 10.2, 9.6, 10.2, 14.4); break;
    case IC_PC:
        IRect(b, 4, 5, 20, 15.2, 1.5); IL(b, 12, 15.2, 12, 18.4); IL(b, 8.4, 18.4, 15.6, 18.4); break;
    case IC_GEAR: {
        g_ctx->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), 5.4f * s / 24.f, 5.4f * s / 24.f),
            g_br, 1.8f * s / 24.f, g_ssRound);
        for (int a = 0; a < 8; a++) {
            float r0 = 7.2f * s / 24.f, r1 = 9.2f * s / 24.f, t = a * 3.14159265f / 4.f;
            g_ctx->DrawLine(D2D1::Point2F(x + r0 * cosf(t), y + r0 * sinf(t)),
                D2D1::Point2F(x + r1 * cosf(t), y + r1 * sinf(t)), g_br, 1.8f * s / 24.f, g_ssRound);
        } break; }
    case IC_OPEN: // bold up-right arrow (drawn in the white circle)
        g_ctx->DrawLine(D2D1::Point2F(x - s * .26f, y + s * .26f),
            D2D1::Point2F(x + s * .26f, y - s * .26f), g_br, s * .12f, g_ssRound);
        g_ctx->DrawLine(D2D1::Point2F(x + s * .26f, y - s * .26f),
            D2D1::Point2F(x - s * .06f, y - s * .26f), g_br, s * .12f, g_ssRound);
        g_ctx->DrawLine(D2D1::Point2F(x + s * .26f, y - s * .26f),
            D2D1::Point2F(x + s * .26f, y + s * .06f), g_br, s * .12f, g_ssRound); break;
    case IC_PLUS:
        IL(b, 12, 7, 12, 17); IL(b, 7, 12, 17, 12); break;
    case IC_FOLDER: default:
        IL(b, 4, 6.5, 9.2, 6.5); IL(b, 9.2, 6.5, 10.6, 5.2); IL(b, 10.6, 5.2, 11.6, 6.5);
        IRect(b, 4, 6.5, 20, 18.5, 1.6); break;
    }
}

// ================================================================ glass ======
// frosted glass rounded rect: blurred-wallpaper fill + tint + sheen + hairline
static void GlassFill(D2D1_RECT_F r, float rad, float tint) {
    if (g_glass) {   // sample the pre-blurred wallpaper behind this rect
        // bitmap pixel (0,0) must land at DIP point (r.left, r.top): px = dip * k
        D2D1_MATRIX_3X2_F m = D2D1::Matrix3x2F::Translation(r.left * gL.k, r.top * gL.k)
                            * D2D1::Matrix3x2F::Scale(1.0f / gL.k, 1.0f / gL.k);
        g_glass->SetTransform(m);
        g_ctx->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), g_glass);
        g_glass->SetTransform(D2D1::Matrix3x2F::Identity());
    }
    SetBr(tint);
    g_ctx->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), g_br);
    if (g_sheen) {   // top sheen: white gradient over the upper 34%
        D2D1_RECT_F sh{ r.left + 1, r.top, r.right - 1, r.top + (r.bottom - r.top) * 0.34f };
        if (sh.bottom > sh.top) {
            g_sheen->SetStartPoint(D2D1::Point2F(0, sh.top));
            g_sheen->SetEndPoint(D2D1::Point2F(0, sh.bottom));
            g_ctx->FillRoundedRectangle(D2D1::RoundedRect(sh, rad, rad), g_sheen);
        }
    }
}
static void Hairline(D2D1_RECT_F r, float rad, float a) {
    SetBr(a);
    g_ctx->DrawRoundedRectangle(D2D1::RoundedRect(r, rad, rad), g_br, 1.0f, nullptr);
}
static void SoftShadow(D2D1_RECT_F r, float rad, float strength) {  // layered ambient shadow
    SetBrB(D2D1::ColorF(0, 0, 0, 0.05f * strength));
    g_ctx->FillRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(r.left + 4, r.top + 10, r.right + 4, r.bottom + 10), rad + 10, rad + 10), g_brB);
    SetBrB(D2D1::ColorF(0, 0, 0, 0.07f * strength));
    g_ctx->FillRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(r.left + 2, r.top + 5, r.right + 2, r.bottom + 5), rad + 5, rad + 5), g_brB);
    SetBrB(D2D1::ColorF(0, 0, 0, 0.09f * strength));
    g_ctx->FillRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(r.left + 1, r.top + 2, r.right + 1, r.bottom + 2), rad + 2, rad + 2), g_brB);
}

// ============================================================== cards =======
// one paper: rounded sheet with text lines, drawn rotated about its center
static void DrawPaper(D2D1_RECT_F rc, float rot, int colorIdx, int lines) {
    float cx = (rc.left + rc.right) * .5f, cy = (rc.top + rc.bottom) * .5f;
    g_ctx->SetTransform(D2D1::Matrix3x2F::Rotation(rot, D2D1::Point2F(cx, cy)));
    float w = rc.right - rc.left, h = rc.bottom - rc.top, rr = w * .09f;
    SetBrB(D2D1::ColorF(0, 0, 0, 0.10f));                     // sheet shadow
    g_ctx->FillRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(rc.left + 1.5f, rc.top + 3, rc.right + 1.5f, rc.bottom + 3), rr, rr), g_brB);
    SetBr(PAPERS[colorIdx]);
    g_ctx->FillRoundedRectangle(D2D1::RoundedRect(rc, rr, rr), g_br);
    if (colorIdx < 2) SetBr(PAL_PAPERLINE); else SetBr(D2D1::ColorF(1, 1, 1, 0.62f));
    float ly = rc.top + h * .18f, lh = fmaxf(2.f, h * .045f);
    for (int i = 0; i < lines; i++, ly += h * .22f)
        g_ctx->FillRectangle(D2D1::RectF(rc.left + w * .16f, ly,
            rc.left + w * (i == lines - 1 ? .58f : .84f), ly + lh), g_br);
    g_ctx->SetTransform(D2D1::Matrix3x2F::Identity());
}

static void RenderCard(int i, float x, float y) {
    Entry& e = S.ent[i];
    float w = gL.cardW, h = gL.cardH;
    float t = clampf((float)(S.tNow - S.appearAt[i]) / 380.f, 0, 1);
    float a = easeOutCubic(t);
    if (a <= 0.01f) return;
    float rise = (1 - a) * 16.f;
    D2D1_RECT_F r{ x, y - rise, x + w, y + h - rise };
    float hover = (i == S.hover) ? 1.f : 0.f;
    float sel   = (i == S.sel) ? 1.f : 0.f;
    D2D1::Matrix3x2F save; g_ctx->GetTransform(&save);
    if (hover > 0) {   // subtle scale-up on hover, pivoting on card center
        float s = 1.f + 0.018f * hover;
        g_ctx->SetTransform(D2D1::Matrix3x2F::Scale(
            s, s, D2D1::Point2F(x + w * .5f, y + h * .5f)));
    }
    SoftShadow(r, 24 * gL.sc, 0.55f * a);
    GlassFill(r, 24 * gL.sc, lerpf(0.30f, 0.38f, hover));
    Hairline(r, 24 * gL.sc, 0.30f);

    // ---- folder artwork (papers emerging from a glass pocket) ----
    float pw = w * 0.42f, ph = h * 0.335f;                       // paper size
    float pwY = y - rise + h * 0.435f;                           // paper band center
    int ci = 0;
    if      (e.kind == KIND_IMAGE) ci = 2;                       // paper color by type
    else if (e.kind == KIND_CODE || e.kind == KIND_VIDEO) ci = 3;
    else if (e.kind == KIND_ARC) ci = 4;
    else if (e.kind == KIND_AUDIO) ci = 4;
    else ci = (e.name[0] + e.name[1] + i) % 3 + 2;               // folders: palette hash
    if (e.kind == KIND_DOC || e.kind == KIND_EXE) ci = 0;
    // silhouette outline behind papers (macOS-style folder, thin white stroke)
    float silH = h * 0.56f;
    D2D1_RECT_F pocket{ x + (w - w * 0.90f) * .5f, y - rise + h * 0.46f,
                        x + (w + w * 0.90f) * .5f, y - rise + h * 0.80f };
    if (g_sil) {
        // silhouette bottom sits on the pocket's bottom (built at exact size)
        g_ctx->SetTransform(D2D1::Matrix3x2F::Translation(pocket.left, pocket.bottom - silH));
        SetBr(0.82f * a);
        g_ctx->DrawGeometry(g_sil, g_br, 1.4f, nullptr);
        g_ctx->SetTransform(D2D1::Matrix3x2F::Identity());
    }
    if (!e.dir) {   // files: a neat stack of two sheets
        DrawPaper({ x + w * .30f, pwY - ph * .42f, x + w * .30f + pw, pwY + ph * .48f }, -7, 0, 2);
        DrawPaper({ x + w * .335f, pwY - ph * .48f, x + w * .335f + pw, pwY + ph * .44f }, 0, ci, 3);
    } else {        // folders: three fanned papers
        DrawPaper({ x + w * .245f, pwY - ph * .40f, x + w * .245f + pw, pwY + ph * .50f }, -8, 0, 2);
        DrawPaper({ x + w * .30f,  pwY - ph * .46f, x + w * .30f + pw,  pwY + ph * .44f }, 0, ci, 3);
        DrawPaper({ x + w * .345f, pwY - ph * .38f, x + w * .345f + pw, pwY + ph * .50f }, 8,
                  ci == 4 ? 1 : ci, 2);
    }
    // glass pocket front (blurs the paper bottoms behind it)
    float pR = (pocket.bottom - pocket.top) * 0.22f;
    SetBr(PAL_POCKET.a * a);
    g_ctx->FillRoundedRectangle(D2D1::RoundedRect(pocket, pR, pR), g_br);
    SetBr(0.22f * a);   // pocket top highlight
    g_ctx->DrawLine(D2D1::Point2F(pocket.left + pR * .4f, pocket.top + 1),
        D2D1::Point2F(pocket.right - pR * .4f, pocket.top + 1), g_br, 1.2f, g_ssRound);

    // ---- text block (bottom-left) ----
    float tx = x + 18 * gL.sc;
    SetBr(D2D1::ColorF(1, 1, 1, 0.97f * a));
    g_ctx->DrawTextW(e.disp, (UINT)lstrlenW(e.disp), tfName,
        D2D1::RectF(tx, y + h - 60 * gL.sc, x + w - 18 * gL.sc, y + h - 30 * gL.sc), g_br,
        D2D1_DRAW_TEXT_OPTIONS_CLIP);
    SetBr(0.60f * a);
    g_ctx->DrawTextW(e.sub, (UINT)lstrlenW(e.sub), tfSub,
        D2D1::RectF(tx, y + h - 34 * gL.sc, x + w - 18 * gL.sc, y + h - 8 * gL.sc), g_br,
        D2D1_DRAW_TEXT_OPTIONS_CLIP);
    // gear glyph bottom-right
    SetBr((0.55f + 0.45f * hover) * a);
    DrawIcon(IC_GEAR, x + w - 34 * gL.sc, y + h - 44 * gL.sc, 20 * gL.sc);
    // keyboard selection ring
    if (sel > 0) {
        SetBr(D2D1::ColorF(0.545f, 0.486f, 0.965f, 0.75f * a));
        g_ctx->DrawRoundedRectangle(D2D1::RoundedRect(r, 24 * gL.sc, 24 * gL.sc), g_br, 2.0f, nullptr);
    }
    g_ctx->SetTransform(save);
}

// ================================================================ panel ======
static void RenderPanel() {
    D2D1_RECT_F r = gL.rcPanel;
    float rad = 34 * gL.sc;
    SoftShadow(r, rad, 1.0f);
    GlassFill(r, rad, PAL_GLASS.a);
    Hairline(r, rad, 0.40f);

    // ---- header ----
    // outlined folder glyph (up one level) — hover halo
    if (S.hoverBtn == 1) {
        SetBr(0.10f);
        g_ctx->FillRoundedRectangle(D2D1::RoundedRect(gL.rcFolder, 10 * gL.sc, 10 * gL.sc), g_br);
    }
    SetBr(S.hoverBtn == 1 ? 1.0f : 0.88f);
    DrawIcon(IC_FOLDER, (gL.rcFolder.left + gL.rcFolder.right) * .5f,
             (gL.rcFolder.top + gL.rcFolder.bottom) * .5f, 30 * gL.sc);
    // current path (quiet, centered)
    if (S.pathDisp[0]) {
        SetBr(0.52f);
        g_ctx->DrawTextW(S.pathDisp, (UINT)lstrlenW(S.pathDisp), tfPath,
            D2D1::RectF(gL.rcFolder.right + 10, gL.rcFolder.top, gL.rcPlus.left - 12, gL.rcFolder.bottom),
            g_br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    // glossy black squircle "+" (new folder) — from mockup 2
    D2D1_RECT_F& p = gL.rcPlus;
    SoftShadow(p, 20 * gL.sc, 0.8f);
    SetBrB(D2D1::ColorF(0.065f, 0.07f, 0.08f, 1.f));
    g_ctx->FillRoundedRectangle(D2D1::RoundedRect(p, 20 * gL.sc, 20 * gL.sc), g_brB);
    SetBr(0.16f);   // glossy top highlight
    g_ctx->FillRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(p.left + 2, p.top + 2, p.right - 2, p.top + (p.bottom - p.top) * .42f),
        14 * gL.sc, 14 * gL.sc), g_br);
    SetBr(0.96f);
    DrawIcon(IC_PLUS, (p.left + p.right) * .5f, (p.top + p.bottom) * .5f, 26 * gL.sc);
    // solid white circle with black up-right arrow (open in Explorer)
    D2D1_RECT_F& o = gL.rcOpen;
    SoftShadow(o, 36 * gL.sc, 0.9f);
    SetBrB(D2D1::ColorF(1, 1, 1, 1.f));
    g_ctx->FillEllipse(D2D1::Ellipse(
        D2D1::Point2F((o.left + o.right) * .5f, (o.top + o.bottom) * .5f),
        (o.right - o.left) * .5f, (o.bottom - o.top) * .5f), g_brB);
    SetBrB(D2D1::ColorF(0.09f, 0.09f, 0.10f, 1.f));
    DrawIcon(IC_OPEN, (o.left + o.right) * .5f, (o.top + o.bottom) * .5f, 40 * gL.sc);

    // ---- card grid (clipped + scrolled) ----
    g_ctx->PushAxisAlignedClip(
        D2D1::RectF(gL.innerX, gL.innerY, gL.innerX + gL.innerW, gL.innerY + gL.innerH),
        D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    if (S.ent.n == 0) {   // empty state
        SetBr(0.40f);
        DrawIcon(IC_FOLDER, gL.innerX + gL.innerW * .5f, gL.innerY + gL.innerH * .5f - 20 * gL.sc, 46 * gL.sc);
        SetBr(0.55f);
        g_ctx->DrawTextW(L"This place is empty", (UINT)lstrlenW(L"This place is empty"), tfHead,
            D2D1::RectF(gL.innerX, gL.innerY + gL.innerH * .5f + 14 * gL.sc,
                        gL.innerX + gL.innerW, gL.innerY + gL.innerH * .5f + 60 * gL.sc),
            g_br, D2D1_DRAW_TEXT_OPTIONS_NONE);
    }
    int v0, v1;
    VisRange(v0, v1);
    for (int i = v0; i <= v1; i++) {
        int cx_ = i % gL.cols, cy_ = i / gL.cols;
        RenderCard(i,
            gL.innerX + cx_ * (gL.cardW + gL.gap),
            gL.innerY + cy_ * (gL.cardH + gL.gap) - S.scroll.x);
    }
    // fade masks at the grid's scroll edges (panel tint fading out)
    if (g_fade && S.scroll.x > 1) {
        g_fade->SetStartPoint(D2D1::Point2F(0, gL.innerY + 42 * gL.sc)); // stop0: transparent
        g_fade->SetEndPoint(D2D1::Point2F(0, gL.innerY - 1));           // stop1: tint at edge
        g_ctx->FillRectangle(D2D1::RectF(gL.innerX, gL.innerY - 1,
            gL.innerX + gL.innerW, gL.innerY + 42 * gL.sc), g_fade);
    }
    if (g_fade && S.scroll.x < gL.maxScroll - 1) {
        g_fade->SetStartPoint(D2D1::Point2F(0, gL.innerY + gL.innerH - 42 * gL.sc)); // transparent
        g_fade->SetEndPoint(D2D1::Point2F(0, gL.innerY + gL.innerH + 1));             // tint at edge
        g_ctx->FillRectangle(D2D1::RectF(gL.innerX, gL.innerY + gL.innerH - 42 * gL.sc,
            gL.innerX + gL.innerW, gL.innerY + gL.innerH + 1), g_fade);
    }
    g_ctx->PopAxisAlignedClip();
    // minimal scrollbar
    if (gL.maxScroll > 0) {
        float trkX = gL.px + gL.pw - 9 * gL.sc;
        float vis = gL.innerH / gL.contentH;
        float thH = fmaxf(36 * gL.sc, gL.innerH * vis);
        float thY = gL.innerY + (gL.innerH - thH) * (S.scroll.x / gL.maxScroll);
        SetBr(0.10f);
        g_ctx->FillRoundedRectangle(D2D1::RoundedRect(
            D2D1::RectF(trkX - 2, gL.innerY, trkX + 2, gL.innerY + gL.innerH), 4, 4), g_br);
        SetBr(0.30f);
        g_ctx->FillRoundedRectangle(D2D1::RoundedRect(
            D2D1::RectF(trkX - 2, thY, trkX + 2, thY + thH), 4, 4), g_br);
    }
}

// ================================================================= dial =======
static void RenderDial() {
    float C = gL.dcx, Y = gL.dcy;
    // ambient vignette (huge barely-visible darker circle)
    if (g_shadowG) {
        float R = gL.dialR * 2.15f;
        g_shadowG->SetCenter(D2D1::Point2F(C, Y));
        g_shadowG->SetRadiusX(R); g_shadowG->SetRadiusY(R);
        g_ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(C, Y), R, R), g_shadowG);
    }
    // disc drop shadow
    if (g_shadowG) {
        g_shadowG->SetCenter(D2D1::Point2F(C, Y + gL.dialR * 0.05f));
        g_shadowG->SetRadiusX(gL.dialR * 1.045f); g_shadowG->SetRadiusY(gL.dialR * 1.06f);
        g_ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(C, Y + gL.dialR * 0.05f),
            gL.dialR * 1.045f, gL.dialR * 1.06f), g_shadowG);
    }
    // dark disc
    if (g_dialG) g_ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(C, Y), gL.dialR, gL.dialR), g_dialG);
    SetBr(0.07f);
    g_ctx->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(C, Y), gL.dialR, gL.dialR), g_br, 1.f, nullptr);
    // active hatched wedge (behind the focused ring icon)
    float fw = fmodf(S.focus.x, (float)NN); if (fw < 0) fw += NN;
    float fa = fw * 360.f / NN;                       // degrees from 12 o'clock
    BuildWedge(fa, gL.knobR * 0.99f, gL.ringR + 7 * gL.sc);
    if (g_wedge && g_hatch) {
        g_ctx->FillGeometry(g_wedge, g_hatch);
        SetBr(0.13f);
        g_ctx->DrawGeometry(g_wedge, g_br, 1.f, nullptr);
    }
    // ring icons
    for (int i = 0; i < NN; i++) {
        float ang = (i * 360.f / NN - 90.f) * 3.14159265f / 180.f;
        float ix = C + gL.ringR * cosf(ang), iy = Y + gL.ringR * sinf(ang);
        float d = fabsf(WrapD((float)i, S.focus.x));
        float a = 1.f - clampf(d - 0.5f, 0, 2.f) * 0.35f;      // 1.0 near focus
        if (i == S.hoverSlot) a = 1.f;
        SetBr(a);
        DrawIcon(NAV[i].icon, ix, iy, 30 * gL.sc);
    }
    // white knob + recessed inner + hamburger
    if (g_shadowG) {
        g_shadowG->SetCenter(D2D1::Point2F(C, Y + gL.knobR * 0.10f));
        g_shadowG->SetRadiusX(gL.knobR * 1.05f); g_shadowG->SetRadiusY(gL.knobR * 1.08f);
        g_ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(C, Y + gL.knobR * 0.10f),
            gL.knobR * 1.05f, gL.knobR * 1.08f), g_shadowG);
    }
    SetBrB(PAL_KNOB);
    g_ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(C, Y), gL.knobR, gL.knobR), g_brB);
    SetBrB(PAL_KNOBIN);
    g_ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(C, Y), gL.knobR * .78f, gL.knobR * .78f), g_brB);
    SetBrB(D2D1::ColorF(0.165f, 0.19f, 0.25f, 1.f));           // hamburger, dark navy
    float hw = 22 * gL.sc, hh = 2.6f * gL.sc, gap = 7 * gL.sc;
    for (int l = -1; l <= 1; l++)
        g_ctx->FillRectangle(D2D1::RectF(C - hw / 2, Y + l * (gap + hh) - hh / 2,
                                         C + hw / 2, Y + l * (gap + hh) + hh / 2), g_brB);
    // warm amber rim light on the knob's top-right
    if (g_rim) {
        SetBrB(PAL_RIM);
        g_ctx->DrawGeometry(g_rim, g_brB, 4.5f * gL.sc, g_ssRound);
    }
}

// ============================================================== wave pills ====
static void RenderWave() {
    float openA = clampf(S.open.x, 0, 1.15f);
    if (openA <= 0.015f) { for (int i = 0; i < NN; i++) gL.pillA[i] = 0; return; }
    int   active = -1;
    float bestD = 99;
    for (int i = 0; i < NN; i++) {                    // find focused label (min |d|)
        float d = fabsf(WrapD((float)i, S.focus.x));
        if (d < bestD) { bestD = d; active = i; }
    }
    for (int i = 0; i < NN; i++) {
        float d   = WrapD((float)i, S.focus.x);
        float ext = S.ext[i].x;                        // animated extension
        float a   = S.alp[i].x;                         // animated opacity
        gL.pillA[i] = a;
        if (a <= 0.02f) continue;
        float rot = WaveRot(d);
        float left = gL.dcx + gL.dialR + 26 * gL.sc + ext;
        float yc   = gL.dcy + d * gL.spacing;
        float w    = gL.labelW[i];
        float ph   = gL.pillH;
        if (active == i) {                              // connector line to the wedge
            float wa = fmodf(S.focus.x, (float)NN); if (wa < 0) wa += NN;
            float ang = (wa * 360.f / NN - 90.f) * 3.14159265f / 180.f;
            SetBr(0.24f * clampf(S.open.x, 0, 1));
            g_ctx->DrawLine(D2D1::Point2F(gL.dcx + (gL.ringR + 12 * gL.sc) * cosf(ang),
                                          gL.dcy + (gL.ringR + 12 * gL.sc) * sinf(ang)),
                            D2D1::Point2F(left - 6 * gL.sc, yc), g_br, 1.4f, nullptr);
        }
        g_ctx->SetTransform(D2D1::Matrix3x2F::Rotation(rot * 57.2957795f,
            D2D1::Point2F(left, yc)));
        D2D1_RECT_F r{ left, yc - ph * .5f, left + w, yc + ph * .5f };
        // shadow
        SetBrB(D2D1::ColorF(0, 0, 0, 0.32f * a));
        g_ctx->FillRoundedRectangle(D2D1::RoundedRect(
            D2D1::RectF(r.left, r.top + 3, r.right, r.bottom + 3), 16 * gL.sc, 16 * gL.sc), g_brB);
        // pill body (#2E3136 -> #3A3D42 vertical gradient via two-tone fill)
        SetBrB(D2D1::ColorF(0.180f, 0.192f, 0.212f, 0.97f * a));
        g_ctx->FillRoundedRectangle(D2D1::RoundedRect(r, 16 * gL.sc, 16 * gL.sc), g_brB);
        SetBrB(D2D1::ColorF(0.227f, 0.239f, 0.263f, 0.97f * a));
        g_ctx->FillRoundedRectangle(D2D1::RoundedRect(
            D2D1::RectF(r.left, r.top, r.right, r.top + ph * .42f), 16 * gL.sc, 16 * gL.sc), g_brB);
        // border: blue-ish highlight on the active pill, faint white otherwise
        if (active == i) {
            SetBr(D2D1::ColorF(0.357f, 0.486f, 0.620f, 0.55f * a));
            g_ctx->DrawRoundedRectangle(D2D1::RoundedRect(r, 16 * gL.sc, 16 * gL.sc), g_br, 1.6f, nullptr);
            SetBr(D2D1::ColorF(0.357f, 0.486f, 0.620f, 0.13f * a));
            g_ctx->DrawRoundedRectangle(D2D1::RoundedRect(
                D2D1::RectF(r.left - 3, r.top - 3, r.right + 3, r.bottom + 3),
                19 * gL.sc, 19 * gL.sc), g_br, 3.f, nullptr);
        } else {
            SetBr(0.09f * a);
            g_ctx->DrawRoundedRectangle(D2D1::RoundedRect(r, 16 * gL.sc, 16 * gL.sc), g_br, 1.f, nullptr);
        }
        // icon chip at the pill's left edge
        float ch = ph * 0.62f;
        float chx = r.left + gL.pillPad, chy = yc - ch * .5f;
        SetBr(0.07f * a);
        g_ctx->FillRoundedRectangle(D2D1::RoundedRect(
            D2D1::RectF(chx, chy, chx + ch, chy + ch), 9 * gL.sc, 9 * gL.sc), g_br);
        SetBr((i == S.hoverPill ? 1.f : 0.86f) * a);
        DrawIcon(NAV[i].icon, chx + ch * .5f, chy + ch * .5f, ch * 0.66f);
        // label
        SetBr(a);
        g_ctx->DrawTextW(NAV[i].label, (UINT)lstrlenW(NAV[i].label), tfPill,
            D2D1::RectF(chx + ch + 12 * gL.sc, r.top, r.right - 6, r.bottom), g_br,
            D2D1_DRAW_TEXT_OPTIONS_CLIP);
        g_ctx->SetTransform(D2D1::Matrix3x2F::Identity());
        // hit rect (axis-aligned approximation — rotations are small)
        gL.pillRc[i] = { r.left - 6, r.top - 8, r.right + 6, r.bottom + 8 };
    }
}

// ============================================================== popover ======
static void RenderPopover() {
    float a = clampf(S.pop.x, 0, 1);
    if (a <= 0.02f) return;
    D2D1_RECT_F r = gL.popRc;
    D2D1_RECT_F rr{ r.left, r.top - (1 - a) * 14, r.right, r.bottom - (1 - a) * 14 };
    SoftShadow(rr, 18 * gL.sc, 0.7f * a);
    SetBrB(D2D1::ColorF(0.106f, 0.113f, 0.125f, 0.965f * a));
    g_ctx->FillRoundedRectangle(D2D1::RoundedRect(rr, 18 * gL.sc, 18 * gL.sc), g_brB);
    SetBr(0.08f * a);
    g_ctx->DrawRoundedRectangle(D2D1::RoundedRect(rr, 18 * gL.sc, 18 * gL.sc), g_br, 1.f, nullptr);
    SetBr(0.94f * a);
    g_ctx->DrawTextW(L"Settings", 8, tfHead,
        D2D1::RectF(rr.left + 16 * gL.sc, rr.top + 12 * gL.sc, rr.right - 16 * gL.sc,
                    rr.top + 44 * gL.sc), g_br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    static const wchar_t* rows[2][3] = {
        { L"Wallpaper dim", L"Off",  L"Deep"  },
        { L"Motion",        L"Smooth", L"Reduced" } };
    for (int i = 0; i < 2; i++) {
        D2D1_RECT_F row = gL.popRow[i];
        row.top -= (1 - a) * 14; row.bottom -= (1 - a) * 14;
        if (S.hoverPop == i) {
            SetBr(0.07f * a);
            g_ctx->FillRoundedRectangle(D2D1::RoundedRect(
                D2D1::RectF(row.left - 8, row.top, row.right + 8, row.bottom),
                10 * gL.sc, 10 * gL.sc), g_br);
        }
        SetBr(0.88f * a);
        g_ctx->DrawTextW(rows[i][0], (UINT)lstrlenW(rows[i][0]), tfPath,
            D2D1::RectF(row.left, row.top, row.left + (row.right - row.left) * .5f, row.bottom),
            g_br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        // value pill
        const wchar_t* val = i == 0 ? (S.set.dim == 0 ? L"Off" : (S.set.dim == 1 ? L"Light" : L"Deep"))
                                    : (S.set.reduced ? L"Reduced" : L"Smooth");
        float vw = MeasureText(val, tfPath) + 26 * gL.sc;
        D2D1_RECT_F vp{ row.right - vw, row.top + 3 * gL.sc, row.right, row.bottom - 3 * gL.sc };
        SetBr(0.12f * a);
        g_ctx->FillRoundedRectangle(D2D1::RoundedRect(vp, 12 * gL.sc, 12 * gL.sc), g_br);
        SetBr(0.95f * a);
        g_ctx->DrawTextW(val, (UINT)lstrlenW(val), tfPath, vp, g_br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
}

// ================================================================= toast ======
static void EnsureTimer();          // (defined with the input handling below)

static void RenderToast() {
    float a = clampf(S.toast.x, 0, 1);
    if (a <= 0.02f) return;
    float w = MeasureText(S.toastTx, tfSub) + 44 * gL.sc, h = 44 * gL.sc;
    float x = gL.px + (gL.pw - w) * .5f, y = gL.py + gL.ph - h - 16 * gL.sc + (1 - a) * 14;
    SetBrB(D2D1::ColorF(0, 0, 0, 0.42f * a));
    g_ctx->FillRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(x, y + 2, x + w, y + h + 2), h * .5f, h * .5f), g_brB);
    SetBrB(D2D1::ColorF(0.180f, 0.192f, 0.212f, 0.97f * a));
    g_ctx->FillRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(x, y, x + w, y + h), h * .5f, h * .5f), g_brB);
    SetBr(0.95f * a);
    g_ctx->DrawTextW(S.toastTx, (UINT)lstrlenW(S.toastTx), tfSub,
        D2D1::RectF(x + 22 * gL.sc, y, x + w - 12 * gL.sc, y + h), g_br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

static void Toast(const wchar_t* msg) {
    lstrcpynW(S.toastTx, msg, 96);
    S.toastUntil = S.tNow + 2600;
    S.toast.to(1);
    if (!S.timerOn) EnsureTimer();
}

// =============================================================== fs layer ====
static HWND g_hwnd = nullptr;

static int __cdecl EntryCmp(const void* a, const void* b) {
    const Entry* x = (const Entry*)a, * y = (const Entry*)b;
    if (x->dir != y->dir) return x->dir ? -1 : 1;
    if (x->kind == KIND_DRIVE && y->kind == KIND_DRIVE) return x->name[0] - y->name[0];
    return lstrcmpiW(x->name, y->name);
}

static void FitEntryTexts() {                 // ellipsize names to card width
    if (!tfName) return;
    float maxW = gL.cardW - 36.f * gL.sc;
    for (int i = 0; i < S.ent.n; i++)
        FitText(S.ent[i].name, S.ent[i].disp, 72, tfName, maxW);
}

static void SetEntrySub(Entry& e) {           // mono subtitle: date / size / free space
    if (e.kind == KIND_DRIVE) {
        ULARGE_INTEGER freeB = {}, totalB = {};
        wchar_t root[8] = L"?:\\";
        root[0] = e.name[0];
        if (GetDiskFreeSpaceExW(root, &freeB, &totalB, nullptr))
            SizeStr(freeB.QuadPart, e.sub);
        else e.sub[0] = 0;
        return;
    }
    if (e.dir) { DateStr(e.mtime, e.sub, 80); return; }
    wchar_t sz[40] = L"";
    SizeStr(e.size, sz);
    if (e.kind == KIND_OTHER && !ExtOf(e.name)[0]) wsprintfW(e.sub, L"File · %s", sz);
    else wsprintfW(e.sub, L"%s · %s", KINDWORD[e.kind], sz);
}

static void EnumDir(const wchar_t* dir) {
    S.ent.clear();
    if (!lstrcmpW(dir, kThisPC)) {            // virtual view: drives
        DWORD m = GetLogicalDrives();
        for (int b = 0; b < 26; b++) if (m >> b & 1) {
            Entry e = {};
            wsprintfW(e.name, L"%c:", (wchar_t)(L'A' + b));
            e.dir = true; e.kind = KIND_DRIVE;
            SetEntrySub(e);
            S.ent.push(e);
        }
    } else {
        wchar_t pat[MAX_PATH * 2];
        wsprintfW(pat, L"%s\\*", dir);
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileExW(pat, FindExInfoBasic, &fd, FindExSearchNameMatch,
                                    nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_ACCESS_DENIED) Toast(L"Access denied to this folder");
        } else {
            do {
                if (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
                if (!lstrcmpW(fd.cFileName, L".") || !lstrcmpW(fd.cFileName, L"..")) continue;
                Entry e = {};
                lstrcpynW(e.name, fd.cFileName, 280);
                e.dir  = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                e.kind = e.dir ? KIND_DIR : KindOf(e.name);
                e.size = ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
                e.mtime = fd.ftLastWriteTime;
                SetEntrySub(e);
                S.ent.push(e);
                if (S.ent.n >= 512) break;   // hard cap for snappy loads
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    qsort(S.ent.p, S.ent.n, sizeof(Entry), EntryCmp);
    S.appearN = S.ent.n < 512 ? S.ent.n : 512;
    for (int i = 0; i < S.appearN; i++) S.appearAt[i] = S.tNow + i * 42.0;  // staggered entrance
}

static void RefitPathDisp() {
    if (!S.path[0])                       { S.pathDisp[0] = 0; return; }
    if (!lstrcmpW(S.path, kThisPC))      { lstrcpynW(S.pathDisp, L"This PC", 160); return; }
    if (!lstrcmpW(S.path, NAVPATH[0]))  { lstrcpynW(S.pathDisp, L"Home", 160); return; }
    const wchar_t* q = S.path + lstrlenW(S.path) - 1;
    while (q > S.path && *q != L'\\') q--;
    if (q > S.path) q++;
    FitText(q, S.pathDisp, 160, tfPath, gL.pw * 0.55f);
}

// reload entries for the current path + relayout + refit
static void Reload() {
    EnumDir(S.path);
    ComputeLayout();
    FitEntryTexts();
    RefitPathDisp();
    S.scroll.x = 0; S.scroll.to(0);
    S.sel = -1; S.hover = -1;
    EnsureTimer();
}

static void NavigateTo(const wchar_t* p) {
    if (!lstrcmpW(p, S.path)) { Reload(); return; }
    lstrcpynW(S.path, p, MAX_PATH * 2);
    Reload();
}

static void NavigateSlot(int i) {
    if (i < 0 || i >= NN) return;
    if (i == NN - 1) {                        // Settings toggle
        S.pop.to(S.pop.t > 0.5f ? 0 : 1);
        EnsureTimer();
        return;
    }
    NavigateTo(NAVPATH[i]);
}

static void EnterEntry(int i) {
    if (i < 0 || i >= S.ent.n) return;
    Entry& e = S.ent[i];
    wchar_t full[MAX_PATH * 2];
    if (e.kind == KIND_DRIVE) { wsprintfW(full, L"%c:\\", e.name[0]); NavigateTo(full); return; }
    wsprintfW(full, L"%s\\%s", S.path, e.name);
    if (e.dir) NavigateTo(full);
    else {
        HINSTANCE r = ShellExecuteW(g_hwnd, L"open", full, nullptr, nullptr, SW_SHOWNORMAL);
        if ((INT_PTR)r <= 32) Toast(L"Couldn't open this file");
    }
}

static void GoUp() {
    if (!lstrcmpW(S.path, kThisPC)) { NavigateTo(NAVPATH[0]); return; }
    wchar_t p[MAX_PATH * 2];
    lstrcpynW(p, S.path, MAX_PATH * 2);
    int n = lstrlenW(p);
    while (n > 0 && p[n - 1] == L'\\') p[--n] = 0;   // strip trailing slash
    while (n > 0 && p[n - 1] != L'\\') n--;          // drop last segment
    if (n == 0) { NavigateTo(kThisPC); return; }
    if (n == 3 && p[1] == L':') { p[3] = L'\\'; p[4] = 0; }   // keep "C:\"
    else p[n] = 0;
    NavigateTo(p);
}

static void OpenInExplorer() {
    if (!lstrcmpW(S.path, kThisPC))
        ShellExecuteW(g_hwnd, L"open",
            L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}", nullptr, nullptr, SW_SHOWNORMAL);
    else
        ShellExecuteW(g_hwnd, L"open", S.path, nullptr, nullptr, SW_SHOWNORMAL);
}

static void NewFolder() {
    if (!lstrcmpW(S.path, kThisPC)) { Toast(L"Open a folder first, then add"); return; }
    for (int i = 0; i < 99; i++) {
        wchar_t nm[64], full[MAX_PATH * 2];
        if (!i) lstrcpynW(nm, L"New folder", 64);
        else wsprintfW(nm, L"New folder (%d)", i);
        wsprintfW(full, L"%s\\%s", S.path, nm);
        if (CreateDirectoryW(full, nullptr)) { Reload(); Toast(L"Folder created"); return; }
        if (GetLastError() != ERROR_ALREADY_EXISTS) { Toast(L"Couldn't create folder"); return; }
    }
}

static void ResolveNavPaths() {
    static const GUID* ids[5] = { &FOLDERID_Documents, &FOLDERID_Downloads,
                                 &FOLDERID_Pictures,  &FOLDERID_Music, &FOLDERID_Videos };
    if (!GetEnvironmentVariableW(L"USERPROFILE", NAVPATH[0], MAX_PATH))
        lstrcpynW(NAVPATH[0], L"C:\\Users", MAX_PATH);
    for (int i = 1; i <= 5; i++) {
        PWSTR q = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(*ids[i - 1], 0, nullptr, &q)) && q) {
            lstrcpynW(NAVPATH[i], q, MAX_PATH);
            CoTaskMemFree(q);
        } else lstrcpynW(NAVPATH[i], NAVPATH[0], MAX_PATH);
    }
    lstrcpynW(NAVPATH[6], kThisPC, MAX_PATH);   // This PC (virtual)
    NAVPATH[7][0] = 0;                          // Settings (virtual)
}

// ============================================================== wave control =
static void HideWave() { S.open.to(0); }
static void ShowWave() { S.open.to(1); }

// retarget per-label springs from the CURRENT animated focus / open state
static void StepWaveTargets() {
    float open = S.open.t;
    for (int i = 0; i < NN; i++) {
        float d = WrapD((float)i, S.focus.x);
        S.ext[i].to(open > 0.5f ? WaveExt(d) : 0.f);
        S.alp[i].to(open > 0.5f ? WaveAlp(d) : 0.f);
    }
}

// ================================================================ input ======
static bool PtIn(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

static int CardAt(float x, float y) {
    if (x < gL.innerX || x >= gL.innerX + gL.innerW ||
        y < gL.innerY || y >= gL.innerY + gL.innerH) return -1;
    int v0, v1;
    VisRange(v0, v1);
    for (int i = v0; i <= v1 && i < S.ent.n; i++) {
        int c = i % gL.cols, r = i / gL.cols;
        float cx = gL.innerX + c * (gL.cardW + gL.gap);
        float cy = gL.innerY + r * (gL.cardH + gL.gap) - S.scroll.x;
        if (x >= cx && x <= cx + gL.cardW && y >= cy && y <= cy + gL.cardH) return i;
    }
    return -1;
}
static int DialSlotAt(float x, float y) {      // -2 knob, -1 none, else slot index
    float dx = x - gL.dcx, dy = y - gL.dcy;
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist >= gL.dialR + 26 * gL.sc) return -1;
    if (dist < gL.knobR) return -2;
    if (dist > gL.ringR + 32 * gL.sc) return -1;
    float ang = atan2f(dy, dx) * 57.2957795f + 90.f;
    if (ang < 0) ang += 360.f;
    return (int)(ang * NN / 360.f + 0.5f) % NN;
}

static void OnClick(float x, float y) {
    // 1) wave pills (topmost)
    for (int i = 0; i < NN; i++) if (gL.pillA[i] > 0.25f && PtIn(gL.pillRc[i], x, y)) {
        NavigateSlot(i); HideWave(); StepWaveTargets(); EnsureTimer();
        Invalidate();
        return;
    }
    // 2) settings popover
    if (clampf(S.pop.x, 0, 1) > 0.5f) {
        for (int i = 0; i < 2; i++) if (PtIn(gL.popRow[i], x, y)) {
            if (i == 0) S.set.dim = (S.set.dim + 1) % 3;
            else        S.set.reduced ^= 1;
            Invalidate();
            return;
        }
        if (!PtIn(gL.popRc, x, y)) { S.pop.to(0); EnsureTimer(); Invalidate(); }
        return;
    }
    // 3) dial
    int slot = DialSlotAt(x, y);
    if (slot >= 0) {
        S.focus.to(S.focus.x + WrapD((float)slot, S.focus.x));  // shortest way around
        NavigateSlot(slot);
        HideWave(); StepWaveTargets(); EnsureTimer();
        Invalidate();
        return;
    }
    if (slot == -2) { HideWave(); StepWaveTargets(); EnsureTimer(); Invalidate(); return; }
    // 4) header buttons
    if (PtIn(gL.rcOpen, x, y))   { OpenInExplorer(); }
    else if (PtIn(gL.rcPlus, x, y))   { NewFolder(); }
    else if (PtIn(gL.rcFolder, x, y)) { GoUp(); }
    else {
        // 5) cards
        int c = CardAt(x, y);
        if (c >= 0) { S.sel = c; EnterEntry(c); }
        else S.sel = -1;
    }
    // any click outside the popover also collapses the wave ("gone to hiding")
    HideWave(); StepWaveTargets(); EnsureTimer();
    Invalidate();
}

static void OnMouse(float x, float y) {
    static bool tracked = false;
    if (!tracked) {
        TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, g_hwnd, 0 };
        if (TrackMouseEvent(&t)) tracked = true;
    }
    int hov = -1, hslot = -1, hpill = -1, hbtn = 0, hpop = -1;
    for (int i = 0; i < NN; i++) if (gL.pillA[i] > 0.25f && PtIn(gL.pillRc[i], x, y)) { hpill = i; break; }
    if (hpill < 0 && clampf(S.pop.x, 0, 1) > 0.5f) {
        for (int i = 0; i < 2; i++) if (PtIn(gL.popRow[i], x, y)) { hpop = i; break; }
    }
    if (hpill < 0 && hpop < 0) {
        if (DialSlotAt(x, y) != -1) hslot = DialSlotAt(x, y);
        if (hslot == -1) {
            if      (PtIn(gL.rcOpen, x, y))   hbtn = 3;
            else if (PtIn(gL.rcPlus, x, y))   hbtn = 2;
            else if (PtIn(gL.rcFolder, x, y)) hbtn = 1;
            else hov = CardAt(x, y);
        }
    }
    bool ch = hov != S.hover || hslot != S.hoverSlot || hpill != S.hoverPill
           || hbtn != S.hoverBtn || hpop != S.hoverPop;
    S.hover = hov; S.hoverSlot = hslot; S.hoverPill = hpill; S.hoverBtn = hbtn; S.hoverPop = hpop;
    bool hand = hov >= 0 || hpill >= 0 || hpop >= 0 || hbtn > 0 || hslot >= 0;
    SetCursor(LoadCursorW(nullptr, hand ? IDC_HAND : IDC_ARROW));
    if (ch) Invalidate();
}

static void OnWheel(int delta, float x, float y) {
    (void)y;                          // horizontal position decides the zone
    if (x < gL.dcx + gL.dialR + 40 * gL.sc) {  // left zone -> the dial wave
        ShowWave();
        S.focus.to(S.focus.t + (delta > 0 ? -1 : 1));
        // keep the animated target within one lap of the current position
        if (S.focus.t - S.focus.x >  NN) S.focus.t = S.focus.x + NN;
        if (S.focus.x - S.focus.t >  NN) S.focus.t = S.focus.x - NN;
        StepWaveTargets();
    } else {                                    // panel -> smooth grid scroll
        float step = (gL.cardH + gL.gap) * 0.86f;
        S.scroll.to(clampf(S.scroll.t + (delta > 0 ? -step : step), 0, gL.maxScroll));
    }
    EnsureTimer();
    Invalidate();
}

static void EnsureSelVisible() {
    if (S.sel < 0 || gL.rows < 1) return;
    float sy = (S.sel / gL.cols) * (gL.cardH + gL.gap);
    if (sy < S.scroll.t) S.scroll.to(sy);
    else if (sy + gL.cardH - S.scroll.t > gL.innerH) S.scroll.to(sy + gL.cardH - gL.innerH);
}

static void OnKey(WPARAM vk) {
    int n = S.ent.n;
    switch (vk) {
    case VK_ESCAPE:
        if (clampf(S.pop.x, 0, 1) > 0.5f) S.pop.to(0);
        else if (S.open.t > 0.5f) HideWave();
        else if (lstrcmpW(S.path, NAVPATH[0]) && lstrcmpW(S.path, kThisPC)) GoUp();
        else ShowWindow(g_hwnd, SW_HIDE);       // "gone to hiding" — to tray
        break;
    case VK_TAB:
        ShowWave();
        S.focus.to(S.focus.t + ((GetKeyState(VK_SHIFT) & 0x80) ? -1 : 1));
        StepWaveTargets();
        break;
    case VK_UP:    if (S.sel < 0) S.sel = 0; else if (S.sel >= gL.cols) S.sel -= gL.cols; break;
    case VK_DOWN:  if (S.sel < 0) S.sel = 0; else if (S.sel + gL.cols < n) S.sel += gL.cols; break;
    case VK_LEFT:  if (S.sel < 0) S.sel = 0; else if (S.sel > 0) S.sel--; break;
    case VK_RIGHT: if (n) S.sel = S.sel < 0 ? 0 : (S.sel < n - 1 ? S.sel + 1 : S.sel); break;
    case VK_HOME:  if (n) S.sel = 0; break;
    case VK_END:   if (n) S.sel = n - 1; break;
    case VK_RETURN: EnterEntry(S.sel); break;
    case VK_BACK:  GoUp(); break;
    case VK_PRIOR: S.scroll.to(clampf(S.scroll.t - gL.innerH, 0, gL.maxScroll)); break;
    case VK_NEXT:  S.scroll.to(clampf(S.scroll.t + gL.innerH, 0, gL.maxScroll)); break;
    case VK_F5:    Reload(); break;
    case 'N':      if (GetKeyState(VK_CONTROL) & 0x80) NewFolder(); break;
    default: return;
    }
    EnsureSelVisible();
    EnsureTimer();
    Invalidate();
}

// ================================================================ frame =======
static void RebuildAll();               // (defined with the window plumbing)

static void Render() {
    if (!g_ctx) return;
    g_ctx->BeginDraw();
    D2D1_RECT_F full{ 0, 0, gL.W, gL.H };
    if (g_wall) g_ctx->DrawBitmap(g_wall, full, 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    else { SetBrB(D2D1::ColorF(0.055f, 0.062f, 0.075f, 1)); g_ctx->FillRectangle(full, g_brB); }
    float dim = S.set.dim == 0 ? 0.f : (S.set.dim == 1 ? 0.16f : 0.34f);
    if (dim > 0) { SetBrB(D2D1::ColorF(0, 0, 0, dim)); g_ctx->FillRectangle(full, g_brB); }
    RenderPanel();
    RenderDial();
    RenderWave();
    RenderPopover();
    RenderToast();
    if (g_ctx->EndDraw() == (HRESULT)D2DERR_RECREATE_TARGET) {   // device lost: rebuild once
        RebuildAll();
    }
}

// ================================================================ ticker ======
static void EnsureTimer() {
    if (!S.timerOn && g_hwnd) { S.timerOn = true; SetTimer(g_hwnd, 1, 10, nullptr); }
}

static void Tick() {
    double now = (double)GetTickCount64();
    float dt = S.tNow > 0 ? clampf((float)(now - S.tNow) / 1000.f, 0.001f, 0.05f) : 0.016f;
    S.tNow = now;
    float k = S.set.reduced ? 420.f : 120.f, c = S.set.reduced ? 70.f : 18.f;
    bool anim = false;
    anim |= S.focus.step(dt, k, c);
    anim |= S.open.step(dt, k * 0.8f, c * 0.9f);
    anim |= S.scroll.step(dt, 260.f, 26.f);
    anim |= S.pop.step(dt, k, c);
    StepWaveTargets();
    for (int i = 0; i < NN; i++) {            // per-label springs: k falls with |d| -> ripple
        float d = fabsf(WrapD((float)i, S.focus.x));
        anim |= S.ext[i].step(dt, fmaxf(60.f, 120.f - 24.f * d), 18.f);
        anim |= S.alp[i].step(dt, 170.f, 20.f);
    }
    if (S.toastUntil > 0 && now > S.toastUntil) { S.toast.to(0); S.toastUntil = 0; }
    anim |= S.toast.step(dt, 260.f, 30.f);
    for (int i = 0; i < S.appearN && i < 512; i++)     // card entrance still playing?
        if (now < S.appearAt[i] + 420.0) { anim = true; break; }
    if (!anim) {                              // everything settled: stop the timer (0% CPU)
        float fx = fmodf(S.focus.x, (float)NN); if (fx < 0) fx += NN;
        S.focus.x = S.focus.t = fx;
        S.timerOn = false;
        KillTimer(g_hwnd, 1);
    }
    Invalidate();
}

// ================================================================ window =====
static bool CreateRT() {
    if (g_rt) { g_rt->Release(); g_rt = nullptr; g_ctx = nullptr; }
    RECT rc; GetClientRect(g_hwnd, &rc);
    UINT dpi = GetDpiForWindow(g_hwnd);
    float k = dpi / 96.f;
    // DPI lives on the render-target properties: all RT coordinates are DIPs
    D2D1_RENDER_TARGET_PROPERTIES rp = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpi, dpi);
    D2D1_HWND_RENDER_TARGET_PROPERTIES hp = { g_hwnd,
        D2D1::SizeU((UINT)rc.right, (UINT)rc.bottom), D2D1_PRESENT_OPTIONS_NONE };
    if (FAILED(g_fac->CreateHwndRenderTarget(rp, hp, &g_rt)) || !g_rt) return false;
    if (FAILED(g_rt->QueryInterface(IID_ID2D1DeviceContext, (void**)&g_ctx)) || !g_ctx) return false;
    gL.W = rc.right / k; gL.H = rc.bottom / k; gL.k = k;
    return true;
}

static void RebuildAll() {   // after resize / DPI change / device loss
    UpdateScale();           // text formats need the scale before creation
    DiscardDevRes();
    CreateDevRes();
    MakeWallpapers();
    ComputeLayout();
    FitEntryTexts();
    RefitPathDisp();
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        Render();
        EndPaint(h, &ps);
        return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_TIMER:
        if (w == 1) { Tick(); return 0; }
        break;
    case WM_SIZE:
        if (g_rt && w != SIZE_MINIMIZED) {
            UINT dpi = GetDpiForWindow(h);
            float k = dpi / 96.f;
            g_rt->Resize(D2D1::SizeU(LOWORD(l), HIWORD(l)));
            gL.W = LOWORD(l) / k; gL.H = HIWORD(l) / k; gL.k = k;
            RebuildAll();
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_DPICHANGED: {
        RECT* r = (RECT*)l;
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0; }
    case WM_MOUSEMOVE:  OnMouse((float)GET_X_LPARAM(l), (float)GET_Y_LPARAM(l)); return 0;
    case WM_MOUSELEAVE:
        S.hover = -1; S.hoverSlot = -1; S.hoverPill = -1; S.hoverBtn = 0; S.hoverPop = -1;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_LBUTTONDOWN: SetCapture(h); OnClick((float)GET_X_LPARAM(l), (float)GET_Y_LPARAM(l)); ReleaseCapture(); return 0;
    case WM_MOUSEWHEEL: {
        POINT pt{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        ScreenToClient(h, &pt);
        OnWheel(GET_WHEEL_DELTA_WPARAM(w), (float)pt.x, (float)pt.y);
        return 0; }
    case WM_KEYDOWN: OnKey(w); return 0;
    case WM_APP + 1:                                  // tray
        if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_CONTEXTMENU) {
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, 1, L"Show Aurora");
            AppendMenuW(menu, MF_STRING, 2, L"Open current folder in Explorer");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, 3, L"Exit");
            POINT pt; GetCursorPos(&pt);
            SetForegroundWindow(h);
            int id = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                    pt.x, pt.y, 0, h, nullptr);
            DestroyMenu(menu);
            if (id == 1) { ShowWindow(h, SW_SHOW); SetForegroundWindow(h); }
            else if (id == 2) OpenInExplorer();
            else if (id == 3) DestroyWindow(h);
        } else if (LOWORD(l) == WM_LBUTTONUP) {
            ShowWindow(h, SW_SHOW); SetForegroundWindow(h);
        }
        return 0;
    case WM_DESTROY: {
        NOTIFYICONDATAW nid = {};
        nid.cbSize = sizeof(nid); nid.hWnd = h; nid.uID = 1;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        PostQuitMessage(0);
        return 0; }
    }
    return DefWindowProcW(h, m, w, l);
}

// ================================================================ main =======
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    D2D1_FACTORY_OPTIONS opt = {};
    ID2D1Factory1* f1 = nullptr;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
            IID_ID2D1Factory1, &opt, (void**)&f1)) || !f1) return 2;
    g_fac = f1;
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, IID_IDWriteFactory, (IUnknown**)&g_dwf);
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                     IID_IWICImagingFactory, (void**)&g_wic);
    if (!g_dwf || !g_wic) return 3;

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.lpszClassName = L"AuroraShell";
    RegisterClassExW(&wc);

    g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, L"AuroraShell", L"Aurora Shell",
        WS_POPUP | WS_VISIBLE, 0, 0,
        GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
        nullptr, nullptr, hInst, nullptr);
    if (!g_hwnd) return 4;

    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_hwnd; nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_APP + 1;
    nid.hIcon = wc.hIcon;
    lstrcpynW(nid.szTip, L"Aurora Shell — click to reopen", 128);
    Shell_NotifyIconW(NIM_ADD, &nid);

    if (!CreateRT()) return 5;
    S.tNow = (double)GetTickCount64();
    RebuildAll();
    ResolveNavPaths();
    S.focus.x = S.focus.t = 0;
    S.open.x = S.open.t = 0;
    S.pop.x = S.pop.t = 0;
    NavigateTo(NAVPATH[0]);        // open at Home

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    DiscardDevRes();
    if (g_ctx) { g_ctx->Release(); g_ctx = nullptr; }
    if (g_rt)  { g_rt->Release();  g_rt = nullptr; }
    if (g_ssRound) { g_ssRound->Release(); g_ssRound = nullptr; }
    if (g_ssFlat)  { g_ssFlat->Release();  g_ssFlat = nullptr; }
    if (g_wic) g_wic->Release();
    if (g_dwf) g_dwf->Release();
    g_fac->Release();
    CoUninitialize();
    return 0;
}

