// Window, input handling, widgets and actions.
#include "ui_internal.h"
#include "../settings.h"
#include "../system.h"
#include "../memory.h"
#include <windowsx.h>
#include <dwmapi.h>
#include <shobjidl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <math.h>
#include <string.h>
#include <wchar.h>

Ui u;

namespace {
enum { TIMER_ANIM = 1, TIMER_GRAPH = 2, WM_EDIT_KEY = WM_APP + 50 };
MemReader gUiReader;
bool gGraphTimer;
const float TITLE_H = 32;
const float RESIZE_BAND = 6;

LARGE_INTEGER gFreq;
}

// ---------------------------------------------------------------- time and animation
double NowSec() {
    if (!gFreq.QuadPart) QueryPerformanceFrequency(&gFreq);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)gFreq.QuadPart;
}

float EaseOut(float t) {
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    float k = 1 - t;
    return 1 - k * k * k;
}

float AnimT(double start, double dur) {
    if (!g.animations || dur <= 0) return 1;
    float t = (float)((u.now - start) / dur);
    if (t < 1) { u.animating = true; return t < 0 ? 0 : t; }
    return 1;
}

float HoverT(int id) {
    if (!id) return 0;
    if (id == u.hvA) return EaseOut(AnimT(u.hvAStart, 0.15));
    if (id == u.hvB) return u.hvBFrom * (1 - AnimT(u.hvBStart, 0.10));
    return 0;
}

Color C(uint32_t v) { return Rgba(v); }

void Invalidate() { if (u.hwnd) InvalidateRect(u.hwnd, nullptr, FALSE); }

// ---------------------------------------------------------------- hits and focus
static RectF gFocusRect[MAX_FOCUS];

static void AddFocusRect(int id, RectF r) {
    if (!u.collectFocus || u.measuring) return;
    for (int i = 0; i < u.focusCount; i++) if (u.focusOrder[i] == id) return;
    if (u.focusCount < MAX_FOCUS) { gFocusRect[u.focusCount] = r; u.focusOrder[u.focusCount++] = id; }
}

void AddFocus(int id) { AddFocusRect(id, R(0, 0, 0, 0)); }
void AddFocusAt(int id, RectF windowRect) { AddFocusRect(id, windowRect); }

static bool FocusRectOf(int id, RectF* out) {
    for (int i = 0; i < u.focusCount; i++) if (u.focusOrder[i] == id) { *out = gFocusRect[i]; return true; }
    return false;
}

void AddHit(RectF r, int id, float radius, bool disabled, const wchar_t* tip, bool focusable) {
    if (u.measuring) return;
    RectF w = R(r.x + u.ox, r.y + u.oy, r.w, r.h);
    RectF full = w;
    if (focusable && !disabled) AddFocusRect(id, full);
    if (u.hitClipOn) {
        // Scrolling content: clip hit regions to the visible area.
        RectF c = u.hitClip;
        if (w.b() <= c.y || w.y >= c.b()) return;
        if (w.y < c.y) { w.h -= c.y - w.y; w.y = c.y; }
        if (w.b() > c.b()) w.h = c.b() - w.y;
    }
    if (u.hitCount < MAX_HITS) {
        Hit& h = u.hits[u.hitCount++];
        h.r = w;
        h.full = full;
        h.clip = u.hitClip;
        h.clipped = u.hitClipOn;
        h.id = id;
        h.radius = radius;
        h.disabled = disabled;
        h.tip = tip;
    }
}

static const Hit* FindHit(int id) {
    for (int i = u.hitCount - 1; i >= 0; i--) if (u.hits[i].id == id) return &u.hits[i];
    return nullptr;
}

static const Hit* HitAt(float x, float y) {
    for (int i = u.hitCount - 1; i >= 0; i--) if (u.hits[i].r.contains(x, y)) return &u.hits[i];
    return nullptr;
}

// ---------------------------------------------------------------- drawing wrappers
void DFill(RectF r, Color c) { if (!u.measuring) u.gfx.Fill(r, c); }
void DFillRR(RectF r, float rad, Color c) { if (!u.measuring) u.gfx.FillRR(r, rad, c); }
void DStroke(RectF r, float rad, Color c, float w) { if (!u.measuring) u.gfx.StrokeRR(r, rad, c, w); }
void DLine(float x0, float y0, float x1, float y1, Color c, float w, ID2D1StrokeStyle* s) { if (!u.measuring) u.gfx.Line(x0, y0, x1, y1, c, w, s); }
TextSize DText(const wchar_t* s, RectF r, TextStyle st, Color c, unsigned flags) {
    return u.gfx.Text(s, r, st, c, u.measuring ? (flags | TF_MEASURE) : flags);
}
void DIcon(int icon, float x, float y, float size, Color c) { if (!u.measuring) u.gfx.Icon(icon, x, y, size, c); }
void DHLine(float x0, float x1, float y, Color c) { if (!u.measuring) u.gfx.Fill(R(x0, y, x1 - x0, u.gfx.Hair()), c); }

void Spinner(float x, float y, float size) {
    if (u.measuring) return;
    float angle = 0;
    if (g.animations) { angle = (float)fmod(u.now * 400.0, 360.0); u.animating = true; }
    u.gfx.Spinner(x, y, size, angle, C(u.tc.track), C(u.tc.accent), 2.0f);
}

// ---------------------------------------------------------------- widgets
float ButtonWidth(const wchar_t* label, int icon, bool compact, bool large) {
    float pad = large ? 20.0f : compact ? 10.0f : 12.0f;
    float gap = compact ? 6.0f : 8.0f;
    float w = u.gfx.Measure(label, (large) ? TS_BODY_STRONG : TS_BODY).w;
    if (icon >= 0) w += 16 + gap;
    w = ceilf(w + pad * 2 + 2);
    if (large && w < 136) w = 136;
    return w;
}

void Button(RectF r, int id, const wchar_t* label, int icon, BtnKind kind, bool compact, bool disabled, const wchar_t* tip) {
    AddHit(r, id, 6, disabled, tip, true);
    if (u.measuring) return;
    const ThemeColors& t = u.tc;
    float hv = disabled ? 0 : HoverT(id);
    bool down = !disabled && u.pressed == id && u.hover == id;
    Color bg, border, fg;
    bool large = r.h >= 40;
    if (disabled) {
        bg = kind == BTN_GHOST ? C(0) : C(t.disabled_bg);
        border = kind == BTN_GHOST ? C(0) : C(t.disabled_border);
        fg = C(t.disabled_text);
    } else if (kind == BTN_PRIMARY) {
        bg = down ? C(t.accent_pressed) : Lerp(C(t.accent), C(t.accent_hover), hv);
        border = bg;
        fg = C(t.on_accent);
    } else if (kind == BTN_SECONDARY) {
        bg = down ? C(t.surface_3) : Lerp(C(t.surface), C(t.surface_2), hv);
        border = C(t.control_border);
        fg = C(t.text);
    } else {
        bg = down ? C(t.surface_3) : Alpha(C(t.surface_2), hv);
        border = C(0);
        fg = C(t.text);
    }
    u.gfx.FillRR(r, 6, bg);
    if (border.a > 0 && kind != BTN_PRIMARY) u.gfx.StrokeRR(r, 6, border, u.gfx.Hair());
    TextStyle ts = (kind == BTN_PRIMARY || large) ? TS_BODY_STRONG : TS_BODY;
    float gap = compact ? 6.0f : 8.0f;
    float tw = u.gfx.Measure(label, ts).w;
    float total = tw + (icon >= 0 ? 16 + gap : 0);
    float x = r.x + (r.w - total) / 2;
    // Icons trail the label for disclosure chevrons, lead otherwise.
    bool trailing = icon == IC_CHEVRON_DOWN || icon == IC_CHEVRON_UP || icon == IC_EXTERNAL;
    if (icon >= 0 && !trailing) { u.gfx.Icon(icon, u.gfx.Snap(x), u.gfx.Snap(r.y + (r.h - 16) / 2), 16, fg); x += 16 + gap; }
    u.gfx.Text(label, R(x, r.y, tw + 4, r.h), ts, fg, TF_VCENTER);
    if (icon >= 0 && trailing) u.gfx.Icon(icon, u.gfx.Snap(x + tw + gap), u.gfx.Snap(r.y + (r.h - 16) / 2), 16, fg);
}

void IconButton(RectF r, int id, int icon, float iconSize, bool disabled, const wchar_t* tip) {
    AddHit(r, id, 6, disabled, tip, true);
    if (u.measuring) return;
    const ThemeColors& t = u.tc;
    float hv = disabled ? 0 : HoverT(id);
    bool down = !disabled && u.pressed == id && u.hover == id;
    Color bg = down ? C(t.surface_3) : Alpha(C(t.surface_2), hv);
    u.gfx.FillRR(r, 6, bg);
    Color fg = disabled ? C(t.disabled_text) : Lerp(C(t.text_2), C(t.text), down ? 1 : hv);
    u.gfx.Icon(icon, u.gfx.Snap(r.x + (r.w - iconSize) / 2), u.gfx.Snap(r.y + (r.h - iconSize) / 2), iconSize, fg);
}

float SegWidth(const wchar_t* const* labels, int n, bool compact) {
    float w = 2 * 1 + 2 * 2 + (n - 1) * 2;
    for (int i = 0; i < n; i++) {
        w += ceilf(u.gfx.Measure(labels[i], compact ? TS_CAPTION_STRONG : TS_BODY_STRONG).w) + (compact ? 16 : 20) + 2;
    }
    return w;
}

void Segmented(RectF r, int kind, const wchar_t* const* labels, int n, int sel, bool compact, bool disabled) {
    const ThemeColors& t = u.tc;
    if (!u.measuring) {
        u.gfx.FillRR(r, 6, C(t.surface_2));
        u.gfx.StrokeRR(r, 6, C(t.border), u.gfx.Hair());
    }
    float x = r.x + 3, bh = compact ? 22.0f : 26.0f, y = r.y + (r.h - bh) / 2;
    for (int i = 0; i < n; i++) {
        float w = ceilf(u.gfx.Measure(labels[i], compact ? TS_CAPTION_STRONG : TS_BODY_STRONG).w) + (compact ? 16 : 20) + 2;
        RectF b = R(x, y, w, bh);
        int id = MakeId(kind, i);
        AddHit(b, id, 4, disabled, nullptr, i == sel);
        if (!u.measuring) {
            bool on = i == sel;
            float hv = disabled || on ? 0 : HoverT(id);
            if (on) {
                if (disabled) {
                    u.gfx.FillRR(b, 4, C(t.disabled_bg));
                    u.gfx.StrokeRR(b, 4, C(t.disabled_border), u.gfx.Hair());
                } else {
                    u.gfx.FillRR(R(b.x, b.y + 1, b.w, b.h), 4, Alpha(C(0x10161C1F), 1.0f));
                    u.gfx.FillRR(b, 4, C(t.seg_selected));
                    u.gfx.StrokeRR(b, 4, C(t.control_border), u.gfx.Hair());
                }
            } else if (hv > 0) {
                u.gfx.FillRR(b, 4, Alpha(C(t.surface_3), hv));
            }
            Color fg = disabled ? C(t.disabled_text) : on ? C(t.text) : Lerp(C(t.text_2), C(t.text), hv);
            TextStyle ts = compact ? (on ? TS_CAPTION_STRONG : TS_CAPTION) : (on ? TS_BODY_STRONG : TS_BODY);
            u.gfx.Text(labels[i], b, ts, fg, TF_CENTER | TF_VCENTER);
        }
        x += w + 2;
    }
}

float SwitchWidth() { return 24 + 8 + 40; }

void Switch(float right, float cy, int tg, bool on, bool disabled) {
    const ThemeColors& t = u.tc;
    RectF sw = R(right - 40, u.gfx.Snap(cy - 10), 40, 20);
    int id = MakeId(K_TOGGLE, tg);
    AddHit(R(right - SwitchWidth(), cy - 14, SwitchWidth(), 28), id, 10, disabled, nullptr, true);
    if (u.measuring) return;
    float target = on ? 1.0f : 0.0f;
    float& a = u.toggleAnim[tg];
    if (a < -0.5f) a = target;
    if (a != target) {
        float step = g.animations ? 1.0f / 9.0f : 1.0f;   // about 150 ms at 60 fps
        a += a < target ? step : -step;
        if ((on && a > 1) || (!on && a < 0)) a = target;
        if (fabsf(a - target) < 0.001f) a = target;
        if (a != target) u.animating = true;
    }
    float k = EaseOut(a);
    float hv = disabled ? 0 : HoverT(id);
    u.gfx.Text(on ? L"On" : L"Off", R(sw.x - 8 - 40, cy - 10, 40, 20), TS_BODY, disabled ? C(t.disabled_text) : C(t.text_2), TF_RIGHT | TF_VCENTER);
    Color offBg = Lerp(C(t.surface), C(t.surface_2), hv);
    Color onBg = Lerp(C(t.accent), C(t.accent_hover), hv);
    Color bg, border, knob;
    if (disabled) {
        bg = on ? C(t.disabled_text) : C(t.disabled_bg);
        border = C(t.disabled_text);
        knob = on ? C(t.disabled_bg) : C(t.disabled_text);
    } else {
        bg = Lerp(offBg, onBg, k);
        border = Lerp(C(t.border_strong), onBg, k);
        knob = Lerp(C(t.text_2), C(t.on_accent), k);
    }
    u.gfx.FillRR(sw, 10, bg);
    u.gfx.StrokeRR(sw, 10, border, 1);
    u.gfx.FillCircle(sw.x + 10 + 20 * k, sw.y + 10, 6, knob);
}

static int StepIcon(StepState s) {
    switch (s) {
    case SS_DONE: return IC_CHECK_CIRCLE;
    case SS_SKIPPED: return IC_SKIP;
    case SS_FAILED: return IC_X_CIRCLE;
    default: return IC_PENDING;
    }
}

void Steps(RectF r, const StepInfo* steps) {
    const ThemeColors& t = u.tc;
    for (int i = 0; i < STEP_COUNT; i++) {
        const StepInfo& s = steps[i];
        float y = r.y + i * 28;
        float cy = y + 14;
        if (u.measuring) continue;
        if (s.state == SS_RUNNING) Spinner(r.x, cy - 8, 16);
        else {
            Color ic = s.state == SS_DONE ? C(t.success) : s.state == SS_FAILED ? C(t.danger) : C(t.text_3);
            u.gfx.Icon(StepIcon(s.state), r.x, u.gfx.Snap(cy - 8), 16, ic);
        }
        wchar_t st[96], gb[32];
        switch (s.state) {
        case SS_PENDING: lstrcpynW(st, L"Pending", 96); break;
        case SS_RUNNING: lstrcpynW(st, L"Clearing\x2026", 96); break;
        case SS_DONE:
            if (s.freedGB >= 0.005) { FormatGB(s.freedGB, gb, 32); Fmt(st, 96, L"Done \x00B7 %s", gb); }
            else lstrcpynW(st, L"Done", 96);
            break;
        case SS_SKIPPED: Fmt(st, 96, L"Skipped \x00B7 %s", s.detail[0] ? s.detail : L"off"); break;
        case SS_FAILED: Fmt(st, 96, L"Failed \x00B7 %s", s.detail[0] ? s.detail : L"error"); break;
        }
        Color stc = s.state == SS_RUNNING ? C(t.accent_text) : s.state == SS_FAILED ? C(t.danger) : C(t.text_3);
        TextSize sw = u.gfx.Text(st, R(r.x, y, r.w, 28), TS_CAPTION, stc, TF_RIGHT | TF_VCENTER | TF_TABULAR);
        Color lc = (s.state == SS_PENDING || s.state == SS_SKIPPED) ? C(t.text_2) : C(t.text);
        u.gfx.Text(kStepLabels[i], R(r.x + 26, y, r.w - 26 - sw.w - 8, 28), s.state == SS_RUNNING ? TS_BODY_STRONG : TS_BODY, lc, TF_VCENTER | TF_ELLIPSIS);
    }
}

// ---------------------------------------------------------------- state helpers
bool ClearEnabled() { return g.elevated && !g.clearing.active && AnyOpEnabled(); }

const wchar_t* ClearTip() {
    if (!g.elevated) return L"Needs administrator rights";
    if (!AnyOpEnabled()) return L"Nothing is selected in Settings \x203A What to clear";
    if (g.clearing.active) return L"A clear is running";
    return L"Clear now (Ctrl+Enter)";
}

bool IsDisabledToggle(int tg) { (void)tg; return false; }

void ShowToast(const wchar_t* text) {
    lstrcpynW(u.toast, text, 192);
    u.toastStart = NowSec();
    Invalidate();
}

void NumberBounds(int field, int* lo, int* hi) {
    if (field == NUM_TIMER) { *lo = 1; *hi = g.set.timerUnit ? 24 : 720; }
    else { *lo = 1; *hi = 120; }
}

// ---------------------------------------------------------------- page file settings
void PfRefresh(bool reset) {
    PageFileEdit& p = u.pf;
    ULONGLONG now = GetTickCount64();
    if (!reset && p.loadedAt && now - p.loadedAt < 1000) return;
    bool keep = !reset && p.loadedAt && PfDirty();
    PageFileLoad(&p.now);
    p.loadedAt = now;
    if (keep) return;
    p.custom = p.now.custom;
    if (p.now.custom) {
        p.mb[0] = p.now.minMB;
        p.mb[1] = p.now.maxMB;
        return;
    }
    // Starting point for a custom size: the current size up to the most Windows would use, in whole GB.
    int most = (int)p.now.managedMaxGB * 1024, least = (int)(p.now.sizeGB + 0.5) * 1024;
    if (most < 1024) most = 1024;
    if (least < 1024) least = 1024;
    int limit = PfLimitMB();
    if (most < least) most = least;
    p.mb[0] = least < limit ? least : limit;
    p.mb[1] = most < limit ? most : limit;
}

bool PfDirty() {
    const PageFileEdit& p = u.pf;
    if (p.custom != p.now.custom) return true;
    return p.custom && (p.mb[0] != p.now.minMB || p.mb[1] != p.now.maxMB);
}

int PfTopMB() {
    double mb = floor(u.pf.now.driveGB) * 1024;
    if (mb < 2048) mb = 2048;
    return mb > PF_MAX_MB ? PF_MAX_MB : (int)mb;
}

int PfLimitMB() {
    double room = u.pf.now.freeGB + u.pf.now.sizeGB;   // the current page file's space gets reused
    double mb = room >= 1 ? floor(room) * 1024 : floor(room * 1024);
    if (mb < PF_MIN_MB) mb = PF_MIN_MB;
    int top = PfTopMB();
    return mb > top ? top : (int)mb;
}

// The slider's scale: every doubling takes the same distance, so small sizes are easy to pick.
static const int PF_SLIDER_MIN = 256;

float PfPosition(int mb) {
    if (mb <= PF_SLIDER_MIN) return 0;
    int top = PfTopMB();
    if (mb >= top) return 1;
    return logf((float)mb / PF_SLIDER_MIN) / logf((float)top / PF_SLIDER_MIN);
}

// Step between slider positions around a size.
static int PfStep(int mb) {
    return mb < 1024 ? 256 : mb < 4096 ? 512 : mb < 32 * 1024 ? 1024 : mb < 64 * 1024 ? 2048
         : mb < 256 * 1024 ? 4096 : mb < 512 * 1024 ? 8192 : mb < 2048 * 1024 ? 16384 : 65536;
}

static int PfFromPosition(float t) {
    int top = PfTopMB();
    if (t >= 1) return top;
    if (t < 0) t = 0;
    int mb = (int)(PF_SLIDER_MIN * expf(t * logf((float)top / PF_SLIDER_MIN)) + 0.5f);
    int st = PfStep(mb);
    mb = (mb + st / 2) / st * st;
    return mb < PF_SLIDER_MIN ? PF_SLIDER_MIN : mb > top ? top : mb;
}

// Sets one end. The other end moves along if it would otherwise be passed.
static void PfSet(int which, int mb) {
    PageFileEdit& p = u.pf;
    int limit = PfLimitMB();
    if (mb < PF_MIN_MB) mb = PF_MIN_MB;
    if (mb > limit) mb = limit;
    p.mb[which] = mb;
    if (which == 0 && p.mb[1] < mb) p.mb[1] = mb;
    if (which == 1 && p.mb[0] > mb) p.mb[0] = mb;
    Invalidate();
}

// The next multiple of a step above or below.
static int NextStep(int mb, int step, int dir) {
    return dir > 0 ? (mb / step + 1) * step : ((mb + step - 1) / step - 1) * step;
}

static void PfMoveHandle(int which, int dir, int count) {
    int mb = u.pf.mb[which], top = PfTopMB();
    for (int i = 0; i < count; i++) {
        mb = NextStep(mb, PfStep(dir < 0 && mb > PF_SLIDER_MIN ? mb - 1 : mb), dir);
        if (mb < PF_SLIDER_MIN) mb = PF_SLIDER_MIN;
        if (mb > top) mb = top;
    }
    PfSet(which, mb);
}

static void PfDragTo(float x) {
    PageFileEdit& p = u.pf;
    const Hit* h = FindHit(MakeId(K_PF_TRACK));
    if (!h || p.drag < 0) return;
    if (p.drag == 2) {   // both handles share a spot: the first movement decides which one is meant
        if (fabsf(x - p.dragX) < 2) return;
        p.drag = x < p.dragX ? 0 : 1;
        u.focus = u.pressed = MakeId(K_PF_HANDLE, p.drag);
    }
    PfSet(p.drag, PfFromPosition((x - h->full.x - 9) / (h->full.w - 18)));
}

static void PfStartDrag(float x) {
    PageFileEdit& p = u.pf;
    const Hit* h = FindHit(MakeId(K_PF_TRACK));
    if (!h) return;
    float w = h->full.w - 18, at[2];
    for (int i = 0; i < 2; i++) at[i] = h->full.x + 9 + PfPosition(p.mb[i]) * w;
    p.dragX = x;
    bool on = fabsf(x - at[0]) <= 10 || fabsf(x - at[1]) <= 10;   // on a handle, not the track
    if (at[1] - at[0] < 4 && on) p.drag = 2;
    else p.drag = fabsf(x - at[0]) < fabsf(x - at[1]) || (at[1] - at[0] < 4 && x < at[0]) ? 0 : 1;
    int id = MakeId(K_PF_HANDLE, p.drag == 0 ? 0 : 1);
    SetFocusId(id);
    u.pressed = id;
    SetCapture(u.hwnd);
    if (!on) PfDragTo(x);
}

int PfWarnings(PageFileWarning* out) {
    const PageFileEdit& p = u.pf;
    int n = 0;
    double minGB = p.mb[0] / 1024.0, maxGB = p.custom ? p.mb[1] / 1024.0 : p.now.managedMaxGB;
    double room = p.now.freeGB + p.now.sizeGB;   // the current page file's space gets reused
    wchar_t a[32], b[32], drive = (wchar_t)(L'A' + p.now.drive);
    // Committed memory has to fit in RAM plus the page file.
    if (g.mem.valid && g.mem.commitGB >= 0.9 * (g.mem.totalGB + maxGB)) {
        FormatGB(g.mem.commitGB, a, 32);
        FormatGB(g.mem.totalGB + maxGB, b, 32);
        PageFileWarning& w = out[n++];
        w.strong = true; w.blocks = false;
        Fmt(w.text, 200, L"Apps could run out of memory. Committed memory is %s now, and RAM plus this maximum is %s.", a, b);
    }
    if (!p.custom) return n;
    if (minGB > room) {
        FormatGB(room, a, 32);
        PageFileWarning& w = out[n++];
        w.strong = w.blocks = true;
        Fmt(w.text, 200, L"The minimum doesn\x2019t fit. %c: has room for %s.", drive, a);
    } else if (maxGB > room) {
        FormatGB(room, a, 32);
        PageFileWarning& w = out[n++];
        w.strong = true; w.blocks = false;
        Fmt(w.text, 200, L"The page file can\x2019t reach this maximum. %c: has room for %s.", drive, a);
    } else if (maxGB > room * 0.9) {
        FormatGB(room - maxGB, a, 32);
        PageFileWarning& w = out[n++];
        w.strong = true; w.blocks = false;
        Fmt(w.text, 200, L"At its maximum, the page file would use over 90%% of the space available on %c:, leaving %s free.", drive, a);
    }
    if (g.mem.valid && maxGB > g.mem.totalGB * 3 && maxGB > 4) {
        PageFileWarning& w = out[n++];
        w.strong = w.blocks = false;
        lstrcpynW(w.text, L"This is more than three times your RAM, the most Windows would use itself.", 200);
    }
    if (p.mb[0] < 1024 && n < MAX_PF_WARNINGS) {
        PageFileWarning& w = out[n++];
        w.strong = w.blocks = false;
        lstrcpynW(w.text, p.mb[0] < 200 ? L"With a minimum under 200 MB, Windows may not be able to record details if it crashes."
                                        : L"With a small minimum, Windows has to enlarge the page file more often.", 200);
    }
    return n;
}

bool PfCanApply() {
    if (!g.elevated || u.pf.now.count != 1 || !PfDirty()) return false;
    PageFileWarning w[MAX_PF_WARNINGS];
    int n = PfWarnings(w);
    for (int i = 0; i < n; i++) if (w[i].blocks) return false;
    return true;
}

// "Managed by Windows" or "16 GB to 128 GB"
void PfDescribe(bool custom, int minMB, int maxMB, wchar_t* out, int cap) {
    if (!custom) { lstrcpynW(out, L"managed by Windows", cap); return; }
    wchar_t a[24], b[24];
    FormatMB(minMB, a, 24);
    FormatMB(maxMB, b, 24);
    Fmt(out, cap, L"%s to %s", a, b);
}

static void PfApply() {
    wchar_t err[160];
    PageFileEdit& p = u.pf;
    if (!PageFileApply(p.now, p.custom, p.mb[0], p.mb[1], err, 160)) {
        ShowToast(err);
        return;
    }
    PfRefresh(true);
    if (p.now.restartPending) OpenDialog(DLG_PF_RESTART);
    else ShowToast(L"The page file is back to the size Windows started with.");
}

// ---------------------------------------------------------------- number boxes
int NumberValue(int field) {
    if (field == NUM_PF_MIN || field == NUM_PF_MAX) return u.pf.mb[field - NUM_PF_MIN];
    return field == NUM_TIMER ? g.set.timerVal : g.set.cooldown;
}

void NumberText(int field, wchar_t* out, int cap) {
    int v = NumberValue(field);
    bool gb = (field == NUM_PF_MIN || field == NUM_PF_MAX) && !u.pf.inMB;
    if (!gb) { Fmt(out, cap, L"%d", v); return; }
    if (v % 1024 == 0) { Fmt(out, cap, L"%d", v / 1024); return; }
    Fmt(out, cap, L"%.2f", v / 1024.0);
    int n = lstrlenW(out);
    if (n && out[n - 1] == L'0') out[n - 1] = 0;
}

void StepNumber(int field, int dir) {
    if (field == NUM_PF_MIN || field == NUM_PF_MAX) SetNumber(field, NextStep(NumberValue(field), u.pf.inMB ? 256 : 1024, dir));
    else SetNumber(field, NumberValue(field) + dir);
}

void SetNumber(int field, int v) {
    if (field == NUM_PF_MIN || field == NUM_PF_MAX) { PfSet(field - NUM_PF_MIN, v); return; }
    int lo, hi;
    NumberBounds(field, &lo, &hi);
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    if (field == NUM_TIMER) { if (g.set.timerVal != v) { g.set.timerVal = v; ResetTimer(); } }
    else g.set.cooldown = v;
    OnSettingChanged();
}

void CommitNumber() {
    if (u.numEditing < 0) return;
    int f = u.numEditing;
    u.numEditing = -1;
    if (u.numBuf[0]) {
        double v = 0, place = 0;
        for (const wchar_t* p = u.numBuf; *p; p++) {
            if (*p == L'.') place = 1;
            else if (place > 0) { place /= 10; v += (*p - L'0') * place; }
            else v = v * 10 + (*p - L'0');
        }
        bool size = f == NUM_PF_MIN || f == NUM_PF_MAX;
        wchar_t was[16];
        NumberText(f, was, 16);
        if (size && lstrcmpW(was, u.numBuf) == 0) { Invalidate(); return; }   // unchanged: keep the exact size
        if (size && !u.pf.inMB) v *= 1024;
        SetNumber(f, v > PF_MAX_MB ? PF_MAX_MB : (int)(v + 0.5));
    }
    Invalidate();
}

void SetFocusId(int id) {
    if (u.numEditing >= 0 && id != MakeId(K_NUM, u.numEditing)) CommitNumber();
    u.focus = id;
    if (id == MakeId(K_EX_INPUT) && u.exEdit) SetFocus(u.exEdit);
    else if (id == MakeId(K_PICK_FILTER) && u.pickEdit) SetFocus(u.pickEdit);
    else if (GetFocus() != u.hwnd && u.hwnd) SetFocus(u.hwnd);
    if (KindOf(id) != K_GRAPH && !u.mouseIn) u.graphHoverF = -1;
    // Keep the focused row visible in the picker list.
    if (u.pickerOpen && KindOf(id) == K_PICK_ROW) {
        RectF fr;
        if (FocusRectOf(id, &fr) && fr.h > 0) {
            float top = u.pickViewTop, bot = u.pickViewTop + u.pickViewH;
            if (fr.y < top) u.pickScroll -= top - fr.y;
            else if (fr.b() > bot) u.pickScroll += fr.b() - bot;
            if (u.pickScroll < 0) u.pickScroll = 0;
        }
    }
    // Keep the focused control visible in the main view's scrolling middle.
    if (u.view == 0 && !u.pickerOpen && u.midH > 0) {
        RectF fr;
        if (FocusRectOf(id, &fr) && fr.h > 0 && fr.y >= u.midTop - 200 && fr.b() <= u.midTop + u.midH + 400) {
            float top = u.midTop, bot = u.midTop + u.midH;
            if (fr.b() > top && fr.y < bot + 400) {
                if (fr.y < top + 4) u.mainScroll -= (top + 4) - fr.y;
                else if (fr.b() > bot - 4) u.mainScroll += fr.b() - (bot - 4);
                if (u.mainScroll < 0) u.mainScroll = 0;
            }
        }
    }
    // Keep the focused control visible in the scrolling settings page.
    if (u.view == 1 && !u.pickerOpen) {
        RectF fr;
        if (FocusRectOf(id, &fr) && u.viewH > 0 && fr.h > 0) {
            float top = u.viewTop, bot = u.viewTop + u.viewH;
            if (fr.y < top + 8) u.scroll -= (top + 8) - fr.y;
            else if (fr.b() > bot - 8) u.scroll += fr.b() - (bot - 8);
            if (u.scroll < 0) u.scroll = 0;
        }
    }
    Invalidate();
}

// ---------------------------------------------------------------- actions
void OpenSettings(int anchor) {
    u.rangeOpen = false;
    if (u.view != 1) {
        u.view = 1;
        u.viewDir = 1;
        u.viewAnimStart = NowSec();
        u.scroll = 0;
        StrListFree(&u.running);
        ListRunningProcesses(&u.running);
        PfRefresh(true);
    }
    u.scrollAnchor = anchor;
    u.focus = anchor == 1 ? MakeId(K_TOGGLE, TG_TIMER) : MakeId(K_BACK);
    if (GetFocus() != u.hwnd) SetFocus(u.hwnd);
    Invalidate();
}

void CloseSettings() {
    if (u.view != 1) return;
    CommitNumber();
    ClosePicker();
    u.view = 0;
    u.viewDir = -1;
    u.viewAnimStart = NowSec();
    u.exError[0] = 0;
    u.focus = MakeId(K_GEAR);
    SetFocus(u.hwnd);
    Invalidate();
}

void OpenPicker() {
    StrListFree(&u.procs);
    ListRunningProcesses(&u.procs);
    StrListSort(&u.procs);
    u.pickerOpen = true;
    u.pickerAnimStart = NowSec();
    u.pickScroll = 0;
    if (u.pickEdit) SetWindowTextW(u.pickEdit, L"");
    u.focus = MakeId(K_PICK_FILTER);
    Invalidate();
}

void ClosePicker() {
    if (!u.pickerOpen) return;
    u.pickerOpen = false;
    u.pickEditVisible = false;
    if (u.pickEdit) ShowWindow(u.pickEdit, SW_HIDE);
    u.focus = MakeId(K_PICK_OPEN);
    SetFocus(u.hwnd);
    StrListFree(&u.running);
    ListRunningProcesses(&u.running);
    Invalidate();
}

static bool IsExcluded(const wchar_t* name) {
    for (int i = 0; i < g.set.exCount; i++) if (StrIEq(g.set.ex[i], name)) return true;
    return false;
}

static bool ValidateExclusion(const wchar_t* v) {
    u.exError[0] = 0;
    int n = lstrlenW(v);
    bool badChar = false;
    for (const wchar_t* p = v; *p; p++) if (wcschr(L"\\/:*?\"<>|", *p)) badChar = true;
    bool exe = n > 4 && StrIEq(v + n - 4, L".exe");
    if (!n) lstrcpynW(u.exError, L"Type a process name, for example game.exe.", 128);
    else if (badChar || !exe || n >= EX_NAME_LEN) lstrcpynW(u.exError, L"Use the program\x2019s file name ending in .exe, for example game.exe.", 128);
    else if (IsExcluded(v)) Fmt(u.exError, 128, L"%s is already in the list.", v);
    else if (g.set.exCount >= MAX_EXCLUSIONS) lstrcpynW(u.exError, L"The list is full.", 128);
    return u.exError[0] == 0;
}

static void TrimInPlace(wchar_t* s) {
    int n = lstrlenW(s);
    while (n > 0 && (s[n - 1] == L' ' || s[n - 1] == L'\t')) s[--n] = 0;
    int i = 0;
    while (s[i] == L' ' || s[i] == L'\t') i++;
    if (i) memmove(s, s + i, (size_t)(n - i + 1) * sizeof(wchar_t));
}

void AddExclusionFromEdit() {
    wchar_t v[128];
    GetWindowTextW(u.exEdit, v, 128);
    TrimInPlace(v);
    if (!ValidateExclusion(v)) { Invalidate(); if (u.exEdit) SetFocus(u.exEdit); return; }
    lstrcpynW(g.set.ex[g.set.exCount++], v, EX_NAME_LEN);
    SetWindowTextW(u.exEdit, L"");
    OnSettingChanged();
    Invalidate();
}

static void BrowseForExclusion() {
    wchar_t path[MAX_PATH] = L"", dir[MAX_PATH] = L"";
    SHGetFolderPathW(nullptr, CSIDL_PROGRAM_FILES, nullptr, SHGFP_TYPE_CURRENT, dir);
    OPENFILENAMEW ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = u.hwnd;
    ofn.lpstrTitle = L"Choose a program to exclude";
    ofn.lpstrFilter = L"Programs (*.exe)\0*.exe\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrInitialDir = dir;
    // Shortcuts (.lnk) are resolved to the program they point to.
    ofn.Flags = OFN_NOCHANGEDIR | OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) return;
    // Exclusions match the running process's file name, so keep just that part.
    const wchar_t* name = path;
    for (const wchar_t* p = path; *p; p++) if (*p == L'\\' || *p == L'/') name = p + 1;
    if (!ValidateExclusion(name)) { Invalidate(); return; }
    lstrcpynW(g.set.ex[g.set.exCount++], name, EX_NAME_LEN);
    OnSettingChanged();
    wchar_t msg[128];
    Fmt(msg, 128, L"Added %s.", name);
    ShowToast(msg);
}

static void AddExclusion(const wchar_t* name) {
    if (IsExcluded(name) || g.set.exCount >= MAX_EXCLUSIONS || lstrlenW(name) >= EX_NAME_LEN) return;
    lstrcpynW(g.set.ex[g.set.exCount++], name, EX_NAME_LEN);
    OnSettingChanged();
}

void RemoveExclusion(int i) {
    if (i < 0 || i >= g.set.exCount) return;
    for (int j = i; j < g.set.exCount - 1; j++) lstrcpynW(g.set.ex[j], g.set.ex[j + 1], EX_NAME_LEN);
    g.set.exCount--;
    OnSettingChanged();
    if (g.set.exCount) u.focus = MakeId(K_EX_REMOVE, i < g.set.exCount ? i : g.set.exCount - 1);
    else SetFocusId(MakeId(K_EX_INPUT));
    Invalidate();
}

static void DoToggle(int tg) {
    Settings& s = g.set;
    switch (tg) {
    case TG_STARTUP: {
        wchar_t msg[192];
        bool want = !s.startup;
        if (StartupApply(want, g.elevated, msg, 192)) s.startup = want;
        if (msg[0]) ShowToast(msg);
        break;
    }
    case TG_TIMER: s.timerOn = !s.timerOn; if (s.timerOn) ResetTimer(); break;
    case TG_THR: s.thrOn = !s.thrOn; break;
    case TG_WS: s.ops[STEP_WS] = !s.ops[STEP_WS]; break;
    case TG_MOD: s.ops[STEP_MOD] = !s.ops[STEP_MOD]; break;
    case TG_P0: s.ops[STEP_P0] = !s.ops[STEP_P0]; break;
    case TG_SB: s.ops[STEP_SB] = !s.ops[STEP_SB]; break;
    case TG_NCLEAR: s.notifyClear = !s.notifyClear; break;
    case TG_NSKIP: s.notifySkip = !s.notifySkip; break;
    case TG_NCOMMIT: s.notifyCommit = !s.notifyCommit; break;
    case TG_SSD: s.ssdFriendly = !s.ssdFriendly; break;
    case TG_SMOOTH: s.smoothGraph = !s.smoothGraph; break;
    }
    OnSettingChanged();
}

static bool FileDialog(bool save, wchar_t* path, int cap) {
    OPENFILENAMEW ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    wchar_t docs[MAX_PATH] = L"";
    SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, docs);
    if (save) lstrcpynW(path, L"Clear Memory settings.ini", cap);
    else path[0] = 0;
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = u.hwnd;
    ofn.lpstrFilter = L"Clear Memory settings (*.ini)\0*.ini\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = (DWORD)cap;
    ofn.lpstrInitialDir = docs;
    ofn.lpstrDefExt = L"ini";
    ofn.Flags = OFN_NOCHANGEDIR | OFN_EXPLORER | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    return save ? GetSaveFileNameW(&ofn) != FALSE : GetOpenFileNameW(&ofn) != FALSE;
}

static const wchar_t* FileName(const wchar_t* path) {
    const wchar_t* f = path;
    for (const wchar_t* p = path; *p; p++) if (*p == L'\\' || *p == L'/') f = p + 1;
    return f;
}

void Activate(int id) {
    int k = KindOf(id), i = IdxOf(id);
    switch (k) {
    case K_GEAR: OpenSettings(0); break;
    case K_MIN: ShowWindow(u.hwnd, SW_MINIMIZE); break;
    case K_CLOSE: UiRequestClose(); break;
    case K_CLEAR: if (ClearEnabled()) StartClear(SRC_MANUAL, false); break;
    case K_RANGE_BTN:
        u.rangeOpen = !u.rangeOpen;
        u.rangeHot = g.set.range;
        u.rangeAnimStart = NowSec();
        u.focus = id;
        break;
    case K_RANGE_ITEM:
        if (i >= 0 && i < GRAPH_RANGES) { g.set.range = i; OnSettingChanged(); }
        u.rangeOpen = false;
        u.focus = MakeId(K_RANGE_BTN);
        break;
    case K_RANGE_DISMISS: u.rangeOpen = false; break;
    case K_PF_BTN: g.set.pageFile = !g.set.pageFile; u.focus = id; OnSettingChanged(); break;
    case K_LINE:
        if (i >= 0 && i < CH_LINES) { g.set.lines[i] = !g.set.lines[i]; u.focus = id; OnSettingChanged(); }
        break;
    case K_TITLE_STAT:
        if (i >= 0 && i < TITLE_STATS) { g.set.title[i] = !g.set.title[i]; u.focus = id; OnSettingChanged(); }
        break;
    case K_DETAILS: u.details = !u.details; if (u.details) u.mainScroll = 100000; Invalidate(); break;
    case K_RETRY: StartClear(SRC_MANUAL, false); break;
    case K_FORCE: StartClear(SRC_MANUAL, true); break;
    case K_ELEVATE: RestartElevated(); break;
    case K_CHIP_TIMER:
    case K_CHIP_THR: OpenSettings(1); break;
    case K_PAUSE: SetPaused(true); u.focus = MakeId(K_RESUME); break;
    case K_RESUME: SetPaused(false); u.focus = MakeId(K_PAUSE); break;
    case K_GRAPH: SetFocusId(id); break;
    case K_BACK: CloseSettings(); break;
    case K_TOGGLE: DoToggle(i); break;
    case K_THEME: g.set.theme = i; SettingsSave(&g.set); ApplyTheme(); break;
    case K_STORE: {
        bool portable = i == 1;
        if (portable == g.set.portable) break;
        wchar_t err[160];
        if (SettingsSetPortable(&g.set, portable, err, 160)) ShowToast(portable ? L"Settings moved next to ClearMemory.exe." : L"Settings moved to AppData.");
        else ShowToast(err);
        break;
    }
    case K_EXPORT: {
        wchar_t path[MAX_PATH], msg[MAX_PATH + 32];
        if (FileDialog(true, path, MAX_PATH)) {
            if (SettingsExport(&g.set, path)) { Fmt(msg, MAX_PATH + 32, L"Exported to %s", FileName(path)); ShowToast(msg); }
            else ShowToast(L"Couldn't write the settings file.");
        }
        break;
    }
    case K_IMPORT: {
        wchar_t path[MAX_PATH], msg[MAX_PATH + 32];
        if (FileDialog(false, path, MAX_PATH)) {
            bool oldStartup = g.set.startup;
            if (SettingsImport(&g.set, path)) {
                if (g.set.startup != oldStartup) {
                    wchar_t m2[192];
                    if (!StartupApply(g.set.startup, g.elevated, m2, 192)) g.set.startup = oldStartup;
                }
                ResetTimer();
                OnSettingChanged();
                ApplyTheme();
                Fmt(msg, MAX_PATH + 32, L"Imported settings from %s", FileName(path));
                ShowToast(msg);
            } else {
                ShowToast(L"That file isn't a Clear Memory settings file.");
            }
        }
        break;
    }
    case K_NUM: SetFocusId(id); break;
    case K_NUM_DEC: CommitNumber(); StepNumber(i, -1); break;
    case K_NUM_INC: CommitNumber(); StepNumber(i, 1); break;
    case K_UNIT:
        if (g.set.timerUnit != i) {
            g.set.timerUnit = i;
            if (i == 1 && g.set.timerVal > 24) g.set.timerVal = 1;
            SetNumber(NUM_TIMER, g.set.timerVal);
            ResetTimer();
        }
        break;
    case K_PF_MODE: CommitNumber(); u.pf.custom = i == 1; u.focus = id; break;
    case K_PF_UNIT: CommitNumber(); u.pf.inMB = i == 0; u.focus = id; break;
    case K_PF_UNDO: PfRefresh(true); u.focus = MakeId(K_PF_MODE, u.pf.custom ? 1 : 0); break;
    case K_PF_APPLY: CommitNumber(); if (PfCanApply()) OpenDialog(DLG_PF_APPLY); break;
    case K_PF_RESTART: OpenDialog(DLG_PF_RESTART); break;
    case K_PF_WINDOWS: PageFileOpenWindowsSettings(u.hwnd); break;
    case K_EX_REMOVE: RemoveExclusion(i); break;
    case K_EX_INPUT: SetFocusId(id); break;
    case K_EX_ADD: AddExclusionFromEdit(); break;
    case K_PICK_OPEN: OpenPicker(); break;
    case K_EX_BROWSE: BrowseForExclusion(); break;
    case K_SCRIM:
    case K_PICK_CLOSE:
    case K_PICK_DONE: ClosePicker(); break;
    case K_PICK_FILTER: SetFocusId(id); break;
    case K_ELEV: g.set.elevateMode = i; OnSettingChanged(); break;
    case K_CLOSEACT: g.set.closeAction = i; OnSettingChanged(); break;
    case K_DLG_CHECK: u.dialogCheck = !u.dialogCheck; break;
    case K_DISC_EXIT: ExitApp(); return;
    case K_DISC_VIEW:
        CommitNumber();
        u.discView = true;
        u.discScroll = 0;
        u.focus = MakeId(K_DISC_CLOSE);
        u.viewAnimStart = NowSec();
        u.viewDir = 1;
        if (GetFocus() != u.hwnd) SetFocus(u.hwnd);
        Invalidate();
        return;
    case K_DISC_CLOSE:
        u.discView = false;
        u.focus = MakeId(K_DISC_VIEW);
        u.viewAnimStart = NowSec();
        u.viewDir = -1;
        Invalidate();
        return;
    case K_DISC_AGREE:
        OnDisclaimerAccepted();
        UpdateTitle();
        u.focus = MakeId(K_CLEAR);
        u.focusVisible = false;
        u.viewAnimStart = NowSec();
        u.viewDir = 1;
        if (g.askElevateOnShow && !g.elevated) { g.askElevateOnShow = false; OpenDialog(DLG_ELEVATE); }
        Invalidate();
        return;
    case K_DLG_PRIMARY: DialogResult(1); return;
    case K_DLG_SECONDARY: DialogResult(2); return;
    case K_DLG_SCRIM: DialogResult(0); return;
    case K_PICK_ROW:
        if (i < u.procs.count) {
            AddExclusion(u.procs.items[i]);
            // Move focus to the next row that can still be added.
            u.focus = MakeId(K_PICK_FILTER);
            for (int j = i + 1; j < u.procs.count; j++) if (!IsExcluded(u.procs.items[j])) { u.focus = MakeId(K_PICK_ROW, j); break; }
        }
        break;
    }
    Invalidate();
}

void OpenDialog(int kind) {
    CommitNumber();
    u.dialog = kind;
    u.dialogCheck = false;
    u.dialogAnimStart = NowSec();
    // Restarting the PC shouldn't be one stray Enter away.
    u.focus = MakeId(kind == DLG_PF_RESTART ? K_DLG_SECONDARY : K_DLG_PRIMARY);
    u.focusVisible = false;
    if (u.hwnd && GetFocus() != u.hwnd) SetFocus(u.hwnd);
    Invalidate();
}

void DialogResult(int choice) {
    int kind = u.dialog;
    bool remember = u.dialogCheck;
    u.dialog = DLG_NONE;
    u.focus = MakeId(K_CLEAR);
    Invalidate();
    if (kind == DLG_ELEVATE) {
        if (remember && choice == 1) g.set.elevateMode = ELEVATE_ALWAYS;
        if (remember && choice == 2) g.set.elevateMode = ELEVATE_NEVER;
        if (remember) SettingsSave(&g.set);
        if (choice == 1) RestartElevated();
    } else if (kind == DLG_PF_APPLY) {
        u.focus = MakeId(K_PF_MODE, u.pf.custom ? 1 : 0);
        if (choice == 1) PfApply();
    } else if (kind == DLG_PF_RESTART) {
        u.focus = MakeId(K_PF_MODE, u.pf.custom ? 1 : 0);
        if (choice == 1) {
            SettingsSave(&g.set);
            if (!RestartWindows()) ShowToast(L"Windows couldn\x2019t restart. Restart it from the Start menu.");
        }
    } else if (kind == DLG_CLOSE) {
        if (choice == 0) return;   // cancelled: keep the window open
        if (remember) { g.set.closeAction = choice == 1 ? CLOSE_TRAY : CLOSE_EXIT; SettingsSave(&g.set); }
        if (choice == 1) UiClose();
        else ExitApp();
    }
}

void UiRequestClose() {
    if (!u.hwnd) return;
    if (!g.agreed) { ExitApp(); return; }   // can't keep running without the disclaimer accepted
    switch (g.set.closeAction) {
    case CLOSE_TRAY: UiClose(); break;
    case CLOSE_EXIT: ExitApp(); break;
    default:
        if (u.dialog == DLG_CLOSE) return;
        if (IsIconic(u.hwnd)) ShowWindow(u.hwnd, SW_RESTORE);
        ClosePicker();
        OpenDialog(DLG_CLOSE);
        break;
    }
}

// ---------------------------------------------------------------- edit controls
static LRESULT CALLBACK EditSubclass(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_KEYDOWN && (wp == VK_TAB || wp == VK_RETURN || wp == VK_ESCAPE || (wp == VK_LEFT && (GetKeyState(VK_MENU) & 0x8000)))) {
        SendMessageW(GetParent(h), WM_EDIT_KEY, wp, (LPARAM)h);
        return 0;
    }
    if (msg == WM_CHAR && (wp == L'\t' || wp == L'\r' || wp == 27)) return 0;
    if (msg == WM_MOUSEWHEEL) return SendMessageW(GetParent(h), msg, wp, lp);
    if (msg == WM_KEYDOWN && wp == VK_RETURN && (GetKeyState(VK_CONTROL) & 0x8000)) return 0;
    if (msg == WM_SETFOCUS) { u.focus = (h == u.exEdit) ? MakeId(K_EX_INPUT) : MakeId(K_PICK_FILTER); Invalidate(); }
    if (msg == WM_KILLFOCUS && h == u.exEdit) {
        wchar_t v[128];
        GetWindowTextW(h, v, 128);
        TrimInPlace(v);
        if (v[0]) ValidateExclusion(v);
        Invalidate();
    }
    return CallWindowProcW(u.editProc, h, msg, wp, lp);
}

static void UpdateEditFont() {
    if (u.editFont) DeleteObject(u.editFont);
    u.editFont = CreateFontW(-(int)floorf(14 * u.scale + 0.5f), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    if (u.exEdit) SendMessageW(u.exEdit, WM_SETFONT, (WPARAM)u.editFont, TRUE);
    if (u.pickEdit) SendMessageW(u.pickEdit, WM_SETFONT, (WPARAM)u.editFont, TRUE);
}

static void UpdateEditBrush() {
    if (u.editBrush) DeleteObject(u.editBrush);
    uint32_t c = u.tc.surface;
    u.editBrush = CreateSolidBrush(RGB((c >> 24) & 255, (c >> 16) & 255, (c >> 8) & 255));
}

static HWND MakeEdit(const wchar_t* cue) {
    HWND e = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL | WS_TABSTOP, 0, 0, 10, 10, u.hwnd, nullptr, g.hInst, nullptr);
    if (!e) return nullptr;
    WNDPROC old = (WNDPROC)SetWindowLongPtrW(e, GWLP_WNDPROC, (LONG_PTR)EditSubclass);
    if (!u.editProc) u.editProc = old;
    SendMessageW(e, EM_SETLIMITTEXT, 100, 0);
    SendMessageW(e, 0x1501 /*EM_SETCUEBANNER*/, FALSE, (LPARAM)cue);
    return e;
}

static void PlaceEdit(HWND e, bool visible, RectF r) {
    if (!e) return;
    if (!visible) { if (IsWindowVisible(e)) ShowWindow(e, SW_HIDE); return; }
    float lh = 20;
    int x = (int)floorf(r.x * u.scale + 0.5f), y = (int)floorf((r.y + (r.h - lh) / 2) * u.scale + 0.5f);
    int w = (int)floorf(r.w * u.scale + 0.5f), h = (int)floorf(lh * u.scale + 0.5f);
    SetWindowPos(e, HWND_TOP, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

// ---------------------------------------------------------------- rendering
// The chosen figures, e.g. "39% used \x00B7 38.1 GB free". Empty when none are chosen.
// "Free" here is the Available figure: memory Windows can hand to apps straight away.
static void BuildTitleStats(wchar_t* out, int cap) {
    out[0] = 0;
    if (!g.agreed || !g.mem.valid || g.mem.totalGB <= 0) return;
    const double vals[2] = { g.mem.inUseGB, g.mem.availGB };
    const wchar_t* const names[2] = { L"used", L"free" };
    wchar_t part[2][64];
    for (int i = 0; i < 2; i++) {
        part[i][0] = 0;
        bool pct = g.set.title[i * 2], gb = g.set.title[i * 2 + 1];
        int p = (int)(vals[i] / g.mem.totalGB * 100 + 0.5);
        wchar_t v[32];
        FormatGB(vals[i], v, 32);
        if (pct && gb) Fmt(part[i], 64, L"%d%% (%s) %s", p, v, names[i]);
        else if (pct) Fmt(part[i], 64, L"%d%% %s", p, names[i]);
        else if (gb) Fmt(part[i], 64, L"%s %s", v, names[i]);
    }
    Fmt(out, cap, L"%s%s%s", part[0], part[0][0] && part[1][0] ? L" \x00B7 " : L"", part[1]);
}

void UpdateTitle() {
    if (!u.hwnd) return;
    wchar_t stats[128], title[160], cur[160];
    BuildTitleStats(stats, 128);
    // Figures first: taskbar labels are cut off on the right.
    if (stats[0]) Fmt(title, 160, L"%s - %s", stats, APP_NAME);
    else lstrcpynW(title, APP_NAME, 160);
    GetWindowTextW(u.hwnd, cur, 160);
    if (lstrcmpW(cur, title) != 0) SetWindowTextW(u.hwnd, title);
}

static void DrawTitleBar() {
    const ThemeColors& t = u.tc;
    // App mark: the 16 px app icon drawn as vectors.
    float ax = 12, ay = 8;
    u.gfx.FillRR(R(ax, ay, 16, 16), 3, C(0x0E8A7EFF));
    u.gfx.FillRR(R(ax + 3, ay + 3, 10, 10), 1, C(0xFFFFFFFF));
    u.gfx.FillRR(R(ax + 5, ay + 8, 6, 3), 0.5f, C(0x0B7A6FFF));
    {
        // Name, then the figures. The name gives way first when there isn't room for both.
        float room = u.W - 36 - 46 * 2 - 32 - 8;
        wchar_t stats[128];
        BuildTitleStats(stats, 128);
        float nw = u.gfx.Measure(APP_NAME, TS_CAPTION).w;
        float sw = stats[0] ? u.gfx.Measure(stats, TS_CAPTION, 10000, TF_TABULAR).w : 0;
        float x0 = 36;
        if (!stats[0] || nw + 12 + sw <= room) {
            u.gfx.Text(APP_NAME, R(x0, 0, nw + 4, TITLE_H), TS_CAPTION, C(t.text_2), TF_VCENTER);
            x0 += nw + 12;
        }
        if (stats[0]) u.gfx.Text(stats, R(x0, 0, 36 + room - x0, TITLE_H), TS_CAPTION, C(t.text), TF_VCENTER | TF_TABULAR | TF_ELLIPSIS);
    }

    float x = u.W - 46;
    int id = MakeId(K_CLOSE);
    AddHit(R(x, 0, 46, TITLE_H), id, 0, false, g.agreed ? L"Close" : L"Exit", false);
    float hv = HoverT(id);
    if (hv > 0 || u.pressed == id) u.gfx.Fill(R(x, 0, 46, TITLE_H), Alpha(C(t.close_hover), u.pressed == id ? 1 : hv));
    u.gfx.Icon(IC_CLOSE, x + 17, 10, 12, Lerp(C(t.text), C(t.on_close_hover), u.pressed == id ? 1 : hv));
    x -= 46;
    id = MakeId(K_MIN);
    AddHit(R(x, 0, 46, TITLE_H), id, 0, false, L"Minimize", false);
    hv = HoverT(id);
    if (hv > 0 || u.pressed == id) u.gfx.Fill(R(x, 0, 46, TITLE_H), Alpha(C(t.surface_3), u.pressed == id ? 1 : hv));
    u.gfx.Icon(IC_MINIMIZE, x + 17, 10, 12, C(t.text));
    x -= 4 + 28;
    if (g.agreed && !u.discView) IconButton(R(x, 2, 28, 28), MakeId(K_GEAR), IC_SETTINGS, 16, false, L"Settings (Ctrl+,)");
}

static void DrawToast() {
    if (!u.toast[0]) return;
    const ThemeColors& t = u.tc;
    double age = u.now - u.toastStart;
    const double shown = 2.6;
    float a, rise;
    if (age < 0.2) { float k = EaseOut(AnimT(u.toastStart, 0.2)); a = k; rise = 8 * (1 - k); }
    else if (age < 0.2 + shown) { a = 1; rise = 0; u.animating = true; }
    else if (age < 0.2 + shown + 0.13) { float k = AnimT(u.toastStart + 0.2 + shown, 0.13); a = 1 - k; rise = 8 * k; }
    else { u.toast[0] = 0; return; }
    if (!g.animations) { a = 1; rise = 0; if (age > 2.8) { u.toast[0] = 0; return; } u.animating = true; }
    float w = u.W - 32;
    TextSize ts = u.gfx.Measure(u.toast, TS_CAPTION, w - 24, TF_WRAP);
    float h = ts.h + 20;
    RectF r = R(16, u.H - 64 - h + rise, w, h);
    u.gfx.PushOpacity(a);
    u.gfx.Shadow(r, 6, 24, 8, Alpha(C(0x10161CFF), g.lightTheme ? 0.14f : 0.45f));
    u.gfx.FillRR(r, 6, C(t.toast_bg));
    u.gfx.Text(u.toast, R(r.x + 12, r.y + 10, w - 24, ts.h + 2), TS_CAPTION, C(t.toast_text), TF_WRAP);
    u.gfx.PopOpacity();
}

static void DrawTooltip() {
    if (!u.mouseIn || !u.hover || u.pressed) return;
    const Hit* h = FindHit(u.hover);
    if (!h || !h->tip) return;
    double wait = u.now - u.hoverSince;
    if (wait < 0.6) { u.animating = true; return; }
    const ThemeColors& t = u.tc;
    TextSize ts = u.gfx.Measure(h->tip, TS_CAPTION);
    float w = ceilf(ts.w) + 16, hh = 24;
    float mx = u.mouse.x / u.scale, my = u.mouse.y / u.scale;
    float x = mx - w / 2, y = h->r.b() + 6;
    if (y + hh > u.H - 4) y = h->r.y - hh - 6;
    if (x + w > u.W - 4) x = u.W - 4 - w;
    if (x < 4) x = 4;
    (void)my;
    RectF r = R(u.gfx.Snap(x), u.gfx.Snap(y), w, hh);
    u.gfx.Shadow(r, 4, 12, 4, Alpha(C(0x10161CFF), g.lightTheme ? 0.12f : 0.4f));
    u.gfx.FillRR(r, 4, C(t.surface));
    u.gfx.StrokeRR(r, 4, C(t.border), u.gfx.Hair());
    u.gfx.Text(h->tip, r, TS_CAPTION, C(t.text), TF_CENTER | TF_VCENTER);
}

static void DrawFocusRing() {
    if (!u.focusVisible || !u.focus) return;
    int k = KindOf(u.focus);
    if (k == K_EX_INPUT || k == K_PICK_FILTER) return;   // text fields draw their own ring while focused
    const Hit* h = FindHit(u.focus);
    if (!h) return;
    if (h->clipped) u.gfx.PushClip(h->clip);
    u.gfx.StrokeRR(Inset(h->full, -3), h->radius + 3, C(u.tc.focus), 2);
    if (h->clipped) u.gfx.PopClip();
}

static void Render() {
    if (!u.hwnd) return;
    RECT rc;
    GetClientRect(u.hwnd, &rc);
    u.W = (rc.right - rc.left) / u.scale;
    u.H = (rc.bottom - rc.top) / u.scale;
    u.now = NowSec();
    u.animating = false;
    u.hitCount = 0;
    u.focusCount = 0;
    u.ox = u.oy = 0;
    u.hitClipOn = false;
    u.exEditVisible = false;
    u.pickEditVisible = false;

    if (!u.gfx.BeginFrame(u.hwnd, u.dpi)) return;
    const ThemeColors& t = u.tc;
    u.gfx.Clear(C(t.bg));

    // Body view with the slide-in transition.
    RectF body = R(0, TITLE_H, u.W, u.H - TITLE_H);
    float k = EaseOut(AnimT(u.viewAnimStart, 0.2));
    bool transitioning = k < 1;
    u.collectFocus = !u.pickerOpen && !u.dialog;
    if (transitioning) {
        u.gfx.PushOpacity(k);
        u.gfx.Translate(16 * (1 - k) * (u.viewDir >= 0 ? 1 : -1), 0);
    }
    if (!g.agreed || u.discView) DrawDisclaimer(body);
    else if (u.view == 0) DrawMain(body);
    else DrawSettings(body);
    if (transitioning) {
        u.gfx.ResetTransform();
        u.gfx.PopOpacity();
        u.exEditVisible = false;
    }
    if (u.rangeOpen && u.view == 0 && g.agreed && !u.discView && !transitioning) DrawRangeMenu();
    else u.rangeOpen = false;
    u.collectFocus = !u.dialog;
    if (u.pickerOpen) DrawPicker(body);
    u.collectFocus = true;
    if (u.dialog) DrawDialog(body);

    // Title bar on top so content never covers it; hits added last win.
    DrawTitleBar();
    DrawToast();
    DrawFocusRing();
    DrawTooltip();

    if (!u.win11) u.gfx.StrokeRR(R(0, 0, u.W, u.H), 0, C(t.window_border), u.gfx.Hair());

    if (!u.gfx.EndFrame()) { Invalidate(); return; }

    PlaceEdit(u.exEdit, u.exEditVisible && !u.pickerOpen && !u.dialog && g.agreed && !u.discView, u.exEditRect);
    PlaceEdit(u.pickEdit, u.pickEditVisible && !u.dialog, u.pickEditRect);
    if (u.animating) SetTimer(u.hwnd, TIMER_ANIM, 16, nullptr);
    else KillTimer(u.hwnd, TIMER_ANIM);
    // Smooth graph: sample and redraw 10 times a second, only while the main view is on screen.
    bool wantGraph = g.set.smoothGraph && g.agreed && !u.discView && u.view == 0 && IsWindowVisible(u.hwnd) && !IsIconic(u.hwnd);
    if (wantGraph != gGraphTimer) {
        if (wantGraph) SetTimer(u.hwnd, TIMER_GRAPH, 100, nullptr);
        else { KillTimer(u.hwnd, TIMER_GRAPH); u.fineCount = u.fineHead = 0; }
        gGraphTimer = wantGraph;
    }
}

// ---------------------------------------------------------------- input
static void SetHover(int id) {
    if (id == u.hover) return;
    float cur = HoverT(u.hvA);
    u.hvB = u.hvA;
    u.hvBFrom = cur;
    u.hvBStart = NowSec();
    u.hvA = id;
    u.hvAStart = NowSec();
    u.hover = id;
    u.hoverSince = NowSec();
    Invalidate();
}

static void MoveFocus(int dir) {
    if (!u.focusCount) return;
    int idx = -1;
    for (int i = 0; i < u.focusCount; i++) if (u.focusOrder[i] == u.focus) idx = i;
    if (idx < 0) idx = dir > 0 ? -1 : u.focusCount;
    idx = (idx + dir + u.focusCount) % u.focusCount;
    u.focusVisible = true;
    SetFocusId(u.focusOrder[idx]);
}

static void SliderFromX(float x) {
    const Hit* h = FindHit(MakeId(K_SLIDER));
    if (!h) return;
    float t = (x - h->r.x - 9) / (h->r.w - 18);
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    int v = 5 + (int)floorf(t * 45 + 0.5f);
    if (v != g.set.thr) { g.set.thr = v; OnSettingChanged(); }
}

static void ScrollTo(float y) {
    float maxS = u.contentH - u.viewH;
    if (maxS < 0) maxS = 0;
    if (y < 0) y = 0;
    if (y > maxS) y = maxS;
    if (y != u.scroll) { u.scroll = y; Invalidate(); }
}

static bool OnKey(WPARAM vk, bool fromEdit) {
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    int fk = KindOf(u.focus), fi = IdxOf(u.focus);

    if (!g.agreed || u.discView) {
        if (vk == VK_TAB) { MoveFocus(shift ? -1 : 1); return true; }
        if (u.discView && (vk == VK_ESCAPE || (vk == VK_LEFT && alt))) { Activate(MakeId(K_DISC_CLOSE)); return true; }
        if (!u.discView && (vk == VK_LEFT || vk == VK_RIGHT)) {
            u.focusVisible = true;
            SetFocusId(MakeId(KindOf(u.focus) == K_DISC_AGREE ? K_DISC_EXIT : K_DISC_AGREE));
            return true;
        }
        if (vk == VK_SPACE || vk == VK_RETURN) { u.focusVisible = true; if (u.focus) Activate(u.focus); return true; }
        float step = vk == VK_UP ? -40.0f : vk == VK_DOWN ? 40.0f : vk == VK_PRIOR ? -u.discViewH * 0.9f : vk == VK_NEXT ? u.discViewH * 0.9f : 0;
        if (step != 0) { u.discScroll += step; if (u.discScroll < 0) u.discScroll = 0; Invalidate(); }
        return true;   // Esc and shortcuts do nothing here
    }
    if (u.dialog) {
        if (vk == VK_ESCAPE) { DialogResult(0); return true; }
        if (vk == VK_TAB) { MoveFocus(shift ? -1 : 1); return true; }
        if (vk == VK_LEFT || vk == VK_RIGHT) {
            u.focusVisible = true;
            if (KindOf(u.focus) == K_DLG_PRIMARY) SetFocusId(MakeId(K_DLG_SECONDARY));
            else if (KindOf(u.focus) == K_DLG_SECONDARY) SetFocusId(MakeId(K_DLG_PRIMARY));
            return true;
        }
        if (vk == VK_SPACE || vk == VK_RETURN) { u.focusVisible = true; if (u.focus) Activate(u.focus); return true; }
        return true;
    }
    if (u.rangeOpen) {
        int h = u.rangeHot;
        if (vk == VK_UP) h = h > 0 ? h - 1 : 0;
        else if (vk == VK_DOWN) h = h < GRAPH_RANGES - 1 ? h + 1 : GRAPH_RANGES - 1;
        else if (vk == VK_HOME) h = 0;
        else if (vk == VK_END) h = GRAPH_RANGES - 1;
        else if (vk == VK_RETURN || vk == VK_SPACE) { u.focusVisible = true; Activate(MakeId(K_RANGE_ITEM, h)); return true; }
        else if (vk == VK_ESCAPE || vk == VK_TAB) { u.rangeOpen = false; Invalidate(); return true; }
        u.rangeHot = h;
        Invalidate();
        return true;
    }
    if (vk == VK_RETURN && ctrl) { if (ClearEnabled()) StartClear(SRC_MANUAL, false); return true; }
    if (vk == VK_OEM_COMMA && ctrl) { if (!u.pickerOpen) OpenSettings(0); return true; }
    if (vk == VK_LEFT && alt) { if (u.view == 1 && !u.pickerOpen) CloseSettings(); return true; }
    if (vk == VK_ESCAPE) {
        if (u.numEditing >= 0) { u.numEditing = -1; Invalidate(); return true; }
        if (u.rangeOpen) { u.rangeOpen = false; Invalidate(); return true; }
        if (fk == K_GRAPH && u.graphHoverF >= 0) { u.graphHoverF = -1; Invalidate(); return true; }
        if (u.pickerOpen) ClosePicker();
        else if (u.view == 1) CloseSettings();
        else UiClose();
        return true;
    }
    if (vk == VK_TAB) { MoveFocus(shift ? -1 : 1); return true; }
    if (fromEdit) {
        if (vk == VK_RETURN) {
            if (fk == K_EX_INPUT) AddExclusionFromEdit();
            return true;
        }
        return false;
    }
    u.focusVisible = true;

    // Number field typing
    if (fk == K_NUM) {
        if ((vk >= '0' && vk <= '9') || (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)) {
            wchar_t ch = (wchar_t)(vk >= VK_NUMPAD0 ? L'0' + (vk - VK_NUMPAD0) : vk);
            if (u.numEditing != fi) { u.numEditing = fi; u.numBuf[0] = 0; }
            int n = lstrlenW(u.numBuf);
            if (n < (fi >= NUM_PF_MIN ? 8 : 3)) { u.numBuf[n] = ch; u.numBuf[n + 1] = 0; }
            Invalidate();
            return true;
        }
        if ((vk == VK_OEM_PERIOD || vk == VK_DECIMAL || vk == VK_OEM_COMMA) && fi >= NUM_PF_MIN && !u.pf.inMB) {
            if (u.numEditing != fi) { u.numEditing = fi; u.numBuf[0] = 0; }
            int n = lstrlenW(u.numBuf);
            if (n < 8 && !wcschr(u.numBuf, L'.')) { u.numBuf[n] = L'.'; u.numBuf[n + 1] = 0; }
            Invalidate();
            return true;
        }
        if (vk == VK_BACK) {
            if (u.numEditing != fi) { u.numEditing = fi; NumberText(fi, u.numBuf, 12); }
            int n = lstrlenW(u.numBuf);
            if (n) u.numBuf[n - 1] = 0;
            Invalidate();
            return true;
        }
        if (vk == VK_RETURN) { CommitNumber(); return true; }
        if (vk == VK_UP || vk == VK_DOWN) { CommitNumber(); StepNumber(fi, vk == VK_UP ? 1 : -1); return true; }
    }
    if (vk == VK_SPACE || vk == VK_RETURN) {
        if (u.focus && fk != K_GRAPH && fk != K_SLIDER && fk != K_PF_HANDLE) {
            const Hit* h = FindHit(u.focus);
            if (!h || !h->disabled) Activate(u.focus);
        }
        return true;
    }
    bool left = vk == VK_LEFT || vk == VK_UP, right = vk == VK_RIGHT || vk == VK_DOWN;
    if (left || right || vk == VK_HOME || vk == VK_END) {
        int d = left ? -1 : right ? 1 : 0;
        switch (fk) {
        case K_RANGE: case K_THEME: case K_UNIT: case K_STORE: case K_ELEV: case K_CLOSEACT: case K_PF_MODE: case K_PF_UNIT: {
            int n = fk == K_RANGE ? 4 : (fk == K_THEME || fk == K_ELEV || fk == K_CLOSEACT) ? 3 : 2;
            int ni = vk == VK_HOME ? 0 : vk == VK_END ? n - 1 : (fi + d + n) % n;
            const Hit* h = FindHit(MakeId(fk, ni));
            if (h && h->disabled) return true;
            u.focus = MakeId(fk, ni);
            Activate(MakeId(fk, ni));
            return true;
        }
        case K_PF_HANDLE:
            if (vk == VK_HOME) PfSet(fi, PF_SLIDER_MIN);
            else if (vk == VK_END) PfSet(fi, PfTopMB());
            else PfMoveHandle(fi, (vk == VK_LEFT || vk == VK_DOWN) ? -1 : 1, shift ? 4 : 1);
            return true;
        case K_SLIDER: {
            int v = vk == VK_HOME ? 5 : vk == VK_END ? 50 : g.set.thr + d * (shift ? 5 : 1);
            if (v < 5) v = 5;
            if (v > 50) v = 50;
            g.set.thr = v;
            OnSettingChanged();
            return true;
        }
        case K_GRAPH: {
            float h = u.graphHoverF < 0 ? 1.0f : u.graphHoverF;
            if (vk == VK_HOME) h = 0;
            else if (vk == VK_END) h = 1;
            else h += d * (shift ? 10.0f : 1.0f) / 60.0f;
            if (h < 0) h = 0;
            if (h > 1) h = 1;
            u.graphHoverF = h;
            Invalidate();
            return true;
        }
        case K_RANGE_BTN:
            if (vk == VK_DOWN || vk == VK_UP) { Activate(u.focus); return true; }
            break;
        }
        if (u.view == 1 && !u.pickerOpen && (vk == VK_UP || vk == VK_DOWN)) { ScrollTo(u.scroll + (vk == VK_UP ? -40.0f : 40.0f)); return true; }
    }
    if (u.view == 1 && !u.pickerOpen) {
        if (vk == VK_PRIOR) { ScrollTo(u.scroll - u.viewH * 0.9f); return true; }
        if (vk == VK_NEXT) { ScrollTo(u.scroll + u.viewH * 0.9f); return true; }
    }
    return false;
}

static LRESULT HitTestNC(HWND hwnd, LPARAM lp) {
    POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
    ScreenToClient(hwnd, &pt);
    float x = pt.x / u.scale, y = pt.y / u.scale;
    if (!IsZoomed(hwnd)) {
        bool l = x < RESIZE_BAND, r = x >= u.W - RESIZE_BAND, t = y < 4, b = y >= u.H - RESIZE_BAND;
        if (t && l) return HTTOPLEFT;
        if (t && r) return HTTOPRIGHT;
        if (b && l) return HTBOTTOMLEFT;
        if (b && r) return HTBOTTOMRIGHT;
        if (l) return HTLEFT;
        if (r) return HTRIGHT;
        if (t) return HTTOP;
        if (b) return HTBOTTOM;
    }
    if (y < TITLE_H) {
        const Hit* h = HitAt(x, y);
        if (h && (KindOf(h->id) == K_GEAR || KindOf(h->id) == K_MIN || KindOf(h->id) == K_CLOSE)) return HTCLIENT;
        return HTCAPTION;
    }
    return HTCLIENT;
}

static void SavePlacement() {
    if (!u.hwnd || IsIconic(u.hwnd) || IsZoomed(u.hwnd)) return;
    RECT r;
    GetWindowRect(u.hwnd, &r);
    g.set.winX = r.left;
    g.set.winY = r.top;
    g.set.winW = (int)((r.right - r.left) / u.scale + 0.5f);
    g.set.winH = (int)((r.bottom - r.top) / u.scale + 0.5f);
    g.set.winValid = true;
}

static UINT WindowDpi(HWND hwnd) {
    typedef UINT (WINAPI *PFN_GetDpiForWindow)(HWND);
    static PFN_GetDpiForWindow f = (PFN_GetDpiForWindow)(void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    if (f && hwnd) { UINT d = f(hwnd); if (d) return d; }
    HDC dc = GetDC(nullptr);
    UINT d = (UINT)GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(nullptr, dc);
    return d ? d : 96;
}

static void ApplyDwm() {
    BOOL comp = FALSE;
    u.composition = SUCCEEDED(DwmIsCompositionEnabled(&comp)) && comp;
    if (u.composition) {
        MARGINS m = { 1, 1, 1, 1 };
        DwmExtendFrameIntoClientArea(u.hwnd, &m);
    }
    if (u.win11) {
        int pref = 2; // DWMWCP_ROUND
        DwmSetWindowAttribute(u.hwnd, 33, &pref, sizeof(pref));
        uint32_t c = u.tc.window_border;
        COLORREF cr = RGB((c >> 24) & 255, (c >> 16) & 255, (c >> 8) & 255);
        DwmSetWindowAttribute(u.hwnd, 34, &cr, sizeof(cr));
        BOOL dark = g.lightTheme ? FALSE : TRUE;
        DwmSetWindowAttribute(u.hwnd, 20, &dark, sizeof(dark));
    }
}

static void AllowMsg(HWND hwnd, UINT msg) {
    typedef BOOL (WINAPI *PFN)(HWND, UINT, DWORD, void*);
    static PFN f = (PFN)(void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "ChangeWindowMessageFilterEx");
    if (f) f(hwnd, msg, 1, nullptr);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == u.taskbarButtonCreated && u.taskbarButtonCreated) {
        if (!u.taskbar) CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskbarList3, (void**)&u.taskbar);
        if (u.taskbar) u.taskbar->HrInit();
        if (g.clearing.active) UiTaskbarProgress(1, 0.05);
        return 0;
    }
    switch (msg) {
    case WM_NCCALCSIZE:
        if (wp) return 0;
        break;
    case WM_NCACTIVATE:
        return DefWindowProcW(hwnd, msg, wp, -1);
    case WM_NCHITTEST:
        return HitTestNC(hwnd, lp);
    case WM_DWMCOMPOSITIONCHANGED:
        ApplyDwm();
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mm = (MINMAXINFO*)lp;
        float s = u.scale > 0 ? u.scale : 1;
        mm->ptMinTrackSize.x = (LONG)(380 * s);
        mm->ptMinTrackSize.y = (LONG)(520 * s);
        return 0;
    }
    case WM_SETTEXT:
        // Without desktop composition (Windows 7 Basic/Classic) the default handler paints a
        // standard caption over ours. Hiding the window style for the call prevents that.
        if (!u.composition && IsWindowVisible(hwnd)) {
            LONG_PTR st = GetWindowLongPtrW(hwnd, GWL_STYLE);
            SetWindowLongPtrW(hwnd, GWL_STYLE, st & ~(LONG_PTR)WS_VISIBLE);
            LRESULT r = DefWindowProcW(hwnd, msg, wp, lp);
            SetWindowLongPtrW(hwnd, GWL_STYLE, st);
            return r;
        }
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        Render();
        return 0;
    }
    case WM_SIZE:
        u.gfx.Resize(LOWORD(lp), HIWORD(lp));
        Render();
        return 0;
    case WM_EXITSIZEMOVE:
        SavePlacement();
        return 0;
    case WM_DPICHANGED: {
        u.dpi = (float)HIWORD(wp);
        u.scale = u.dpi / 96.0f;
        RECT* r = (RECT*)lp;
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        UpdateEditFont();
        Invalidate();
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_ANIM) Render();
        else if (wp == TIMER_GRAPH) {
            MemStats m;
            if (MemQuery(&gUiReader, &m)) {
                FineSample& f = u.fine[u.fineHead];
                f.tick = GetTickCount64();
                MemToChannels(m, f.v);
                u.fineHead = (u.fineHead + 1) % FINE_LEN;
                if (u.fineCount < FINE_LEN) u.fineCount++;
            }
            if (!u.animating) Render();
        }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) { SetCursor(LoadCursorW(nullptr, IDC_ARROW)); return TRUE; }
        break;
    case WM_MOUSEMOVE: {
        u.mouse.x = GET_X_LPARAM(lp);
        u.mouse.y = GET_Y_LPARAM(lp);
        if (!u.mouseIn) {
            TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);
            u.mouseIn = true;
        }
        float x = u.mouse.x / u.scale, y = u.mouse.y / u.scale;
        if (u.sliderDrag) { SliderFromX(x); return 0; }
        if (u.pf.drag >= 0) { PfDragTo(x); return 0; }
        if (u.scrollDrag) {
            float track = u.viewH, thumb = track * track / u.contentH;
            if (thumb < 24) thumb = 24;
            float t = (y - u.scrollGrab - u.viewTop) / (track - thumb);
            ScrollTo(t * (u.contentH - u.viewH));
            return 0;
        }
        const Hit* h = HitAt(x, y);
        int id = (h && !h->disabled) ? h->id : 0;
        if (h && h->disabled && h->tip) id = h->id;  // show tooltips on disabled controls
        if (id != u.hover) SetHover(id);
        if (h && KindOf(h->id) == K_GRAPH) {
            float pw = u.graphPlotW > 0 ? u.graphPlotW : h->r.w - 34;
            float f = (x - h->r.x) / pw;
            if (f < 0) f = 0;
            if (f > 1) f = 1;
            if (f != u.graphHoverF) { u.graphHoverF = f; Invalidate(); }
        } else if (u.graphHoverF >= 0 && KindOf(u.focus) != K_GRAPH) {
            u.graphHoverF = -1;
            Invalidate();
        }
        if (u.rangeOpen && h && KindOf(h->id) == K_RANGE_ITEM && IdxOf(h->id) != u.rangeHot) { u.rangeHot = IdxOf(h->id); Invalidate(); }
        if (u.hover && FindHit(u.hover) && FindHit(u.hover)->tip) Invalidate();
        return 0;
    }
    case WM_MOUSELEAVE:
        u.mouseIn = false;
        SetHover(0);
        if (KindOf(u.focus) != K_GRAPH) u.graphHoverF = -1;
        Invalidate();
        return 0;
    case WM_LBUTTONDOWN: {
        float x = GET_X_LPARAM(lp) / u.scale, y = GET_Y_LPARAM(lp) / u.scale;
        const Hit* h = HitAt(x, y);
        u.focusVisible = false;
        if (!h || h->disabled) {
            if (GetFocus() != hwnd) SetFocus(hwnd);
            if (u.numEditing >= 0) CommitNumber();
            return 0;
        }
        int k = KindOf(h->id);
        if (k == K_EX_INPUT || k == K_PICK_FILTER) { SetFocusId(h->id); return 0; }
        if (GetFocus() != hwnd) SetFocus(hwnd);
        if (k == K_SLIDER) { SetFocusId(h->id); u.sliderDrag = true; SetCapture(hwnd); SliderFromX(x); u.pressed = h->id; return 0; }
        if (k == K_PF_TRACK || k == K_PF_HANDLE) { PfStartDrag(x); return 0; }
        if (k == K_SCROLLBAR) {
            float track = u.viewH, thumb = track * track / u.contentH;
            if (thumb < 24) thumb = 24;
            float thumbY = u.viewTop + (u.scroll / (u.contentH - u.viewH)) * (track - thumb);
            if (y < thumbY || y > thumbY + thumb) {
                ScrollTo(u.scroll + (y < thumbY ? -u.viewH : u.viewH) * 0.9f);
                return 0;
            }
            u.scrollDrag = true;
            u.scrollGrab = y - thumbY;
            SetCapture(hwnd);
            return 0;
        }
        if (k == K_GRAPH || k == K_NUM) { SetFocusId(h->id); return 0; }
        if (k == K_BLOCK) return 0;
        u.pressed = h->id;
        SetCapture(hwnd);
        Invalidate();
        return 0;
    }
    case WM_LBUTTONUP: {
        float x = GET_X_LPARAM(lp) / u.scale, y = GET_Y_LPARAM(lp) / u.scale;
        bool hadCapture = GetCapture() == hwnd;
        bool pfDrag = u.pf.drag >= 0;   // releasing the capture ends the drag
        if (hadCapture) ReleaseCapture();
        if (pfDrag) { u.pf.drag = -1; u.pressed = 0; Invalidate(); return 0; }
        if (u.sliderDrag) { u.sliderDrag = false; u.pressed = 0; Invalidate(); return 0; }
        if (u.scrollDrag) { u.scrollDrag = false; return 0; }
        int p = u.pressed;
        u.pressed = 0;
        const Hit* h = HitAt(x, y);
        if (p && h && h->id == p && !h->disabled) {
            int k = KindOf(p);
            if (k != K_SCRIM && k != K_PICK_CLOSE && k != K_PICK_DONE && k != K_CLOSE && k != K_MIN && k < K_DLG_SCRIM) {
                if (k == K_TOGGLE || k == K_THEME || k == K_STORE || k == K_UNIT || k == K_RANGE || k == K_ELEV || k == K_CLOSEACT || k == K_NUM_DEC || k == K_NUM_INC)
                    u.focus = (k == K_NUM_DEC || k == K_NUM_INC) ? MakeId(K_NUM, IdxOf(p)) : p;
            }
            Activate(p);
        }
        Invalidate();
        return 0;
    }
    case WM_LBUTTONDBLCLK:
        return 0;
    case WM_CAPTURECHANGED:
        u.sliderDrag = false;
        u.pf.drag = -1;
        u.scrollDrag = false;
        return 0;
    case WM_MOUSEWHEEL: {
        float d = -(float)GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA * 48.0f;
        if (u.dialog) return 0;
        if (!g.agreed || u.discView) { u.discScroll += d; if (u.discScroll < 0) u.discScroll = 0; Invalidate(); return 0; }
        if (u.pickerOpen) {
            float maxS = u.pickContentH - u.pickViewH;
            if (maxS < 0) maxS = 0;
            u.pickScroll += d;
            if (u.pickScroll < 0) u.pickScroll = 0;
            if (u.pickScroll > maxS) u.pickScroll = maxS;
            Invalidate();
        } else if (u.view == 1) {
            ScrollTo(u.scroll + d);
        } else {
            float maxS = u.mainContentH - u.midH;
            if (maxS > 0) {
                u.mainScroll += d;
                if (u.mainScroll < 0) u.mainScroll = 0;
                if (u.mainScroll > maxS) u.mainScroll = maxS;
                Invalidate();
            }
        }
        return 0;
    }
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (OnKey(wp, false)) return 0;
        break;
    case WM_SYSCHAR:
        if (wp == VK_LEFT) return 0;
        break;
    case WM_EDIT_KEY:
        OnKey(wp, true);
        return 0;
    case WM_COMMAND:
        if ((HWND)lp == u.pickEdit && HIWORD(wp) == EN_CHANGE) { u.pickScroll = 0; Invalidate(); }
        if ((HWND)lp == u.exEdit && HIWORD(wp) == EN_CHANGE && u.exError[0]) { u.exError[0] = 0; Invalidate(); }
        return 0;
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)wp;
        uint32_t tx = u.tc.text, bg = u.tc.surface;
        SetTextColor(dc, RGB((tx >> 24) & 255, (tx >> 16) & 255, (tx >> 8) & 255));
        SetBkColor(dc, RGB((bg >> 24) & 255, (bg >> 16) & 255, (bg >> 8) & 255));
        return (LRESULT)u.editBrush;
    }
    case WM_SETFOCUS:
        Invalidate();
        return 0;
    case WM_ACTIVATE:
        Invalidate();
        break;
    case WM_CLOSE:
        UiRequestClose();
        return 0;
    case WM_DESTROY:
        SavePlacement();
        KillTimer(hwnd, TIMER_ANIM);
        KillTimer(hwnd, TIMER_GRAPH);
        gGraphTimer = false;
        MemReaderFree(&gUiReader);
        if (u.taskbar) { u.taskbar->Release(); u.taskbar = nullptr; }
        u.gfx.DiscardDevice();
        u.hwnd = nullptr;
        u.exEdit = u.pickEdit = nullptr;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------- public API
void UiOnThemeChanged() {
    u.tc = g.lightTheme ? kTheme_light : kTheme_dark;
    if (!u.hwnd) return;
    UpdateEditBrush();
    ApplyDwm();
    if (u.exEdit) InvalidateRect(u.exEdit, nullptr, TRUE);
    if (u.pickEdit) InvalidateRect(u.pickEdit, nullptr, TRUE);
    Invalidate();
}

static bool gClassRegistered;

void UiShow() {
    if (u.hwnd) {
        if (IsIconic(u.hwnd)) ShowWindow(u.hwnd, SW_RESTORE);
        ShowWindow(u.hwnd, SW_SHOW);
        SetForegroundWindow(u.hwnd);
        return;
    }
    if (!u.gfx.InitFactories()) {
        MessageBoxW(nullptr, L"Direct2D isn't available on this system, so the window can't be shown.", APP_NAME, MB_ICONERROR);
        return;
    }
    if (!gClassRegistered) {
        WNDCLASSEXW wc;
        ZeroMemory(&wc, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = WndProc;
        wc.hInstance = g.hInst;
        wc.hIcon = LoadIconW(g.hInst, MAKEINTRESOURCEW(1));
        wc.hIconSm = (HICON)LoadImageW(g.hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = APP_UI_CLASS;
        RegisterClassExW(&wc);
        gClassRegistered = true;
        u.taskbarButtonCreated = RegisterWindowMessageW(L"TaskbarButtonCreated");
    }
    u.win11 = g.osMajor >= 10 && g.osBuild >= 22000;
    u.tc = g.lightTheme ? kTheme_light : kTheme_dark;
    u.view = 0;
    u.viewAnimStart = 0;
    u.pickerOpen = false;
    u.numEditing = -1;
    u.graphHoverF = -1;
    u.rangeOpen = false;
    u.fineCount = u.fineHead = 0;
    MemReaderFree(&gUiReader);
    MemReaderInit(&gUiReader);
    u.focus = MakeId(K_CLEAR);
    u.focusVisible = false;
    u.toast[0] = 0;
    u.exError[0] = 0;
    u.dialog = DLG_NONE;
    u.pf.drag = -1;
    u.pf.loadedAt = 0;
    for (int i = 0; i < TG_COUNT; i++) u.toggleAnim[i] = -1;

    // Placement: remembered position, else bottom-right of the primary work area.
    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    POINT probe = { work.right - 1, work.bottom - 1 };
    HMONITOR mon = MonitorFromPoint(probe, MONITOR_DEFAULTTOPRIMARY);
    UINT dpi = 96;
    {
        typedef HRESULT (WINAPI *PFN_GetDpiForMonitor)(HMONITOR, int, UINT*, UINT*);
        HMODULE sh = LoadLibraryW(L"shcore.dll");
        PFN_GetDpiForMonitor f = sh ? (PFN_GetDpiForMonitor)(void*)GetProcAddress(sh, "GetDpiForMonitor") : nullptr;
        UINT dx = 0, dy = 0;
        if (g.set.winValid) {
            POINT p = { g.set.winX + 20, g.set.winY + 20 };
            HMONITOR m2 = MonitorFromPoint(p, MONITOR_DEFAULTTONULL);
            if (m2) mon = m2;
        }
        if (f && SUCCEEDED(f(mon, 0, &dx, &dy)) && dx) dpi = dx;
        else dpi = WindowDpi(nullptr);
    }
    u.dpi = (float)dpi;
    u.scale = u.dpi / 96.0f;
    int w = (int)(g.set.winW * u.scale), h = (int)(g.set.winH * u.scale);
    int x = work.right - w - (int)(12 * u.scale), y = work.bottom - h - (int)(12 * u.scale);
    if (g.set.winValid) {
        RECT want = { g.set.winX, g.set.winY, g.set.winX + w, g.set.winY + h };
        if (MonitorFromRect(&want, MONITOR_DEFAULTTONULL)) { x = g.set.winX; y = g.set.winY; }
    }

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    u.hwnd = CreateWindowExW(WS_EX_APPWINDOW, APP_UI_CLASS, APP_NAME, style, x, y, w, h, nullptr, nullptr, g.hInst, nullptr);
    if (!u.hwnd) return;
    UINT real = WindowDpi(u.hwnd);
    if (real != dpi) {
        u.dpi = (float)real;
        u.scale = u.dpi / 96.0f;
        SetWindowPos(u.hwnd, nullptr, x, y, (int)(g.set.winW * u.scale), (int)(g.set.winH * u.scale), SWP_NOZORDER | SWP_NOACTIVATE);
    }
    AllowMsg(u.hwnd, u.taskbarButtonCreated);
    ApplyDwm();
    UpdateTitle();
    u.exEdit = MakeEdit(L"game.exe");
    u.pickEdit = MakeEdit(L"Filter by name");
    UpdateEditFont();
    UpdateEditBrush();
    SetWindowPos(u.hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    ShowWindow(u.hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(u.hwnd);
    SetFocus(u.hwnd);
    u.discScroll = 0;
    u.discView = false;
    if (!g.agreed) u.focus = MakeId(K_DISC_AGREE);
    else if (g.askElevateOnShow && !g.elevated) {
        g.askElevateOnShow = false;
        OpenDialog(DLG_ELEVATE);
    }
    UpdateWindow(u.hwnd);
}

void UiClose() {
    if (!u.hwnd) return;
    CommitNumber();
    HWND h = u.hwnd;
    DestroyWindow(h);
    if (u.editFont) { DeleteObject(u.editFont); u.editFont = nullptr; }
    if (u.editBrush) { DeleteObject(u.editBrush); u.editBrush = nullptr; }
    StrListFree(&u.procs);
    StrListFree(&u.running);
    SettingsSave(&g.set);
    // Drop the graphics stack's pages; the window is gone until the tray icon reopens it.
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

bool UiIsOpen() { return u.hwnd != nullptr; }
HWND UiHwnd() { return u.hwnd; }

void UiRefresh() {
    UpdateTitle();   // also while minimised, so the taskbar label stays current
    if (u.hwnd && !IsIconic(u.hwnd)) Invalidate();
}

void UiToast(const wchar_t* text) {
    if (u.hwnd) ShowToast(text);
}

void UiTaskbarProgress(int state, double value) {
    if (!u.taskbar || !u.hwnd) return;
    if (state == 0) { u.taskbar->SetProgressState(u.hwnd, TBPF_NOPROGRESS); return; }
    u.taskbar->SetProgressState(u.hwnd, state == 2 ? TBPF_INDETERMINATE : TBPF_NORMAL);
    if (state == 1) u.taskbar->SetProgressValue(u.hwnd, (ULONGLONG)(value * 1000), 1000);
}
