// Reading and changing the page file size set in Windows (app only).
#pragma once
#include "app.h"

// Smallest and largest size Windows accepts.
const int PF_MIN_MB = 16;
const int PF_MAX_MB = 16 * 1024 * 1024;

struct PageFileSetup {
    int count;                  // page files set up in Windows
    bool custom;                // fixed minimum and maximum; otherwise Windows manages the size
    int drive;                  // 0 = A:
    int minMB, maxMB;           // when custom
    double sizeGB, usedGB;      // right now
    double driveGB, freeGB;     // the drive's size and free space
    double managedMaxGB;        // the most Windows would use when it manages the size
    bool restartPending;        // changed here since Windows last started
    wchar_t path[MAX_PATH];     // e.g. C:\pagefile.sys
};

void PageFileLoad(PageFileSetup* out);
// Changes the setting. Windows applies it at the next restart. Needs administrator rights.
bool PageFileApply(const PageFileSetup& cur, bool custom, int minMB, int maxMB, wchar_t* err, int cap);
// Lists the page files and their sizes, e.g. "C: 16 GB to 128 GB, D: managed by Windows".
void PageFileDescribeAll(wchar_t* out, int cap);
void PageFileOpenWindowsSettings(HWND owner);
bool RestartWindows();
void FormatMB(int mb, wchar_t* out, int cap);   // "512 MB", "16 GB", "19.53 GB"
