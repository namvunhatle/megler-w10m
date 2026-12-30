// The library on Windows Phone 8.1: the APKs in the phone's Downloads folder, each as LibraryScreen.cpp shows one, looked
// for again every two seconds while the list is shown. Touching one gives its path and ends the screen: the window is then
// the app's.
#include "pch.h"

#include <map>

#include <winrt/Windows.Data.Json.h>

#include "megler.h"
#include "shell/Platform.h"
#include "shell/ShellLog.h"
#include "shell/Strings.h"
#include "shell/Text.h"
#include "ui/Theme.h"

using namespace winrt;
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml::Media;
using namespace megler::app;
using namespace megler::app::ui;
using i18n::t;

namespace {

constexpr wchar_t kFolder[] = L"C:\\Data\\Users\\Public\\Downloads\\";

struct Apk {
    std::wstring file;
    std::string title, package, status, icon; // icon: its file's name in LocalFolder\icons, or nothing
    bool runs = false;
};

std::mutex gLock;
std::vector<Apk> gFound; // under gLock, with
int gTimes = 0;          // how often it changed
std::atomic<bool> gOpen{true};

Apk look(std::wstring const& name, std::string const& icon) {
    Apk a;
    a.file = kFolder + name;
    a.title = to_string(name);
    a.status = t("library.status.unreadable");
    const std::string path = to_string(a.file);
    if (char* json = megler_apk_report(path.c_str())) {
        try {
            const auto o = Windows::Data::Json::JsonObject::Parse(to_hstring(json));
            const std::string label = to_string(o.GetNamedString(L"label", L""));
            if (!label.empty()) a.title = label;
            a.package = to_string(o.GetNamedString(L"package", L""));
            const std::string reason = to_string(o.GetNamedString(L"reason", L""));
            a.runs = !a.package.empty() && o.GetNamedBoolean(L"runnable", false) && o.GetNamedBoolean(L"supported", true);
            if (a.runs) a.status = t("library.status.ready");
            else if (!a.package.empty()) a.status = reason.empty() ? t("library.status.cannotRun") : reason;
            shellLog::write("library: " + path + " is " + a.package + (a.runs ? ", runs" : ", does not run: " + reason));
        } catch (hresult_error const& e) {
            shellLog::write("library: the report of " + path + ": " + to_string(e.message()));
        }
        megler_free(json);
    }
    uint8_t* data = nullptr;
    size_t size = 0;
    if (megler_apk_icon(path.c_str(), &data, &size)) {
        const std::wstring folder = platform::localStateDirectory() + L"\\icons";
        CreateDirectoryW(folder.c_str(), nullptr);
        HANDLE f = CreateFile2((folder + L"\\" + std::wstring(to_hstring(icon))).c_str(), GENERIC_WRITE, 0, CREATE_ALWAYS, nullptr);
        DWORD n = 0;
        if (f != INVALID_HANDLE_VALUE) {
            if (WriteFile(f, data, DWORD(size), &n, nullptr) && n == size) a.icon = icon;
            CloseHandle(f);
        }
        megler_free(data);
    }
    return a;
}

/// On a thread of its own: an APK is read once for each size and time it has.
void watch() {
    std::map<std::wstring, Apk> known;
    std::wstring before = L"?";
    int icons = 0;
    while (gOpen) {
        std::vector<std::pair<std::wstring, std::wstring>> files; // the name, and what tells it from another of that name
        std::wstring all;
        WIN32_FIND_DATAW d;
        HANDLE h = FindFirstFileExW((std::wstring(kFolder) + L"*").c_str(), FindExInfoBasic, &d, FindExSearchNameMatch, nullptr, 0);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                const std::wstring name = d.cFileName;
                if ((d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || name.size() < 5 || _wcsicmp(name.c_str() + name.size() - 4, L".apk")) continue;
                files.push_back({name, name + L"|" + std::to_wstring(d.nFileSizeLow) + L"|" + std::to_wstring(d.ftLastWriteTime.dwLowDateTime)});
                all += files.back().second + L"\n";
            } while (FindNextFileW(h, &d));
            FindClose(h);
        }
        if (all != before) {
            before = all;
            std::vector<Apk> found;
            for (auto& [name, key] : files) {
                if (!gOpen) return;
                if (!known.count(key)) known[key] = look(name, std::to_string(icons++) + ".icon");
                found.push_back(known[key]);
            }
            std::lock_guard<std::mutex> lock(gLock);
            gFound = std::move(found);
            ++gTimes;
        }
        for (int i = 0; i < 20 && gOpen; i++) Sleep(100);
    }
}

UIElement iconOf(Apk const& a) {
    const auto& p = palette();
    Grid holder;
    holder.Width(48);
    holder.Height(48);
    holder.VerticalAlignment(VerticalAlignment::Top);
    Border under;
    under.CornerRadius(CornerRadiusHelper::FromUniformRadius(12));
    under.Background(brush(p.secondaryContainer));
    auto sign = icon(glyphs::game, 24);
    sign.HorizontalAlignment(HorizontalAlignment::Center);
    sign.VerticalAlignment(VerticalAlignment::Center);
    under.Child(sign);
    holder.Children().Append(under);
    if (!a.icon.empty()) {
        Imaging::BitmapImage bitmap;
        bitmap.DecodePixelWidth(96);
        bitmap.UriSource(Windows::Foundation::Uri(L"ms-appdata:///local/icons/" + to_hstring(a.icon)));
        ImageBrush image;
        image.ImageSource(bitmap);
        image.Stretch(Stretch::UniformToFill);
        Border picture;
        picture.CornerRadius(CornerRadiusHelper::FromUniformRadius(12));
        picture.Background(image);
        holder.Children().Append(picture);
    }
    return holder;
}

/// LibraryScreen.cpp's apkRow.
UIElement rowOf(Apk const& a) {
    const auto& p = palette();
    Grid row;
    ColumnDefinition c0, c1;
    c0.Width(GridLengthHelper::Auto());
    c1.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
    row.ColumnDefinitions().Append(c0);
    row.ColumnDefinitions().Append(c1);
    row.Children().Append(iconOf(a));
    auto middle = vstack(0);
    middle.VerticalAlignment(VerticalAlignment::Center);
    middle.Margin(ThicknessHelper::FromLengths(16, 0, 0, 0));
    auto line = [&middle](const std::string& words, double size, Windows::UI::Color color) {
        auto b = text(words, size, weightNormal(), color);
        b.TextWrapping(TextWrapping::NoWrap);
        b.TextTrimming(TextTrimming::CharacterEllipsis);
        add(middle, b);
    };
    line(a.title, font::bodyLarge, p.onSurface);
    if (!a.package.empty() && a.package != a.title) line(a.package, font::bodyMedium, p.onSurfaceVariant);
    line(a.status, font::bodyMedium, a.runs ? p.green : p.orange);
    Grid::SetColumn(middle, 1);
    row.Children().Append(middle);
    row.MinHeight(72);
    row.Padding(ThicknessHelper::FromLengths(16, 12, 24, 12));
    return row;
}

struct Screen {
    StackPanel list{nullptr};
    DispatcherTimer timer{nullptr};
    std::string chosen;
    int shown = -1, pictured = -1;

    void fill() {
        std::vector<Apk> found;
        {
            std::lock_guard<std::mutex> lock(gLock);
            if (gTimes == shown) return;
            shown = gTimes;
            found = gFound;
        }
        list.Children().Clear();
        if (!shown) return add(list, text(t("library.reading"), font::bodyMedium, weightNormal(), palette().onSurfaceVariant));
        if (found.empty()) {
            const bool vi = i18n::language() == "vi";
            auto empty = contentUnavailable(glyphs::game, t("library.empty.title"),
                                            vi ? "Chép file .apk vào thư mục Downloads của điện thoại qua cáp USB. Ứng dụng sẽ tự hiện ở đây."
                                               : "Copy .apk files into the phone's Downloads folder over USB. They show up here by themselves.");
            empty.Margin(ThicknessHelper::FromLengths(8, 64, 8, 0));
            return add(list, empty);
        }
        for (auto& a : found)
            add(list, button(rowOf(a), [this, a] {
                    if (!a.runs) return;
                    shellLog::write("library: " + to_string(a.file) + " chosen");
                    chosen = to_string(a.file);
                    mx::stop();
                }, ButtonKind::rounded, a.title));
    }

    UIElement build() {
        const auto& p = palette();
        Grid root;
        root.Background(brush(p.surface));
        RowDefinition top, rest;
        top.Height(GridLengthHelper::Auto());
        rest.Height(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
        root.RowDefinitions().Append(top);
        root.RowDefinitions().Append(rest);
        auto title = text("Megler", font::titleLarge, weightNormal(), p.onSurface);
        title.VerticalAlignment(VerticalAlignment::Center);
        title.Margin(ThicknessHelper::FromLengths(16, 0, 8, 0));
        Grid bar;
        bar.Height(64);
        bar.Children().Append(title);
        root.Children().Append(bar);
        list = vstack(0);
        list.Padding(ThicknessHelper::FromLengths(0, 8, 0, 24));
        auto page = scrollingPage(list);
        Grid::SetRow(page, 1);
        root.Children().Append(page);
        fill();
        timer = DispatcherTimer();
        timer.Interval(std::chrono::milliseconds(200));
        // (A picture of the list each time it has changed, to be looked at over the cable.)
        timer.Tick([this](auto&&, auto&&) {
            const int before = shown;
            fill();
            if (pictured != before && shown == before) pictured = shown, mx::screenshot(platform::localStateDirectory() + L"\\library.bmp");
        });
        timer.Start();
        return root;
    }
};

} // namespace

/// On the window's thread, the core started. Nothing: the screen was left.
std::string wp81Library() {
    std::thread(watch).detach();
    Screen screen;
    try {
        mx::run([&] { installStyles(); return screen.build().ptr(); }, [] { return false; }, [](const std::string& line) { shellLog::write(line); });
    } catch (hresult_error const& e) {
        shellLog::write("the library ended, " + to_string(e.message()));
    }
    gOpen = false;
    return screen.chosen;
}
