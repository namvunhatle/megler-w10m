// Megler's core on Windows Phone 8.1, without the shell: runs the core's own tests (megler_selftest) and keeps what they
// say in the app's local folder, to be read back over the cable. groups.txt in the package names the groups to run
// (MG_TESTS_ONLY, core/tests/mg_tests.c); none named, all of them. "probe" among them runs megler_probe first.
// app.txt in the package names an APK there: that app is run on the screen in place of the tests, with touch and Back.
// Where nothing is said for 20 seconds, what every thread is at is said once (megler_say_stacks).
#include <windows.h>
#include <unknwn.h>
#include <d3d11.h>
#include <dxgi1_2.h>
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
#include <winrt/Windows.Graphics.Display.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Input.h>

#include "../../core/include/megler.h"
#include "player/GfxHost.h"

// The static C runtime has it; its headers leave it out for apps.
extern "C" int __cdecl _putenv(const char*);
// core/src/ndk/mg_egl.c: the app's window surface, made on the window's own thread.
extern "C" void* (*mg_wp81_window_surface)(void* create, void* display, void* config);

using namespace winrt;
using namespace winrt::Windows::ApplicationModel::Core;
using namespace winrt::Windows::UI::Core;

namespace {

std::wstring gLogPath;
volatile ULONGLONG gSaid;
SRWLOCK gLogLock = SRWLOCK_INIT;
agile_ref<CoreWindow> gWindow;
CoreDispatcher gDispatcher{nullptr};
int gWidth, gHeight;     // the screen's pixels
float gScale = 1;        // to a window unit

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

std::string groups(std::string const& package, const char* file = "\\groups.txt") {
    std::string all;
    FILE* f = nullptr;
    if (fopen_s(&f, (package + file).c_str(), "rb") || !f) return all;
    char b[4096];
    size_t n = fread(b, 1, sizeof(b), f);
    fclose(f);
    for (size_t i = 0; i < n; i++)
        if (b[i] > ' ') all += b[i];
    return all;
}

/// Done on the window's own thread, and waited for.
template <class F> void onWindow(F work) {
    HANDLE done = CreateEventExW(nullptr, nullptr, 0, EVENT_ALL_ACCESS);
    gDispatcher.RunAsync(CoreDispatcherPriority::High, [&] {
        work(gWindow.get());
        SetEvent(done);
    });
    WaitForSingleObjectEx(done, INFINITE, FALSE);
    CloseHandle(done);
}

void* windowSurface(void* create, void* display, void* config) {
    void* made = nullptr;
    onWindow([&](CoreWindow const& window) {
        made = reinterpret_cast<void* (*)(void*, void*, void*, const int*)>(create)(display, config, get_unknown(window), nullptr);
    });
    char line[80];
    sprintf_s(line, "window surface: %p", made);
    put(line);
    return made;
}

// A Java app's window: its pictures come drawn in memory (megler_window_host.present_pixels), and go to a swap chain of the
// window by way of a texture that keeps the last one, for a picture of which only a part is new.
struct Pictures {
    com_ptr<ID3D11Device> device;
    com_ptr<ID3D11DeviceContext> context;
    com_ptr<IDXGISwapChain1> chain;
    com_ptr<ID3D11Texture2D> last, back;
    int width = 0, height = 0, shown = 0;

    static void check(const char* what, HRESULT hr) {
        if (SUCCEEDED(hr)) return;
        char line[120];
        sprintf_s(line, "pictures: %s failed, %08x", what, unsigned(hr));
        put(line);
        throw_hresult(hr);
    }
    void make(int w, int h) {
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0, D3D_FEATURE_LEVEL_9_3};
        *this = {};
        check("D3D11CreateDevice", D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 3,
                                                     D3D11_SDK_VERSION, device.put(), nullptr, context.put()));
        com_ptr<IDXGIAdapter> adapter;
        check("GetAdapter", device.as<IDXGIDevice>()->GetAdapter(adapter.put()));
        com_ptr<IDXGIFactory2> factory;
        check("GetParent", adapter->GetParent(__uuidof(IDXGIFactory2), factory.put_void()));
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = w, desc.Height = h;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        HRESULT hr = E_FAIL;
        onWindow([&](CoreWindow const& window) {
            hr = factory->CreateSwapChainForCoreWindow(device.get(), get_unknown(window), &desc, nullptr, chain.put());
        });
        check("CreateSwapChainForCoreWindow", hr);
        check("GetBuffer", chain->GetBuffer(0, __uuidof(ID3D11Texture2D), back.put_void()));
        D3D11_TEXTURE2D_DESC t{};
        t.Width = w, t.Height = h, t.MipLevels = 1, t.ArraySize = 1;
        t.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        t.SampleDesc.Count = 1;
        t.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        check("CreateTexture2D", device->CreateTexture2D(&t, nullptr, last.put()));
        width = w, height = h;
        put("pictures: the window's swap chain is made");
    }
    void show(const void* pixels, int w, int h, int stride, int x, int y, int pw, int ph) {
        const bool fresh = !chain || w != width || h != height;
        if (fresh) make(w, h), x = y = 0, pw = w, ph = h;
        const D3D11_BOX box{UINT(x), UINT(y), 0, UINT(x + pw), UINT(y + ph), 1};
        context->UpdateSubresource(last.get(), 0, &box, static_cast<const uint8_t*>(pixels) + size_t(y) * stride + size_t(x) * 4, stride, 0);
        context->CopyResource(back.get(), last.get());
        const HRESULT hr = chain->Present(1, 0);
        if (++shown <= 3 || shown % 100 == 0 || FAILED(hr)) {
            char line[120];
            sprintf_s(line, "picture %d: %dx%d, its part %d,%d %dx%d, Present %08x", shown, w, h, x, y, pw, ph, unsigned(hr));
            put(line);
        }
        // (The first is kept as a file too, and then one a second at most: to be looked at over the cable.)
        static ULONGLONG kept = 0;
        const ULONGLONG now = GetTickCount64();
        if (shown == 1 || now - kept >= 1000) kept = now, keep(pixels, w, h, stride);
    }
    static void keep(const void* pixels, int w, int h, int stride) {
        const std::wstring path = gLogPath.substr(0, gLogPath.rfind(L'\\')) + L"\\picture.raw";
        HANDLE f = CreateFile2(path.c_str(), GENERIC_WRITE, 0, CREATE_ALWAYS, nullptr);
        if (f == INVALID_HANDLE_VALUE) return;
        DWORD n = 0;
        const int32_t head[] = {w, h};
        WriteFile(f, head, 8, &n, nullptr);
        for (int y = 0; y < h; y++) WriteFile(f, static_cast<const uint8_t*>(pixels) + size_t(y) * stride, w * 4, &n, nullptr);
        CloseHandle(f);
    }
} gPictures;

void presentPart(void*, const void* pixels, int w, int h, int stride, int x, int y, int pw, int ph) {
    try {
        gPictures.show(pixels, w, h, stride, x, y, pw, ph);
    } catch (hresult_error const&) {
    }
}
void presentPixels(void* user, const void* pixels, int w, int h, int stride) { presentPart(user, pixels, w, h, stride, 0, 0, w, h); }

void onExit(void*, int status, const char* reason) {
    char line[400];
    sprintf_s(line, "APP ENDED: status %d, %.300s", status, reason ? reason : "no reason");
    put(line);
}

void runApp(std::string const& apk, std::string const& package) {
    static std::string path;
    path = apk;
    mg_wp81_window_surface = &windowSurface;
    megler_run_config run = {};
    run.apk_path = path.c_str();
    run.width = gWidth;
    run.height = gHeight;
    run.density_dpi = gWidth * 160 / 360;
    run.on_exit = &onExit;
    auto& gfx = megler::app::GfxHost::shared();
    gfx.setLog([](const char* line, void*) { put((std::string("gfx: ") + line).c_str()); }, nullptr);
    gfx.setFontFolder((std::wstring(to_hstring(package)) + L"\\android\\fonts").c_str());
    run.gfx = gfx.callbacks();
    run.window.present_pixels = &presentPixels;
    run.window.present_pixels_part = &presentPart;
    char line[500];
    const bool started = megler_run(&run);
    sprintf_s(line, "megler_run %s at %dx%d: %s", apk.c_str(), gWidth, gHeight, started ? "started" : megler_last_error());
    put(line);
    uint32_t before = 0;
    for (int i = 0; started && megler_running(); i++) {
        Sleep(1000);
        const uint32_t now = megler_frames();
        if (i < 10 || i % 10 == 0) {
            sprintf_s(line, "frames: %u, %u in this second", unsigned(now), unsigned(now - before));
            put(line);
        }
        before = now;
    }
}

/// Which of the phone's own folders an app may look into for APKs: said in the log, of the files only how many and the APKs.
void findApks() {
    for (const wchar_t* folder : {L"C:\\Data\\Users\\Public\\Downloads", L"C:\\Data\\Users\\Public\\Documents", L"C:\\Data\\Users\\Public",
                                  L"D:"}) {
        WIN32_FIND_DATAW found;
        const std::wstring all = std::wstring(folder) + L"\\*";
        HANDLE h = FindFirstFileExW(all.c_str(), FindExInfoBasic, &found, FindExSearchNameMatch, nullptr, 0);
        const DWORD error = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
        int n = 0;
        std::string apks;
        if (!error) {
            do {
                const std::wstring name = found.cFileName;
                n++;
                if (name.size() > 4 && !_wcsicmp(name.c_str() + name.size() - 4, L".apk")) {
                    HANDLE f = CreateFile2((std::wstring(folder) + L"\\" + name).c_str(), GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, nullptr);
                    apks += " " + to_string(name) + (f == INVALID_HANDLE_VALUE ? " (not readable: " + std::to_string(GetLastError()) + ")" : " (readable)");
                    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
                }
            } while (FindNextFileW(h, &found));
            FindClose(h);
        }
        put(("folder " + to_string(folder) + ": error " + std::to_string(error) + ", " + std::to_string(n) + " entries; APKs:" + apks).c_str());
    }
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
    findApks();
    const std::string app = groups(package, "\\app.txt");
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
    if (!app.empty()) return runApp(package + "\\" + app, package);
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
    void SetWindow(CoreWindow const& window) {
        gWindow = window;
        gDispatcher = window.Dispatcher();
        const auto touch = [](int phase) {
            return [phase](auto&&, PointerEventArgs const& e) {
                const auto p = e.CurrentPoint();
                if (megler_running()) megler_touch(phase, int(p.PointerId()), p.Position().X * gScale, p.Position().Y * gScale);
            };
        };
        window.PointerPressed(touch(0));
        window.PointerMoved([move = touch(1)](auto&& s, PointerEventArgs const& e) { if (e.CurrentPoint().IsInContact()) move(s, e); });
        window.PointerReleased(touch(2));
        gDispatcher.AcceleratorKeyActivated([](auto&&, AcceleratorKeyEventArgs const& e) {
            if (e.VirtualKey() != Windows::System::VirtualKey::GoBack || !megler_running()) return;
            if (e.EventType() == CoreAcceleratorKeyEventType::KeyDown) megler_key(4, true);
            if (e.EventType() == CoreAcceleratorKeyEventType::KeyUp) megler_key(4, false);
            e.Handled(true);
        });
    }
    void Load(hstring const&) {}
    void Run() {
        CoreWindow window = CoreWindow::GetForCurrentThread();
        window.Activate();
        // (DisplayInformation is refused a native XAP; this is Windows Phone 8's.)
        try {
            gScale = int(Windows::Graphics::Display::DisplayProperties::ResolutionScale()) / 100.f;
        } catch (hresult_error const&) {
        }
        gWidth = int(window.Bounds().Width * gScale + 0.5f), gHeight = int(window.Bounds().Height * gScale + 0.5f);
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
