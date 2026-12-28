// Memory statistics and the four clearing operations.
#pragma once
#include "app.h"

// Commands for NtSetSystemInformation(SystemMemoryListInformation).
enum MemCommand {
    MEMCMD_EMPTY_WORKING_SETS = 2,
    MEMCMD_FLUSH_MODIFIED_LIST = 3,
    MEMCMD_PURGE_STANDBY_LIST = 4,
    MEMCMD_PURGE_LOW_PRIORITY_STANDBY_LIST = 5,
};

void MemInit();
bool MemEnablePrivileges();   // SeProfileSingleProcessPrivilege + SeIncreaseQuotaPrivilege

// A stats reader. Each thread that queries memory owns one (the PDH fallback keeps state).
struct MemReader {
    void* pdhQuery;
    void* counters[4];  // modified, standby core, standby normal, standby reserve
    bool pdhTried;
    bool pdhOk;
    bool primed;
    ULONGLONG pfSetAt;  // when the page file settings were last read
    double pfSet[26];   // maximum size set for each drive A-Z, in GB; 0 = none
};
void MemReaderInit(MemReader* r);
void MemReaderFree(MemReader* r);
bool MemQuery(MemReader* r, MemStats* out);

// Runs one command. Returns the NTSTATUS (0 = success).
long MemRun(MemCommand cmd);
int  StepCommand(int step);
void DescribeStatus(long status, wchar_t* out, int cap);

// Runs the enabled steps in order (working sets, modified, priority 0 standby, standby).
// Calls cb with SS_RUNNING before each step and SS_DONE / SS_FAILED after it.
// minStepMs keeps each step on screen for the UI (0 for none).
// Returns the memory freed (increase in free memory) in GB; fills *after when given.
typedef void (*StepCallback)(void* ctx, int step, const StepInfo* info);
// *pfDeltaGB, when given, is the change in page file use over the whole clear.
double MemClear(const bool ops[STEP_COUNT], DWORD minStepMs, StepCallback cb, void* ctx, MemStats* after, double* pfDeltaGB);

// Page files. Sizes are in GB, one slot per drive A-Z.
struct PageFiles { double size[26]; double usedGB; };
void QueryPageFiles(PageFiles* f);                       // as they are now
// One entry of the PagingFiles setting in Windows: "C:\pagefile.sys <min MB> <max MB>". "0 0" or no
// numbers means Windows manages the size (minMB and maxMB are 0), and "?:" that it also picks the
// drive (drive is -1).
struct PageFileEntry { wchar_t path[MAX_PATH]; int drive; double minMB, maxMB; };
int    ReadPageFileEntries(PageFileEntry* out, int cap);
int    SystemDriveIndex();
bool   DriveSpace(int drive, double* totalGB, double* freeGB);
double ManagedMaxGB(int drive, double ramGB);

double CommitPercent(const MemStats& m);      // committed memory as a share of the most Windows can promise
bool   CommitHigh(const MemStats& m);         // at or above COMMIT_HIGH_PCT
// Turns off the steps that lead to page file writes. Returns true if any were on.
bool   DropPageFileSteps(bool ops[STEP_COUNT]);
// Whether the steps can raise Available memory. Standby memory already counts as available.
bool   StepsRaiseAvailable(const bool ops[STEP_COUNT]);
void   MemToChannels(const MemStats& m, float v[CH_COUNT]);
