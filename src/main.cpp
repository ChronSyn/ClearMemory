// Entry point: single instance, elevation and command-line handling.
#include "app.h"
#include "util.h"
#include "system.h"
#include "settings.h"
#include <shellapi.h>
#include <objbase.h>
#include <shobjidl.h>
#include <commctrl.h>
#include <string.h>

namespace {

struct Args {
    bool autostart, show, clear, togglePause, noElevate, accepted;
    DWORD waitPid;
};

void ParseArgs(Args* a) {
    ZeroMemory(a, sizeof(*a));
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return;
    for (int i = 1; i < argc; i++) {
        const wchar_t* s = argv[i];
        if (!lstrcmpiW(s, L"--autostart")) a->autostart = true;
        else if (!lstrcmpiW(s, L"--show")) a->show = true;
        else if (!lstrcmpiW(s, L"--clear")) a->clear = true;
        else if (!lstrcmpiW(s, L"--toggle-pause")) a->togglePause = true;
        else if (!lstrcmpiW(s, L"--no-elevate")) a->noElevate = true;
        else if (!lstrcmpiW(s, L"--accepted")) a->accepted = true;
        else if (!lstrcmpiW(s, L"--wait") && i + 1 < argc) {
            DWORD v = 0;
            for (const wchar_t* p = argv[++i]; *p >= L'0' && *p <= L'9'; p++) v = v * 10 + (DWORD)(*p - L'0');
            a->waitPid = v;
        }
    }
    LocalFree(argv);
}

void SetAppId() {
    typedef HRESULT (WINAPI *PFN_SetAppId)(PCWSTR);
    PFN_SetAppId f = (PFN_SetAppId)(void*)GetProcAddress(GetModuleHandleW(L"shell32.dll"), "SetCurrentProcessExplicitAppUserModelID");
    if (f) f(APP_AUMID);
}

// Jump list tasks on the taskbar button: Clear now, Pause/resume.
const PROPERTYKEY kPKEY_Title = { { 0xF29F85E0, 0x4FF9, 0x1068, { 0xAB, 0x91, 0x08, 0x00, 0x2B, 0x27, 0xB3, 0xD9 } }, 2 };

IShellLinkW* MakeTask(const wchar_t* exe, const wchar_t* args, const wchar_t* title) {
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&link))) return nullptr;
    link->SetPath(exe);
    link->SetArguments(args);
    link->SetIconLocation(exe, 0);
    IPropertyStore* ps = nullptr;
    if (SUCCEEDED(link->QueryInterface(IID_IPropertyStore, (void**)&ps))) {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        size_t n = ((size_t)lstrlenW(title) + 1) * sizeof(wchar_t);
        pv.vt = VT_LPWSTR;
        pv.pwszVal = (LPWSTR)CoTaskMemAlloc(n);
        if (pv.pwszVal) {
            memcpy(pv.pwszVal, title, n);
            ps->SetValue(kPKEY_Title, pv);
            ps->Commit();
        }
        PropVariantClear(&pv);
        ps->Release();
    }
    return link;
}

void SetupJumpList() {
    ICustomDestinationList* list = nullptr;
    if (FAILED(CoCreateInstance(CLSID_DestinationList, nullptr, CLSCTX_INPROC_SERVER, IID_ICustomDestinationList, (void**)&list))) return;
    list->SetAppID(APP_AUMID);
    UINT minSlots = 0;
    IObjectArray* removed = nullptr;
    if (SUCCEEDED(list->BeginList(&minSlots, IID_IObjectArray, (void**)&removed))) {
        IObjectCollection* tasks = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_EnumerableObjectCollection, nullptr, CLSCTX_INPROC_SERVER, IID_IObjectCollection, (void**)&tasks))) {
            wchar_t exe[MAX_PATH];
            GetExePath(exe, MAX_PATH);
            IShellLinkW* a = MakeTask(exe, L"--clear", L"Clear now");
            IShellLinkW* b = MakeTask(exe, L"--toggle-pause", L"Pause or resume automatic clearing");
            if (a) { tasks->AddObject(a); a->Release(); }
            if (b) { tasks->AddObject(b); b->Release(); }
            IObjectArray* arr = nullptr;
            if (SUCCEEDED(tasks->QueryInterface(IID_IObjectArray, (void**)&arr))) {
                list->AddUserTasks(arr);
                arr->Release();
            }
            tasks->Release();
        }
        list->CommitList();
        if (removed) removed->Release();
    }
    list->Release();
}

bool ForwardToRunningInstance(const Args& a) {
    HWND other = nullptr;
    for (int i = 0; i < 20 && !other; i++) {
        other = FindWindowW(APP_CORE_CLASS, nullptr);
        if (!other) Sleep(100);
    }
    if (!other) return false;
    if (a.autostart) return true; // already running; nothing to do
    UINT msg = RegisterWindowMessageW(APP_ACTIVATE_MSG);
    WPARAM cmd = a.clear ? CMD_CLEAR : a.togglePause ? CMD_TOGGLE_PAUSE : CMD_SHOW;
    DWORD pid = 0;
    GetWindowThreadProcessId(other, &pid);
    AllowSetForegroundWindow(pid ? pid : ASFW_ANY);
    PostMessageW(other, msg, cmd, 0);
    return true;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int showCmd) {
    g.hInst = hInst;
    Args a;
    ParseArgs(&a);

    if (a.waitPid) {
        HANDLE p = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, a.waitPid);
        if (p) {
            // Restarted by a copy of this exe where the disclaimer was already accepted: carry it over.
            if (a.accepted) {
                wchar_t img[MAX_PATH], self[MAX_PATH];
                DWORD n = MAX_PATH;
                GetExePath(self, MAX_PATH);
                if (QueryFullProcessImageNameW(p, 0, img, &n) && StrIEq(img, self)) {
                    wchar_t name[96];
                    Fmt(name, 96, APP_HANDOFF_EVENT, a.waitPid);
                    HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, name);
                    if (e) { g.agreed = true; SetEvent(e); CloseHandle(e); }
                }
            }
            WaitForSingleObject(p, 15000);
            CloseHandle(p);
        }
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, APP_MUTEX_NAME);
    DWORD err = GetLastError();
    if (!mutex || err == ERROR_ALREADY_EXISTS || err == ERROR_ACCESS_DENIED) {
        ForwardToRunningInstance(a);
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    // Started by hand without admin rights: elevate straight away, ask first, or stay as is (Settings).
    bool askElevate = false;
    if (!a.autostart && !a.noElevate && !a.waitPid && !IsProcessElevated()) {
        Settings s;
        SettingsLoad(&s);
        if (s.elevateMode == ELEVATE_ALWAYS) {
            wchar_t args[96];
            Fmt(args, 96, L"--wait %lu --show%s", GetCurrentProcessId(), a.clear ? L" --clear" : L"");
            if (RelaunchElevated(args)) {
                CloseHandle(mutex);
                return 0;
            }
        } else if (s.elevateMode == ELEVATE_ASK) {
            askElevate = true;
        }
    }
    g.askElevateOnShow = askElevate;

    SetAppId();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);
    SetupJumpList();

    bool showWindow = !a.autostart || a.show;
    if (!CoreInit(showCmd, showWindow)) {
        CoUninitialize();
        CloseHandle(mutex);
        return 1;
    }
    if (a.clear) StartClear(SRC_MANUAL, false);
    if (a.togglePause) SetPaused(!g.set.paused);
    // Nothing else is loaded until the window opens; trim the start-up working set.
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CoreShutdown();
    CoUninitialize();
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return 0;
}
