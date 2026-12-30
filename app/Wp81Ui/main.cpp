// Megler's interface on Windows Phone 8.1, a first look: app/Megler/ui/Theme.cpp as it is, over app/Wp81Xaml, with the frame
// AppShell.cpp builds (the top app bar, the pages, the navigation bar) and a page for each tab of what the screens are made
// of. The screens themselves come next. It writes screen.log, and with "auto" in mode.txt goes through the tabs and keeps a
// picture of each (shot0.bmp...).
#include "pch.h"

#include "player/PhoneState.h"
#include "shell/Files.h"
#include "shell/Platform.h"
#include "shell/ShellLog.h"
#include "shell/Strings.h"
#include "shell/Text.h"
#include "ui/Theme.h"

using namespace winrt;
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace megler::app;
using namespace megler::app::ui;
using i18n::t;

// MARK: What the shell's other files say, until they are here

namespace megler::app {
static std::vector<std::string> kept;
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

// MARK: The frame

namespace {

struct Shell {
    Grid root{nullptr}, bar{nullptr}, tabs{nullptr};
    TextBlock title{nullptr};
    Border content{nullptr};
    std::vector<Button> buttons;
    std::vector<Border> pills;
    std::vector<TextBlock> labels;
    std::vector<UIElement> pages;
    std::unique_ptr<LineList> log;
    TextBox field{nullptr};
    int chosen = 0, taps = 0;

    UIElement library() {
        auto column = vstack(0);
        column.Padding(ThicknessHelper::FromLengths(16, 8, 16, 96));
        auto empty = contentUnavailable(glyphs::game, t("library.empty.title"), t("library.empty"));
        empty.Margin(ThicknessHelper::FromLengths(8, 64, 8, 0));
        auto first = primaryButton(t("library.installApk"), glyphs::add, [this] { shellLog::write("tap: install"); });
        first.HorizontalAlignment(HorizontalAlignment::Center);
        first.Margin(ThicknessHelper::FromLengths(0, 24, 0, 0));
        empty.Children().Append(first);
        auto demo = textButton(t("library.addDemo"), [] { shellLog::write("tap: demo"); });
        demo.HorizontalAlignment(HorizontalAlignment::Center);
        demo.Margin(ThicknessHelper::FromLengths(0, 8, 0, 0));
        empty.Children().Append(demo);
        add(column, empty);
        auto addButton = fab(t("library.installApk"), glyphs::add, [] { shellLog::write("tap: fab"); });
        addButton.Margin(ThicknessHelper::FromLengths(16, 16, 16, 16));
        Grid layers;
        layers.Children().Append(scrollingPage(column));
        layers.Children().Append(addButton);
        return layers;
    }

    UIElement parts() {
        const auto& p = palette();
        auto column = vstack(16);
        column.Padding(ThicknessHelper::FromLengths(16, 8, 16, 24));
        auto count = text("0", font::titleMedium, weightMedium(), p.onSurface);
        auto row = flow(8);
        add(row, primaryButton(t("library.updateAll"), glyphs::refresh, [this, count] {
                count.Text(hs(std::to_string(++taps)));
                shellLog::write("tap: " + std::to_string(taps));
            }));
        add(row, tonalButton(t("tab.device"), glyphs::device, [] {}));
        add(row, outlinedButton(t("common.tryAgain"), glyphs::refresh, [] {}));
        add(row, textButton(t("tab.log"), [] {}));
        add(column, row);
        auto inCard = vstack(0);
        add(inCard, count);
        ProgressBar endless;
        endless.IsIndeterminate(true);
        endless.Foreground(brush(p.primary));
        endless.Background(brush(p.secondaryContainer));
        endless.Margin(ThicknessHelper::FromLengths(0, 12, 0, 12));
        add(inCard, endless);
        ProgressBar part;
        part.Maximum(1);
        part.Value(0.4);
        part.Foreground(brush(p.primary));
        part.Background(brush(p.secondaryContainer));
        add(inCard, part);
        add(column, card(inCard, 12, 16));
        ProgressRing ring;
        ring.IsActive(true);
        ring.Width(40);
        ring.Height(40);
        ring.Foreground(brush(p.primary));
        add(column, outlinedCard(ring));
        add(column, textField(field, "", t("library.installApk")));
        std::vector<UIElement> rows;
        for (int i = 0; i < 12; ++i)
            rows.push_back(button(listItem(t("tab.library") + " " + std::to_string(i + 1), t("library.notInstalled"), i % 2 ? glyphs::info : glyphs::folder),
                                  [i] { shellLog::write("tap: row " + std::to_string(i)); }));
        add(column, listSection(t("tab.settings"), rows, t("library.checking")));
        return scrollingPage(column);
    }

    UIElement lines() {
        log = std::make_unique<LineList>(2000);
        log->append(kept);
        return log->view();
    }

    UIElement build() {
        const auto& p = palette();
        root = Grid();
        root.Background(brush(p.surface));
        for (int i = 0; i < 3; ++i) {
            RowDefinition row;
            row.Height(i == 1 ? GridLengthHelper::FromValueAndType(1, GridUnitType::Star) : GridLengthHelper::Auto());
            root.RowDefinitions().Append(row);
        }
        bar = Grid();
        bar.Height(64);
        title = text("Megler", font::titleLarge, weightNormal(), p.onSurface);
        title.VerticalAlignment(VerticalAlignment::Center);
        title.Margin(ThicknessHelper::FromLengths(16, 0, 8, 0));
        bar.Children().Append(title);
        root.Children().Append(bar);
        content = Border();
        Grid::SetRow(content, 1);
        root.Children().Append(content);
        tabs = Grid();
        tabs.Height(80);
        tabs.Background(brush(p.surfaceContainer));
        const std::pair<std::string, wchar_t> each[] = {{t("tab.library"), glyphs::library}, {t("tab.device"), glyphs::device},
                                                        {t("tab.log"), glyphs::log}, {t("tab.settings"), glyphs::settings}};
        for (int i = 0; i < 4; ++i) {
            ColumnDefinition c;
            c.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
            tabs.ColumnDefinitions().Append(c);
            auto in = vstack(4);
            in.HorizontalAlignment(HorizontalAlignment::Center);
            in.VerticalAlignment(VerticalAlignment::Center);
            Border pill;
            pill.Width(64);
            pill.Height(32);
            pill.CornerRadius(CornerRadiusHelper::FromUniformRadius(16));
            auto g = icon(each[i].second, 24);
            g.HorizontalAlignment(HorizontalAlignment::Center);
            pill.Child(g);
            pill.HorizontalAlignment(HorizontalAlignment::Center);
            add(in, pill);
            auto word = text(each[i].first, font::labelMedium, weightMedium());
            word.HorizontalAlignment(HorizontalAlignment::Center);
            word.TextWrapping(TextWrapping::NoWrap);
            Viewbox fit;
            fit.StretchDirection(StretchDirection::DownOnly);
            fit.Margin(ThicknessHelper::FromLengths(2, 0, 2, 0));
            fit.Child(word);
            add(in, fit);
            auto b = button(in, [this, i] { select(i); }, ButtonKind::plain, each[i].first);
            b.VerticalAlignment(VerticalAlignment::Stretch);
            b.Padding(ThicknessHelper::FromLengths(0, 12, 0, 16));
            Grid::SetColumn(b, i);
            tabs.Children().Append(b);
            buttons.push_back(b);
            pills.push_back(pill);
            labels.push_back(word);
        }
        Grid::SetRow(tabs, 2);
        root.Children().Append(tabs);
        pages = {library(), parts(), lines(), contentUnavailable(glyphs::settings, t("tab.settings"))};
        select(0);
        return root;
    }

    void select(int i) {
        const auto& p = palette();
        chosen = i;
        content.Child(pages[i]);
        for (int k = 0; k < 4; ++k) {
            const bool on = k == i;
            buttons[k].Foreground(brush(on ? p.onSecondaryContainer : p.onSurfaceVariant));
            pills[k].Background(brush(on ? p.secondaryContainer : withAlpha(p.secondaryContainer, 0)));
            labels[k].Foreground(brush(on ? p.onSurface : p.onSurfaceVariant));
        }
        title.Text(i == 0 ? hstring(L"Megler") : labels[i].Text());
        shellLog::write("tab " + std::to_string(i));
    }
};

struct App : implements<App, Windows::ApplicationModel::Core::IFrameworkViewSource, Windows::ApplicationModel::Core::IFrameworkView> {
    Shell shell;
    DispatcherTimer test{nullptr};
    int step = 0;

    Windows::ApplicationModel::Core::IFrameworkView CreateView() { return *this; }
    void Initialize(Windows::ApplicationModel::Core::CoreApplicationView const& view) {
        view.Activated([](auto&&, auto&&) { Windows::UI::Core::CoreWindow::GetForCurrentThread().Activate(); });
    }
    void SetWindow(Windows::UI::Core::CoreWindow const&) {}
    void Load(hstring const&) {}
    void Uninitialize() {}

    void next() {
        // (In the layout's units, 360 wide: the tabs' middles are at 45, 135, 225, 315.)
        const std::wstring to = platform::localStateDirectory() + L"\\shot" + std::to_wstring(step) + L".bmp";
        const float bottom = float(shell.root.ActualHeight()) - 40;
        switch (step) {
        case 1: mx::touch(135, bottom, 135, bottom); break;
        case 2: mx::touch(80, 100, 80, 100); mx::touch(180, 400, 180, 150); break;
        case 3: mx::touch(225, bottom, 225, bottom); break;
        case 4: mx::touch(45, bottom, 45, bottom); break;
        }
        if (step < 4) shellLog::write("shot " + std::to_string(step) + (mx::screenshot(to) ? " ok" : " failed"));
        else test.Stop(), shellLog::write("DONE");
        ++step;
    }

    void Run() {
        try {
            mx::run(
                [this] {
                    installStyles();
                    shellLog::write("language " + i18n::language());
                    return shell.build().ptr();
                },
                [this] {
                    if (shell.chosen == 0) return false;
                    shell.select(0);
                    return true;
                },
                [this](const std::string& line) {
                    shellLog::write(line);
                    if (line != "first frame") return;
                    if (files::size(platform::installDirectory() + L"\\auto.txt") == 0) return;
                    test = DispatcherTimer();
                    test.Interval(std::chrono::milliseconds(700));
                    test.Tick([this](auto&&, auto&&) { next(); });
                    test.Start();
                });
        } catch (const hresult_error& e) {
            char code[40];
            sprintf_s(code, "ENDED %08x ", unsigned(e.code()));
            shellLog::write(code + to_string(e.message()));
        } catch (const std::exception& e) {
            shellLog::write(std::string("ENDED ") + e.what());
        }
    }
};

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    init_apartment();
    Windows::ApplicationModel::Core::CoreApplication::Run(make<App>());
    return 0;
}
