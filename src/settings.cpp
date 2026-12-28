#include "settings.h"
#include "util.h"
#include <shlobj.h>

static const wchar_t* kSec = L"ClearMemory";
static const wchar_t* kExSec = L"Exclusions";
static const wchar_t* const kTitleKeys[TITLE_STATS] = { L"TitleUsedPercent", L"TitleUsedGB", L"TitleFreePercent", L"TitleFreeGB" };
static const wchar_t* const kLineKeys[CH_LINES] = { L"GraphInUse", L"GraphStandby", L"GraphModified", L"GraphCommitted", L"GraphPageFileLine" };
static wchar_t gPath[MAX_PATH];

void SettingsAppDataPath(wchar_t* out, int cap) {
    wchar_t dir[MAX_PATH];
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, dir))) dir[0] = 0;
    Fmt(out, cap, L"%s\\Clear Memory\\settings.ini", dir);
}

void SettingsPortablePath(wchar_t* out, int cap) {
    wchar_t dir[MAX_PATH];
    GetExeDir(dir, MAX_PATH);
    Fmt(out, cap, L"%s\\settings.ini", dir);
}

const wchar_t* SettingsPath() { return gPath; }

static bool FileExists(const wchar_t* p) {
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static void EnsureDirFor(const wchar_t* file) {
    wchar_t dir[MAX_PATH];
    lstrcpynW(dir, file, MAX_PATH);
    wchar_t* slash = nullptr;
    for (wchar_t* p = dir; *p; p++) if (*p == L'\\') slash = p;
    if (slash) { *slash = 0; CreateDirectoryW(dir, nullptr); }
}

// Writing a UTF-16 BOM first makes the profile APIs keep Unicode process names intact.
static bool EnsureUnicodeFile(const wchar_t* file) {
    if (FileExists(file)) return true;
    EnsureDirFor(file);
    HANDLE h = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_EXISTS;
    const unsigned char bom[2] = { 0xFF, 0xFE };
    DWORD w;
    BOOL ok = WriteFile(h, bom, 2, &w, nullptr);
    CloseHandle(h);
    return ok != FALSE;
}

void SettingsDefaults(Settings* s) {
    ZeroMemory(s, sizeof(*s));
    s->startup = false;
    s->theme = THEME_SYSTEM;
    s->portable = false;
    s->timerOn = true;
    s->timerVal = 30;
    s->timerUnit = 0;
    s->thrOn = true;
    s->thr = 20;
    s->cooldown = 10;
    for (int i = 0; i < STEP_COUNT; i++) s->ops[i] = true;
    s->notifyClear = true;
    s->notifySkip = true;
    s->paused = false;
    s->range = 1;
    s->notifyCommit = true;
    s->smoothGraph = true;
    for (int i = 0; i < CH_LINES; i++) s->lines[i] = true;
    s->title[TITLE_USED_PCT] = true;
    s->title[TITLE_FREE_GB] = true;
    s->winW = 420;
    s->winH = 560;
}

static int Clamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

void SettingsClampAll(Settings* s) {
    s->theme = Clamp(s->theme, 0, 2);
    s->timerUnit = Clamp(s->timerUnit, 0, 1);
    s->timerVal = Clamp(s->timerVal, 1, s->timerUnit ? 24 : 720);
    s->thr = Clamp(s->thr, 5, 50);
    s->cooldown = Clamp(s->cooldown, 1, 120);
    s->range = Clamp(s->range, 0, GRAPH_RANGES - 1);
    s->elevateMode = Clamp(s->elevateMode, 0, 2);
    s->closeAction = Clamp(s->closeAction, 0, 2);
    s->exCount = Clamp(s->exCount, 0, MAX_EXCLUSIONS);
    s->winW = Clamp(s->winW, 380, 4000);
    s->winH = Clamp(s->winH, 520, 4000);
}

static int GetInt(const wchar_t* file, const wchar_t* key, int def) {
    return (int)GetPrivateProfileIntW(kSec, key, def, file);
}

static void ReadFrom(Settings* s, const wchar_t* file) {
    s->startup = GetInt(file, L"StartWithWindows", s->startup) != 0;
    s->theme = GetInt(file, L"Theme", s->theme);
    s->timerOn = GetInt(file, L"TimerOn", s->timerOn) != 0;
    s->timerVal = GetInt(file, L"TimerValue", s->timerVal);
    s->timerUnit = GetInt(file, L"TimerUnitHours", s->timerUnit);
    s->thrOn = GetInt(file, L"LowMemoryOn", s->thrOn) != 0;
    s->thr = GetInt(file, L"LowMemoryPercent", s->thr);
    s->cooldown = GetInt(file, L"LowMemoryCooldownMin", s->cooldown);
    s->ops[STEP_WS] = GetInt(file, L"ClearWorkingSets", s->ops[STEP_WS]) != 0;
    s->ops[STEP_MOD] = GetInt(file, L"ClearModifiedList", s->ops[STEP_MOD]) != 0;
    s->ops[STEP_P0] = GetInt(file, L"ClearPriority0Standby", s->ops[STEP_P0]) != 0;
    s->ops[STEP_SB] = GetInt(file, L"ClearStandby", s->ops[STEP_SB]) != 0;
    s->ssdFriendly = GetInt(file, L"SsdFriendlyMode", s->ssdFriendly) != 0;
    s->notifyClear = GetInt(file, L"NotifyAfterClear", s->notifyClear) != 0;
    s->notifySkip = GetInt(file, L"NotifyWhenSkipped", s->notifySkip) != 0;
    s->paused = GetInt(file, L"Paused", s->paused) != 0;
    s->range = GetInt(file, L"GraphRange", s->range);
    s->notifyCommit = GetInt(file, L"NotifyMemoryNearlyFull", s->notifyCommit) != 0;
    s->smoothGraph = GetInt(file, L"SmoothGraph", s->smoothGraph) != 0;
    s->pageFile = GetInt(file, L"GraphShowPageFile", s->pageFile) != 0;
    for (int i = 0; i < CH_LINES; i++) s->lines[i] = GetInt(file, kLineKeys[i], s->lines[i]) != 0;
    for (int i = 0; i < TITLE_STATS; i++) s->title[i] = GetInt(file, kTitleKeys[i], s->title[i]) != 0;
    s->elevateMode = GetInt(file, L"LaunchAsAdmin", s->elevateMode);
    s->closeAction = GetInt(file, L"CloseButton", s->closeAction);
    s->winValid = GetInt(file, L"WindowSaved", 0) != 0;
    s->winX = GetInt(file, L"WindowX", s->winX);
    s->winY = GetInt(file, L"WindowY", s->winY);
    s->winW = GetInt(file, L"WindowWidth", s->winW);
    s->winH = GetInt(file, L"WindowHeight", s->winH);

    int n = (int)GetPrivateProfileIntW(kExSec, L"Count", 0, file);
    if (n < 0) n = 0;
    if (n > MAX_EXCLUSIONS) n = MAX_EXCLUSIONS;
    s->exCount = 0;
    for (int i = 0; i < n; i++) {
        wchar_t key[16], val[EX_NAME_LEN];
        Fmt(key, 16, L"Item%d", i);
        GetPrivateProfileStringW(kExSec, key, L"", val, EX_NAME_LEN, file);
        if (val[0]) lstrcpynW(s->ex[s->exCount++], val, EX_NAME_LEN);
    }
    SettingsClampAll(s);
}

static void PutInt(const wchar_t* file, const wchar_t* key, int v) {
    wchar_t b[16];
    Fmt(b, 16, L"%d", v);
    WritePrivateProfileStringW(kSec, key, b, file);
}

static bool WriteTo(const Settings* s, const wchar_t* file) {
    if (!EnsureUnicodeFile(file)) return false;
    PutInt(file, L"StartWithWindows", s->startup);
    PutInt(file, L"Theme", s->theme);
    PutInt(file, L"TimerOn", s->timerOn);
    PutInt(file, L"TimerValue", s->timerVal);
    PutInt(file, L"TimerUnitHours", s->timerUnit);
    PutInt(file, L"LowMemoryOn", s->thrOn);
    PutInt(file, L"LowMemoryPercent", s->thr);
    PutInt(file, L"LowMemoryCooldownMin", s->cooldown);
    PutInt(file, L"ClearWorkingSets", s->ops[STEP_WS]);
    PutInt(file, L"ClearModifiedList", s->ops[STEP_MOD]);
    PutInt(file, L"ClearPriority0Standby", s->ops[STEP_P0]);
    PutInt(file, L"ClearStandby", s->ops[STEP_SB]);
    PutInt(file, L"SsdFriendlyMode", s->ssdFriendly);
    PutInt(file, L"NotifyAfterClear", s->notifyClear);
    PutInt(file, L"NotifyWhenSkipped", s->notifySkip);
    PutInt(file, L"Paused", s->paused);
    PutInt(file, L"GraphRange", s->range);
    PutInt(file, L"NotifyMemoryNearlyFull", s->notifyCommit);
    PutInt(file, L"SmoothGraph", s->smoothGraph);
    PutInt(file, L"GraphShowPageFile", s->pageFile);
    for (int i = 0; i < CH_LINES; i++) PutInt(file, kLineKeys[i], s->lines[i]);
    for (int i = 0; i < TITLE_STATS; i++) PutInt(file, kTitleKeys[i], s->title[i]);
    PutInt(file, L"LaunchAsAdmin", s->elevateMode);
    PutInt(file, L"CloseButton", s->closeAction);
    PutInt(file, L"WindowSaved", s->winValid);
    PutInt(file, L"WindowX", s->winX);
    PutInt(file, L"WindowY", s->winY);
    PutInt(file, L"WindowWidth", s->winW);
    PutInt(file, L"WindowHeight", s->winH);
    WritePrivateProfileStringW(kExSec, nullptr, nullptr, file); // drop the old list
    wchar_t b[16];
    Fmt(b, 16, L"%d", s->exCount);
    WritePrivateProfileStringW(kExSec, L"Count", b, file);
    for (int i = 0; i < s->exCount; i++) {
        wchar_t key[16];
        Fmt(key, 16, L"Item%d", i);
        WritePrivateProfileStringW(kExSec, key, s->ex[i], file);
    }
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, file); // flush the profile cache
    return true;
}

bool StepBlockedBySsdMode(int step) { return step == STEP_WS || step == STEP_MOD; }

void SettingsEffectiveOps(const Settings* s, bool ops[STEP_COUNT]) {
    for (int i = 0; i < STEP_COUNT; i++) ops[i] = s->ops[i] && !(s->ssdFriendly && StepBlockedBySsdMode(i));
}

void SettingsLoad(Settings* s) {
    SettingsDefaults(s);
    wchar_t portable[MAX_PATH];
    SettingsPortablePath(portable, MAX_PATH);
    if (FileExists(portable)) {
        lstrcpynW(gPath, portable, MAX_PATH);
        s->portable = true;
    } else {
        SettingsAppDataPath(gPath, MAX_PATH);
        s->portable = false;
    }
    if (FileExists(gPath)) ReadFrom(s, gPath);
}

bool SettingsLoadFrom(Settings* s, const wchar_t* path) {
    SettingsDefaults(s);
    if (!FileExists(path)) return false;
    lstrcpynW(gPath, path, MAX_PATH);
    ReadFrom(s, path);
    return true;
}

bool SettingsActiveFileExists() { return FileExists(gPath); }

void SettingsSave(const Settings* s) {
    WriteTo(s, gPath);
}

bool SettingsSetPortable(Settings* s, bool portable, wchar_t* err, int errCap) {
    if (s->portable == portable) return true;
    wchar_t target[MAX_PATH];
    if (portable) SettingsPortablePath(target, MAX_PATH);
    else SettingsAppDataPath(target, MAX_PATH);
    DeleteFileW(target);
    bool old = s->portable;
    s->portable = portable;
    if (!WriteTo(s, target) || !FileExists(target)) {
        s->portable = old;
        DeleteFileW(target);
        lstrcpynW(err, portable ? L"Couldn't write next to the exe. Check the folder isn't read-only."
                                : L"Couldn't write to AppData.", errCap);
        return false;
    }
    // The portable file's presence decides the location, so remove the old copy.
    if (!DeleteFileW(gPath) && old) {
        // Portable file couldn't be removed: AppData would be ignored next start.
        DeleteFileW(target);
        s->portable = old;
        lstrcpynW(err, L"Couldn't remove settings.ini next to the exe.", errCap);
        return false;
    }
    lstrcpynW(gPath, target, MAX_PATH);
    return true;
}

bool SettingsExport(const Settings* s, const wchar_t* path) {
    DeleteFileW(path);
    if (!WriteTo(s, path)) return false;
    // Window placement is machine-specific; leave it out of backups.
    WritePrivateProfileStringW(kSec, L"WindowSaved", nullptr, path);
    WritePrivateProfileStringW(kSec, L"WindowX", nullptr, path);
    WritePrivateProfileStringW(kSec, L"WindowY", nullptr, path);
    WritePrivateProfileStringW(kSec, L"WindowWidth", nullptr, path);
    WritePrivateProfileStringW(kSec, L"WindowHeight", nullptr, path);
    WritePrivateProfileStringW(kSec, L"Paused", nullptr, path);
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, path);
    return FileExists(path);
}

bool SettingsImport(Settings* s, const wchar_t* path) {
    wchar_t probe[8];
    if (!FileExists(path)) return false;
    if (GetPrivateProfileStringW(kSec, L"TimerOn", L"", probe, 8, path) == 0) return false;
    Settings n = *s;   // keep window placement, location and pause state
    ReadFrom(&n, path);
    n.portable = s->portable;
    n.winValid = s->winValid; n.winX = s->winX; n.winY = s->winY; n.winW = s->winW; n.winH = s->winH;
    n.paused = s->paused;
    *s = n;
    SettingsSave(s);
    return true;
}
