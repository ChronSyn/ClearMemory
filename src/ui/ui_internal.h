// Shared state for the window and its views.
#pragma once
#include "../app.h"
#include "../util.h"
#include "gfx.h"
#include "theme_gen.h"

struct ITaskbarList3;

// ---------------------------------------------------------------- element ids
enum Kind {
    K_NONE,
    // title bar
    K_GEAR, K_MIN, K_CLOSE,
    // main view
    K_CLEAR, K_RANGE, K_DETAILS, K_RETRY, K_FORCE, K_ELEVATE, K_CHIP_TIMER, K_CHIP_THR, K_PAUSE, K_RESUME, K_GRAPH,
    // settings
    K_BACK, K_TOGGLE, K_THEME, K_STORE, K_EXPORT, K_IMPORT, K_NUM, K_NUM_DEC, K_NUM_INC, K_UNIT, K_SLIDER,
    K_EX_REMOVE, K_EX_INPUT, K_EX_ADD, K_PICK_OPEN, K_SCROLLBAR,
    // picker
    K_SCRIM, K_PICK_CLOSE, K_PICK_FILTER, K_PICK_ROW, K_PICK_DONE,
    K_BLOCK,   // swallows clicks (sheet background)
    // settings added later
    K_ELEV, K_CLOSEACT,
    // dialog
    K_DLG_SCRIM, K_DLG_PRIMARY, K_DLG_SECONDARY, K_DLG_CHECK,
    // disclaimer
    K_DISC_AGREE, K_DISC_EXIT, K_DISC_VIEW, K_DISC_CLOSE,
    K_EX_BROWSE,
    // graph range dropdown
    K_RANGE_BTN, K_RANGE_ITEM, K_RANGE_DISMISS,
    K_TITLE_STAT,   // title text checkboxes, index = TitleStat
};
enum DialogKind { DLG_NONE, DLG_ELEVATE, DLG_CLOSE };
inline int MakeId(int kind, int idx = 0) { return (kind << 16) | (idx & 0xFFFF); }
inline int KindOf(int id) { return id >> 16; }
inline int IdxOf(int id) { return id & 0xFFFF; }

enum Toggle { TG_STARTUP, TG_TIMER, TG_THR, TG_WS, TG_MOD, TG_P0, TG_SB, TG_NCLEAR, TG_NSKIP, TG_SSD, TG_SMOOTH, TG_COUNT };
enum NumField { NUM_TIMER, NUM_COOLDOWN, NUM_COUNT };

struct Hit {
    RectF r;          // clipped, window coordinates
    RectF full;       // unclipped (for the focus ring)
    RectF clip;       // clip region the hit was registered under
    bool clipped;
    int id;
    float radius;
    bool disabled;
    const wchar_t* tip;
};

enum { MAX_HITS = 256, MAX_FOCUS = 128, FINE_LEN = 640 };

// 100 ms samples for the smooth graph (kept only while the window is open).
struct FineSample { ULONGLONG tick; float u, s, m; };

struct Ui {
    HWND hwnd;
    Gfx gfx;
    float dpi, scale;
    float W, H;              // client size in DIPs
    ThemeColors tc;
    bool measuring;          // layout pass: draw calls are skipped
    float ox, oy;            // current translation applied to hits

    Hit hits[MAX_HITS];
    int hitCount;
    int focusOrder[MAX_FOCUS];
    int focusCount;
    bool collectFocus;

    int hover, pressed, focus;
    bool focusVisible;
    int hvA, hvB;
    double hvAStart, hvBStart;
    float hvBFrom;
    double hoverSince;
    POINT mouse;
    bool mouseIn;

    int view;                // 0 main, 1 settings
    double viewAnimStart;
    int viewDir;             // +1 entering settings, -1 back

    float scroll, contentH, viewTop, viewH;
    float mainScroll, mainContentH, midTop, midH;
    bool wasClearing;
    bool hitClipOn;
    RectF hitClip;
    float groupH[16];
    int scrollAnchor;        // 0 none, 1 automation
    bool scrollDrag;
    float scrollGrab;

    bool details;
    float graphHoverF;       // hovered position across the plot, 0..1; -1 none
    bool rangeOpen;          // range dropdown
    int rangeHot;
    double rangeAnimStart;
    RectF rangeBtn;          // window coordinates of the dropdown button
    FineSample fine[FINE_LEN];
    int fineCount, fineHead; // ring buffer: fineHead is the next slot

    bool pickerOpen;
    double pickerAnimStart;
    float pickScroll, pickContentH, pickViewH, pickViewTop;
    StrList procs;
    StrList running;         // refreshed when settings open (for "Running now" tags)

    HWND exEdit, pickEdit;
    WNDPROC editProc;
    HFONT editFont;
    HBRUSH editBrush;
    RectF exEditRect, pickEditRect;
    bool exEditVisible, pickEditVisible;
    wchar_t exError[128];

    wchar_t toast[192];
    double toastStart;

    float toggleAnim[TG_COUNT];
    double progressFrom, progressTo, progressStart;
    float progressShown;

    int numEditing;          // NumField being typed into, or -1
    wchar_t numBuf[8];
    bool sliderDrag;

    ITaskbarList3* taskbar;
    UINT taskbarButtonCreated;

    float discScroll, discContentH, discViewTop, discViewH;
    bool discView;           // re-reading the disclaimer from Settings > About

    int dialog;              // DialogKind
    double dialogAnimStart;
    bool dialogCheck;

    double now;
    bool animating;
    bool composition;
    bool win11;
};

extern Ui u;

// ---------------------------------------------------------------- helpers (ui.cpp)
double NowSec();
float EaseOut(float t);
float AnimT(double start, double dur);          // 0..1, marks the frame as animating when < 1
float HoverT(int id);                           // 0..1 hover amount
Color C(uint32_t v);
bool IsDisabledToggle(int tg);

void AddHit(RectF r, int id, float radius, bool disabled, const wchar_t* tip, bool focusable);
void AddFocus(int id);
void AddFocusAt(int id, RectF windowRect);

// Drawing wrappers that respect the measuring pass and the current translation.
void DFill(RectF r, Color c);
void DFillRR(RectF r, float rad, Color c);
void DStroke(RectF r, float rad, Color c, float w);
void DLine(float x0, float y0, float x1, float y1, Color c, float w, ID2D1StrokeStyle* s = nullptr);
TextSize DText(const wchar_t* s, RectF r, TextStyle st, Color c, unsigned flags);
void DIcon(int icon, float x, float y, float size, Color c);
void DHLine(float x0, float x1, float y, Color c);      // hairline

// Widgets: each draws, registers its hit region and returns its width or height as noted.
enum BtnKind { BTN_PRIMARY, BTN_SECONDARY, BTN_GHOST };
float ButtonWidth(const wchar_t* label, int icon, bool compact, bool large);
void Button(RectF r, int id, const wchar_t* label, int icon, BtnKind kind, bool compact, bool disabled, const wchar_t* tip);
void IconButton(RectF r, int id, int icon, float iconSize, bool disabled, const wchar_t* tip);
float SegWidth(const wchar_t* const* labels, int n, bool compact);
void Segmented(RectF r, int kind, const wchar_t* const* labels, int n, int sel, bool compact, bool disabled);
void Switch(float right, float cy, int tg, bool on, bool disabled);  // includes On/Off text; right edge
float SwitchWidth();
void Steps(RectF r, const StepInfo* steps);
void Spinner(float x, float y, float size);

// Views
void DrawMain(RectF body);
void DrawSettings(RectF body);
void DrawPicker(RectF body);
void DrawDialog(RectF body);
void DrawDisclaimer(RectF body);
void DrawRangeMenu();
extern const wchar_t* const kRangeNames[GRAPH_RANGES];
void OpenDialog(int kind);
void DialogResult(int choice);   // 1 primary, 2 secondary, 0 cancel
float SettingsLayout(float width, bool draw);   // returns content height

// Actions shared by views
void Activate(int id);
void OpenSettings(int anchor);
void CloseSettings();
void OpenPicker();
void ClosePicker();
void AddExclusionFromEdit();
void RemoveExclusion(int i);
void CommitNumber();
void SetNumber(int field, int value);
int  NumberValue(int field);
void NumberBounds(int field, int* lo, int* hi);
void ShowToast(const wchar_t* text);
void UpdateTitle();   // refreshes the window title (also the taskbar label and Alt+Tab)
void SetFocusId(int id);
void Invalidate();
bool ClearEnabled();
const wchar_t* ClearTip();
