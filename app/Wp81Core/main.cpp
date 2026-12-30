// Megler's core on Windows Phone 8.1, without the shell: runs the core's own tests (megler_selftest) and keeps what they
// say in the app's local folder, to be read back over the cable. groups.txt in the package names the groups to run
// (MG_TESTS_ONLY, core/tests/mg_tests.c); none named, all of them. "probe" among them runs megler_probe first.
// Where nothing is said for 20 seconds, what every thread is at is said once (megler_say_stacks).
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <winrt/base.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.ApplicationModel.Activation.h>
#include <winrt/Windows.ApplicationModel.Core.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.UI.Core.h>

#include "../../core/include/megler.h"

// The static C runtime has it; its headers leave it out for apps.
extern "C" int __cdecl _putenv(const char*);

using namespace winrt;
using namespace winrt::Windows::ApplicationModel::Core;
using namespace winrt::Windows::UI::Core;

namespace {

std::wstring gLogPath;
volatile ULONGLONG gSaid;
SRWLOCK gLogLock = SRWLOCK_INIT;

void put(const char* text) {
    gSaid = GetTickCount64();
    AcquireSRWLockExclusive(&gLogLock);
    std::string line = std::string(text) + "\n";
    // (Opened for each line: the cable's reader is refused a file that somebody has open to be written, and the reverse.)
    for (int i = 0; i < 200 && !gLogPath.empty(); i++) {
        HANDLE f = CreateFile2(gLogPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, OPEN_ALWAYS, nullptr);
        if (f == INVALID_HANDLE_VALUE) {
            Sleep(5);
            continue;
        }
        DWORD n = 0;
        WriteFile(f, line.data(), DWORD(line.size()), &n, nullptr);
        CloseHandle(f);
        break;
    }
    ReleaseSRWLockExclusive(&gLogLock);
}

void onLog(int level, const char* line, void*) {
    if (level >= MEGLER_LOG_INFO) put((std::string("log ") + char('0' + level) + ": " + line).c_str());
}
void onTest(const char* line, void*) { put(line); }

std::string groups(std::string const& package) {
    std::string all;
    FILE* f = nullptr;
    if (fopen_s(&f, (package + "\\groups.txt").c_str(), "rb") || !f) return all;
    char b[4096];
    size_t n = fread(b, 1, sizeof(b), f);
    fclose(f);
    for (size_t i = 0; i < n; i++)
        if (b[i] > ' ') all += b[i];
    return all;
}

void work() {
    init_apartment(apartment_type::multi_threaded);
    static std::string data, package;
    try {
        data = to_string(Windows::Storage::ApplicationData::Current().LocalFolder().Path());
        package = to_string(Windows::ApplicationModel::Package::Current().InstalledLocation().Path());
    } catch (hresult_error const&) {
    }
    if (data.empty()) return;
    gLogPath = std::wstring(to_hstring(data)) + L"\\core.log";
    DeleteFileW(gLogPath.c_str());
    put(("started; package " + package).c_str());
    std::string only = groups(package);
    if (!only.empty()) _putenv(("MG_TESTS_ONLY=" + only).c_str());
    _putenv("MG_TESTS_TIMES=1");
    megler_config config = {};
    config.data_dir = data.c_str();
    config.package_dir = package.c_str();
    config.log = &onLog;
    bool runs = megler_init(&config);
    char line[128];
    sprintf_s(line, "megler_init: %s, version %s", runs ? "guest code can run" : "guest code CANNOT run", megler_version());
    put(line);
    if (("," + only + ",").find(",probe,") != std::string::npos) megler_probe(&onTest, nullptr);
    std::thread([] {
        while (GetTickCount64() - gSaid < 20000) Sleep(1000);
        put("QUIET for 20 s: the threads");
        megler_say_stacks();
    }).detach();
    int failed = megler_selftest(&onTest, nullptr);
    sprintf_s(line, "SELFTEST ENDED: %d failed", failed);
    put(line);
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
        std::thread(work).detach();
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
