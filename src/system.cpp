#include "system.h"
#include <tlhelp32.h>
#include <shellapi.h>
#include <stdlib.h>

#define SECURITY_WIN32
#include <security.h>

static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* kTaskName = L"Clear Memory";

// ---------------------------------------------------------------- processes
void ListRunningProcesses(StrList* out) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == 0 || pe.th32ProcessID == 4) continue; // Idle, System
            StrListAddUnique(out, pe.szExeFile);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

int FindRunningExclusions(const wchar_t (*names)[EX_NAME_LEN], int count, wchar_t* first, int cap) {
    if (first && cap) first[0] = 0;
    if (count <= 0) return 0;
    StrList procs;
    StrListInit(&procs);
    ListRunningProcesses(&procs);
    int n = 0;
    for (int i = 0; i < count; i++) {
        if (StrListHas(&procs, names[i])) {
            if (n == 0 && first) lstrcpynW(first, names[i], cap);
            n++;
        }
    }
    StrListFree(&procs);
    return n;
}

void DescribeTopCommit(int count, wchar_t* out, int cap) {
    out[0] = 0;
    // PROCESS_MEMORY_COUNTERS; PagefileUsage is the process's committed memory.
    struct Counters { DWORD cb, faults; SIZE_T peakWs, ws, qpp, qp, qpnp, qnp, commit, peakCommit; };
    typedef BOOL (WINAPI *PFN_GetProcessMemoryInfo)(HANDLE, Counters*, DWORD);
    PFN_GetProcessMemoryInfo info = (PFN_GetProcessMemoryInfo)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32GetProcessMemoryInfo");
    HANDLE snap = info ? CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0) : INVALID_HANDLE_VALUE;
    if (snap == INVALID_HANDLE_VALUE) return;
    struct AppUse { wchar_t name[EX_NAME_LEN]; double gb; };
    const int MAX_APPS = 512;
    AppUse* apps = (AppUse*)calloc(MAX_APPS, sizeof(AppUse));
    int n = 0;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    if (apps && Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == 0 || pe.th32ProcessID == 4) continue;
            HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (!p) continue;
            Counters c;
            ZeroMemory(&c, sizeof(c));
            c.cb = sizeof(c);
            BOOL ok = info(p, &c, sizeof(c));
            CloseHandle(p);
            if (!ok) continue;
            wchar_t name[EX_NAME_LEN];
            lstrcpynW(name, pe.szExeFile, EX_NAME_LEN);
            int i = 0;
            while (i < n && !StrIEq(apps[i].name, name)) i++;
            if (i == n) {
                if (n == MAX_APPS) continue;
                lstrcpynW(apps[n++].name, name, EX_NAME_LEN);
            }
            apps[i].gb += (double)c.commit / (1024.0 * 1024.0 * 1024.0);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    int len = 0;
    for (int k = 0; k < count && k < n; k++) {
        int best = -1;
        for (int i = 0; i < n; i++) if (apps[i].gb > 0 && (best < 0 || apps[i].gb > apps[best].gb)) best = i;
        if (best < 0) break;
        wchar_t gb[32], item[64];
        FormatGB(apps[best].gb, gb, 32);
        Fmt(item, 64, L"%s%.28s %s", k ? L", " : L"", apps[best].name, gb);
        if (len + lstrlenW(item) >= cap) break;
        lstrcpynW(out + len, item, cap - len);
        len = lstrlenW(out);
        apps[best].gb = 0;
    }
    free(apps);
}

bool IsProcessElevated() {
    HANDLE token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION e;
    DWORD len = 0;
    BOOL ok = GetTokenInformation(token, TokenElevation, &e, sizeof(e), &len);
    CloseHandle(token);
    return ok && e.TokenIsElevated;
}

// ---------------------------------------------------------------- OS
void ReadOsVersion(DWORD* major, DWORD* minor, DWORD* build) {
    // GetVersionEx lies without a manifest entry; RtlGetVersion does not.
    typedef LONG (WINAPI *PFN_RtlGetVersion)(OSVERSIONINFOW*);
    OSVERSIONINFOW v;
    ZeroMemory(&v, sizeof(v));
    v.dwOSVersionInfoSize = sizeof(v);
    PFN_RtlGetVersion f = (PFN_RtlGetVersion)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    if (f) f(&v);
    *major = v.dwMajorVersion;
    *minor = v.dwMinorVersion;
    *build = v.dwBuildNumber;
}

static bool ReadPersonalize(const wchar_t* name, bool def) {
    DWORD val = 0, size = sizeof(val), type = 0;
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0, KEY_READ, &k) != ERROR_SUCCESS) return def;
    LONG r = RegQueryValueExW(k, name, nullptr, &type, (BYTE*)&val, &size);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS || type != REG_DWORD) return def;
    return val != 0;
}

bool ReadAppsUseLightTheme() { return ReadPersonalize(L"AppsUseLightTheme", true); }
bool ReadSystemUsesLightTheme() { return ReadPersonalize(L"SystemUsesLightTheme", false); }

bool ReadClientAreaAnimation() {
    BOOL on = TRUE;
    if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) return true;
    return on != FALSE;
}

// ---------------------------------------------------------------- helpers
static DWORD RunHidden(const wchar_t* exe, wchar_t* cmdLine) {
    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(exe, cmdLine, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return (DWORD)-1;
    DWORD code = (DWORD)-1;
    if (WaitForSingleObject(pi.hProcess, 15000) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code;
}

static void SchtasksPath(wchar_t* out, int cap) {
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    Fmt(out, cap, L"%s\\schtasks.exe", sys);
}

static void XmlEscape(const wchar_t* in, wchar_t* out, int cap) {
    int o = 0;
    for (const wchar_t* p = in; *p && o < cap - 7; p++) {
        const wchar_t* rep = nullptr;
        switch (*p) {
        case L'&': rep = L"&amp;"; break;
        case L'<': rep = L"&lt;"; break;
        case L'>': rep = L"&gt;"; break;
        case L'"': rep = L"&quot;"; break;
        case L'\'': rep = L"&apos;"; break;
        }
        if (rep) { while (*rep) out[o++] = *rep++; }
        else out[o++] = *p;
    }
    out[o] = 0;
}

static bool CurrentUserName(wchar_t* out, ULONG cap) {
    typedef BOOLEAN (SEC_ENTRY *PFN_GetUserNameExW)(EXTENDED_NAME_FORMAT, LPWSTR, PULONG);
    HMODULE m = LoadLibraryW(L"secur32.dll");
    bool ok = false;
    if (m) {
        PFN_GetUserNameExW f = (PFN_GetUserNameExW)(void*)GetProcAddress(m, "GetUserNameExW");
        ULONG n = cap;
        if (f && f(NameSamCompatible, out, &n)) ok = true;
        FreeLibrary(m);
    }
    if (!ok) {
        DWORD n = cap;
        ok = GetUserNameW(out, &n) != FALSE;
    }
    return ok;
}

static bool CreateTask() {
    wchar_t exe[MAX_PATH], exeX[MAX_PATH * 2], user[256], userX[512];
    GetExePath(exe, MAX_PATH);
    if (!CurrentUserName(user, 256)) return false;
    XmlEscape(exe, exeX, MAX_PATH * 2);
    XmlEscape(user, userX, 512);

    static wchar_t xml[8192];
    Fmt(xml, 8192,
        L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
        L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
        L"  <RegistrationInfo><Author>ChronSyn</Author><Description>Starts Clear Memory in the notification area when you sign in.</Description></RegistrationInfo>\r\n"
        L"  <Triggers><LogonTrigger><Enabled>true</Enabled><UserId>%s</UserId></LogonTrigger></Triggers>\r\n"
        L"  <Principals><Principal id=\"Author\"><UserId>%s</UserId><LogonType>InteractiveToken</LogonType><RunLevel>HighestAvailable</RunLevel></Principal></Principals>\r\n"
        L"  <Settings>\r\n"
        L"    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>\r\n"
        L"    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>\r\n"
        L"    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>\r\n"
        L"    <AllowHardTerminate>true</AllowHardTerminate>\r\n"
        L"    <StartWhenAvailable>false</StartWhenAvailable>\r\n"
        L"    <RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>\r\n"
        L"    <IdleSettings><StopOnIdleEnd>false</StopOnIdleEnd><RestartOnIdle>false</RestartOnIdle></IdleSettings>\r\n"
        L"    <AllowStartOnDemand>true</AllowStartOnDemand>\r\n"
        L"    <Enabled>true</Enabled>\r\n"
        L"    <Hidden>false</Hidden>\r\n"
        L"    <RunOnlyIfIdle>false</RunOnlyIfIdle>\r\n"
        L"    <WakeToRun>false</WakeToRun>\r\n"
        L"    <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>\r\n"
        L"    <Priority>6</Priority>\r\n"
        L"  </Settings>\r\n"
        L"  <Actions Context=\"Author\"><Exec><Command>%s</Command><Arguments>--autostart</Arguments></Exec></Actions>\r\n"
        L"</Task>\r\n",
        userX, userX, exeX);

    wchar_t tmpDir[MAX_PATH], tmpFile[MAX_PATH];
    GetTempPathW(MAX_PATH, tmpDir);
    if (!GetTempFileNameW(tmpDir, L"cmt", 0, tmpFile)) return false;
    HANDLE h = CreateFileW(tmpFile, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const unsigned char bom[2] = { 0xFF, 0xFE };
    DWORD w;
    WriteFile(h, bom, 2, &w, nullptr);
    WriteFile(h, xml, (DWORD)(lstrlenW(xml) * sizeof(wchar_t)), &w, nullptr);
    CloseHandle(h);

    wchar_t st[MAX_PATH], cmd[MAX_PATH * 3];
    SchtasksPath(st, MAX_PATH);
    Fmt(cmd, MAX_PATH * 3, L"\"%s\" /Create /TN \"%s\" /XML \"%s\" /F", st, kTaskName, tmpFile);
    DWORD code = RunHidden(st, cmd);
    DeleteFileW(tmpFile);
    return code == 0;
}

static bool DeleteTask() {
    wchar_t st[MAX_PATH], cmd[MAX_PATH * 2];
    SchtasksPath(st, MAX_PATH);
    Fmt(cmd, MAX_PATH * 2, L"\"%s\" /Delete /TN \"%s\" /F", st, kTaskName);
    return RunHidden(st, cmd) == 0;
}

static bool TaskExists() {
    wchar_t st[MAX_PATH], cmd[MAX_PATH * 2];
    SchtasksPath(st, MAX_PATH);
    Fmt(cmd, MAX_PATH * 2, L"\"%s\" /Query /TN \"%s\"", st, kTaskName);
    return RunHidden(st, cmd) == 0;
}

static bool SetRunKey(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    LONG r;
    if (on) {
        wchar_t exe[MAX_PATH], val[MAX_PATH + 32];
        GetExePath(exe, MAX_PATH);
        Fmt(val, MAX_PATH + 32, L"\"%s\" --autostart", exe);
        r = RegSetValueExW(k, APP_NAME, 0, REG_SZ, (const BYTE*)val, (DWORD)((lstrlenW(val) + 1) * sizeof(wchar_t)));
    } else {
        r = RegDeleteValueW(k, APP_NAME);
        if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
    }
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

bool StartupApply(bool enable, bool elevated, wchar_t* msg, int msgCap) {
    msg[0] = 0;
    if (enable) {
        if (elevated) {
            if (!CreateTask()) { lstrcpynW(msg, L"Couldn't create the startup task.", msgCap); return false; }
            SetRunKey(false);
            return true;
        }
        if (!SetRunKey(true)) { lstrcpynW(msg, L"Couldn't add Clear Memory to startup.", msgCap); return false; }
        lstrcpynW(msg, L"Starts without administrator rights. Restart as admin and toggle this again to start elevated.", msgCap);
        return true;
    }
    SetRunKey(false);
    if (elevated) {
        DeleteTask();
    } else if (TaskExists() && !DeleteTask()) {
        lstrcpynW(msg, L"The elevated startup task can only be removed as administrator.", msgCap);
        return false;
    }
    return true;
}

void StartupRefreshTask() {
    CreateTask();
    SetRunKey(false);
}

bool RelaunchElevated(const wchar_t* extraArgs) {
    wchar_t exe[MAX_PATH];
    GetExePath(exe, MAX_PATH);
    SHELLEXECUTEINFOW sei;
    ZeroMemory(&sei, sizeof(sei));
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOASYNC;
    sei.lpVerb = L"runas";
    sei.lpFile = exe;
    sei.lpParameters = extraArgs;
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) != FALSE;
}
