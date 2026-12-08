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
static double gPageGB;
static bool gNtListsBroken;   // query failed once (no privilege or WOW64 layout); use PDH

void MemInit() {
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    if (nt) {
        pNtQuery = (PFN_NtQuerySystemInformation)(void*)GetProcAddress(nt, "NtQuerySystemInformation");
        pNtSet = (PFN_NtSetSystemInformation)(void*)GetProcAddress(nt, "NtSetSystemInformation");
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

bool MemQuery(MemReader* r, MemStats* out) {
    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof(ms);
    if (!GlobalMemoryStatusEx(&ms)) { out->valid = false; return false; }
    const double GB = 1024.0 * 1024.0 * 1024.0;
    out->totalGB = (double)ms.ullTotalPhys / GB;
    out->availGB = (double)ms.ullAvailPhys / GB;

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

double MemClear(const bool ops[STEP_COUNT], DWORD minStepMs, StepCallback cb, void* ctx, MemStats* afterOut) {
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
    double freed = after.freeGB - start.freeGB;
    return freed > 0 ? freed : 0;
}
