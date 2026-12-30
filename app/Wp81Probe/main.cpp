// Asks Windows Phone 8.1 the one question a port of Megler depends on: may an app make memory executable and run it?
// Writes each way tried to probe.txt in the app's local folder, line by line, so a crash still leaves what came before;
// the message box is only a convenience.
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <winrt/base.h>
#include <winrt/Windows.ApplicationModel.Activation.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.ApplicationModel.Core.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Popups.h>

using namespace winrt;
using namespace winrt::Windows::ApplicationModel::Core;
using namespace winrt::Windows::UI::Core;

namespace {

constexpr SIZE_T kPage = 4096;
const unsigned short kCode[] = {0x202a, 0x4770}; // Thumb: movs r0, #42 ; bx lr

std::wstring gReport;
HANDLE gLog = INVALID_HANDLE_VALUE;
void say(const wchar_t* what, const wchar_t* result, DWORD code) {
    wchar_t line[256];
    swprintf_s(line, L"%s: %s (%lu / 0x%08lX)\n", what, result, code, code);
    gReport += line;
    if (gLog == INVALID_HANDLE_VALUE) return;
    DWORD n = 0;
    WriteFile(gLog, line, DWORD(wcslen(line) * sizeof(wchar_t)), &n, nullptr);
    FlushFileBuffers(gLog);
}

// No C++ objects here: __try does not go with unwinding.
bool call(void* at, int* value, DWORD* fault) {
    __try {
        *value = reinterpret_cast<int (*)()>(reinterpret_cast<ULONG_PTR>(at) | 1)();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *fault = GetExceptionCode();
        return false;
    }
}

void run(const wchar_t* what, void* at) {
    int value = 0;
    DWORD fault = 0;
    FlushInstructionCache(GetCurrentProcess(), at, sizeof(kCode));
    if (!call(at, &value, &fault)) say(what, L"FAULT when run", fault);
    else say(what, value == 42 ? L"OK, code ran" : L"ran, WRONG value", DWORD(value));
}

void protectRx() {
    const wchar_t* what = L"1 VirtualAlloc RW, VirtualProtect RX";
    void* p = VirtualAlloc(nullptr, kPage, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!p) return say(what, L"alloc refused", GetLastError());
    memcpy(p, kCode, sizeof(kCode));
    DWORD old = 0;
    if (!VirtualProtect(p, kPage, PAGE_EXECUTE_READ, &old)) say(what, L"protect REFUSED", GetLastError());
    else run(what, p);
    VirtualFree(p, 0, MEM_RELEASE);
}

void allocRwx() {
    const wchar_t* what = L"2 VirtualAlloc RWX";
    void* p = VirtualAlloc(nullptr, kPage, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!p) return say(what, L"REFUSED", GetLastError());
    memcpy(p, kCode, sizeof(kCode));
    run(what, p);
    VirtualFree(p, 0, MEM_RELEASE);
}

void sectionViews(const wchar_t* what, HANDLE file) {
    HANDLE m = CreateFileMappingW(file, nullptr, PAGE_EXECUTE_READWRITE, 0, kPage, nullptr);
    if (!m) return say(what, L"section REFUSED", GetLastError());
    void* w = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, kPage);
    DWORD e = w ? 0 : GetLastError();
    void* x = w ? MapViewOfFile(m, FILE_MAP_READ | FILE_MAP_EXECUTE, 0, 0, kPage) : nullptr;
    if (w && !x) e = GetLastError();
    if (!w) say(what, L"writable view refused", e);
    else if (!x) say(what, L"executable view REFUSED", e);
    else {
        memcpy(w, kCode, sizeof(kCode));
        run(what, x);
    }
    if (x) UnmapViewOfFile(x);
    if (w) UnmapViewOfFile(w);
    CloseHandle(m);
}

void fileViews(std::wstring const& folder) {
    const wchar_t* what = L"4 file section, RW + RX views";
    HANDLE f = CreateFile2((folder + L"\\code.bin").c_str(), GENERIC_READ | GENERIC_WRITE | GENERIC_EXECUTE, 0, CREATE_ALWAYS, nullptr);
    if (f == INVALID_HANDLE_VALUE) return say(what, L"file refused", GetLastError());
    sectionViews(what, f);
    CloseHandle(f);
}

void probe() {
    std::wstring folder;
    try {
        folder = Windows::Storage::ApplicationData::Current().LocalFolder().Path().c_str();
    } catch (hresult_error const& e) {
        say(L"LocalFolder", L"failed", DWORD(e.code().value));
    }
    if (!folder.empty()) gLog = CreateFile2((folder + L"\\probe.txt").c_str(), GENERIC_WRITE, FILE_SHARE_READ, CREATE_ALWAYS, nullptr);
    say(L"0 started", L"", 0);
    protectRx();
    allocRwx();
    sectionViews(L"3 memory section, RW + RX views", INVALID_HANDLE_VALUE);
    if (!folder.empty()) fileViews(folder);
    try {
        say(L"App memory limit, MB", L"", DWORD(Windows::System::MemoryManager::AppMemoryUsageLimit() >> 20));
    } catch (hresult_error const& e) {
        say(L"App memory limit", L"failed", DWORD(e.code().value));
    }
    say(L"9 finished", L"", 0);
    if (gLog != INVALID_HANDLE_VALUE) CloseHandle(gLog);
    gLog = INVALID_HANDLE_VALUE;
}

struct View : implements<View, IFrameworkViewSource, IFrameworkView> {
    IFrameworkView CreateView() { return *this; }
    void Initialize(CoreApplicationView const& view) {
        view.Activated([](auto&&, auto&&) { CoreWindow::GetForCurrentThread().Activate(); });
    }
    void SetWindow(CoreWindow const&) {}
    void Load(hstring const&) {}
    void Run() {
        CoreWindow window = CoreWindow::GetForCurrentThread();
        window.Activate();
        probe();
        try {
            Windows::UI::Popups::MessageDialog(gReport, L"Megler WP8.1 probe").ShowAsync();
        } catch (hresult_error const&) {
        }
        window.Dispatcher().ProcessEvents(CoreProcessEventsOption::ProcessUntilQuit);
    }
    void Uninitialize() {}
};

} // namespace

int __stdcall wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    init_apartment(apartment_type::multi_threaded);
    CoreApplication::Run(make<View>());
    return 0;
}
