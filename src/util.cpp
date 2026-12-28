#include "util.h"
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>

const wchar_t* const kStepLabels[STEP_COUNT] = {
    L"Working sets", L"Modified page list", L"Priority 0 standby list", L"Standby list"
};

void Fmt(wchar_t* out, int cap, const wchar_t* fmt, ...) {
    if (cap <= 0) return;
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnwprintf(out, (size_t)cap, fmt, ap);
    va_end(ap);
    if (n < 0 || n >= cap) out[cap - 1] = 0;
}

void FormatGB(double gb, wchar_t* out, int cap) {
    if (gb < 0) gb = 0;
    if (gb < 1.0) Fmt(out, cap, L"%d MB", (int)(gb * 1024.0 + 0.5));
    else Fmt(out, cap, L"%.1f GB", gb);
}

void FormatPageFileChange(double gb, const wchar_t* prefix, wchar_t* out, int cap) {
    out[0] = 0;
    double a = gb < 0 ? -gb : gb;
    if (a < 50.0 / 1024.0) return;
    wchar_t v[32];
    FormatGB(a, v, 32);
    Fmt(out, cap, L"%s%c%s", prefix, gb < 0 ? L'\x2212' : L'+', v);
}

void FormatClock(ULONGLONG msFromNow, wchar_t* out, int cap, bool seconds) {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER t;
    t.LowPart = ft.dwLowDateTime;
    t.HighPart = ft.dwHighDateTime;
    t.QuadPart += msFromNow * 10000ULL;
    ft.dwLowDateTime = t.LowPart;
    ft.dwHighDateTime = t.HighPart;
    FILETIME lft;
    SYSTEMTIME st;
    FileTimeToLocalFileTime(&ft, &lft);
    FileTimeToSystemTime(&lft, &st);
    if (seconds) Fmt(out, cap, L"%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
    else Fmt(out, cap, L"%02d:%02d", st.wHour, st.wMinute);
}

void FormatAgo(ULONGLONG ms, wchar_t* out, int cap) {
    ULONGLONG s = ms / 1000;
    if (s < 45) { lstrcpynW(out, L"Just now", cap); return; }
    ULONGLONG m = (s + 30) / 60;
    if (m < 60) { Fmt(out, cap, L"%d min ago", (int)m); return; }
    Fmt(out, cap, L"%d h ago", (int)(m / 60));
}

const wchar_t* SourceName(ClearSource s) {
    switch (s) {
    case SRC_TIMER: return L"Timer";
    case SRC_LOWMEM: return L"Low memory";
    default: return L"Manual";
    }
}

bool StrIEq(const wchar_t* a, const wchar_t* b) {
    return CompareStringW(LOCALE_INVARIANT, NORM_IGNORECASE, a, -1, b, -1) == CSTR_EQUAL;
}

bool StrIContains(const wchar_t* hay, const wchar_t* needle) {
    if (!needle[0]) return true;
    int hn = lstrlenW(hay), nn = lstrlenW(needle);
    for (int i = 0; i + nn <= hn; i++) {
        if (CompareStringW(LOCALE_INVARIANT, NORM_IGNORECASE, hay + i, nn, needle, nn) == CSTR_EQUAL) return true;
    }
    return false;
}

void GetExePath(wchar_t* out, int cap) {
    DWORD n = GetModuleFileNameW(nullptr, out, (DWORD)cap);
    if (n == 0 || n >= (DWORD)cap) out[0] = 0;
}

void GetExeDir(wchar_t* out, int cap) {
    GetExePath(out, cap);
    wchar_t* slash = nullptr;
    for (wchar_t* p = out; *p; p++) if (*p == L'\\' || *p == L'/') slash = p;
    if (slash) *slash = 0;
}

// ---------------------------------------------------------------- StrList
void StrListInit(StrList* l) { l->items = nullptr; l->count = 0; l->cap = 0; }

void StrListFree(StrList* l) {
    for (int i = 0; i < l->count; i++) free(l->items[i]);
    free(l->items);
    StrListInit(l);
}

bool StrListHas(const StrList* l, const wchar_t* s) {
    for (int i = 0; i < l->count; i++) if (StrIEq(l->items[i], s)) return true;
    return false;
}

bool StrListAddUnique(StrList* l, const wchar_t* s) {
    if (StrListHas(l, s)) return false;
    if (l->count == l->cap) {
        int nc = l->cap ? l->cap * 2 : 64;
        wchar_t** ni = (wchar_t**)realloc(l->items, sizeof(wchar_t*) * (size_t)nc);
        if (!ni) return false;
        l->items = ni;
        l->cap = nc;
    }
    size_t n = (size_t)lstrlenW(s) + 1;
    wchar_t* copy = (wchar_t*)malloc(n * sizeof(wchar_t));
    if (!copy) return false;
    memcpy(copy, s, n * sizeof(wchar_t));
    l->items[l->count++] = copy;
    return true;
}

static int CmpI(const void* a, const void* b) {
    const wchar_t* x = *(const wchar_t* const*)a;
    const wchar_t* y = *(const wchar_t* const*)b;
    return CompareStringW(LOCALE_INVARIANT, NORM_IGNORECASE, x, -1, y, -1) - 2;
}

void StrListSort(StrList* l) {
    if (l->count > 1) qsort(l->items, (size_t)l->count, sizeof(wchar_t*), CmpI);
}
