// What the shell's screens ask of files of the shell that are not built for Windows Phone 8.1 yet.
#include "pch.h"

#include "player/PhoneState.h"
#include "shell/Files.h"
#include "shell/Platform.h"
#include "shell/ShellLog.h"
#include "shell/Strings.h"
#include "shell/Text.h"

namespace megler::app {
std::vector<std::string> kept;
namespace shellLog {
void write(const std::string& line) {
    static HANDLE file = INVALID_HANDLE_VALUE;
    kept.push_back(line);
    if (file == INVALID_HANDLE_VALUE) file = CreateFile2((platform::localStateDirectory() + L"\\screen.log").c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, CREATE_ALWAYS, nullptr);
    const std::string out = timeOfDay() + " " + line + "\r\n";
    DWORD n;
    WriteFile(file, out.data(), DWORD(out.size()), &n, nullptr);
    FlushFileBuffers(file);
}
} // namespace shellLog
namespace platform {
const std::wstring& localStateDirectory() {
    static const std::wstring d(winrt::Windows::Storage::ApplicationData::Current().LocalFolder().Path());
    return d;
}
const std::wstring& installDirectory() {
    static const std::wstring d = [] {
        wchar_t b[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, b, MAX_PATH);
        std::wstring s(b);
        s.resize(s.rfind(L'\\'));
        return s;
    }();
    return d;
}
} // namespace platform
namespace phoneState {
uint32_t accent() { return 0xFF0078D7; }
bool dark() { return true; }
} // namespace phoneState
namespace files {
uint64_t size(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    return GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d) ? (uint64_t(d.nFileSizeHigh) << 32) | d.nFileSizeLow : 0;
}
bool makeDirectory(const std::wstring& path) { return CreateDirectoryW(path.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS; }
bool copy(const std::wstring& from, const std::wstring& to) { return SUCCEEDED(CopyFile2(from.c_str(), to.c_str(), nullptr)); }
bool move(const std::wstring& from, const std::wstring& to) { return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING) != 0; }
} // namespace files
} // namespace megler::app
