// What Windows Phone 8.1 lets a native XAP show, in two ways named by mode.txt in the package:
//   gles  OpenGL ES 2 through ANGLE's libEGL.dll and libGLESv2.dll (put into the package beside it) on the app's CoreWindow
//   xaml  Windows.UI.Xaml, which Megler's own screens are made of
// Each step is said in screen.log in the app's local folder.
#include <windows.h>
#include <d3d11.h>
#include <cmath>
#include <cstdio>
#include <string>
#include <winrt/base.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.ApplicationModel.Activation.h>
#include <winrt/Windows.ApplicationModel.Core.h>
#include <winrt/Windows.ApplicationModel.Resources.Core.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Input.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.Xaml.Interop.h>
#include <winrt/Windows.UI.Xaml.Markup.h>
#include <winrt/Windows.UI.Xaml.Media.h>

extern "C" __declspec(dllimport) HMODULE WINAPI LoadPackagedLibrary(LPCWSTR, DWORD);

using namespace winrt;
using namespace winrt::Windows::ApplicationModel::Core;
using namespace winrt::Windows::UI::Core;
namespace WX = winrt::Windows::UI::Xaml;

namespace {

std::wstring gLog;
std::string gEarly;  // said before the local folder could be asked for: Windows Phone 8.1 answers once the app runs

void say(const char* format, ...) {
    char line[600];
    va_list ap;
    va_start(ap, format);
    int n = vsnprintf(line, sizeof(line) - 2, format, ap);
    va_end(ap);
    if (n < 0 || n > int(sizeof(line)) - 2) n = int(strlen(line));
    line[n++] = '\n';
    if (gLog.empty()) {
        gEarly.append(line, size_t(n));
        return;
    }
    for (int i = 0; i < 100 && !gLog.empty(); i++) {
        HANDLE f = CreateFile2(gLog.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, OPEN_ALWAYS, nullptr);
        if (f == INVALID_HANDLE_VALUE) {
            Sleep(5);
            continue;
        }
        DWORD wrote = 0;
        WriteFile(f, line, DWORD(n), &wrote, nullptr);
        CloseHandle(f);
        return;
    }
}

void openLog() {
    if (!gLog.empty()) return;
    try {
        gLog = std::wstring(Windows::Storage::ApplicationData::Current().LocalFolder().Path()) + L"\\screen.log";
        DeleteFileW(gLog.c_str());
        std::string early;
        early.swap(gEarly);
        if (!early.empty()) say("%s(the log opens)", early.c_str());
    } catch (hresult_error const& e) {
        say("no local folder yet: 0x%08x", unsigned(e.code().value));
    }
}

// Every exception the process meets, first chance, with the module it was met in: the last one said tells why it ended.
LONG CALLBACK onException(EXCEPTION_POINTERS* e) {
    static volatile LONG said;
    if (InterlockedIncrement(&said) > 60) return EXCEPTION_CONTINUE_SEARCH;
    auto name = [](void* at, char* out) {
        HMODULE m = nullptr;
        wchar_t file[MAX_PATH] = L"?";
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(at), &m)) GetModuleFileNameW(m, file, MAX_PATH);
        const wchar_t* base = wcsrchr(file, L'\\');
        sprintf_s(out, 120, "%ls+0x%x", base ? base + 1 : file, unsigned(reinterpret_cast<char*>(at) - reinterpret_cast<char*>(m)));
    };
    char at[120], from[120];
    const EXCEPTION_RECORD* x = e->ExceptionRecord;
    name(x->ExceptionAddress, at);
    name(reinterpret_cast<void*>(e->ContextRecord->Lr), from);
    say("exception 0x%08lx at %s, called from %s, with 0x%lx 0x%lx", x->ExceptionCode, at, from,
        x->NumberParameters > 0 ? ULONG(x->ExceptionInformation[0]) : 0, x->NumberParameters > 1 ? ULONG(x->ExceptionInformation[1]) : 0);
    if (x->ExceptionCode == 0xE06D7363 && x->NumberParameters >= 3 && x->ExceptionInformation[1]) {
        const ULONG* o = reinterpret_cast<const ULONG*>(x->ExceptionInformation[1]);
        say("  thrown: 0x%lx 0x%lx 0x%lx 0x%lx", o[0], o[1], o[2], o[3]);
    }
    // The return addresses the stack holds: each odd word that points behind a BL or BLX of a module's code.
    const ULONG* sp = reinterpret_cast<const ULONG*>(e->ContextRecord->Sp);
    MEMORY_BASIC_INFORMATION stack{}, code{};
    if (!VirtualQuery(sp, &stack, sizeof(stack))) return EXCEPTION_CONTINUE_SEARCH;
    const ULONG* end = reinterpret_cast<const ULONG*>(static_cast<char*>(stack.BaseAddress) + stack.RegionSize);
    std::string line;
    int found = 0;
    for (; sp < end && found < 45; sp++) {
        if (!(*sp & 1) || *sp < 0x10000) continue;
        char* to = reinterpret_cast<char*>(*sp - 1);
        if (!VirtualQuery(to - 4, &code, sizeof(code)) || code.State != MEM_COMMIT || code.Type != MEM_IMAGE || !(code.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) continue;
        const USHORT a = reinterpret_cast<USHORT*>(to)[-2], b = reinterpret_cast<USHORT*>(to)[-1];
        if (!((a & 0xF800) == 0xF000 && (b & 0xC000) == 0xC000) && (b & 0xFF87) != 0x4780) continue;
        name(to, at);
        line += std::string(" ") + at;
        if (++found % 6 == 0) {
            say("  stack:%s", line.c_str());
            line.clear();
        }
    }
    if (!line.empty()) say("  stack:%s", line.c_str());
    return EXCEPTION_CONTINUE_SEARCH;
}

DWORD WINAPI alive(void*) {
    for (int i = 1; i <= 8; i++) {
        Sleep(1000);
        openLog();
        say("alive %d s", i);
    }
    return 0;
}

void* symbol(HMODULE lib, const char* name) {
    void* p = reinterpret_cast<void*>(GetProcAddress(lib, name));
    if (!p) say("no %s", name);
    return p;
}
#define SYM(lib, result, name, ...) auto name = reinterpret_cast<result(__stdcall*)(__VA_ARGS__)>(symbol(lib, #name))

void deviceLevel() {
    ID3D11Device* device = nullptr;
    D3D_FEATURE_LEVEL got = {};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device, &got, nullptr);
    say("Direct3D 11 device: 0x%08lx, feature level 0x%x", hr, unsigned(got));
    if (device) device->Release();
}

struct GlesView : implements<GlesView, IFrameworkViewSource, IFrameworkView> {
    bool closed = false;
    int touches = 0;
    IFrameworkView CreateView() { return *this; }
    void Initialize(CoreApplicationView const& view) {
        view.Activated([](auto&&, auto&&) { CoreWindow::GetForCurrentThread().Activate(); });
    }
    void SetWindow(CoreWindow const& window) {
        window.Closed([this](auto&&, auto&&) { closed = true; });
        window.PointerPressed([this](auto&&, PointerEventArgs const& e) {
            auto p = e.CurrentPoint().Position();
            say("touch %d at %.0f, %.0f", ++touches, p.X, p.Y);
        });
    }
    void Load(hstring const&) {}
    void Uninitialize() {}
    void Run() {
        CoreWindow window = CoreWindow::GetForCurrentThread();
        window.Activate();
        openLog();
        deviceLevel();
        if (!draw(window)) say("NOT DRAWN");
        while (!closed) window.Dispatcher().ProcessEvents(CoreProcessEventsOption::ProcessOneAndAllPending);
    }
    bool draw(CoreWindow const& window) {
        SetLastError(0);
        HMODULE gl = LoadPackagedLibrary(L"libGLESv2.dll", 0);
        say("libGLESv2.dll: %p (error %lu)", gl, GetLastError());
        HMODULE egl = gl ? LoadPackagedLibrary(L"libEGL.dll", 0) : nullptr;
        say("libEGL.dll: %p (error %lu)", egl, GetLastError());
        if (!egl) return false;
        SYM(egl, void*, eglGetProcAddress, const char*);
        SYM(egl, unsigned, eglInitialize, void*, int*, int*);
        SYM(egl, unsigned, eglChooseConfig, void*, const int*, void**, int, int*);
        SYM(egl, void*, eglCreateContext, void*, void*, void*, const int*);
        SYM(egl, void*, eglCreateWindowSurface, void*, void*, void*, const int*);
        SYM(egl, unsigned, eglMakeCurrent, void*, void*, void*, void*);
        SYM(egl, unsigned, eglQuerySurface, void*, void*, int, int*);
        SYM(egl, unsigned, eglSwapBuffers, void*, void*);
        SYM(egl, int, eglGetError);
        auto platform = reinterpret_cast<void*(__stdcall*)(unsigned, void*, const int*)>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
        if (!platform) return say("no eglGetPlatformDisplayEXT"), false;
        // ANGLE's platform, its type Direct3D 11, trimmed when suspended; then the same held to feature level 9_3; then WARP.
        const int full[] = {0x3203, 0x3208, 0x320F, 1, 0x3038};
        const int nine[] = {0x3203, 0x3208, 0x3204, 9, 0x3205, 3, 0x320F, 1, 0x3038};
        const int warp[] = {0x3203, 0x3208, 0x3209, 0x320B, 0x320F, 1, 0x3038};
        const int* tries[] = {full, nine, warp};
        void *display = nullptr, *config = nullptr;
        int major = 0, minor = 0, count = 0;
        for (int i = 0; i < 3; i++) {
            void* d = platform(0x3202, nullptr, tries[i]);
            bool ok = d && eglInitialize(d, &major, &minor);
            say("display %d: %s, EGL %d.%d, error 0x%x", i, ok ? "ok" : "refused", major, minor, eglGetError());
            if (ok) {
                display = d;
                break;
            }
        }
        if (!display) return false;
        const int wanted[] = {0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3021, 8, 0x3025, 24, 0x3040, 4, 0x3038};
        if (!eglChooseConfig(display, wanted, &config, 1, &count) || !count) return say("no config, error 0x%x", eglGetError()), false;
        void *context = nullptr, *surface = nullptr;
        for (int version = 3; version >= 2 && !context; version--) {
            const int attributes[] = {0x3098, version, 0x3038};
            context = eglCreateContext(display, config, nullptr, attributes);
            say("OpenGL ES %d context: %p, error 0x%x", version, context, eglGetError());
        }
        surface = eglCreateWindowSurface(display, config, winrt::get_unknown(window), nullptr);
        say("window surface: %p, error 0x%x", surface, eglGetError());
        if (!context || !surface || !eglMakeCurrent(display, surface, surface, context)) return say("not current, error 0x%x", eglGetError()), false;
        SYM(gl, const char*, glGetString, unsigned);
        SYM(gl, unsigned, glCreateShader, unsigned);
        SYM(gl, void, glShaderSource, unsigned, int, const char* const*, const int*);
        SYM(gl, void, glCompileShader, unsigned);
        SYM(gl, void, glGetShaderiv, unsigned, unsigned, int*);
        SYM(gl, void, glGetShaderInfoLog, unsigned, int, int*, char*);
        SYM(gl, unsigned, glCreateProgram);
        SYM(gl, void, glAttachShader, unsigned, unsigned);
        SYM(gl, void, glBindAttribLocation, unsigned, unsigned, const char*);
        SYM(gl, void, glLinkProgram, unsigned);
        SYM(gl, void, glGetProgramiv, unsigned, unsigned, int*);
        SYM(gl, void, glUseProgram, unsigned);
        SYM(gl, int, glGetUniformLocation, unsigned, const char*);
        SYM(gl, void, glUniform1f, int, float);
        SYM(gl, void, glEnableVertexAttribArray, unsigned);
        SYM(gl, void, glVertexAttribPointer, unsigned, int, unsigned, unsigned char, int, const void*);
        SYM(gl, void, glViewport, int, int, int, int);
        SYM(gl, void, glClearColor, float, float, float, float);
        SYM(gl, void, glClear, unsigned);
        SYM(gl, void, glDrawArrays, unsigned, int, int);
        SYM(gl, void, glReadPixels, int, int, int, int, unsigned, unsigned, void*);
        SYM(gl, unsigned, glGetError);
        say("GL_RENDERER %s; GL_VERSION %s", glGetString(0x1F01), glGetString(0x1F02));
        say("GL_EXTENSIONS %.560s", glGetString(0x1F03));
        const char* vertex = "attribute vec2 p; attribute vec3 c; varying vec3 v; uniform float a;"
                             "void main() { v = c; float s = sin(a), k = cos(a); gl_Position = vec4(p.x * k - p.y * s, (p.x * s + p.y * k) * 0.56, 0.0, 1.0); }";
        const char* pixel = "precision mediump float; varying vec3 v; void main() { gl_FragColor = vec4(v, 1.0); }";
        unsigned program = glCreateProgram();
        for (int i = 0; i < 2; i++) {
            unsigned shader = glCreateShader(i ? 0x8B30 : 0x8B31);
            int ok = 0;
            char why[300] = "";
            glShaderSource(shader, 1, i ? &pixel : &vertex, nullptr);
            glCompileShader(shader);
            glGetShaderiv(shader, 0x8B81, &ok);
            if (!ok) glGetShaderInfoLog(shader, sizeof(why), nullptr, why);
            say("%s shader: %s %s", i ? "pixel" : "vertex", ok ? "ok" : "REFUSED", why);
            glAttachShader(program, shader);
        }
        glBindAttribLocation(program, 0, "p");
        glBindAttribLocation(program, 1, "c");
        glLinkProgram(program);
        int linked = 0, width = 0, height = 0;
        glGetProgramiv(program, 0x8B82, &linked);
        say("program: %s", linked ? "ok" : "NOT LINKED");
        if (!linked) return false;
        const float data[] = {0, 0.8f, 1, 0.2f, 0.2f, -0.7f, -0.4f, 0.2f, 1, 0.2f, 0.7f, -0.4f, 0.2f, 0.4f, 1};
        glUseProgram(program);
        glEnableVertexAttribArray(0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(0, 2, 0x1406, 0, 20, data);
        glVertexAttribPointer(1, 3, 0x1406, 0, 20, data + 2);
        int angle = glGetUniformLocation(program, "a");
        ULONGLONG start = GetTickCount64(), last = start;
        for (unsigned frame = 1, since = 0; !closed; frame++) {
            window.Dispatcher().ProcessEvents(CoreProcessEventsOption::ProcessAllIfPresent);
            eglQuerySurface(display, surface, 0x3057, &width);
            eglQuerySurface(display, surface, 0x3056, &height);
            glViewport(0, 0, width, height);
            touches & 1 ? glClearColor(0.0f, 0.35f, 0.3f, 1) : glClearColor(0.1f, 0.1f, 0.2f, 1);
            glClear(0x4000);
            glUniform1f(angle, float(GetTickCount64() - start) / 1000.0f);
            glDrawArrays(4, 0, 3);
            if (frame == 1) {
                unsigned char middle[4] = {}, corner[4] = {};
                glReadPixels(width / 2, height / 2, 1, 1, 0x1908, 0x1401, middle);
                glReadPixels(2, 2, 1, 1, 0x1908, 0x1401, corner);
                say("first frame %d x %d: middle %d %d %d, corner %d %d %d, GL error 0x%x", width, height, middle[0], middle[1], middle[2], corner[0], corner[1], corner[2], glGetError());
            }
            if (!eglSwapBuffers(display, surface)) return say("swap refused, error 0x%x", eglGetError()), false;
            if (frame == 1) say("FIRST FRAME SHOWN");
            since++;
            ULONGLONG now = GetTickCount64();
            if (now - last >= 5000) {
                say("%.1f frames a second", double(since) * 1000.0 / double(now - last));
                last = now;
                since = 0;
            }
        }
        return true;
    }
};

// A XAP has no package identity to Windows' own functions, and the resource manager XAML starts with asks for one. Its
// questions are said, and the ones left without an answer are answered here, for this process alone: in the import table of
// the DLL that asks.
const wchar_t kFamily[] = L"5B0F3C1E-6D0A-4D0F-9A53-0D1D7A7C8121_a1b2c3d4e5f6g";
const wchar_t kFull[] = L"5B0F3C1E-6D0A-4D0F-9A53-0D1D7A7C8121_0.1.0.0_arm__a1b2c3d4e5f6g";
struct Question {
    const char* name;
    void** slot;
    void* was;
    void* mine;
};
const char* const kAsked[] = {"GetCurrentPackageFullName", "GetCurrentPackageFamilyName", "GetPackagePathByFullName", "GetCurrentPackageId", "GetCurrentPackageInfo",
    "GetStagedPackageOrigin", "PackageIdFromFullName", "PackageFamilyNameFromFullName", "GetCurrentPackageApplicationResourcesContext",
    "GetCurrentPackageResourcesContext", "GetPackageResourcesProperty", "AppXGetOSMaxVersionTested"};
constexpr int kQuestions = int(std::size(kAsked)), kModules = 2;
Question gQuestions[kModules][kQuestions];

bool readable(ULONG at) {
    MEMORY_BASIC_INFORMATION m{};
    return at > 0x10000 && VirtualQuery(reinterpret_cast<void*>(at), &m, sizeof(m)) && m.State == MEM_COMMIT && !(m.Protect & (PAGE_NOACCESS | PAGE_GUARD));
}

void put(void** slot, void* what) {
    DWORD old = 0;
    if (VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old)) {
        *slot = what;
        VirtualProtect(slot, sizeof(*slot), old, &old);
    }
}

LONG text(const wchar_t* what, ULONG length, ULONG out) {
    const UINT32 need = UINT32(wcslen(what)) + 1;
    UINT32& have = *reinterpret_cast<UINT32*>(length);
    const bool fits = have >= need && out;
    have = need;
    if (!fits) return ERROR_INSUFFICIENT_BUFFER;
    wcscpy_s(reinterpret_cast<wchar_t*>(out), need, what);
    return ERROR_SUCCESS;
}

// PACKAGE_INFO (appmodel.h) as 32-bit Windows lays it out.
struct PackageInfo {
    UINT32 reserved, flags;
    const wchar_t *path, *full, *family;
    UINT32 idReserved, architecture;
    USHORT revision, build, minor, major;
    const wchar_t *name, *publisher, *resource, *publisherId;
};
static_assert(sizeof(PackageInfo) == 0x34);

const wchar_t* folder() {
    static wchar_t exe[MAX_PATH];
    if (!exe[0]) {
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        *wcsrchr(exe, L'\\') = 0;
    }
    return exe;
}

LONG packages(ULONG length, ULONG out, ULONG count) {
    if (!readable(length)) return ERROR_INVALID_PARAMETER;
    UINT32& have = *reinterpret_cast<UINT32*>(length);
    const bool fits = have >= sizeof(PackageInfo) && out;
    have = sizeof(PackageInfo);
    if (readable(count)) *reinterpret_cast<UINT32*>(count) = 1;
    if (!fits) return ERROR_INSUFFICIENT_BUFFER;
    *reinterpret_cast<PackageInfo*>(out) = {0, 0, folder(), kFull, kFamily, 0, PROCESSOR_ARCHITECTURE_ARM, 0, 0, 1, 0, L"5B0F3C1E-6D0A-4D0F-9A53-0D1D7A7C8121", L"CN=MeglerWp81", nullptr, L"a1b2c3d4e5f6g"};
    return ERROR_SUCCESS;
}

template <int M, int Q>
LONG WINAPI answer(ULONG a, ULONG b, ULONG c, ULONG d, ULONG e, ULONG f, ULONG g, ULONG h) {
    Question& q = gQuestions[M][Q];
    const UINT32 had = Q <= 1 && readable(a) ? *reinterpret_cast<UINT32*>(a) : Q == 2 && readable(b) ? *reinterpret_cast<UINT32*>(b) : 0;
    LONG got = reinterpret_cast<LONG(WINAPI*)(ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, ULONG, ULONG)>(q.was)(a, b, c, d, e, f, g, h);
    // (A delay-loaded function's first call writes the function itself over this one.)
    if (*q.slot != q.mine) {
        q.was = *q.slot;
        put(q.slot, q.mine);
    }
    const wchar_t* asked = (Q == 2 || (Q >= 5 && Q <= 7)) && readable(a) ? reinterpret_cast<const wchar_t*>(a) : L"";
    const wchar_t* said = L"";
    if (!got && Q <= 1 && readable(b)) said = reinterpret_cast<const wchar_t*>(b);
    if (!got && (Q == 2 || Q == 7) && readable(c)) said = reinterpret_cast<const wchar_t*>(c);
    say("%s asks %s(0x%lx, 0x%lx, 0x%lx, 0x%lx) %ls: 0x%lx %ls", M ? "XAML" : "MRT", q.name, a, b, c, d, asked, got, said);
    if (Q == 3 && readable(a)) {
        PackageInfo all{};
        UINT32 size = sizeof(all), one = 0;
        packages(ULONG(&size), ULONG(&all), ULONG(&one));
        constexpr UINT32 kId = sizeof(PackageInfo) - offsetof(PackageInfo, idReserved);
        got = b && *reinterpret_cast<UINT32*>(a) >= kId ? ERROR_SUCCESS : ERROR_INSUFFICIENT_BUFFER;
        *reinterpret_cast<UINT32*>(a) = kId;
        if (!got) memcpy(reinterpret_cast<void*>(b), &all.idReserved, kId);
        say("  answered here: 0x%lx", got);
    }
    if (Q == 4) {
        got = packages(b, c, d);
        say("  answered here: 0x%lx, one package at %ls", got, folder());
    }
    if (got && got != ERROR_INSUFFICIENT_BUFFER) {
        LONG now = got;
        if (Q <= 1 && readable(a)) {
            *reinterpret_cast<UINT32*>(a) = had;
            now = text(Q ? kFamily : kFull, a, b);
        } else if (Q == 2 && readable(b)) {
            *reinterpret_cast<UINT32*>(b) = had;
            now = text(folder(), b, c);
        } else if (Q == 5 && readable(b)) {
            *reinterpret_cast<int*>(b) = 2;
            now = ERROR_SUCCESS;
        }
        if (now != got) say("  answered here: 0x%lx", now);
        got = now;
    }
    return got;
}

// What XAML does with its window by MinUser's functions, which know no window of a native XAP: kept here instead.
struct Kept { LONG_PTR hwnd; LONG_PTR key; LONG_PTR value; };
Kept gKept[64];
LONG_PTR* kept(LONG_PTR hwnd, LONG_PTR key, bool make) {
    for (auto& k : gKept) {
        if (k.hwnd == hwnd && k.key == key) return &k.value;
        if (!k.hwnd && make) {
            k = {hwnd, key, 0};
            return &k.value;
        }
    }
    return nullptr;
}
void *gSetLong, *gGetLong, *gSetProp, *gGetProp;
LRESULT CALLBACK noMessages(HWND, UINT, WPARAM, LPARAM) { return 0; }
// (A property's name is an atom or a string: the string's own hash is its key.)
LONG_PTR propKey(const wchar_t* name) {
    if (ULONG(name) < 0x10000) return 0x100000 + LONG_PTR(name);
    ULONG h = 5381;
    for (; *name; name++) h = h * 33 + *name;
    return LONG_PTR(h | 0x40000000);
}
LONG WINAPI setLong(HWND w, int i, LONG v) {
    SetLastError(0);
    LONG got = reinterpret_cast<decltype(&setLong)>(gSetLong)(w, i, v);
    say("XAML SetWindowLong(%p, %d, 0x%lx): 0x%lx, error %lu", w, i, v, got, GetLastError());
    if (got || !GetLastError()) return got;
    LONG_PTR* k = kept(LONG_PTR(w) | 1, i, true);
    LONG was = k ? LONG(*k) : 0;
    if (k) *k = v;
    return was ? was : i == -4 ? LONG(&noMessages) : 0;
}
LONG WINAPI getLong(HWND w, int i) {
    LONG got = reinterpret_cast<decltype(&getLong)>(gGetLong)(w, i);
    LONG_PTR* k = got ? nullptr : kept(LONG_PTR(w) | 1, i, false);
    say("XAML GetWindowLong(%p, %d): 0x%lx, kept 0x%lx", w, i, got, k ? LONG(*k) : 0);
    return k ? LONG(*k) : got;
}
BOOL WINAPI setProp(HWND w, const wchar_t* name, HANDLE v) {
    BOOL got = reinterpret_cast<decltype(&setProp)>(gSetProp)(w, name, v);
    say("XAML SetProp(%p, %p): %d", w, name, got);
    if (!got)
        if (LONG_PTR* k = kept(LONG_PTR(w) | 1, propKey(name), true)) *k = LONG_PTR(v), got = TRUE;
    return got;
}
HANDLE WINAPI getProp(HWND w, const wchar_t* name) {
    HANDLE got = reinterpret_cast<decltype(&getProp)>(gGetProp)(w, name);
    if (!got)
        if (LONG_PTR* k = kept(LONG_PTR(w) | 1, propKey(name), false)) got = HANDLE(*k);
    return got;
}
const struct { const char* name; void** was; void* mine; } kWindowAsked[] = {
    {"SetWindowLongW", &gSetLong, reinterpret_cast<void*>(&setLong)}, {"GetWindowLongW", &gGetLong, reinterpret_cast<void*>(&getLong)},
    {"SetPropW", &gSetProp, reinterpret_cast<void*>(&setProp)}, {"GetPropW", &gGetProp, reinterpret_cast<void*>(&getProp)}};

template <int M, int... Q>
void askHere(const wchar_t* module, std::integer_sequence<int, Q...>) {
    void* mine[] = {reinterpret_cast<void*>(&answer<M, Q>)...};
    char* base = reinterpret_cast<char*>(GetModuleHandleW(module));
    if (!base) return say("%ls is not loaded", module);
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    int found = 0;
    auto table = [&](DWORD names, DWORD slots) {
        auto n = reinterpret_cast<IMAGE_THUNK_DATA*>(base + names);
        auto at = reinterpret_cast<void**>(base + slots);
        for (; n->u1.AddressOfData; n++, at++) {
            if (IMAGE_SNAP_BY_ORDINAL(n->u1.Ordinal)) continue;
            const char* name = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + n->u1.AddressOfData)->Name;
            for (auto& w : kWindowAsked)
                if (M == 1 && !strcmp(name, w.name)) {
                    // (The function itself, not a delay-loaded one's stub, which would write over this.)
                    HMODULE user = GetModuleHandleW(L"MinUser.dll");
                    *w.was = user ? reinterpret_cast<void*>(GetProcAddress(user, name)) : nullptr;
                    if (*w.was) put(at, w.mine), found++;
                }
            for (int q = 0; q < kQuestions; q++)
                if (!strcmp(name, kAsked[q])) {
                    gQuestions[M][q] = {kAsked[q], at, *at, mine[q]};
                    put(at, mine[q]);
                    found++;
                }
        }
    };
    auto dir = nt->OptionalHeader.DataDirectory;
    if (DWORD rva = dir[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress)
        for (auto d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + rva); d->Name; d++) table(d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk, d->FirstThunk);
    if (DWORD rva = dir[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress)
        for (auto d = reinterpret_cast<IMAGE_DELAYLOAD_DESCRIPTOR*>(base + rva); d->DllNameRVA; d++) table(d->ImportNameTableRVA, d->ImportAddressTableRVA);
    say("%ls: %d questions answered here", module, found);
}

void giveIdentity() {
    try {
        auto factory = get_activation_factory<Windows::ApplicationModel::Resources::Core::ResourceManager>();
        askHere<0>(L"MrmCoreR.dll", std::make_integer_sequence<int, kQuestions>{});
        askHere<1>(L"Windows.UI.Xaml.dll", std::make_integer_sequence<int, kQuestions>{});
        auto current = Windows::ApplicationModel::Resources::Core::ResourceManager::Current();
        say("RESOURCE MANAGER WORKS, main map %ls", current.MainResourceMap().Uri().ToString().c_str());
    } catch (hresult_error const& e) {
        say("resource manager: 0x%08x %ls", unsigned(e.code().value), e.message().c_str());
    }
}

struct App : WX::ApplicationT<App, WX::Markup::IXamlMetadataProvider> {
    App() {
        say("Application made");
        openLog();
        giveIdentity();
        UnhandledException([](auto&&, WX::UnhandledExceptionEventArgs const& e) {
            say("unhandled: 0x%08x %ls", unsigned(e.Exception().value), e.Message().c_str());
        });
    }
    void OnWindowCreated(WX::WindowCreatedEventArgs const&) { say("OnWindowCreated"); }
    void OnActivated(Windows::ApplicationModel::Activation::IActivatedEventArgs const& e) { say("OnActivated, kind %d", int(e.Kind())); }
    void OnLaunched(Windows::ApplicationModel::Activation::LaunchActivatedEventArgs const&) {
        openLog();
        say("OnLaunched");
        try {
            WX::Controls::StackPanel panel;
            panel.Margin({16, 48, 16, 16});
            WX::Controls::TextBlock text;
            text.Text(L"XAML runs in a native XAP on Windows Phone 8.1");
            text.TextWrapping(WX::TextWrapping::Wrap);
            text.FontSize(28);
            WX::Controls::Button button;
            button.Content(box_value(L"Touch me"));
            button.Click([text](auto&&, auto&&) {
                static int n;
                say("button %d", ++n);
                text.Text(L"Touched " + to_hstring(n));
            });
            WX::Controls::SwapChainPanel swap;
            say("SwapChainPanel made");
            panel.Children().Append(text);
            panel.Children().Append(button);
            WX::Window::Current().Content(panel);
            WX::Window::Current().Activate();
            say("XAML WINDOW ACTIVATED");
        } catch (hresult_error const& e) {
            say("XAML refused: 0x%08x %ls", unsigned(e.code().value), e.message().c_str());
        }
    }
    WX::Markup::IXamlType GetXamlType(WX::Interop::TypeName const&) { return nullptr; }
    WX::Markup::IXamlType GetXamlType(hstring const&) { return nullptr; }
    com_array<WX::Markup::XmlnsDefinition> GetXmlnsDefinitions() { return {}; }
};

} // namespace

int __stdcall wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    init_apartment(apartment_type::multi_threaded);
    AddVectoredExceptionHandler(1, onException);
    CloseHandle(CreateThread(nullptr, 0, alive, nullptr, 0, nullptr));
    std::string mode;
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring path(exe);
    path = path.substr(0, path.rfind(L'\\') + 1) + L"mode.txt";
    HANDLE f = CreateFile2(path.c_str(), GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        char b[32] = {};
        DWORD got = 0;
        if (ReadFile(f, b, 31, &got, nullptr)) mode.assign(b, got);
        CloseHandle(f);
    }
    openLog();
    say("mode %s", mode.c_str());
    try {
        if (mode.rfind("xaml", 0) == 0) WX::Application::Start([](auto&&) { make<App>(); });

        else CoreApplication::Run(make<GlesView>());
    } catch (hresult_error const& e) {
        say("ended: 0x%08x %ls", unsigned(e.code().value), e.message().c_str());
    }
    return 0;
}
