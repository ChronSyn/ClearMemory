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
double MemClear(const bool ops[STEP_COUNT], DWORD minStepMs, StepCallback cb, void* ctx, MemStats* after);
