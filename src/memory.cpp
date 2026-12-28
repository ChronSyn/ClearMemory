#include "memory.h"
#include "util.h"

// ---------------------------------------------------------------- ntdll
typedef LONG (WINAPI *PFN_NtQuerySystemInformation)(ULONG, PVOID, ULONG, PULONG);
typedef LONG (WINAPI *PFN_NtSetSystemInformation)(ULONG, PVOID, ULONG);

static const ULONG kSystemMemoryListInformation = 80;

struct SYSTEM_MEMORY_LIST_INFORMATION_ {
    ULONG_PTR ZeroPageCount;
    ULONG_PTR FreePageCount;
    ULONG_PTR ModifiedPageCount;
    ULONG_PTR ModifiedNoWritePageCount;
    ULONG_PTR BadPageCount;
    ULONG_PTR PageCountByPriority[8];
    ULONG_PTR RepurposedPagesByPriority[8];
    ULONG_PTR ModifiedPageCountPageFile;
};

static PFN_NtQuerySystemInformation pNtQuery;
static PFN_NtSetSystemInformation pNtSet;
// PERFORMANCE_INFORMATION / ENUM_PAGE_FILE_INFORMATION from psapi.h. Both functions live in kernel32
// from Windows 7 and need no administrator rights.
struct PerfInfo_ {
    DWORD cb;
    SIZE_T CommitTotal, CommitLimit, CommitPeak, PhysicalTotal, PhysicalAvailable, SystemCache;
    SIZE_T KernelTotal, KernelPaged, KernelNonpaged, PageSize;
    DWORD HandleCount, ProcessCount, ThreadCount;
};
struct PageFileInfo_ { DWORD cb; DWORD Reserved; SIZE_T TotalSize, TotalInUse, PeakUsage; };
typedef BOOL (WINAPI *PFN_PageFileCb)(LPVOID, PageFileInfo_*, LPCWSTR);
typedef BOOL (WINAPI *PFN_GetPerformanceInfo)(PerfInfo_*, DWORD);
typedef BOOL (WINAPI *PFN_EnumPageFilesW)(PFN_PageFileCb, LPVOID);
static PFN_GetPerformanceInfo pPerfInfo;
static PFN_EnumPageFilesW pEnumPageFiles;
static double gPageGB;
static bool gNtListsBroken;   // query failed once (no privilege or WOW64 layout); use PDH

void MemInit() {
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    if (nt) {
        pNtQuery = (PFN_NtQuerySystemInformation)(void*)GetProcAddress(nt, "NtQuerySystemInformation");
        pNtSet = (PFN_NtSetSystemInformation)(void*)GetProcAddress(nt, "NtSetSystemInformation");
    }
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (k32) {
        pPerfInfo = (PFN_GetPerformanceInfo)(void*)GetProcAddress(k32, "K32GetPerformanceInfo");
        pEnumPageFiles = (PFN_EnumPageFilesW)(void*)GetProcAddress(k32, "K32EnumPageFilesW");
    }
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    gPageGB = (double)si.dwPageSize / (1024.0 * 1024.0 * 1024.0);
#if !defined(_WIN64)
    // A 32-bit build on 64-bit Windows gets a different structure layout. Use PDH there.
    BOOL wow = FALSE;
    typedef BOOL (WINAPI *PFN_IsWow64Process)(HANDLE, PBOOL);
    PFN_IsWow64Process isWow = (PFN_IsWow64Process)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process");
    if (isWow && isWow(GetCurrentProcess(), &wow) && wow) gNtListsBroken = true;
#endif
}

static bool EnablePrivilege(HANDLE token, const wchar_t* name) {
    TOKEN_PRIVILEGES tp;
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    if (!LookupPrivilegeValueW(nullptr, name, &tp.Privileges[0].Luid)) return false;
    if (!AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr)) return false;
    return GetLastError() == ERROR_SUCCESS;
}

bool MemEnablePrivileges() {
    HANDLE token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return false;
    bool a = EnablePrivilege(token, L"SeProfileSingleProcessPrivilege");
    EnablePrivilege(token, L"SeIncreaseQuotaPrivilege");
    CloseHandle(token);
    return a;
}

// ---------------------------------------------------------------- PDH (loaded on demand)
typedef LONG (WINAPI *PFN_PdhOpenQueryW)(LPCWSTR, DWORD_PTR, void**);
typedef LONG (WINAPI *PFN_PdhAddEnglishCounterW)(void*, LPCWSTR, DWORD_PTR, void**);
typedef LONG (WINAPI *PFN_PdhCollectQueryData)(void*);
typedef LONG (WINAPI *PFN_PdhGetFormattedCounterValue)(void*, DWORD, LPDWORD, void*);
typedef LONG (WINAPI *PFN_PdhCloseQuery)(void*);

struct PdhValue { DWORD CStatus; DWORD pad; union { LONG longValue; double doubleValue; LONGLONG largeValue; }; };

static HMODULE gPdh;
static PFN_PdhOpenQueryW pPdhOpen;
static PFN_PdhAddEnglishCounterW pPdhAdd;
static PFN_PdhCollectQueryData pPdhCollect;
static PFN_PdhGetFormattedCounterValue pPdhGet;
static PFN_PdhCloseQuery pPdhClose;

static bool LoadPdh() {
    if (gPdh) return pPdhOpen != nullptr;
    gPdh = LoadLibraryW(L"pdh.dll");
    if (!gPdh) return false;
    pPdhOpen = (PFN_PdhOpenQueryW)(void*)GetProcAddress(gPdh, "PdhOpenQueryW");
    pPdhAdd = (PFN_PdhAddEnglishCounterW)(void*)GetProcAddress(gPdh, "PdhAddEnglishCounterW");
    pPdhCollect = (PFN_PdhCollectQueryData)(void*)GetProcAddress(gPdh, "PdhCollectQueryData");
    pPdhGet = (PFN_PdhGetFormattedCounterValue)(void*)GetProcAddress(gPdh, "PdhGetFormattedCounterValue");
    pPdhClose = (PFN_PdhCloseQuery)(void*)GetProcAddress(gPdh, "PdhCloseQuery");
    if (!pPdhOpen || !pPdhAdd || !pPdhCollect || !pPdhGet || !pPdhClose) { pPdhOpen = nullptr; return false; }
    return true;
}

void MemReaderInit(MemReader* r) { ZeroMemory(r, sizeof(*r)); }

void MemReaderFree(MemReader* r) {
    if (r->pdhQuery && pPdhClose) pPdhClose(r->pdhQuery);
    ZeroMemory(r, sizeof(*r));
}

static bool PdhOpen(MemReader* r) {
    if (r->pdhTried) return r->pdhOk;
    r->pdhTried = true;
    if (!LoadPdh()) return false;
    if (pPdhOpen(nullptr, 0, &r->pdhQuery) != 0) return false;
    static const wchar_t* paths[4] = {
        L"\\Memory\\Modified Page List Bytes",
        L"\\Memory\\Standby Cache Core Bytes",
        L"\\Memory\\Standby Cache Normal Priority Bytes",
        L"\\Memory\\Standby Cache Reserve Bytes",
    };
    for (int i = 0; i < 4; i++) {
        if (pPdhAdd(r->pdhQuery, paths[i], 0, &r->counters[i]) != 0) r->counters[i] = nullptr;
    }
    pPdhCollect(r->pdhQuery);
    r->pdhOk = true;
    return true;
}

static double PdhBytes(MemReader* r, int i) {
    if (!r->counters[i]) return 0;
    PdhValue v;
    ZeroMemory(&v, sizeof(v));
    const DWORD PDH_FMT_DOUBLE_ = 0x00000200;
    if (pPdhGet(r->counters[i], PDH_FMT_DOUBLE_, nullptr, &v) != 0) return 0;
    return v.doubleValue;
}

// ---------------------------------------------------------------- page files
static int DriveIndex(const wchar_t* path) {
    const wchar_t* c = path;
    while (*c && *c != L':') c++;
    if (*c != L':' || c == path) return -1;
    wchar_t d = c[-1];
    if (d >= L'a' && d <= L'z') return d - L'a';
    if (d >= L'A' && d <= L'Z') return d - L'A';
    return -1;
}

int SystemDriveIndex() {
    wchar_t dir[MAX_PATH] = L"";
    GetWindowsDirectoryW(dir, MAX_PATH);
    int i = DriveIndex(dir);
    return i < 0 ? 2 : i;
}

static BOOL WINAPI AddPageFile(LPVOID ctx, PageFileInfo_* info, LPCWSTR name) {
    PageFiles* f = (PageFiles*)ctx;
    // swapfile.sys is a separate file for Store apps, not part of the page file size set in Windows.
    int n = name ? lstrlenW(name) : 0;
    if (n >= 12 && lstrcmpiW(name + n - 12, L"swapfile.sys") == 0) return TRUE;
    int d = name ? DriveIndex(name) : -1;
    f->size[d < 0 ? SystemDriveIndex() : d] += (double)info->TotalSize * gPageGB;
    f->usedGB += (double)info->TotalInUse * gPageGB;
    return TRUE;
}

bool DriveSpace(int drive, double* totalGB, double* freeGB) {
    wchar_t root[4] = { (wchar_t)(L'A' + drive), L':', L'\\', 0 };
    ULARGE_INTEGER total, avail;
    if (!GetDiskFreeSpaceExW(root, nullptr, &total, &avail)) return false;
    const double GB = 1024.0 * 1024.0 * 1024.0;
    *totalGB = (double)total.QuadPart / GB;
    *freeGB = (double)avail.QuadPart / GB;
    return true;
}

// Microsoft's documented maximum when Windows manages the size: three times RAM or 4 GB, whichever
// is larger, but no more than an eighth of the drive.
double ManagedMaxGB(int drive, double ramGB) {
    double most = ramGB * 3 > 4 ? ramGB * 3 : 4, total, avail;
    if (DriveSpace(drive, &total, &avail) && most > total / 8) most = total / 8;
    return most;
}

static bool AllDigits(const wchar_t* s) {
    if (!*s) return false;
    for (; *s; s++) if (*s < L'0' || *s > L'9') return false;
    return true;
}

int ReadPageFileEntries(PageFileEntry* out, int cap) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management",
                      0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return 0;
    wchar_t buf[2048];
    DWORD type = 0, cb = sizeof(buf) - 2 * sizeof(wchar_t);
    LONG rc = RegQueryValueExW(k, L"PagingFiles", nullptr, &type, (BYTE*)buf, &cb);
    RegCloseKey(k);
    if (rc != ERROR_SUCCESS || (type != REG_MULTI_SZ && type != REG_SZ)) return 0;
    buf[cb / sizeof(wchar_t)] = 0;
    buf[cb / sizeof(wchar_t) + 1] = 0;
    int n = 0;
    for (wchar_t* e = buf; *e && n < cap; ) {
        wchar_t* next = e + lstrlenW(e) + 1;
        // Take the numbers off the end; the path may contain spaces.
        double num[2] = { 0, 0 };   // maximum, minimum
        for (int i = 0; i < 2; i++) {
            wchar_t* sp = nullptr;
            for (wchar_t* c = e; *c; c++) if (*c == L' ') sp = c;
            if (!sp || !AllDigits(sp + 1)) break;
            double v = 0;
            for (wchar_t* c = sp + 1; *c; c++) v = v * 10 + (*c - L'0');
            num[i] = v;
            *sp = 0;
        }
        if (*e) {
            PageFileEntry& f = out[n++];
            lstrcpynW(f.path, e, MAX_PATH);
            f.drive = DriveIndex(e);
            f.minMB = num[1];
            f.maxMB = num[0] > num[1] ? num[0] : num[1];
        }
        e = next;
    }
    return n;
}

void QueryPageFiles(PageFiles* f) {
    ZeroMemory(f, sizeof(*f));
    if (pEnumPageFiles) pEnumPageFiles(AddPageFile, f);
}

// The maximum size set for each drive, in GB.
static void ReadPageFileSettings(double ramGB, double max[26]) {
    for (int i = 0; i < 26; i++) max[i] = 0;
    PageFileEntry e[16];
    int n = ReadPageFileEntries(e, 16);
    for (int i = 0; i < n; i++) {
        int d = e[i].drive < 0 ? SystemDriveIndex() : e[i].drive;
        max[d] += e[i].maxMB > 0 ? e[i].maxMB / 1024.0 : ManagedMaxGB(d, ramGB);
    }
}

static void SetPageFileStats(MemReader* r, const PageFiles& f, MemStats* out) {
    ULONGLONG now = GetTickCount64();
    if (!r->pfSetAt || now - r->pfSetAt >= 1000) {
        r->pfSetAt = now;
        ReadPageFileSettings(out->totalGB, r->pfSet);
    }
    out->pfUsedGB = f.usedGB;
    out->pfSizeGB = out->pfMaxGB = 0;
    double grow = 0;
    for (int i = 0; i < 26; i++) {
        // A smaller or removed setting only applies after a restart, so never go below the current size.
        double most = r->pfSet[i] > f.size[i] ? r->pfSet[i] : f.size[i];
        out->pfSizeGB += f.size[i];
        out->pfMaxGB += most;
        double total, avail;
        if (f.size[i] > 0 && most > f.size[i]) {
            double g = most - f.size[i];
            if (DriveSpace(i, &total, &avail) && g > avail) g = avail;
            grow += g;
        }
    }
    out->commitRoomGB = out->commitLimitGB + grow;
    out->commitMaxGB = out->totalGB + out->pfMaxGB;
}

static void QueryCommit(MemReader* r, const MEMORYSTATUSEX& ms, MemStats* out) {
    PerfInfo_ pi;
    ZeroMemory(&pi, sizeof(pi));
    pi.cb = sizeof(pi);
    if (pPerfInfo && pPerfInfo(&pi, sizeof(pi))) {
        out->commitGB = (double)pi.CommitTotal * gPageGB;
        out->commitLimitGB = (double)pi.CommitLimit * gPageGB;
    } else {
        const double GB = 1024.0 * 1024.0 * 1024.0;
        out->commitLimitGB = (double)ms.ullTotalPageFile / GB;
        out->commitGB = (double)(ms.ullTotalPageFile - ms.ullAvailPageFile) / GB;
    }
    PageFiles f;
    QueryPageFiles(&f);
    SetPageFileStats(r, f, out);
}

bool MemQuery(MemReader* r, MemStats* out) {
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof(ms);
    if (!GlobalMemoryStatusEx(&ms)) { out->valid = false; return false; }
    const double GB = 1024.0 * 1024.0 * 1024.0;
    out->totalGB = (double)ms.ullTotalPhys / GB;
    out->availGB = (double)ms.ullAvailPhys / GB;
    QueryCommit(r, ms, out);

    bool got = false;
    if (!gNtListsBroken && pNtQuery) {
        SYSTEM_MEMORY_LIST_INFORMATION_ info;
        ZeroMemory(&info, sizeof(info));
        ULONG len = 0;
        LONG st = pNtQuery(kSystemMemoryListInformation, &info, sizeof(info), &len);
        if (st == 0) {
            out->modifiedGB = (double)info.ModifiedPageCount * gPageGB;
            ULONG_PTR sb = 0;
            for (int i = 0; i < 8; i++) sb += info.PageCountByPriority[i];
            out->standbyGB = (double)sb * gPageGB;
            out->standbyP0GB = (double)info.PageCountByPriority[0] * gPageGB;
            out->freeGB = (double)(info.FreePageCount + info.ZeroPageCount) * gPageGB;
            got = true;
        } else {
            gNtListsBroken = true;
        }
    }
    if (!got && PdhOpen(r)) {
        pPdhCollect(r->pdhQuery);
        out->modifiedGB = PdhBytes(r, 0) / GB;
        double core = PdhBytes(r, 1), normal = PdhBytes(r, 2), reserve = PdhBytes(r, 3);
        out->standbyGB = (core + normal + reserve) / GB;
        out->standbyP0GB = reserve / GB;
        out->freeGB = out->availGB - out->standbyGB;
        if (out->freeGB < 0) out->freeGB = 0;
        got = true;
    }
    if (!got) {
        out->modifiedGB = 0;
        out->standbyGB = 0;
        out->standbyP0GB = 0;
        out->freeGB = out->availGB;
    }
    out->inUseGB = out->totalGB - out->availGB - out->modifiedGB;
    if (out->inUseGB < 0) out->inUseGB = 0;
    out->valid = true;
    return true;
}

long MemRun(MemCommand cmd) {
    if (!pNtSet) return (long)0xC0000002; // STATUS_NOT_IMPLEMENTED
    ULONG c = (ULONG)cmd;
    return pNtSet(kSystemMemoryListInformation, &c, sizeof(c));
}

int StepCommand(int step) {
    switch (step) {
    case STEP_WS:  return MEMCMD_EMPTY_WORKING_SETS;
    case STEP_MOD: return MEMCMD_FLUSH_MODIFIED_LIST;
    case STEP_P0:  return MEMCMD_PURGE_LOW_PRIORITY_STANDBY_LIST;
    default:       return MEMCMD_PURGE_STANDBY_LIST;
    }
}

void DescribeStatus(long status, wchar_t* out, int cap) {
    unsigned long s = (unsigned long)status;
    if (s == 0xC0000022UL || s == 0xC0000061UL) lstrcpynW(out, L"access denied", cap);
    else if (s == 0xC0000002UL) lstrcpynW(out, L"not supported", cap);
    else Fmt(out, cap, L"error 0x%08lX", s);
}

static double StepMetric(int step, const MemStats& s) {
    switch (step) {
    case STEP_WS: return s.inUseGB;
    case STEP_MOD: return s.modifiedGB;
    case STEP_P0: return s.standbyP0GB;
    default: return s.standbyGB;
    }
}

double CommitPercent(const MemStats& m) {
    return m.valid && m.commitRoomGB > 0 ? m.commitGB / m.commitRoomGB * 100.0 : 0;
}

bool CommitHigh(const MemStats& m) { return CommitPercent(m) >= COMMIT_HIGH_PCT; }

bool DropPageFileSteps(bool ops[STEP_COUNT]) {
    bool any = ops[STEP_WS] || ops[STEP_MOD];
    ops[STEP_WS] = ops[STEP_MOD] = false;
    return any;
}

bool StepsRaiseAvailable(const bool ops[STEP_COUNT]) { return ops[STEP_WS] || ops[STEP_MOD]; }

void MemToChannels(const MemStats& m, float v[CH_COUNT]) {
    v[CH_INUSE] = (float)m.inUseGB;
    v[CH_STANDBY] = (float)m.standbyGB;
    v[CH_MODIFIED] = (float)m.modifiedGB;
    v[CH_COMMIT] = (float)m.commitGB;
    v[CH_PAGEFILE] = (float)m.pfUsedGB;
    v[CH_COMMIT_MAX] = (float)m.commitMaxGB;
    v[CH_PF_MAX] = (float)m.pfMaxGB;
}

double MemClear(const bool ops[STEP_COUNT], DWORD minStepMs, StepCallback cb, void* ctx, MemStats* afterOut, double* pfDeltaGB) {
    MemReader r;
    MemReaderInit(&r);
    MemStats start, before, after;
    MemQuery(&r, &start);
    for (int i = 0; i < STEP_COUNT; i++) {
        if (!ops[i]) continue;
        StepInfo info;
        ZeroMemory(&info, sizeof(info));
        info.state = SS_RUNNING;
        if (cb) cb(ctx, i, &info);
        ULONGLONG t0 = GetTickCount64();
        MemQuery(&r, &before);
        long st = MemRun((MemCommand)StepCommand(i));
        MemQuery(&r, &after);
        ULONGLONG spent = GetTickCount64() - t0;
        if (spent < minStepMs) Sleep((DWORD)(minStepMs - spent));
        if (st == 0) {
            double freed = StepMetric(i, before) - StepMetric(i, after);
            info.state = SS_DONE;
            info.freedGB = freed > 0 ? freed : 0;
        } else {
            info.state = SS_FAILED;
            DescribeStatus(st, info.detail, 48);
        }
        if (cb) cb(ctx, i, &info);
    }
    MemQuery(&r, &after);
    MemReaderFree(&r);
    if (afterOut) *afterOut = after;
    if (pfDeltaGB) *pfDeltaGB = after.pfUsedGB - start.pfUsedGB;
    double freed = after.freeGB - start.freeGB;
    return freed > 0 ? freed : 0;
}
