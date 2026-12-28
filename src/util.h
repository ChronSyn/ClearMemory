// Small helpers: formatting and a growable list of strings.
#pragma once
#include "app.h"

void Fmt(wchar_t* out, int cap, const wchar_t* fmt, ...);
bool StrIEq(const wchar_t* a, const wchar_t* b);
bool StrIContains(const wchar_t* hay, const wchar_t* needle);
// ", page file +1.2 GB" style change. Empty when it's under 50 MB either way.
void FormatPageFileChange(double gb, const wchar_t* prefix, wchar_t* out, int cap);
void GetExeDir(wchar_t* out, int cap);
void GetExePath(wchar_t* out, int cap);

// A list of unique, case-insensitive strings.
struct StrList {
    wchar_t** items;
    int count;
    int cap;
};
void StrListInit(StrList* l);
void StrListFree(StrList* l);
bool StrListAddUnique(StrList* l, const wchar_t* s);
bool StrListHas(const StrList* l, const wchar_t* s);
void StrListSort(StrList* l);
