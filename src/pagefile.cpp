#include "pagefile.h"
#include "memory.h"
#include "util.h"
#include <shellapi.h>
#include <reason.h>

// Windows reads PagingFiles when it starts. Its own Virtual Memory window stores the size here too.
static const wchar_t kMemKey[] = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management";
static const wchar_t kValue[] = L"PagingFiles";
// Holds the setting Windows started with, to tell whether a restart is still needed. The key is
// volatile: Windows drops it on a restart, but keeps it through a Fast Startup shutdown, which
// doesn't apply the new size either.
static const wchar_t kPendingKey[] = L"SOFTWARE\\ClearMemory2026.Pending";

enum { MAX_ENTRIES = 16, RAW_CHARS = 2048 };

static wchar_t gStartRaw[RAW_CHARS];   // fallback when the volatile key can't be created
static DWORD gStartBytes;

static bool ReadRaw(const wchar_t* key, wchar_t* buf, DWORD* cb) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &k) != ERROR_SUCCESS) return false;
    DWORD type = 0;
    *cb = RAW_CHARS * sizeof(wchar_t);
    LONG rc = RegQueryValueExW(k, kValue, nullptr, &type, (BYTE*)buf, cb);
    RegCloseKey(k);
    return rc == ERROR_SUCCESS && (type == REG_MULTI_SZ || type == REG_SZ);
}

static bool RestartPending() {
    static wchar_t now[RAW_CHARS], start[RAW_CHARS];
    DWORD nowBytes, startBytes;
    if (!ReadRaw(kMemKey, now, &nowBytes)) return false;
    if (ReadRaw(kPendingKey, start, &startBytes)) return nowBytes != startBytes || memcmp(now, start, nowBytes) != 0;
    return gStartBytes && (nowBytes != gStartBytes || memcmp(now, gStartRaw, nowBytes) != 0);
}

// Remembers the setting Windows started with, unless an earlier change already did.
static void RememberStart() {
    static wchar_t raw[RAW_CHARS];
    DWORD cb;
    if (ReadRaw(kPendingKey, raw, &cb) || gStartBytes || !ReadRaw(kMemKey, raw, &cb)) return;
    HKEY k;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, kPendingKey, 0, nullptr, REG_OPTION_VOLATILE,
                        KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        LONG rc = RegSetValueExW(k, kValue, 0, REG_MULTI_SZ, (const BYTE*)raw, cb);
        RegCloseKey(k);
        if (rc == ERROR_SUCCESS) return;
    }
    memcpy(gStartRaw, raw, cb);
    gStartBytes = cb;
}

void PageFileLoad(PageFileSetup* out) {
    ZeroMemory(out, sizeof(*out));
    static PageFileEntry e[MAX_ENTRIES];
    int n = ReadPageFileEntries(e, MAX_ENTRIES);
    PageFiles now;
    QueryPageFiles(&now);
    out->count = n;
    out->drive = SystemDriveIndex();
    // "?:" lets Windows pick the drive, so use the one that holds the page file now.
    double largest = 0;
    for (int i = 0; i < 26; i++) if (now.size[i] > largest) { largest = now.size[i]; out->drive = i; }
    if (n >= 1) {
        if (e[0].drive >= 0) out->drive = e[0].drive;
        out->custom = e[0].maxMB > 0;
        out->minMB = (int)(e[0].minMB < PF_MAX_MB ? e[0].minMB : PF_MAX_MB);
        out->maxMB = (int)(e[0].maxMB < PF_MAX_MB ? e[0].maxMB : PF_MAX_MB);
    }
    if (n >= 1 && e[0].drive >= 0) lstrcpynW(out->path, e[0].path, MAX_PATH);
    else Fmt(out->path, MAX_PATH, L"%c:\\pagefile.sys", L'A' + out->drive);
    out->sizeGB = now.size[out->drive];
    out->usedGB = now.usedGB;
    DriveSpace(out->drive, &out->driveGB, &out->freeGB);
    out->managedMaxGB = ManagedMaxGB(out->drive, g.mem.totalGB);
    out->restartPending = RestartPending();
}

bool PageFileApply(const PageFileSetup& cur, bool custom, int minMB, int maxMB, wchar_t* err, int cap) {
    if (cur.count != 1) { lstrcpynW(err, L"The page file setup in Windows has changed.", cap); return false; }
    wchar_t v[MAX_PATH + 40];
    if (custom) {
        if (minMB < PF_MIN_MB || maxMB < minMB || maxMB > PF_MAX_MB) { lstrcpynW(err, L"Those sizes aren\x2019t valid.", cap); return false; }
        Fmt(v, MAX_PATH + 39, L"%s %d %d", cur.path, minMB, maxMB);
    } else if (cur.drive == SystemDriveIndex()) {
        lstrcpynW(v, L"?:\\pagefile.sys", MAX_PATH);   // Windows' default: automatic for all drives
    } else {
        Fmt(v, MAX_PATH + 39, L"%s 0 0", cur.path);     // automatic, staying on this drive
    }
    int n = lstrlenW(v);
    v[n + 1] = 0;   // list terminator
    DWORD cb = (DWORD)((n + 2) * sizeof(wchar_t));

    RememberStart();
    HKEY k;
    LONG rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, kMemKey, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &k);
    if (rc == ERROR_SUCCESS) {
        rc = RegSetValueExW(k, kValue, 0, REG_MULTI_SZ, (const BYTE*)v, cb);
        RegCloseKey(k);
    }
    if (rc != ERROR_SUCCESS) {
        if (rc == ERROR_ACCESS_DENIED) lstrcpynW(err, L"Windows didn\x2019t allow the change (access denied).", cap);
        else Fmt(err, cap, L"Couldn\x2019t change the page file (error %ld).", rc);
        return false;
    }
    static wchar_t back[RAW_CHARS];
    DWORD got;
    if (!ReadRaw(kMemKey, back, &got) || got != cb || memcmp(back, v, cb) != 0) {
        lstrcpynW(err, L"The change didn\x2019t stay. Another program or a policy may control it.", cap);
        return false;
    }
    return true;
}

void FormatMB(int mb, wchar_t* out, int cap) {
    if (mb < 1024) { Fmt(out, cap, L"%d MB", mb); return; }
    if (mb % 1024 == 0) { Fmt(out, cap, L"%d GB", mb / 1024); return; }
    Fmt(out, cap, (mb * 10LL) % 1024 == 0 ? L"%.1f GB" : L"%.2f GB", mb / 1024.0);
}

void PageFileDescribeAll(wchar_t* out, int cap) {
    static PageFileEntry e[MAX_ENTRIES];
    int n = ReadPageFileEntries(e, MAX_ENTRIES);
    out[0] = 0;
    for (int i = 0; i < n; i++) {
        wchar_t one[96], a[24], b[24], d[8];
        if (e[i].drive >= 0) Fmt(d, 8, L"%c:", L'A' + e[i].drive);
        else lstrcpynW(d, L"Any", 8);
        FormatMB((int)e[i].minMB, a, 24);
        FormatMB((int)e[i].maxMB, b, 24);
        if (e[i].maxMB > 0) Fmt(one, 96, L"%s%s %s to %s", i ? L", " : L"", d, a, b);
        else Fmt(one, 96, L"%s%s managed by Windows", i ? L", " : L"", d);
        int len = lstrlenW(out);
        if (len + lstrlenW(one) + 1 > cap) return;
        lstrcpynW(out + len, one, cap - len);
    }
}

void PageFileOpenWindowsSettings(HWND owner) {
    ShellExecuteW(owner, nullptr, L"SystemPropertiesPerformance.exe", nullptr, nullptr, SW_SHOWNORMAL);
}

bool RestartWindows() {
    HANDLE token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return false;
    TOKEN_PRIVILEGES tp;
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    if (LookupPrivilegeValueW(nullptr, L"SeShutdownPrivilege", &tp.Privileges[0].Luid))
        AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    CloseHandle(token);
    // Not forced: apps with unsaved work can still ask to save it.
    return ExitWindowsEx(EWX_REBOOT, SHTDN_REASON_MAJOR_OPERATINGSYSTEM | SHTDN_REASON_MINOR_RECONFIG | SHTDN_REASON_FLAG_PLANNED) != FALSE;
}
