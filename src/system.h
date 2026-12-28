// Processes, start-with-Windows, elevation and OS details.
#pragma once
#include "app.h"
#include "util.h"

void ListRunningProcesses(StrList* out);         // unique exe names
// Counts excluded processes that are running; copies the first one's name into first.
int  FindRunningExclusions(const wchar_t (*names)[EX_NAME_LEN], int count, wchar_t* first, int cap);
// Names of the apps with the most committed memory, processes of the same name added together:
// "chrome.exe 12.1 GB, game.exe 9.0 GB, ...". Empty if nothing could be read.
void DescribeTopCommit(int count, wchar_t* out, int cap);
bool IsProcessElevated();
void ReadOsVersion(DWORD* major, DWORD* minor, DWORD* build);
bool ReadAppsUseLightTheme();                     // false when missing (Windows 7/8)
bool ReadSystemUsesLightTheme();
bool ReadClientAreaAnimation();

// Start with Windows. Elevated: a scheduled task that runs with highest privileges.
// Not elevated: the per-user Run key (starts without administrator rights).
bool StartupApply(bool enable, bool elevated, wchar_t* msg, int msgCap);
void StartupRefreshTask();                        // elevated: point the task at the current exe path

bool RelaunchElevated(const wchar_t* extraArgs);  // ShellExecute "runas"; false if cancelled
