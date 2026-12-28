// ClearMemoryCLI.exe - command-line version of Clear Memory (no UI).
// Shares the clearing, memory, settings and process code with the app.
#include "../app.h"
#include "../util.h"
#include "../memory.h"
#include "../settings.h"
#include "../system.h"
#include "../disclaimer.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

enum ExitCode {
    EXIT_OK = 0,
    EXIT_USAGE = 1,
    EXIT_SKIPPED = 2,
    EXIT_NEEDS_ADMIN = 3,
    EXIT_STEP_FAILED = 4,
    EXIT_ALREADY_RUNNING = 5,
    EXIT_CONFIG = 6,
    EXIT_NOT_AGREED = 7,
};

enum Command { CLI_NONE, CLI_CLEAR, CLI_WATCH, CLI_STATUS, CLI_HELP, CLI_VERSION, CLI_DISCLAIMER };

const wchar_t* const kWatchMutex = L"Local\\ClearMemory2026.CliWatch";
const wchar_t* const kStepKeys[STEP_COUNT] = { L"workingSets", L"modifiedList", L"priority0Standby", L"standby" };

// ---------------------------------------------------------------- output
HANDLE gOut, gErr;
bool gOutConsole, gErrConsole;
bool gQuiet, gJson;
HANDLE gStop;

void WriteRaw(HANDLE h, bool console, const wchar_t* s) {
    DWORD n = (DWORD)lstrlenW(s), w;
    if (!n) return;
    if (console) { WriteConsoleW(h, s, n, &w, nullptr); return; }
    // Redirected to a file or pipe: write UTF-8.
    int bytes = WideCharToMultiByte(CP_UTF8, 0, s, (int)n, nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) return;
    char stackBuf[4096];
    char* buf = bytes <= (int)sizeof(stackBuf) ? stackBuf : (char*)malloc((size_t)bytes);
    if (!buf) return;
    WideCharToMultiByte(CP_UTF8, 0, s, (int)n, buf, bytes, nullptr, nullptr);
    WriteFile(h, buf, (DWORD)bytes, &w, nullptr);
    if (buf != stackBuf) free(buf);
}

void VWrite(HANDLE h, bool console, const wchar_t* fmt, va_list ap) {
    wchar_t buf[4096];
    int n = _vsnwprintf(buf, 4096, fmt, ap);
    if (n < 0 || n >= 4096) buf[4095] = 0;
    WriteRaw(h, console, buf);
}

// Normal text output (suppressed by --quiet and --json).
void Out(const wchar_t* fmt, ...) {
    if (gQuiet || gJson) return;
    va_list ap;
    va_start(ap, fmt);
    VWrite(gOut, gOutConsole, fmt, ap);
    va_end(ap);
}

// JSON output (only with --json).
void Json(const wchar_t* fmt, ...) {
    if (!gJson) return;
    va_list ap;
    va_start(ap, fmt);
    VWrite(gOut, gOutConsole, fmt, ap);
    va_end(ap);
}

// Errors always go to stderr (as JSON too when --json is set).
void Err(const wchar_t* fmt, ...) {
    wchar_t msg[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnwprintf(msg, 1024, fmt, ap);
    va_end(ap);
    if (n < 0 || n >= 1024) msg[1023] = 0;
    WriteRaw(gErr, gErrConsole, L"ClearMemoryCLI: ");
    WriteRaw(gErr, gErrConsole, msg);
    WriteRaw(gErr, gErrConsole, L"\n");
}

void JsonEscape(const wchar_t* in, wchar_t* out, int cap) {
    int o = 0;
    for (const wchar_t* p = in; *p && o < cap - 8; p++) {
        wchar_t c = *p;
        if (c == L'"' || c == L'\\') { out[o++] = L'\\'; out[o++] = c; }
        else if (c < 0x20) { Fmt(out + o, cap - o, L"\\u%04x", (unsigned)c); o += 6; }
        else out[o++] = c;
    }
    out[o] = 0;
}

void LocalClock(wchar_t* out, int cap) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    Fmt(out, cap, L"%04d-%02d-%02d %02d:%02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
}

void Duration(ULONGLONG ms, wchar_t* out, int cap) {
    ULONGLONG s = ms / 1000;
    if (s % 3600 == 0) Fmt(out, cap, L"%d h", (int)(s / 3600));
    else if (s % 60 == 0) Fmt(out, cap, L"%d min", (int)(s / 60));
    else Fmt(out, cap, L"%d s", (int)s);
}

// Word-wraps text to the console width (80 columns) with an indent.
void WriteWrapped(HANDLE h, bool console, const wchar_t* text, int indent) {
    const int width = 79;
    wchar_t line[256];
    const wchar_t* p = text;
    while (*p) {
        int avail = width - indent, n = lstrlenW(p), take = n;
        if (n > avail) {
            take = avail;
            while (take > 0 && p[take] != L' ') take--;
            if (take == 0) take = avail;
        }
        int o = 0;
        for (int i = 0; i < indent; i++) line[o++] = L' ';
        for (int i = 0; i < take && o < 254; i++) line[o++] = p[i];
        line[o++] = L'\n';
        line[o] = 0;
        WriteRaw(h, console, line);
        p += take;
        while (*p == L' ') p++;
    }
}

void PrintDisclaimer(HANDLE h, bool console) {
    WriteRaw(h, console, L"Clear Memory - " DISCLAIMER_TITLE L"\n\n");
    for (size_t i = 0; i < sizeof(kDisclaimer) / sizeof(kDisclaimer[0]); i++) {
        WriteRaw(h, console, kDisclaimer[i].heading);
        WriteRaw(h, console, L"\n");
        WriteWrapped(h, console, kDisclaimer[i].text, 2);
        WriteRaw(h, console, L"\n");
    }
}

// ---------------------------------------------------------------- options
struct Opts {
    Command cmd;
    bool noConfig;
    wchar_t config[MAX_PATH];
    bool stepsSet;
    bool ops[STEP_COUNT];
    bool everySet;
    ULONGLONG everyMs;      // 0 = off
    bool belowSet;
    int below;              // 0 = off
    bool cooldownSet;
    ULONGLONG cooldownMs;
    int exCount;
    wchar_t ex[MAX_EXCLUSIONS][EX_NAME_LEN];
    bool force, json, quiet, allowConcurrent, agree, ssdFriendly;
};

// "30m", "2h", "90s", plain number = minutes.
bool ParseDuration(const wchar_t* s, ULONGLONG* ms) {
    ULONGLONG v = 0;
    const wchar_t* p = s;
    if (*p < L'0' || *p > L'9') return false;
    while (*p >= L'0' && *p <= L'9') { v = v * 10 + (ULONGLONG)(*p - L'0'); p++; if (v > 1000000) return false; }
    ULONGLONG mult = 60000;
    if (*p == L's' || *p == L'S') { mult = 1000; p++; }
    else if (*p == L'm' || *p == L'M') { mult = 60000; p++; if (*p == L'i' || *p == L'I') { p++; if (*p == L'n' || *p == L'N') p++; } }
    else if (*p == L'h' || *p == L'H') { mult = 3600000; p++; }
    if (*p) return false;
    *ms = v * mult;
    return v > 0;
}

// Splits in place on any of delims (portable replacement for wcstok).
wchar_t* NextToken(wchar_t** ctx, const wchar_t* delims) {
    wchar_t* p = *ctx;
    if (!p) return nullptr;
    while (*p && wcschr(delims, *p)) p++;
    if (!*p) { *ctx = nullptr; return nullptr; }
    wchar_t* start = p;
    while (*p && !wcschr(delims, *p)) p++;
    if (*p) { *p = 0; *ctx = p + 1; } else *ctx = nullptr;
    return start;
}

bool IsOff(const wchar_t* s) { return !lstrcmpiW(s, L"off") || !lstrcmpiW(s, L"0") || !lstrcmpiW(s, L"none"); }

bool ParseSteps(const wchar_t* list, bool ops[STEP_COUNT]) {
    for (int i = 0; i < STEP_COUNT; i++) ops[i] = false;
    wchar_t buf[256];
    lstrcpynW(buf, list, 256);
    wchar_t* ctx = buf;
    bool any = false;
    for (wchar_t* t = NextToken(&ctx, L",; "); t; t = NextToken(&ctx, L",; ")) {
        if (!lstrcmpiW(t, L"all")) { for (int i = 0; i < STEP_COUNT; i++) ops[i] = true; }
        else if (!lstrcmpiW(t, L"ws") || !lstrcmpiW(t, L"working-sets") || !lstrcmpiW(t, L"workingsets")) ops[STEP_WS] = true;
        else if (!lstrcmpiW(t, L"modified") || !lstrcmpiW(t, L"mod")) ops[STEP_MOD] = true;
        else if (!lstrcmpiW(t, L"p0") || !lstrcmpiW(t, L"priority0") || !lstrcmpiW(t, L"priority-0")) ops[STEP_P0] = true;
        else if (!lstrcmpiW(t, L"standby") || !lstrcmpiW(t, L"sb")) ops[STEP_SB] = true;
        else { Err(L"Unknown step \"%s\". Use ws, modified, p0, standby or all.", t); return false; }
        any = true;
    }
    if (!any) { Err(L"--steps needs at least one step."); return false; }
    return true;
}

bool AddExclusions(Opts* o, const wchar_t* list) {
    wchar_t buf[1024];
    lstrcpynW(buf, list, 1024);
    wchar_t* ctx = buf;
    for (wchar_t* t = NextToken(&ctx, L",;"); t; t = NextToken(&ctx, L",;")) {
        while (*t == L' ') t++;
        int n = lstrlenW(t);
        while (n > 0 && t[n - 1] == L' ') t[--n] = 0;
        if (!n) continue;
        if (n >= EX_NAME_LEN) { Err(L"Process name too long: %s", t); return false; }
        if (o->exCount >= MAX_EXCLUSIONS) { Err(L"Too many exclusions."); return false; }
        lstrcpynW(o->ex[o->exCount++], t, EX_NAME_LEN);
    }
    return true;
}

bool NeedValue(int i, int argc, const wchar_t* name) {
    if (i + 1 < argc) return true;
    Err(L"%s needs a value.", name);
    return false;
}

bool ParseArgs(int argc, wchar_t** argv, Opts* o) {
    ZeroMemory(o, sizeof(*o));
    o->cooldownMs = 10 * 60000ULL;
    for (int i = 1; i < argc; i++) {
        const wchar_t* a = argv[i];
        if (!lstrcmpiW(a, L"clear")) o->cmd = CLI_CLEAR;
        else if (!lstrcmpiW(a, L"watch")) o->cmd = CLI_WATCH;
        else if (!lstrcmpiW(a, L"status")) o->cmd = CLI_STATUS;
        else if (!lstrcmpiW(a, L"help") || !lstrcmpiW(a, L"--help") || !lstrcmpiW(a, L"-h") || !lstrcmpiW(a, L"/?")) o->cmd = CLI_HELP;
        else if (!lstrcmpiW(a, L"--version") || !lstrcmpiW(a, L"version")) o->cmd = CLI_VERSION;
        else if (!lstrcmpiW(a, L"disclaimer")) o->cmd = CLI_DISCLAIMER;
        else if (!lstrcmpiW(a, L"--agree-disclaimer")) o->agree = true;
        else if (!lstrcmpiW(a, L"--no-config")) o->noConfig = true;
        else if (!lstrcmpiW(a, L"--config")) { if (!NeedValue(i, argc, a)) return false; lstrcpynW(o->config, argv[++i], MAX_PATH); }
        else if (!lstrcmpiW(a, L"--steps")) { if (!NeedValue(i, argc, a) || !ParseSteps(argv[++i], o->ops)) return false; o->stepsSet = true; }
        else if (!lstrcmpiW(a, L"--exclude")) { if (!NeedValue(i, argc, a) || !AddExclusions(o, argv[++i])) return false; }
        else if (!lstrcmpiW(a, L"--every")) {
            if (!NeedValue(i, argc, a)) return false;
            const wchar_t* v = argv[++i];
            o->everySet = true;
            if (IsOff(v)) o->everyMs = 0;
            else if (!ParseDuration(v, &o->everyMs) || o->everyMs < 10000) { Err(L"--every needs a time of at least 10s, e.g. 30m, 2h, 90s, or off."); return false; }
        }
        else if (!lstrcmpiW(a, L"--below")) {
            if (!NeedValue(i, argc, a)) return false;
            const wchar_t* v = argv[++i];
            o->belowSet = true;
            if (IsOff(v)) o->below = 0;
            else {
                int n = 0;
                const wchar_t* p = v;
                while (*p >= L'0' && *p <= L'9') n = n * 10 + (*p++ - L'0');
                if (*p == L'%') p++;
                if (*p || n < 1 || n > 95) { Err(L"--below needs a percentage from 1 to 95, or off."); return false; }
                o->below = n;
            }
        }
        else if (!lstrcmpiW(a, L"--cooldown")) {
            if (!NeedValue(i, argc, a)) return false;
            if (!ParseDuration(argv[++i], &o->cooldownMs)) { Err(L"--cooldown needs a time, e.g. 10m, 1h, 90s."); return false; }
            o->cooldownSet = true;
        }
        else if (!lstrcmpiW(a, L"--force")) o->force = true;
        else if (!lstrcmpiW(a, L"--ssd-friendly")) o->ssdFriendly = true;
        else if (!lstrcmpiW(a, L"--json")) o->json = true;
        else if (!lstrcmpiW(a, L"--quiet") || !lstrcmpiW(a, L"-q")) o->quiet = true;
        else if (!lstrcmpiW(a, L"--allow-concurrent")) o->allowConcurrent = true;
        else { Err(L"Unknown option \"%s\". Run ClearMemoryCLI help for usage.", a); return false; }
    }
    return true;
}

// ---------------------------------------------------------------- effective configuration
struct Config {
    bool ops[STEP_COUNT];
    int exCount;
    wchar_t ex[MAX_EXCLUSIONS][EX_NAME_LEN];
    ULONGLONG everyMs;
    int below;
    ULONGLONG cooldownMs;
    wchar_t source[MAX_PATH];   // settings file used, or empty
    bool ssdFriendly;           // working sets and the modified list were removed
};

bool BuildConfig(const Opts& o, Config* c) {
    ZeroMemory(c, sizeof(*c));
    Settings s;
    bool fromFile = false;
    if (o.noConfig) {
        SettingsDefaults(&s);
    } else if (o.config[0]) {
        if (!SettingsLoadFrom(&s, o.config)) { Err(L"Settings file not found: %s", o.config); return false; }
        fromFile = true;
    } else {
        SettingsLoad(&s);
        fromFile = SettingsActiveFileExists();
    }
    if (fromFile) lstrcpynW(c->source, SettingsPath(), MAX_PATH);
    else { s.timerOn = false; s.thrOn = false; s.exCount = 0; for (int i = 0; i < STEP_COUNT; i++) s.ops[i] = true; }

    // SSD-friendly mode: from --ssd-friendly, or from the settings file when --steps isn't given.
    if (o.stepsSet) { for (int i = 0; i < STEP_COUNT; i++) s.ops[i] = o.ops[i]; s.ssdFriendly = false; }
    if (o.ssdFriendly) s.ssdFriendly = true;
    SettingsEffectiveOps(&s, c->ops);
    c->ssdFriendly = s.ssdFriendly;
    for (int i = 0; i < s.exCount && c->exCount < MAX_EXCLUSIONS; i++) lstrcpynW(c->ex[c->exCount++], s.ex[i], EX_NAME_LEN);
    for (int i = 0; i < o.exCount && c->exCount < MAX_EXCLUSIONS; i++) {
        bool dup = false;
        for (int j = 0; j < c->exCount; j++) if (StrIEq(c->ex[j], o.ex[i])) dup = true;
        if (!dup) lstrcpynW(c->ex[c->exCount++], o.ex[i], EX_NAME_LEN);
    }
    c->everyMs = o.everySet ? o.everyMs : (s.timerOn ? (ULONGLONG)s.timerVal * (s.timerUnit ? 3600000ULL : 60000ULL) : 0);
    c->below = o.belowSet ? o.below : (s.thrOn ? s.thr : 0);
    c->cooldownMs = o.cooldownSet ? o.cooldownMs : (fromFile ? (ULONGLONG)s.cooldown * 60000ULL : 10 * 60000ULL);
    return true;
}

// ---------------------------------------------------------------- commands
void PrintStatusText(const MemStats& m, const Config& c) {
    double total = m.totalGB > 0 ? m.totalGB : 1;
    wchar_t a[32], b[32];
    FormatGB(m.inUseGB, a, 32);
    FormatGB(m.totalGB, b, 32);
    Out(L"Memory in use: %d%% (%s of %s)\n", (int)(m.inUseGB / total * 100 + 0.5), a, b);
    struct { const wchar_t* name; double v; } rows[5] = {
        { L"In use", m.inUseGB }, { L"Modified", m.modifiedGB }, { L"Standby", m.standbyGB },
        { L"Free", m.freeGB }, { L"Available", m.availGB },
    };
    for (int i = 0; i < 5; i++) {
        FormatGB(rows[i].v, a, 32);
        if (i == 2) { FormatGB(m.standbyP0GB, b, 32); Out(L"  %-10s %10s  (priority 0: %s)\n", rows[i].name, a, b); }
        else Out(L"  %-10s %10s\n", rows[i].name, a);
    }
    FormatGB(m.commitGB, a, 32);
    FormatGB(m.commitRoomGB, b, 32);
    Out(L"Committed: %d%% of the limit (%s of %s)\n", (int)(CommitPercent(m) + 0.5), a, b);
    if (m.pfSizeGB > 0) {
        FormatGB(m.pfUsedGB, a, 32);
        FormatGB(m.pfMaxGB, b, 32);
        wchar_t now[32];
        FormatGB(m.pfSizeGB, now, 32);
        Out(L"Page file: %s of %s maximum (current size %s)\n", a, b, now);
    } else {
        Out(L"Page file: none\n");
    }
    Out(L"Administrator: %s\n", IsProcessElevated() ? L"yes" : L"no");
    Out(L"Settings: %s\n", c.source[0] ? c.source : L"(none)");
}

int CmdStatus(const Config& c) {
    MemReader r;
    MemReaderInit(&r);
    MemStats m;
    MemQuery(&r, &m);
    MemReaderFree(&r);
    if (gJson) {
        wchar_t src[MAX_PATH * 2];
        JsonEscape(c.source, src, MAX_PATH * 2);
        Json(L"{\"totalGB\":%.3f,\"inUseGB\":%.3f,\"inUsePercent\":%.1f,\"modifiedGB\":%.3f,\"standbyGB\":%.3f,"
             L"\"priority0StandbyGB\":%.3f,\"freeGB\":%.3f,\"availableGB\":%.3f,\"availablePercent\":%.1f,"
             L"\"committedGB\":%.3f,\"commitLimitGB\":%.3f,\"committedPercent\":%.1f,\"pageFileUsedGB\":%.3f,\"pageFileSizeGB\":%.3f,\"pageFileMaxGB\":%.3f,"
             L"\"administrator\":%s,\"settingsFile\":%s%s%s}\n",
             m.totalGB, m.inUseGB, m.totalGB > 0 ? m.inUseGB / m.totalGB * 100 : 0, m.modifiedGB, m.standbyGB,
             m.standbyP0GB, m.freeGB, m.availGB, m.totalGB > 0 ? m.availGB / m.totalGB * 100 : 0,
             m.commitGB, m.commitRoomGB, CommitPercent(m), m.pfUsedGB, m.pfSizeGB, m.pfMaxGB,
             IsProcessElevated() ? L"true" : L"false", src[0] ? L"\"" : L"null", src, src[0] ? L"\"" : L"");
    } else {
        PrintStatusText(m, c);
    }
    return EXIT_OK;
}

struct ClearRun {
    StepInfo steps[STEP_COUNT];
    bool verbose;     // print each step as it runs (one-off clear)
};

void PrintStepCb(void* ctx, int step, const StepInfo* info) {
    ClearRun* run = (ClearRun*)ctx;
    run->steps[step] = *info;
    if (!run->verbose) return;
    if (info->state == SS_RUNNING) {
        Out(L"  %-25s ", kStepLabels[step]);
        return;
    }
    wchar_t gb[32];
    if (info->state == SS_DONE) { FormatGB(info->freedGB, gb, 32); Out(L"done    %s\n", gb); }
    else Out(L"failed  %s\n", info->detail);
}

bool AnyOp(const bool ops[STEP_COUNT]) {
    for (int i = 0; i < STEP_COUNT; i++) if (ops[i]) return true;
    return false;
}

// A clear started by watch. When committed memory is nearly used up it leaves out the steps that
// write to the page file, as the app does. Returns -1 if nothing was left to run.
int DoClear(const Config& c, bool force, const wchar_t* trigger, bool verbose);
int DoAutoClear(const Config& c, const MemStats& m, bool force, const wchar_t* trigger) {
    static Config held;
    held = c;
    if (!CommitHigh(m) || !DropPageFileSteps(held.ops)) return DoClear(c, force, trigger, false);
    wchar_t clock[32];
    LocalClock(clock, 32);
    Out(L"[%s] %s: committed memory is at %d%% of its limit, so working sets and modified page list are skipped\n",
        clock, trigger, (int)(CommitPercent(m) + 0.5));
    return AnyOp(held.ops) ? DoClear(held, force, trigger, false) : -1;
}

// Runs one clear. Returns an exit code. trigger is "manual", "timer" or "lowMemory".
int DoClear(const Config& c, bool force, const wchar_t* trigger, bool verbose) {
    wchar_t clock[32];
    LocalClock(clock, 32);
    if (!force && c.exCount) {
        wchar_t first[EX_NAME_LEN];
        int n = FindRunningExclusions(c.ex, c.exCount, first, EX_NAME_LEN);
        if (n > 0) {
            wchar_t esc[EX_NAME_LEN * 2];
            JsonEscape(first, esc, EX_NAME_LEN * 2);
            Json(L"{\"time\":\"%s\",\"event\":\"skipped\",\"trigger\":\"%s\",\"process\":\"%s\",\"runningExclusions\":%d}\n", clock, trigger, esc, n);
            if (verbose) Out(L"Skipped: %s is running and is on the exclusions list. Use --force to clear anyway.\n", first);
            else Out(L"[%s] %s: skipped, %s is running\n", clock, trigger, first);
            return EXIT_SKIPPED;
        }
    }
    ClearRun run;
    ZeroMemory(&run, sizeof(run));
    run.verbose = verbose;
    for (int i = 0; i < STEP_COUNT; i++) run.steps[i].state = c.ops[i] ? SS_PENDING : SS_SKIPPED;
    if (verbose) Out(c.ssdFriendly ? L"Clearing memory (SSD-friendly mode: working sets and modified page list skipped)\x2026\n"
                                   : L"Clearing memory\x2026\n");
    MemStats after;
    double pfDelta = 0;
    double freed = MemClear(c.ops, 0, PrintStepCb, &run, &after, &pfDelta);
    wchar_t pf[64];
    FormatPageFileChange(pfDelta, L", page file ", pf, 64);
    int failed = 0;
    for (int i = 0; i < STEP_COUNT; i++) if (run.steps[i].state == SS_FAILED) failed++;
    double pct = after.totalGB > 0 ? after.inUseGB / after.totalGB * 100 : 0;
    wchar_t gb[32];
    FormatGB(freed, gb, 32);
    if (verbose) {
        wchar_t a[32], b[32];
        FormatGB(after.inUseGB, a, 32);
        FormatGB(after.totalGB, b, 32);
        Out(L"Freed %s%s. Memory in use: %d%% (%s of %s).\n", gb, pf, (int)(pct + 0.5), a, b);
        if (failed) Out(L"%d step%s failed.\n", failed, failed == 1 ? L"" : L"s");
    } else {
        Out(L"[%s] %s: freed %s%s, memory in use %d%%%s\n", clock, trigger, gb, pf, (int)(pct + 0.5), failed ? L" (some steps failed)" : L"");
    }
    if (gJson) {
        wchar_t steps[1024];
        int o = 0;
        steps[0] = 0;
        for (int i = 0; i < STEP_COUNT; i++) {
            const StepInfo& s = run.steps[i];
            const wchar_t* st = s.state == SS_DONE ? L"done" : s.state == SS_FAILED ? L"failed" : L"skipped";
            wchar_t d[96];
            JsonEscape(s.detail, d, 96);
            o += _snwprintf(steps + o, 1024 - o, L"%s{\"step\":\"%s\",\"result\":\"%s\",\"freedGB\":%.3f%s%s%s}",
                            i ? L"," : L"", kStepKeys[i], st, s.freedGB,
                            d[0] ? L",\"error\":\"" : L"", d, d[0] ? L"\"" : L"");
            if (o < 0 || o >= 1024) { steps[1023] = 0; break; }
        }
        Json(L"{\"time\":\"%s\",\"event\":\"cleared\",\"trigger\":\"%s\",\"freedGB\":%.3f,\"pageFileChangeGB\":%.3f,\"inUsePercent\":%.1f,\"failedSteps\":%d,\"steps\":[%s]}\n",
             clock, trigger, freed, pfDelta, pct, failed, steps);
    }
    return failed ? EXIT_STEP_FAILED : EXIT_OK;
}

bool RequireAdmin() {
    if (IsProcessElevated()) { MemEnablePrivileges(); return true; }
    Err(L"Clearing memory needs administrator rights. Run this from an elevated terminal (Run as administrator).");
    return false;
}

int CmdClear(const Opts& o, const Config& c) {
    if (!AnyOp(c.ops)) { Err(L"No steps are selected. Use --steps, or turn some on in the app's settings."); return EXIT_USAGE; }
    if (!RequireAdmin()) return EXIT_NEEDS_ADMIN;
    return DoClear(c, o.force, L"manual", true);
}

BOOL WINAPI CtrlHandler(DWORD type) {
    if (gStop) SetEvent(gStop);
    (void)type;
    return TRUE;
}

int CmdWatch(const Opts& o, const Config& c) {
    if (!c.everyMs && !c.below) {
        Err(L"Nothing to watch. Give --every and/or --below, or turn on the timer or low-memory trigger in the app's settings.");
        return EXIT_USAGE;
    }
    if (!AnyOp(c.ops)) { Err(L"No steps are selected. Use --steps, or turn some on in the app's settings."); return EXIT_USAGE; }
    if (!RequireAdmin()) return EXIT_NEEDS_ADMIN;

    HANDLE watchMutex = CreateMutexW(nullptr, TRUE, kWatchMutex);
    bool otherWatch = watchMutex && GetLastError() == ERROR_ALREADY_EXISTS;
    if (!o.allowConcurrent) {
        if (FindWindowW(APP_CORE_CLASS, nullptr)) {
            Err(L"The Clear Memory app is running and may clear at the same time. Exit it, or use --allow-concurrent.");
            if (watchMutex) CloseHandle(watchMutex);
            return EXIT_ALREADY_RUNNING;
        }
        if (otherWatch) {
            Err(L"Another ClearMemoryCLI watch is already running. Stop it, or use --allow-concurrent.");
            CloseHandle(watchMutex);
            return EXIT_ALREADY_RUNNING;
        }
    }

    gStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    SetConsoleCtrlHandler(CtrlHandler, TRUE);

    wchar_t every[32] = L"off", cool[32], clock[32];
    if (c.everyMs) Duration(c.everyMs, every, 32);
    Duration(c.cooldownMs, cool, 32);
    LocalClock(clock, 32);
    if (c.below) Out(L"Watching. Timer: %s. Low memory: below %d%% available (at most once every %s). Press Ctrl+C to stop.\n", c.everyMs ? every : L"off", c.below, cool);
    else Out(L"Watching. Timer: %s. Low memory: off. Press Ctrl+C to stop.\n", every);
    Json(L"{\"time\":\"%s\",\"event\":\"started\",\"everySeconds\":%u,\"belowPercent\":%d,\"cooldownSeconds\":%u,\"ssdFriendly\":%s}\n",
         clock, (unsigned)(c.everyMs / 1000), c.below, (unsigned)(c.cooldownMs / 1000), c.ssdFriendly ? L"true" : L"false");
    if (c.ssdFriendly) Out(L"SSD-friendly mode: working sets and modified page list are skipped.\n");

    MemReader r;
    MemReaderInit(&r);
    ULONGLONG nextTimer = c.everyMs ? GetTickCount64() + c.everyMs : 0;
    ULONGLONG lastLow = 0;
    int clears = 0, skips = 0, failures = 0;
    bool commitWarned = false, lowWarned = false;
    while (WaitForSingleObject(gStop, 1000) == WAIT_TIMEOUT) {
        ULONGLONG now = GetTickCount64();
        int rc = -1;
        MemStats m;
        MemQuery(&r, &m);
        double commitPct = CommitPercent(m);
        if (commitPct < COMMIT_OK_PCT) commitWarned = false;
        if (commitPct >= COMMIT_HIGH_PCT && !commitWarned) {
            commitWarned = true;
            wchar_t top[128], esc[256];
            DescribeTopCommit(3, top, 128);
            JsonEscape(top, esc, 256);
            LocalClock(clock, 32);
            Out(L"[%s] warning: %d%% of the committed memory limit is in use. Clearing can't fix this; close an app.%s%s\n",
                clock, (int)(commitPct + 0.5), top[0] ? L" Using the most: " : L"", top);
            Json(L"{\"time\":\"%s\",\"event\":\"commitHigh\",\"committedPercent\":%.1f,\"top\":\"%s\"}\n", clock, commitPct, esc);
        }
        double availPct = m.totalGB > 0 ? m.availGB / m.totalGB * 100 : 100;
        if (availPct >= c.below + 2) lowWarned = false;
        if (c.everyMs && now >= nextTimer) {
            nextTimer = now + c.everyMs;
            rc = DoAutoClear(c, m, o.force, L"timer");
        } else if (c.below && availPct < c.below && (commitPct >= COMMIT_HIGH_PCT || !StepsRaiseAvailable(c.ops))) {
            // Only the standby lists would be cleared, which can't raise it. The committed memory
            // warning above already covers that case.
            if (!lowWarned && commitPct < COMMIT_HIGH_PCT) {
                lowWarned = true;
                LocalClock(clock, 32);
                Out(L"[%s] lowMemory: %d%% available. Clearing only the standby lists can't raise this, so nothing was cleared.\n", clock, (int)availPct);
                Json(L"{\"time\":\"%s\",\"event\":\"lowMemory\",\"availablePercent\":%.1f}\n", clock, availPct);
            }
        } else if (c.below && availPct < c.below && (lastLow == 0 || now - lastLow >= c.cooldownMs)) {
            lastLow = now;
            rc = DoAutoClear(c, m, o.force, L"lowMemory");
        }
        if (rc == EXIT_OK) clears++;
        else if (rc == EXIT_SKIPPED) skips++;
        else if (rc == EXIT_STEP_FAILED) { clears++; failures++; }
    }
    MemReaderFree(&r);
    LocalClock(clock, 32);
    Out(L"Stopped. %d clear%s, %d skipped.\n", clears, clears == 1 ? L"" : L"s", skips);
    Json(L"{\"time\":\"%s\",\"event\":\"stopped\",\"clears\":%d,\"skipped\":%d,\"withFailedSteps\":%d}\n", clock, clears, skips, failures);
    if (watchMutex) CloseHandle(watchMutex);
    CloseHandle(gStop);
    return EXIT_OK;
}

void PrintHelp() {
    Out(L"Clear Memory CLI %s (%s) - %s\n\n", APP_VERSION_STR, APP_BITNESS, APP_PUBLISHER);
    Out(L"Usage:\n"
        L"  ClearMemoryCLI clear  [options]   Clear memory once, then exit\n"
        L"  ClearMemoryCLI watch  [options]   Clear on a timer and/or when memory runs low, until Ctrl+C\n"
        L"  ClearMemoryCLI status [options]   Show memory usage\n"
        L"  ClearMemoryCLI disclaimer         Show the disclaimer\n"
        L"  ClearMemoryCLI help | --version\n\n");
    Out(L"Options:\n"
        L"  --steps <list>       Steps to run, comma-separated: ws, modified, p0, standby, all\n"
        L"  --exclude <list>     Extra process names that block clearing, e.g. game.exe,obs64.exe\n"
        L"  --force              Clear even if an excluded process is running\n"
        L"  --ssd-friendly       Skip working sets and the modified list (no pagefile writes)\n"
        L"  --every <time>       watch: clear on a timer, e.g. 30m, 2h, 90s (off to disable)\n"
        L"  --below <percent>    watch: clear when available memory drops below this (off to disable)\n"
        L"  --cooldown <time>    watch: minimum time between low-memory clears (default 10m)\n"
        L"  --allow-concurrent   watch: run even if the Clear Memory app or another watch is running\n"
        L"  --config <file>      Read settings from this file\n"
        L"  --no-config          Ignore the Clear Memory app's settings file\n"
        L"  --agree-disclaimer   Accept the disclaimer (required for clear and watch)\n"
        L"  --json               Machine-readable output (one JSON object per line)\n"
        L"  --quiet              Only print errors\n\n");
    Out(L"Settings: unless --no-config is given, the app's settings file (portable settings.ini next to\n"
        L"this exe, else %%APPDATA%%\\Clear Memory\\settings.ini) supplies the defaults for steps, exclusions,\n"
        L"timer, low-memory threshold and cooldown. Options on the command line override it.\n\n"
        L"Clearing needs administrator rights: run from an elevated terminal.\n"
        L"clear and watch also need --agree-disclaimer (read it with: ClearMemoryCLI disclaimer).\n\n");
    Out(L"Exit codes:\n"
        L"  0  Success\n"
        L"  1  Invalid command or options\n"
        L"  2  Skipped: an excluded process is running\n"
        L"  3  Needs administrator rights\n"
        L"  4  One or more steps failed\n"
        L"  5  watch refused: the Clear Memory app or another watch is running\n"
        L"  6  Settings file could not be read\n"
        L"  7  Disclaimer not accepted (add --agree-disclaimer)\n");
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    gOut = GetStdHandle(STD_OUTPUT_HANDLE);
    gErr = GetStdHandle(STD_ERROR_HANDLE);
    DWORD mode;
    gOutConsole = GetConsoleMode(gOut, &mode) != FALSE;
    gErrConsole = GetConsoleMode(gErr, &mode) != FALSE;
    MemInit();

    Opts o;
    if (!ParseArgs(argc, argv, &o)) return EXIT_USAGE;
    gJson = o.json;
    gQuiet = o.quiet;

    switch (o.cmd) {
    case CLI_NONE:
    case CLI_HELP: {
        bool q = gQuiet, j = gJson;
        gQuiet = gJson = false;
        PrintHelp();
        gQuiet = q; gJson = j;
        return o.cmd == CLI_NONE ? EXIT_USAGE : EXIT_OK;
    }
    case CLI_VERSION:
        gQuiet = gJson = false;
        Out(L"%s\n", APP_VERSION_STR);
        return EXIT_OK;
    case CLI_DISCLAIMER:
        PrintDisclaimer(gOut, gOutConsole);
        WriteRaw(gOut, gOutConsole, L"To accept it, add --agree-disclaimer to clear or watch.\n");
        return EXIT_OK;
    default:
        break;
    }

    if ((o.cmd == CLI_CLEAR || o.cmd == CLI_WATCH) && !o.agree) {
        PrintDisclaimer(gErr, gErrConsole);
        Err(L"You need to accept the disclaimer above to clear memory. Add --agree-disclaimer to accept it.");
        return EXIT_NOT_AGREED;
    }

    Config c;
    if (!BuildConfig(o, &c)) return EXIT_CONFIG;
    switch (o.cmd) {
    case CLI_STATUS: return CmdStatus(c);
    case CLI_CLEAR: return CmdClear(o, c);
    case CLI_WATCH: return CmdWatch(o, c);
    default: return EXIT_USAGE;
    }
}
