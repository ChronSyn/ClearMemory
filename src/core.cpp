// The always-running part: hidden window, tray icon, sampler, triggers and the clearing worker.
#include "app.h"
#include "util.h"
#include "memory.h"
#include "settings.h"
#include "system.h"
#include "trayicon.h"
#include <shellapi.h>
#include <process.h>
#include <stdlib.h>
#include <string.h>

App g;

namespace {

enum { TIMER_SAMPLE = 1, TIMER_TRAY_ANIM = 2 };
enum { MENU_OPEN = 100, MENU_CLEAR, MENU_PAUSE, MENU_RESUME, MENU_ELEVATE, MENU_EXIT };
const UINT kTrayId = 1;

UINT gTaskbarCreated;
MemReader gReader;
HICON gTrayIcon;
TrayState gTrayState = TRAY_IDLE;
int gTrayLevel = -1;
int gTrayFrame;
bool gTrayLight;
wchar_t gTrayTip[128];
bool gTrayAdded;

// ---------------------------------------------------------------- dark context menus (Windows 10 1903+)
void ApplyMenuTheme() {
    if (g.osBuild < 18362) return;
    static HMODULE ux = nullptr;
    if (!ux) ux = LoadLibraryExW(L"uxtheme.dll", nullptr, 0x00000800 /*LOAD_LIBRARY_SEARCH_SYSTEM32*/);
    if (!ux) return;
    typedef int (WINAPI *PFN_SetPreferredAppMode)(int);
    typedef void (WINAPI *PFN_FlushMenuThemes)();
    PFN_SetPreferredAppMode setMode = (PFN_SetPreferredAppMode)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(135));
    PFN_FlushMenuThemes flush = (PFN_FlushMenuThemes)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(136));
    if (!setMode) return;
    int mode = g.set.theme == THEME_DARK ? 2 : g.set.theme == THEME_LIGHT ? 3 : 1;
    setMode(mode);
    if (flush) flush();
}

// ---------------------------------------------------------------- tray
TrayState CurrentTrayState() {
    if (g.clearing.active) return TRAY_CLEARING;
    if (!g.elevated) return TRAY_WARNING;
    if (g.set.paused) return TRAY_PAUSED;
    if (g.last.type == RES_PARTIAL) return TRAY_WARNING;
    return TRAY_IDLE;
}

double InUseFraction() {
    if (!g.mem.valid || g.mem.totalGB <= 0) return 0;
    return g.mem.inUseGB / g.mem.totalGB;
}

void BuildTip(wchar_t* tip, int cap) {
    int pct = (int)(InUseFraction() * 100 + 0.5);
    if (g.clearing.active) Fmt(tip, cap, L"%s\nClearing memory\x2026 %d%% in use", APP_NAME, pct);
    else if (!g.elevated) Fmt(tip, cap, L"%s\n%d%% memory in use\nNeeds administrator rights", APP_NAME, pct);
    else if (g.set.paused) Fmt(tip, cap, L"%s\n%d%% memory in use\nAutomatic clearing paused", APP_NAME, pct);
    else Fmt(tip, cap, L"%s\n%d%% memory in use", APP_NAME, pct);
}

void UpdateTray(bool force) {
    TrayState st = CurrentTrayState();
    int size = GetSystemMetrics(SM_CXSMICON);
    if (size < 16) size = 16;
    double level = InUseFraction();
    if (st == TRAY_CLEARING) {
        static const double frames[4] = { -1, 0.45, 0.28, 0.12 };
        if (gTrayFrame > 0) level = frames[gTrayFrame & 3];
    }
    int q = (int)(level * 6 * (size / 16) + 0.5); // whole-pixel fill levels
    int key = q * 8 + gTrayFrame;
    bool iconChanged = force || st != gTrayState || key != gTrayLevel || gTrayLight != g.taskbarLight;

    wchar_t tip[128];
    BuildTip(tip, 128);
    bool tipChanged = force || lstrcmpW(tip, gTrayTip) != 0;
    if (!iconChanged && !tipChanged && gTrayAdded) return;

    NOTIFYICONDATAW nid;
    ZeroMemory(&nid, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = g.core;
    nid.uID = kTrayId;
    nid.uFlags = NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    lstrcpynW(nid.szTip, tip, 128);
    HICON old = nullptr;
    if (iconChanged || !gTrayAdded) {
        old = gTrayIcon;
        gTrayIcon = MakeTrayIcon(size, st, g.taskbarLight, level);
        nid.uFlags |= NIF_ICON;
        gTrayState = st;
        gTrayLevel = key;
        gTrayLight = g.taskbarLight;
    }
    nid.hIcon = gTrayIcon;
    if (!gTrayAdded) {
        if (Shell_NotifyIconW(NIM_ADD, &nid)) {
            nid.uVersion = NOTIFYICON_VERSION_4;
            Shell_NotifyIconW(NIM_SETVERSION, &nid);
            gTrayAdded = true;
        }
    } else {
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }
    lstrcpynW(gTrayTip, tip, 128);
    if (old) DestroyIcon(old);
}

void RemoveTray() {
    if (!gTrayAdded) return;
    NOTIFYICONDATAW nid;
    ZeroMemory(&nid, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = g.core;
    nid.uID = kTrayId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    gTrayAdded = false;
}

void Notify(const wchar_t* title, const wchar_t* body, bool warning) {
    if (!gTrayAdded) return;
    NOTIFYICONDATAW nid;
    ZeroMemory(&nid, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = g.core;
    nid.uID = kTrayId;
    nid.uFlags = NIF_INFO;
    lstrcpynW(nid.szInfoTitle, title, 64);
    lstrcpynW(nid.szInfo, body, 256);
    nid.dwInfoFlags = (warning ? NIIF_WARNING : NIIF_INFO) | NIIF_NOSOUND | NIIF_RESPECT_QUIET_TIME;
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void ShowTrayMenu(int x, int y) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, MENU_OPEN, L"&Open Clear Memory");
    if (g.elevated) {
        UINT f = MF_STRING | ((g.clearing.active || !AnyOpEnabled()) ? MF_GRAYED : 0);
        AppendMenuW(m, f, MENU_CLEAR, L"&Clear now");
    } else {
        AppendMenuW(m, MF_STRING | MF_GRAYED, MENU_CLEAR, L"&Clear now (needs administrator)");
        AppendMenuW(m, MF_STRING, MENU_ELEVATE, L"&Restart as administrator");
    }
    if (g.set.paused) AppendMenuW(m, MF_STRING, MENU_RESUME, L"&Resume automatic clearing");
    else AppendMenuW(m, MF_STRING, MENU_PAUSE, L"&Pause automatic clearing");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, MENU_EXIT, L"E&xit");
    SetMenuDefaultItem(m, MENU_OPEN, FALSE);

    SetForegroundWindow(g.core);
    UINT align = GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
    int cmd = (int)TrackPopupMenuEx(m, align | TPM_BOTTOMALIGN | TPM_RETURNCMD | TPM_NONOTIFY, x, y, g.core, nullptr);
    PostMessageW(g.core, WM_NULL, 0, 0);
    DestroyMenu(m);
    switch (cmd) {
    case MENU_OPEN: UiShow(); break;
    case MENU_CLEAR: StartClear(SRC_MANUAL, false); break;
    case MENU_PAUSE: SetPaused(true); break;
    case MENU_RESUME: SetPaused(false); break;
    case MENU_ELEVATE: RestartElevated(); break;
    case MENU_EXIT: ExitApp(); break;
    }
}

// ---------------------------------------------------------------- sampling and triggers
void FlushMinute(History& h) {
    if (h.accN <= 0) return;
    int j = (int)(h.minuteCount % MINUTE_LEN);
    for (int c = 0; c < CH_COUNT; c++) h.mv[j][c] = (float)(h.acc[c] / h.accN);
    h.mtk[j] = h.lastTick;
    h.minuteCount++;
    h.lastMinuteTick = h.lastTick;
    ZeroMemory(h.acc, sizeof(h.acc));
    h.accN = 0;
}

void PushSample() {
    History& h = g.hist;
    ULONGLONG now = GetTickCount64();
    // After a gap (sleep), close the minute in progress so it isn't averaged with what comes after.
    if (h.count > 0 && now - h.lastTick > 5000) FlushMinute(h);
    int i = (int)(h.count % HISTORY_LEN);
    MemToChannels(g.mem, h.v[i]);
    h.tk[i] = now;
    h.count++;
    h.lastTick = now;
    // One-minute averages for the longer graph ranges.
    for (int c = 0; c < CH_COUNT; c++) h.acc[c] += h.v[i][c];
    if (++h.accN == 60) FlushMinute(h);
}

void AddMark(double freed) {
    History& h = g.hist;
    if (h.count == 0) return;
    if (h.markCount == MAX_MARKS) {
        memmove(h.marks, h.marks + 1, sizeof(ClearMark) * (MAX_MARKS - 1));
        h.markCount--;
    }
    h.marks[h.markCount].tick = GetTickCount64();
    h.marks[h.markCount].freedGB = (float)freed;
    h.markCount++;
}

// Warns once when committed memory nears its limit, and again only after it has dropped back.
void CheckCommit() {
    double pct = CommitPercent(g.mem);
    if (pct < COMMIT_OK_PCT) g.commitWarned = false;
    g.commitHighFor = pct >= COMMIT_HIGH_PCT ? g.commitHighFor + 1 : 0;
    if (g.commitHighFor < 3 || g.commitWarned || !g.agreed) return;   // ignore spikes under 3 seconds
    g.commitWarned = true;
    if (!g.set.notifyCommit) return;
    wchar_t top[128], body[256];
    DescribeTopCommit(3, top, 128);
    Fmt(body, 256, L"%d%% of the limit is in use. Clearing can\x2019t fix this, so close an app you don\x2019t need.%s%s",
        (int)(pct + 0.5), top[0] ? L" Using the most: " : L"", top);
    Notify(L"Memory is nearly used up", body, true);
}

void AlertLowMemory() {
    if (g.lowMemWarned) return;
    g.lowMemWarned = true;
    wchar_t body[256];
    if (!LowMemoryOnlyAlerts()) Fmt(body, 256, L"Available memory is below %d%%, and the page file has little room left. Clearing can\x2019t fix this, so close an app you don\x2019t need.", g.set.thr);
    else Fmt(body, 256, L"Available memory is below %d%%. %s only the standby lists, which can\x2019t raise it. Closing an app will help.",
        g.set.thr, g.set.ssdFriendly ? L"SSD-friendly mode clears" : L"Your settings clear");
    Notify(L"Memory is running low", body, true);
}

void Sample() {
    MemQuery(&gReader, &g.mem);
    PushSample();
    CheckCommit();

    ULONGLONG now = GetTickCount64();
    if (g.elevated && !g.set.paused && g.agreed) {
        if (g.set.timerOn && now >= g.nextTimerDue) {
            ResetTimer();
            if (!g.clearing.active) StartClear(SRC_TIMER, false);
        }
        if (g.set.thrOn && !g.clearing.active && g.mem.valid && g.mem.totalGB > 0) {
            double availPct = g.mem.availGB / g.mem.totalGB * 100.0;
            ULONGLONG cool = (ULONGLONG)g.set.cooldown * 60000ULL;
            if (availPct >= g.set.thr + 2) g.lowMemWarned = false;
            bool high = CommitHigh(g.mem);
            if (high || LowMemoryOnlyAlerts()) {
                // A clear can't raise Available: it would only touch the standby lists. The nearly
                // used up warning already covers the first case when it's switched on.
                if (availPct < g.set.thr && !(high && g.set.notifyCommit)) AlertLowMemory();
            } else if (availPct < g.set.thr && (g.lastAutoAt == 0 || now - g.lastAutoAt >= cool)) {
                g.lastAutoAt = now;
                StartClear(SRC_LOWMEM, false);
            }
        }
    }
    UpdateTray(false);
    UiRefresh();
}

// ---------------------------------------------------------------- worker
struct WorkerArgs { HWND core; bool ops[STEP_COUNT]; };

void CoreStepCb(void* ctx, int step, const StepInfo* info) {
    StepMsg* m = (StepMsg*)calloc(1, sizeof(StepMsg));
    if (!m) return;
    m->step = step;
    m->info = *info;
    if (!PostMessageW((HWND)ctx, WM_APP_STEP, 0, (LPARAM)m)) free(m);
}

unsigned __stdcall WorkerMain(void* p) {
    WorkerArgs* a = (WorkerArgs*)p;
    MemStats after;
    // Some steps finish almost instantly; 400 ms each keeps the progress readable.
    double pfDelta = 0;
    double freed = MemClear(a->ops, 400, CoreStepCb, a->core, &after, &pfDelta);
    DoneMsg* d = (DoneMsg*)calloc(1, sizeof(DoneMsg));
    if (d) {
        d->freedGB = freed;
        d->pfDeltaGB = pfDelta;
        d->inUsePct = after.totalGB > 0 ? after.inUseGB / after.totalGB * 100.0 : 0;
        if (!PostMessageW(a->core, WM_APP_CLEAR_DONE, 0, (LPARAM)d)) free(d);
    }
    free(a);
    return 0;
}

void OnClearDone(DoneMsg* d) {
    ClearingState& c = g.clearing;
    if (c.thread) { CloseHandle(c.thread); c.thread = nullptr; }
    int failed = 0, firstFailed = -1;
    for (int i = 0; i < STEP_COUNT; i++) {
        if (c.steps[i].state == SS_RUNNING || c.steps[i].state == SS_PENDING) c.steps[i].state = SS_FAILED;
        if (c.steps[i].state == SS_FAILED) { failed++; if (firstFailed < 0) firstFailed = i; }
    }
    LastResult& L = g.last;
    ZeroMemory(&L, sizeof(L));
    L.type = failed ? RES_PARTIAL : RES_OK;
    L.freedGB = d->freedGB;
    L.pfDeltaGB = d->pfDeltaGB;
    L.tick = GetTickCount64();
    L.src = c.src;
    L.hasSteps = true;
    memcpy(L.steps, c.steps, sizeof(L.steps));
    ClearSource src = c.src;
    c.active = false;
    if (src == SRC_LOWMEM || src == SRC_TIMER) g.lastAutoAt = L.tick;
    AddMark(d->freedGB);

    KillTimer(g.core, TIMER_TRAY_ANIM);
    gTrayFrame = 0;
    MemQuery(&gReader, &g.mem);
    UpdateTray(true);
    UiTaskbarProgress(0, 0);
    UiRefresh();

    if (!g.set.notifyClear) return;
    wchar_t title[64], body[256], gb[32], pf[64];
    FormatGB(d->freedGB, gb, 32);
    FormatPageFileChange(d->pfDeltaGB, L" Page file ", pf, 60);
    if (pf[0]) lstrcatW(pf, L".");
    int pct = (int)(d->inUsePct + 0.5);
    if (failed) {
        Fmt(title, 64, L"Freed %s, %d step%s failed", gb, failed, failed == 1 ? L"" : L"s");
        static const wchar_t* lower[STEP_COUNT] = { L"working sets", L"modified page list", L"priority 0 standby list", L"standby list" };
        Fmt(body, 256, L"The %s couldn\x2019t be cleared (%s). Open Clear Memory to retry.",
            firstFailed >= 0 ? lower[firstFailed] : L"memory", firstFailed >= 0 ? L.steps[firstFailed].detail : L"error");
        Notify(title, body, true);
        return;
    }
    if (d->freedGB < 50.0 / 1024.0) {
        Fmt(body, 256, L"Freed less than 50 MB. Memory in use is %d%%.%s", pct, pf);
        Notify(L"Memory was already clear", body, false);
        return;
    }
    Fmt(title, 64, L"Freed %s", gb);
    if (src == SRC_TIMER) Fmt(body, 256, L"Scheduled clear finished. Memory in use is now %d%%.%s", pct, pf);
    else if (src == SRC_LOWMEM) Fmt(body, 256, L"Available memory fell below %d%%, so Clear Memory cleared it. Memory in use is now %d%%.%s", g.set.thr, pct, pf);
    else Fmt(body, 256, L"Memory in use is now %d%%.%s", pct, pf);
    Notify(title, body, false);
}

// ---------------------------------------------------------------- window procedure
LRESULT CALLBACK CoreProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == gTaskbarCreated && gTaskbarCreated) {
        gTrayAdded = false;
        UpdateTray(true);
        return 0;
    }
    if (msg == g.activateMsg && g.activateMsg) {
        if (wp == CMD_CLEAR) StartClear(SRC_MANUAL, false);
        else if (wp == CMD_TOGGLE_PAUSE) SetPaused(!g.set.paused);
        else UiShow();
        return 0;
    }
    switch (msg) {
    case WM_TIMER:
        if (wp == TIMER_SAMPLE) Sample();
        else if (wp == TIMER_TRAY_ANIM) { gTrayFrame = (gTrayFrame + 1) & 3; UpdateTray(false); }
        return 0;
    case WM_APP_TRAY:
        switch (LOWORD(lp)) {
        case NIN_SELECT:
        case NIN_KEYSELECT:
        case NIN_BALLOONUSERCLICK:
            UiShow();
            break;
        case WM_CONTEXTMENU:
            ShowTrayMenu((short)LOWORD(wp), (short)HIWORD(wp));
            break;
        }
        return 0;
    case WM_APP_STEP: {
        StepMsg* m = (StepMsg*)lp;
        if (m && g.clearing.active && m->step >= 0 && m->step < STEP_COUNT) {
            g.clearing.steps[m->step] = m->info;
            int done = 0;
            for (int i = 0; i < STEP_COUNT; i++)
                if (g.clearing.steps[i].state != SS_PENDING && g.clearing.steps[i].state != SS_RUNNING) done++;
            UiTaskbarProgress(1, (done + (m->info.state == SS_RUNNING ? 0.5 : 0)) / (double)STEP_COUNT);
            UiRefresh();
        }
        free(m);
        return 0;
    }
    case WM_APP_CLEAR_DONE: {
        DoneMsg* d = (DoneMsg*)lp;
        if (d) { OnClearDone(d); free(d); }
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (lp && lstrcmpiW((const wchar_t*)lp, L"ImmersiveColorSet") == 0) ApplyTheme();
        else if (wp == SPI_SETCLIENTAREAANIMATION) g.animations = ReadClientAreaAnimation();
        return 0;
    case WM_THEMECHANGED:
    case WM_DISPLAYCHANGE:
        UpdateTray(true);
        return 0;
    case WM_QUERYENDSESSION:
        return TRUE;
    case WM_ENDSESSION:
        if (wp) { SettingsSave(&g.set); RemoveTray(); }
        return 0;
    case WM_DESTROY:
        RemoveTray();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void AllowMessage(HWND hwnd, UINT msg) {
    typedef BOOL (WINAPI *PFN_ChangeWindowMessageFilterEx)(HWND, UINT, DWORD, void*);
    static PFN_ChangeWindowMessageFilterEx f = (PFN_ChangeWindowMessageFilterEx)(void*)
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "ChangeWindowMessageFilterEx");
    if (f) f(hwnd, msg, 1 /*MSGFLT_ALLOW*/, nullptr);
}

} // namespace

// ---------------------------------------------------------------- public
bool AnyOpEnabled() {
    bool ops[STEP_COUNT];
    SettingsEffectiveOps(&g.set, ops);
    for (int i = 0; i < STEP_COUNT; i++) if (ops[i]) return true;
    return false;
}

bool LowMemoryOnlyAlerts() {
    bool ops[STEP_COUNT];
    SettingsEffectiveOps(&g.set, ops);
    return AnyOpEnabled() && !StepsRaiseAvailable(ops);
}

ULONGLONG TimerIntervalMs() {
    return (ULONGLONG)g.set.timerVal * (g.set.timerUnit ? 3600000ULL : 60000ULL);
}

void ResetTimer() { g.nextTimerDue = GetTickCount64() + TimerIntervalMs(); }

int RunningExclusions(wchar_t* first, int cap) {
    return FindRunningExclusions(g.set.ex, g.set.exCount, first, cap);
}

void StartClear(ClearSource src, bool force) {
    if (!g.agreed) { UiShow(); return; }   // the disclaimer must be accepted first
    if (g.clearing.active || !g.elevated || !AnyOpEnabled()) return;
    bool ops[STEP_COUNT];
    SettingsEffectiveOps(&g.set, ops);
    // Memory nearly used up: automatic clears leave out the steps that write to the page file.
    bool held = src != SRC_MANUAL && CommitHigh(g.mem) && DropPageFileSteps(ops);
    if (held && !ops[STEP_P0] && !ops[STEP_SB]) return;
    if (!force) {
        wchar_t first[64];
        int n = RunningExclusions(first, 64);
        if (n > 0) {
            LastResult& L = g.last;
            ZeroMemory(&L, sizeof(L));
            L.type = RES_SKIPPED;
            L.tick = GetTickCount64();
            L.src = src;
            L.procCount = n;
            lstrcpynW(L.proc, first, 64);
            if (src == SRC_LOWMEM) g.lastAutoAt = L.tick;
            UpdateTray(false);
            UiRefresh();
            if (g.set.notifySkip) {
                wchar_t body[256];
                if (n == 1) Fmt(body, 256, L"%s is running and is on your exclusions list.", first);
                else Fmt(body, 256, L"%s and %d other excluded process%s are running.", first, n - 1, n - 1 == 1 ? L"" : L"es");
                Notify(L"Clear skipped", body, false);
            }
            return;
        }
    }
    ClearingState& c = g.clearing;
    ZeroMemory(c.steps, sizeof(c.steps));
    WorkerArgs* a = (WorkerArgs*)calloc(1, sizeof(WorkerArgs));
    if (!a) return;
    a->core = g.core;
    memcpy(a->ops, ops, sizeof(ops));
    for (int i = 0; i < STEP_COUNT; i++) {
        c.steps[i].state = ops[i] ? SS_PENDING : SS_SKIPPED;
        if (ops[i]) continue;
        const wchar_t* why = !g.set.ops[i] ? L"off in Settings"
                           : g.set.ssdFriendly && StepBlockedBySsdMode(i) ? L"SSD-friendly mode" : L"memory nearly full";
        lstrcpynW(c.steps[i].detail, why, 48);
    }
    c.src = src;
    c.active = true;
    c.thread = (HANDLE)_beginthreadex(nullptr, 0, WorkerMain, a, 0, nullptr);
    if (!c.thread) { c.active = false; free(a); return; }
    gTrayFrame = 0;
    SetTimer(g.core, TIMER_TRAY_ANIM, 150, nullptr);
    UpdateTray(true);
    UiTaskbarProgress(1, 0.02);
    UiRefresh();
}

void SetPaused(bool paused) {
    if (g.set.paused == paused) return;
    g.set.paused = paused;
    if (!paused) ResetTimer();
    SettingsSave(&g.set);
    UpdateTray(false);
    UiRefresh();
    UiToast(paused ? L"Automatic clearing paused." : L"Automatic clearing resumed.");
}

void RestartElevated() {
    wchar_t args[96];
    Fmt(args, 96, L"--wait %lu%s%s", GetCurrentProcessId(), UiIsOpen() ? L" --show" : L" --autostart",
        g.agreed ? L" --accepted" : L"");
    SettingsSave(&g.set);
    // The new copy confirms the hand-over through this event, so it can skip the disclaimer
    // that was already accepted in this session.
    wchar_t name[96];
    Fmt(name, 96, APP_HANDOFF_EVENT, GetCurrentProcessId());
    HANDLE handoff = g.agreed ? CreateEventW(nullptr, TRUE, FALSE, name) : nullptr;
    if (RelaunchElevated(args)) {
        if (handoff) WaitForSingleObject(handoff, 10000);
        if (handoff) CloseHandle(handoff);
        ExitApp();
        return;
    }
    if (handoff) CloseHandle(handoff);
}

void OnDisclaimerAccepted() {
    g.agreed = true;
    ResetTimer();
    UpdateTray(false);
    if (!g.elevated && !g.set.paused && (g.set.timerOn || g.set.thrOn) && !g.adminNoticeShown) {
        Notify(L"Automatic clearing is off", L"Clear Memory needs administrator rights. Open it and choose Restart as admin.", true);
        g.adminNoticeShown = true;
    }
}

void ExitApp() {
    if (g.clearing.active && g.clearing.thread) WaitForSingleObject(g.clearing.thread, 5000);
    UiClose();
    SettingsSave(&g.set);
    RemoveTray();
    DestroyWindow(g.core);
}

void ApplyTheme() {
    g.systemLight = ReadAppsUseLightTheme();
    g.taskbarLight = ReadSystemUsesLightTheme();
    g.lightTheme = g.set.theme == THEME_SYSTEM ? g.systemLight : g.set.theme == THEME_LIGHT;
    ApplyMenuTheme();
    UpdateTray(true);
    UiOnThemeChanged();
}

void OnSettingChanged() {
    SettingsSave(&g.set);
    UpdateTray(false);
    UiRefresh();
}

bool CoreInit(int showCmd, bool showWindow) {
    (void)showCmd;
    MemInit();
    MemReaderInit(&gReader);
    ReadOsVersion(&g.osMajor, &g.osMinor, &g.osBuild);
    g.elevated = IsProcessElevated();
    if (g.elevated) MemEnablePrivileges();
    g.animations = ReadClientAreaAnimation();
    SettingsLoad(&g.set);

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = CoreProc;
    wc.hInstance = g.hInst;
    wc.lpszClassName = APP_CORE_CLASS;
    RegisterClassExW(&wc);
    // A hidden top-level window (not message-only) so it receives broadcasts such as TaskbarCreated.
    g.core = CreateWindowExW(WS_EX_TOOLWINDOW, APP_CORE_CLASS, APP_NAME, WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, g.hInst, nullptr);
    if (!g.core) return false;

    gTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g.activateMsg = RegisterWindowMessageW(APP_ACTIVATE_MSG);
    AllowMessage(g.core, gTaskbarCreated);
    AllowMessage(g.core, g.activateMsg);

    g.systemLight = ReadAppsUseLightTheme();
    g.taskbarLight = ReadSystemUsesLightTheme();
    g.lightTheme = g.set.theme == THEME_SYSTEM ? g.systemLight : g.set.theme == THEME_LIGHT;
    ApplyMenuTheme();

    MemQuery(&gReader, &g.mem);
    PushSample();
    ResetTimer();
    UpdateTray(true);
    SetTimer(g.core, TIMER_SAMPLE, 1000, nullptr);

    if (g.elevated && g.set.startup) StartupRefreshTask();
    // The disclaimer has to be accepted at every start, so the window always opens until it is.
    if (showWindow || !g.agreed) UiShow();
    return true;
}

void CoreShutdown() {
    MemReaderFree(&gReader);
    if (gTrayIcon) DestroyIcon(gTrayIcon);
}
