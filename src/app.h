// Clear Memory - shared declarations.
#pragma once

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0601   // Windows 7
#undef WINVER
#define WINVER 0x0601
#undef NTDDI_VERSION
#define NTDDI_VERSION 0x06010000

#include <windows.h>
#include <stdint.h>
#include "version.h"

#define APP_NAME        L"Clear Memory"
#define APP_PUBLISHER   L"ChronSyn"
#define APP_VERSION_STR L"" APP_VER_STRING
#define APP_AUMID       L"ChronSyn.ClearMemory"
#define APP_CORE_CLASS  L"ClearMemory2026.Core"
#define APP_UI_CLASS    L"ClearMemory2026.Window"
#define APP_MUTEX_NAME  L"Local\\ClearMemory2026.SingleInstance"
#define APP_ACTIVATE_MSG L"ClearMemory2026.Activate"
#define APP_HANDOFF_EVENT L"Local\\ClearMemory2026.Handoff.%lu"   // + pid of the instance restarting

#if defined(_WIN64)
#define APP_BITNESS L"64-bit"
#else
#define APP_BITNESS L"32-bit"
#endif

// ---------------------------------------------------------------- messages
enum : UINT {
    WM_APP_TRAY = WM_APP + 1,  // tray icon callback
    WM_APP_STEP,               // worker -> core: lParam = StepMsg*
    WM_APP_CLEAR_DONE,         // worker -> core: lParam = DoneMsg*
};

// Commands forwarded from a second instance (wParam of the registered activate message).
enum { CMD_SHOW = 1, CMD_CLEAR = 2, CMD_TOGGLE_PAUSE = 3 };

// ---------------------------------------------------------------- clearing
enum StepId { STEP_WS, STEP_MOD, STEP_P0, STEP_SB, STEP_COUNT };
enum StepState { SS_PENDING, SS_RUNNING, SS_DONE, SS_SKIPPED, SS_FAILED };
enum ClearSource { SRC_MANUAL, SRC_TIMER, SRC_LOWMEM };
enum ResultType { RES_NONE, RES_OK, RES_PARTIAL, RES_SKIPPED };

struct StepInfo {
    StepState state;
    double freedGB;
    wchar_t detail[48];
};

struct StepMsg { int step; StepInfo info; };
struct DoneMsg { double freedGB; double inUsePct; double pfDeltaGB; };

struct ClearingState {
    bool active;
    ClearSource src;
    StepInfo steps[STEP_COUNT];
    HANDLE thread;
};

struct LastResult {
    ResultType type;
    double freedGB;
    double pfDeltaGB;        // page file use after the clear minus before it
    ULONGLONG tick;          // GetTickCount64 when it happened
    ClearSource src;
    wchar_t proc[64];        // first blocking process (skipped)
    int procCount;           // number of blocking processes (skipped)
    StepInfo steps[STEP_COUNT];
    bool hasSteps;
};

// ---------------------------------------------------------------- memory
struct MemStats {
    double totalGB;
    double availGB;      // standby + free + zero
    double inUseGB;      // total - available - modified
    double modifiedGB;
    double standbyGB;
    double standbyP0GB;  // priority 0 (or reserve standby when only PDH is available)
    double freeGB;       // free + zero
    double commitGB;      // memory Windows has promised to apps (commit charge)
    double commitLimitGB; // the most it can promise at the page files' current size
    double commitRoomGB;  // the most it can promise once the page files have grown as far as they can
    double commitMaxGB;   // RAM + the maximum page file size
    double pfUsedGB;      // in use across all page files
    double pfSizeGB;      // current size of all page files; 0 when there are none
    double pfMaxGB;       // maximum size of all page files, as set in Windows
    bool valid;
};

// Committed memory at or above this share of its limit counts as nearly used up. Clearing can't lower
// it, so the user is warned and automatic clears skip the steps that write to the page file.
enum { COMMIT_HIGH_PCT = 90, COMMIT_OK_PCT = 85 };

// ---------------------------------------------------------------- history
// One sample a second for the last hour, plus one-minute averages for the last 24 hours.
enum { HISTORY_LEN = 3600, MINUTE_LEN = 1440, MAX_MARKS = 256, GRAPH_RANGES = 7 };
struct ClearMark { ULONGLONG tick; float freedGB; };
// What each sample holds, in GB. The first CH_LINES are lines on the graph.
enum Channel { CH_INUSE, CH_STANDBY, CH_MODIFIED, CH_COMMIT, CH_PAGEFILE, CH_LINES, CH_COMMIT_MAX = CH_LINES, CH_PF_MAX, CH_COUNT };
struct History {
    // Times are GetTickCount64 values, which keep counting while the PC sleeps,
    // so the graph can place samples correctly and show gaps where none were taken.
    float v[HISTORY_LEN][CH_COUNT];
    ULONGLONG tk[HISTORY_LEN];   // when each sample was taken
    ULONGLONG count;             // samples taken so far; newest is count-1
    ULONGLONG lastTick;          // time of the newest sample
    float mv[MINUTE_LEN][CH_COUNT];
    ULONGLONG mtk[MINUTE_LEN];   // time of the last sample in each minute average
    ULONGLONG minuteCount;       // minute averages so far; newest is minuteCount-1
    ULONGLONG lastMinuteTick;    // time of the last sample in the newest minute
    double acc[CH_COUNT];        // the minute being collected
    int accN;
    ClearMark marks[MAX_MARKS];
    int markCount;
};

// ---------------------------------------------------------------- settings
enum { MAX_EXCLUSIONS = 128, EX_NAME_LEN = 64 };
enum ThemeMode { THEME_SYSTEM, THEME_LIGHT, THEME_DARK };
enum ElevateMode { ELEVATE_ASK, ELEVATE_ALWAYS, ELEVATE_NEVER };
enum CloseAction { CLOSE_ASK, CLOSE_TRAY, CLOSE_EXIT };
// Figures that can be shown in the window title (title bar, taskbar label, Alt+Tab).
enum TitleStat { TITLE_USED_PCT, TITLE_USED_GB, TITLE_FREE_PCT, TITLE_FREE_GB, TITLE_STATS };

struct Settings {
    bool startup;
    int theme;              // ThemeMode
    bool portable;
    bool timerOn;
    int timerVal;
    int timerUnit;          // 0 = min, 1 = h
    bool thrOn;
    int thr;                // percent available
    int cooldown;           // minutes
    bool ops[STEP_COUNT];
    bool ssdFriendly;       // skip the steps that lead to pagefile writes (working sets, modified list)
    bool notifyClear;
    bool notifySkip;
    bool notifyCommit;      // warn when committed memory nears its limit
    bool paused;
    int range;              // graph range 0..GRAPH_RANGES-1 (1m, 5m, 15m, 1h, 6h, 12h, 24h)
    bool smoothGraph;       // sample and redraw the graph 10 times a second while the window is open
    bool pageFile;          // graph: show the page file and committed memory
    bool lines[CH_LINES];   // graph: which lines are shown (Channel)
    bool title[TITLE_STATS]; // TitleStat: figures shown in the window title
    int elevateMode;        // ElevateMode: launching without admin rights
    int closeAction;        // CloseAction: the window's close button
    int exCount;
    wchar_t ex[MAX_EXCLUSIONS][EX_NAME_LEN];
    int winX, winY, winW, winH; // DIP size, physical position
    bool winValid;
};

// ---------------------------------------------------------------- app state
struct App {
    HINSTANCE hInst;
    HWND core;
    bool elevated;
    bool lightTheme;        // effective app theme
    bool systemLight;       // AppsUseLightTheme
    bool taskbarLight;      // SystemUsesLightTheme
    bool animations;        // SPI_GETCLIENTAREAANIMATION
    DWORD osBuild;
    DWORD osMajor, osMinor;
    UINT activateMsg;

    Settings set;
    MemStats mem;
    History hist;
    ClearingState clearing;
    LastResult last;

    ULONGLONG nextTimerDue;     // tick when the timer trigger fires
    ULONGLONG lastAutoAt;       // tick of the last low-memory clear (or skip)
    int commitHighFor;          // samples in a row at or above COMMIT_HIGH_PCT
    bool commitWarned;          // warned; reset once below COMMIT_OK_PCT
    bool lowMemWarned;          // told that clearing can't raise Available; reset once it recovers
    bool adminNoticeShown;
    bool askElevateOnShow;  // show the "restart as administrator?" question when the window opens
    bool agreed;            // disclaimer accepted this session; nothing is cleared until it is
};

extern App g;

// ---------------------------------------------------------------- strings
enum { STEP_LABEL_COUNT = STEP_COUNT };
extern const wchar_t* const kStepLabels[STEP_COUNT];
void FormatGB(double gb, wchar_t* out, int cap);       // "1.2 GB" / "292 MB"
void FormatClock(ULONGLONG msFromNow, wchar_t* out, int cap, bool seconds); // local "14:28"
void FormatAgo(ULONGLONG ms, wchar_t* out, int cap);   // "Just now", "4 min ago"
const wchar_t* SourceName(ClearSource s);

// ---------------------------------------------------------------- core (core.cpp)
bool CoreInit(int showCmd, bool showWindow);
void CoreShutdown();
void StartClear(ClearSource src, bool force);
void SetPaused(bool paused);
void RestartElevated();
void ExitApp();
void ResetTimer();
void OnDisclaimerAccepted();
void ApplyTheme();          // recompute effective theme and refresh UI + tray
void OnSettingChanged();    // persists settings and refreshes dependent state
bool AnyOpEnabled();
bool LowMemoryOnlyAlerts();  // the selected steps can't raise Available, so the low-memory trigger notifies instead
int  RunningExclusions(wchar_t* first, int cap);  // returns count of excluded processes running
ULONGLONG TimerIntervalMs();

// ---------------------------------------------------------------- UI (ui.cpp)
void UiShow();
void UiClose();
void UiRequestClose();                // close button / Alt+F4: asks, hides or exits per settings
bool UiIsOpen();
void UiRefresh();                     // state changed, repaint if open
void UiToast(const wchar_t* text);
void UiTaskbarProgress(int state, double value); // 0 none, 1 normal, 2 indeterminate
void UiOnThemeChanged();
HWND UiHwnd();
