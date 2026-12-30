// The part of Windows.UI.Xaml that Megler's screens are written with, for Windows Phone 8.1, where XAML does not start in a
// native XAP (its window is none of MinUser's). The types have XAML's names and namespaces, so that app/Megler/ui is built as
// it is; their layout is XAML's (measure, arrange), and MiniXaml.cpp draws them with Direct2D and DirectWrite on the CoreWindow.
//
// A handle (TextBlock, Grid...) is a counted reference to its element, as C++/WinRT's are. UI thread only. Where a screen
// needs a property that is not here, it is added here.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Text.h>

// Windows.UI.Text.FontWeights is XAML's too (Windows.UI.Xaml.dll): asked outside a XAML thread it ends in RPC_E_WRONG_THREAD.
namespace winrt::Windows::UI::Text {
struct MxFontWeights {
    static FontWeight Normal() { return {400}; }
    static FontWeight Medium() { return {500}; }
    static FontWeight SemiBold() { return {600}; }
    static FontWeight Bold() { return {700}; }
};
} // namespace winrt::Windows::UI::Text
#define FontWeights MxFontWeights

namespace winrt::Windows::UI::Xaml {

enum class Visibility { Visible, Collapsed };
enum class HorizontalAlignment { Left, Center, Right, Stretch };
enum class VerticalAlignment { Top, Center, Bottom, Stretch };
enum class TextWrapping { NoWrap = 1, Wrap = 2, WrapWholeWords = 3 };
enum class TextAlignment { Center, Left, Right, Justify };
enum class TextTrimming { None, CharacterEllipsis, WordEllipsis, Clip };
enum class GridUnitType { Auto, Pixel, Star };
enum class ElementTheme { Default, Light, Dark };

struct Thickness { double Left = 0, Top = 0, Right = 0, Bottom = 0; };
struct CornerRadius { double TopLeft = 0, TopRight = 0, BottomRight = 0, BottomLeft = 0; };
struct GridLength { double Value = 1; Xaml::GridUnitType GridUnitType = Xaml::GridUnitType::Star; };

struct ThicknessHelper {
    static Thickness FromUniformLength(double v) { return {v, v, v, v}; }
    static Thickness FromLengths(double l, double t, double r, double b) { return {l, t, r, b}; }
};
struct CornerRadiusHelper {
    static CornerRadius FromUniformRadius(double v) { return {v, v, v, v}; }
    static CornerRadius FromRadii(double a, double b, double c, double d) { return {a, b, c, d}; }
};
struct GridLengthHelper {
    static GridLength Auto() { return {0, GridUnitType::Auto}; }
    static GridLength FromPixels(double v) { return {v, GridUnitType::Pixel}; }
    static GridLength FromValueAndType(double v, GridUnitType t) { return {v, t}; }
};

namespace Media { enum class Stretch { None, Fill, Uniform, UniformToFill }; }
namespace Controls {
enum class Orientation { Vertical, Horizontal };
enum class ScrollBarVisibility { Disabled, Auto, Hidden, Visible };
enum class ListViewSelectionMode { None, Single, Multiple, Extended };
enum class StretchDirection { UpOnly, DownOnly, Both };
} // namespace Controls

} // namespace winrt::Windows::UI::Xaml

// MARK: The elements

namespace mx {

namespace X = winrt::Windows::UI::Xaml;
using winrt::Windows::Foundation::IInspectable;
using winrt::Windows::Foundation::Rect;
using winrt::Windows::Foundation::Size;
using winrt::Windows::UI::Color;
struct Painter;
struct Picture; // a decoded bitmap (MiniXaml.cpp)

/// Something changed that moves things (layout) or only how they look: another frame.
void changed(bool layout = true);

struct Node : std::enable_shared_from_this<Node> {
    virtual ~Node() = default;
};
using Ptr = std::shared_ptr<Node>;

struct Image0 : Node { // a BitmapImage
    std::wstring path;
    int decodeWidth = 0;
    std::shared_ptr<Picture> picture;
    bool tried = false;
    std::vector<std::function<void()>> failed;
};
struct Brush0 : Node {
    Color color{0, 0, 0, 0};
    double opacity = 1;
    std::shared_ptr<Image0> image;
    X::Media::Stretch stretch = X::Media::Stretch::Fill;
    std::vector<std::function<void()>> failed;
};
struct Transform0 : Node { double scaleX = 1, scaleY = 1, x = 0, y = 0; };
struct Style0 : Node { double radius = 0; X::Thickness padding; double minHeight = 0; };
struct DataTemplate0 : Node { std::wstring family; double size = 14; Color color{255, 255, 255, 255}; };
struct Dictionary0 : Node {
    std::vector<std::pair<std::wstring, Ptr>> items;
    std::vector<std::shared_ptr<Dictionary0>> merged;
};

using Handler = std::function<void(Ptr const&)>;

struct Element : Node {
    Element* parent = nullptr;
    X::Thickness margin;
    double width = NAN, height = NAN, minWidth = 0, minHeight = 0, maxWidth = INFINITY, maxHeight = INFINITY, opacity = 1;
    X::HorizontalAlignment h = X::HorizontalAlignment::Stretch;
    X::VerticalAlignment v = X::VerticalAlignment::Stretch;
    bool visible = true, hitTest = true, enabled = true;
    int row = 0, column = 0, rowSpan = 1, columnSpan = 1, z = 0;
    double canvasLeft = 0, canvasTop = 0;
    IInspectable tag{nullptr};
    std::shared_ptr<Transform0> transform;
    winrt::Windows::Foundation::Point origin{0, 0};
    std::shared_ptr<Brush0> foreground; // inherited by what is in it
    Size desired{0, 0};
    float x = 0, y = 0, w = 0, ht = 0; // in the parent, once arranged
    std::vector<Handler> sizeChanged, tapped, loaded;

    Size measure(Size available);
    void arrange(Rect slot);
    void paint(Painter& p);
    void adopt(Element* child);
    void letGo(Element* child);
    Brush0* ink();
    bool isEnabled() const;
    virtual void each(std::function<void(Element&)> const&) {}
    virtual Size measureCore(Size) { return {0, 0}; }
    virtual void arrangeCore(Size) {}
    virtual void paintCore(Painter&) {}
    virtual bool takesInput() { return false; } // a tap on it is its own (a button, a text box, a list that scrolls)
    virtual bool clips() { return false; }
    virtual bool solid() { return true; } // a touch on it is on it, not on what lies under it
    void hold(Ptr const& sender, std::vector<Handler> const& to) { for (auto& f : std::vector<Handler>(to)) f(sender); }
    ~Element() override;
};
using ElementPtr = std::shared_ptr<Element>;

struct Panel0 : Element {
    std::vector<ElementPtr> children;
    std::shared_ptr<Brush0> background;
    X::Thickness padding, borderThickness;
    std::shared_ptr<Brush0> borderBrush;
    X::CornerRadius radius;
    void each(std::function<void(Element&)> const& f) override { for (auto& c : std::vector<ElementPtr>(children)) f(*c); }
    bool solid() override { return bool(background); }
    void paintCore(Painter&) override;
    ~Panel0() override { for (auto& c : children) if (c->parent == this) c->parent = nullptr; }
};
struct Stack0 : Panel0 {
    X::Controls::Orientation orientation = X::Controls::Orientation::Vertical;
    Size measureCore(Size) override;
    void arrangeCore(Size) override;
};
struct Definition0 : Node { X::GridLength length; double min = 0, max = INFINITY, size = 0, at = 0; };
struct Grid0 : Panel0 {
    std::vector<std::shared_ptr<Definition0>> rows, columns;
    Size measureCore(Size) override;
    void arrangeCore(Size) override;
};
struct Canvas0 : Panel0 {
    Size measureCore(Size) override;
    void arrangeCore(Size) override;
};
/// One child, or none: a Border, a ContentControl, a Viewbox, a ScrollViewer, a Button.
struct Single : Element {
    ElementPtr child;
    std::shared_ptr<Brush0> background, borderBrush;
    X::Thickness padding, borderThickness;
    X::CornerRadius radius;
    X::HorizontalAlignment contentH = X::HorizontalAlignment::Left;
    X::VerticalAlignment contentV = X::VerticalAlignment::Top;
    void set(ElementPtr c);
    void each(std::function<void(Element&)> const& f) override { if (auto c = child) f(*c); }
    bool solid() override { return bool(background) || takesInput(); }
    Size measureCore(Size) override;
    void arrangeCore(Size) override;
    void paintCore(Painter&) override;
    ~Single() override { if (child && child->parent == this) child->parent = nullptr; }
};
struct Border0 : Single {};
struct Content0 : Single { void arrangeCore(Size) override; };
struct Button0 : Content0 {
    std::vector<Handler> click;
    bool pressed = false;
    void paintCore(Painter&) override;
    bool takesInput() override { return true; }
};
struct Viewbox0 : Single {
    X::Controls::StretchDirection direction = X::Controls::StretchDirection::Both;
    float scale = 1;
    Size measureCore(Size) override;
    void arrangeCore(Size) override;
};
struct Scroll0 : Content0 {
    X::Controls::ScrollBarVisibility vertical = X::Controls::ScrollBarVisibility::Auto, horizontal = X::Controls::ScrollBarVisibility::Disabled;
    float offset = 0, extent = 0, speed = 0;
    unsigned long long movedAt = 0;
    Size measureCore(Size) override;
    void arrangeCore(Size) override;
    void paintCore(Painter&) override;
    bool takesInput() override { return true; }
    bool clips() override { return true; }
    void scrollTo(float to);
};
struct TextLayout; // DirectWrite's (MiniXaml.cpp)
struct Text0 : Element {
    winrt::hstring text;
    std::wstring family;
    double size = 14;
    int weight = 400;
    X::TextWrapping wrapping = X::TextWrapping::NoWrap;
    X::TextAlignment alignment = X::TextAlignment::Left;
    X::TextTrimming trimming = X::TextTrimming::None;
    int maxLines = 0;
    std::shared_ptr<TextLayout> layout;
    Size measureCore(Size) override;
    void arrangeCore(Size) override;
    void paintCore(Painter&) override;
};
struct Input0 : Text0 { // a TextBox or a PasswordBox
    bool secret = false, focused = false, readOnly = false, acceptsReturn = false;
    int maxLength = 0;
    X::Thickness padding;
    std::vector<Handler> textChanged, gotFocus, lostFocus;
    Size measureCore(Size) override;
    void paintCore(Painter&) override;
    bool takesInput() override { return true; }
    void type(wchar_t c);
    winrt::hstring shown() const;
};
struct Path0 : Element { // a PathIcon: 24 square, its path's own coordinates
    std::wstring data;
    std::shared_ptr<void> geometry;
    Size measureCore(Size) override { return {24, 24}; }
    void paintCore(Painter&) override;
};
struct Shape0 : Element { // an Ellipse, a Rectangle or a Polyline
    int kind = 0;
    std::shared_ptr<Brush0> fill, stroke;
    double thickness = 1, radiusX = 0;
    std::vector<winrt::Windows::Foundation::Point> points;
    Size measureCore(Size) override;
    void paintCore(Painter&) override;
};
struct Picture0 : Element { // an Image
    std::shared_ptr<Image0> source;
    X::Media::Stretch stretch = X::Media::Stretch::Uniform;
    Size measureCore(Size) override;
    void paintCore(Painter&) override;
};
struct Progress0 : Element { // a ProgressBar or a ProgressRing
    bool ring = false, running = false;
    double minimum = 0, maximum = 100, value = 0;
    std::shared_ptr<Brush0> background;
    Size measureCore(Size) override { return ring ? Size{20, 20} : Size{0, 4}; }
    void paintCore(Painter&) override;
};
struct List0 : Scroll0 { // a ListView of lines of text
    winrt::Windows::Foundation::Collections::IObservableVector<IInspectable> items{nullptr};
    winrt::event_token token{};
    std::shared_ptr<DataTemplate0> line;
    std::shared_ptr<Style0> container;
    std::vector<ElementPtr> rows;
    bool stale = true, toEnd = false;
    void use(winrt::Windows::Foundation::Collections::IObservableVector<IInspectable> const& v);
    void each(std::function<void(Element&)> const&) override {}
    Size measureCore(Size) override;
    void arrangeCore(Size) override;
    void paintCore(Painter&) override;
    ~List0() override;
};
struct Timer0 : Node {
    long long interval = 0; // 100 ns
    unsigned long long due = 0;
    bool on = false;
    std::vector<Handler> tick;
    void start();
    void stop();
};

/// Runs the app: `root` builds the content once the window is there, `back` is hardware Back (false: Windows' own, the app goes).
void run(std::function<ElementPtr()> root, std::function<bool()> back, std::function<void(const std::string&)> log);
/// Ends run(), which then lets go of the window -- its events and its swap chain -- for something else to draw on it.
void stop();
/// The parsers of the few pieces of markup Megler's code holds.
Ptr readMarkup(std::wstring const& xaml);
std::shared_ptr<Dictionary0> applicationResources();
/// What is on the screen now, as a 32-bit BMP file: for looking at it from the PC.
bool screenshot(std::wstring const& file);
/// A touch made by a test, in the layout's units: down and up at one place, or a drag to another.
void touch(float x, float y, float toX, float toY);

} // namespace mx

// MARK: The handles

namespace winrt::Windows::UI::Xaml {

struct Object {
    mx::Ptr n;
    Object(std::nullptr_t = nullptr) {}
    Object(mx::Ptr p, int) : n(std::move(p)) {}
    explicit operator bool() const { return bool(n); }
    template <class T> T try_as() const { return T(std::dynamic_pointer_cast<typename T::Impl>(n), 0); }
    template <class T> T as() const {
        auto t = try_as<T>();
        if (!t) throw hresult_no_interface();
        return t;
    }
    friend bool operator==(Object const& a, Object const& b) { return a.n == b.n; }
    friend bool operator!=(Object const& a, Object const& b) { return a.n != b.n; }
};
struct RoutedEventArgs {};
struct ExceptionRoutedEventArgs {};
struct SizeChangedEventArgs {};

#define MX_BASE(T, Base, I)                                                                                                     \
    using Impl = I;                                                                                                             \
    T(std::nullptr_t) : Base(nullptr) {}                                                                                        \
    T(mx::Ptr p, int) : Base(std::move(p), 0) {}                                                                                \
    I* i() const {                                                                                                              \
        if (!n) throw hresult_error(E_POINTER);                                                                                 \
        return static_cast<I*>(n.get());                                                                                        \
    }                                                                                                                           \
    std::shared_ptr<I> ptr() const { return std::static_pointer_cast<I>(n); }
#define MX_TYPE(T, Base, I)                                                                                                     \
    MX_BASE(T, Base, I)                                                                                                         \
    T() : Base(std::make_shared<I>(), 0) {}
// A property kept in the element: read and set, another frame for one that changed.
#define MX_PROP(Name, Type, field)                                                                                              \
    Type Name() const { return Type(i()->field); }                                                                              \
    void Name(Type const& value) const {                                                                                        \
        i()->field = value;                                                                                                     \
        mx::changed();                                                                                                          \
    }
#define MX_NUMBER(Name, field)                                                                                                  \
    double Name() const { return i()->field; }                                                                                  \
    void Name(double value) const {                                                                                             \
        if (i()->field == value) return;                                                                                        \
        i()->field = value;                                                                                                     \
        mx::changed();                                                                                                          \
    }
#define MX_REF(Name, Handle, field)                                                                                             \
    Handle Name() const { return Handle(i()->field, 0); }                                                                       \
    void Name(Handle const& value) const {                                                                                      \
        i()->field = value ? value.ptr() : nullptr;                                                                             \
        mx::changed(false);                                                                                                     \
    }
#define MX_IGNORED(Name)                                                                                                        \
    template <class T> void Name(T const&) const {}
#define MX_EVENT(Name, Args, field)                                                                                             \
    template <class F> void Name(F f) const {                                                                                   \
        i()->field.push_back([f = std::move(f)](mx::Ptr const& sender) mutable {                                                \
            const Object from(sender, 0);                                                                                       \
            f(from, Args{});                                                                                                    \
        });                                                                                                                     \
    }

namespace Media {
struct ImageSource : Object { MX_BASE(ImageSource, Object, mx::Image0) };
struct Brush : Object {
    MX_BASE(Brush, Object, mx::Brush0)
    MX_NUMBER(Opacity, opacity)
};
struct SolidColorBrush : Brush {
    MX_TYPE(SolidColorBrush, Brush, mx::Brush0)
    explicit SolidColorBrush(Windows::UI::Color c) : SolidColorBrush() { i()->color = c; }
    Windows::UI::Color Color() const { return i()->color; }
    void Color(Windows::UI::Color c) const { i()->color = c; mx::changed(false); }
};
struct ImageBrush : Brush {
    MX_TYPE(ImageBrush, Brush, mx::Brush0)
    MX_REF(ImageSource, Media::ImageSource, image)
    void Stretch(Media::Stretch s) const { i()->stretch = s; }
    MX_EVENT(ImageFailed, ExceptionRoutedEventArgs, failed)
};
struct FontFamily {
    std::wstring source;
    FontFamily(std::nullptr_t) {}
    explicit FontFamily(std::wstring_view s) : source(s) {}
    hstring Source() const { return hstring(source); }
};
struct Transform : Object { MX_BASE(Transform, Object, mx::Transform0) };
struct ScaleTransform : Transform {
    MX_TYPE(ScaleTransform, Transform, mx::Transform0)
    MX_NUMBER(ScaleX, scaleX)
    MX_NUMBER(ScaleY, scaleY)
};
struct TranslateTransform : Transform {
    MX_TYPE(TranslateTransform, Transform, mx::Transform0)
    MX_NUMBER(X, x)
    MX_NUMBER(Y, y)
};
namespace Imaging {
enum class BitmapCreateOptions { None = 0, IgnoreImageCache = 8 };
struct BitmapImage : Media::ImageSource {
    MX_TYPE(BitmapImage, Media::ImageSource, mx::Image0)
    explicit BitmapImage(Windows::Foundation::Uri const& u) : BitmapImage() { UriSource(u); }
    void UriSource(Windows::Foundation::Uri const& u) const { i()->path = u.RawUri(); i()->tried = false; mx::changed(); }
    void DecodePixelWidth(int w) const { i()->decodeWidth = w; }
    void CreateOptions(BitmapCreateOptions) const {}
    MX_EVENT(ImageFailed, ExceptionRoutedEventArgs, failed)
};
} // namespace Imaging
} // namespace Media

struct Style : Object { MX_TYPE(Style, Object, mx::Style0) };
struct DataTemplate : Object { MX_BASE(DataTemplate, Object, mx::DataTemplate0) };

struct ResourceDictionary : Object {
    MX_TYPE(ResourceDictionary, Object, mx::Dictionary0)
    bool HasKey(Windows::Foundation::IInspectable const& key) const { return bool(find(key)); }
    Object Lookup(Windows::Foundation::IInspectable const& key) const { return Object(find(key), 0); }
    struct Merged {
        std::shared_ptr<mx::Dictionary0> d;
        void Append(ResourceDictionary const& r) const { d->merged.push_back(r.ptr()); }
        std::vector<ResourceDictionary> all() const {
            std::vector<ResourceDictionary> v;
            for (auto& m : d->merged) v.push_back(ResourceDictionary(m, 0));
            return v;
        }
    };
    /// (A copy to go through, or the one to append to.)
    struct MergedView : std::vector<ResourceDictionary> {
        Merged to;
        void Append(ResourceDictionary const& r) const { to.Append(r); }
    };
    MergedView MergedDictionaries() const {
        MergedView v;
        v.to = {ptr()};
        for (auto& r : v.to.all()) v.push_back(r);
        return v;
    }
private:
    mx::Ptr find(Windows::Foundation::IInspectable const& key) const {
        const auto name = unbox_value_or<hstring>(key, L"");
        for (auto& [k, value] : i()->items)
            if (k == name) return value;
        return nullptr;
    }
};
namespace Markup {
struct XamlReader { static Object Load(std::wstring const& xaml) { return Object(mx::readMarkup(xaml), 0); } };
} // namespace Markup

struct UIElement : Object {
    MX_BASE(UIElement, Object, mx::Element)
    UIElement() : Object(nullptr) {}
    Xaml::Visibility Visibility() const { return i()->visible ? Xaml::Visibility::Visible : Xaml::Visibility::Collapsed; }
    void Visibility(Xaml::Visibility v) const {
        const bool on = v == Xaml::Visibility::Visible;
        if (i()->visible == on) return;
        i()->visible = on;
        mx::changed();
    }
    MX_NUMBER(Opacity, opacity)
    MX_PROP(IsHitTestVisible, bool, hitTest)
    MX_REF(RenderTransform, Media::Transform, transform)
    void RenderTransformOrigin(Windows::Foundation::Point p) const { i()->origin = p; }
    void Measure(Windows::Foundation::Size s) const { i()->measure(s); }
    void Arrange(Windows::Foundation::Rect r) const { i()->arrange(r); }
    Windows::Foundation::Size DesiredSize() const { return i()->desired; }
    void UpdateLayout() const {}
    void InvalidateMeasure() const { mx::changed(); }
    MX_EVENT(Tapped, RoutedEventArgs, tapped)
};
struct FrameworkElement : UIElement {
    MX_BASE(FrameworkElement, UIElement, mx::Element)
    FrameworkElement() : UIElement() {}
    MX_PROP(Margin, Thickness, margin)
    MX_NUMBER(Width, width)
    MX_NUMBER(Height, height)
    MX_NUMBER(MinWidth, minWidth)
    MX_NUMBER(MinHeight, minHeight)
    MX_NUMBER(MaxWidth, maxWidth)
    MX_NUMBER(MaxHeight, maxHeight)
    MX_PROP(HorizontalAlignment, Xaml::HorizontalAlignment, h)
    MX_PROP(VerticalAlignment, Xaml::VerticalAlignment, v)
    Windows::Foundation::IInspectable Tag() const { return i()->tag; }
    void Tag(Windows::Foundation::IInspectable const& t) const { i()->tag = t; }
    double ActualWidth() const { return i()->w; }
    double ActualHeight() const { return i()->ht; }
    void RequestedTheme(ElementTheme) const {}
    MX_EVENT(SizeChanged, SizeChangedEventArgs, sizeChanged)
    MX_EVENT(Loaded, RoutedEventArgs, loaded)
};

namespace Controls {

struct UIElementCollection {
    std::shared_ptr<mx::Panel0> p;
    void Append(UIElement const& e) const { p->adopt(e.i()); p->children.push_back(e.ptr()); mx::changed(); }
    void InsertAt(uint32_t at, UIElement const& e) const { p->adopt(e.i()); p->children.insert(p->children.begin() + at, e.ptr()); mx::changed(); }
    void RemoveAt(uint32_t at) const { p->letGo(p->children.at(at).get()); p->children.erase(p->children.begin() + at); mx::changed(); }
    void Clear() const { for (auto& c : p->children) p->letGo(c.get()); p->children.clear(); mx::changed(); }
    uint32_t Size() const { return uint32_t(p->children.size()); }
    UIElement GetAt(uint32_t at) const { return UIElement(p->children.at(at), 0); }
    bool IndexOf(UIElement const& e, uint32_t& at) const {
        for (at = 0; at < p->children.size(); at++)
            if (p->children[at] == e.n) return true;
        return false;
    }
    struct Iterator {
        std::shared_ptr<mx::Panel0> p; size_t at;
        UIElement operator*() const { return UIElement(p->children[at], 0); }
        Iterator& operator++() { ++at; return *this; }
        bool operator!=(Iterator const& o) const { return at != o.at; }
    };
    Iterator begin() const { return {p, 0}; }
    Iterator end() const { return {p, p->children.size()}; }
};
struct Panel : FrameworkElement {
    MX_BASE(Panel, FrameworkElement, mx::Panel0)
    Panel() : FrameworkElement() {}
    UIElementCollection Children() const { return {ptr()}; }
    MX_REF(Background, Media::Brush, background)
};
/// A panel of an app's own: its MeasureOverride and ArrangeOverride are the layout's.
template <class D> struct PanelT : mx::Panel0 {
    UIElementCollection Children() { return {std::static_pointer_cast<mx::Panel0>(shared_from_this())}; }
    mx::Size measureCore(mx::Size s) override { return static_cast<D*>(this)->MeasureOverride(s); }
    void arrangeCore(mx::Size s) override { static_cast<D*>(this)->ArrangeOverride(s); }
};
struct StackPanel : Panel {
    MX_TYPE(StackPanel, Panel, mx::Stack0)
    MX_PROP(Orientation, Controls::Orientation, orientation)
    MX_PROP(Padding, Thickness, padding)
    MX_REF(BorderBrush, Media::Brush, borderBrush)
    MX_PROP(BorderThickness, Thickness, borderThickness)
    MX_PROP(CornerRadius, Xaml::CornerRadius, radius)
};
struct ColumnDefinition : Object {
    MX_TYPE(ColumnDefinition, Object, mx::Definition0)
    MX_PROP(Width, GridLength, length)
    MX_NUMBER(MinWidth, min)
    MX_NUMBER(MaxWidth, max)
};
struct RowDefinition : Object {
    MX_TYPE(RowDefinition, Object, mx::Definition0)
    MX_PROP(Height, GridLength, length)
    MX_NUMBER(MinHeight, min)
    MX_NUMBER(MaxHeight, max)
};
template <class T> struct Definitions {
    std::shared_ptr<mx::Grid0> g;
    std::vector<std::shared_ptr<mx::Definition0>> mx::Grid0::*of;
    void Append(T const& d) const { ((*g).*of).push_back(d.ptr()); mx::changed(); }
    void Clear() const { ((*g).*of).clear(); mx::changed(); }
    uint32_t Size() const { return uint32_t(((*g).*of).size()); }
    T GetAt(uint32_t at) const { return T(((*g).*of).at(at), 0); }
};
struct Grid : Panel {
    MX_TYPE(Grid, Panel, mx::Grid0)
    Definitions<ColumnDefinition> ColumnDefinitions() const { return {ptr(), &mx::Grid0::columns}; }
    Definitions<RowDefinition> RowDefinitions() const { return {ptr(), &mx::Grid0::rows}; }
    MX_PROP(Padding, Thickness, padding)
    MX_REF(BorderBrush, Media::Brush, borderBrush)
    MX_PROP(BorderThickness, Thickness, borderThickness)
    MX_PROP(CornerRadius, Xaml::CornerRadius, radius)
    static void SetRow(FrameworkElement const& e, int n) { e.i()->row = n; mx::changed(); }
    static void SetColumn(FrameworkElement const& e, int n) { e.i()->column = n; mx::changed(); }
    static void SetRowSpan(FrameworkElement const& e, int n) { e.i()->rowSpan = n; mx::changed(); }
    static void SetColumnSpan(FrameworkElement const& e, int n) { e.i()->columnSpan = n; mx::changed(); }
};
struct Canvas : Panel {
    MX_TYPE(Canvas, Panel, mx::Canvas0)
    static void SetLeft(UIElement const& e, double v) { e.i()->canvasLeft = v; mx::changed(); }
    static void SetTop(UIElement const& e, double v) { e.i()->canvasTop = v; mx::changed(); }
    static void SetZIndex(UIElement const& e, int v) { e.i()->z = v; mx::changed(false); }
};
struct Border : FrameworkElement {
    MX_TYPE(Border, FrameworkElement, mx::Border0)
    UIElement Child() const { return UIElement(i()->child, 0); }
    void Child(UIElement const& e) const { i()->set(e ? e.ptr() : nullptr); }
    MX_REF(Background, Media::Brush, background)
    MX_REF(BorderBrush, Media::Brush, borderBrush)
    MX_PROP(BorderThickness, Thickness, borderThickness)
    MX_PROP(CornerRadius, Xaml::CornerRadius, radius)
    MX_PROP(Padding, Thickness, padding)
};
struct Viewbox : FrameworkElement {
    MX_TYPE(Viewbox, FrameworkElement, mx::Viewbox0)
    UIElement Child() const { return UIElement(i()->child, 0); }
    void Child(UIElement const& e) const { i()->set(e ? e.ptr() : nullptr); }
    void StretchDirection(Controls::StretchDirection d) const { i()->direction = d; }
    void Stretch(Media::Stretch) const {}
};
struct TextBlock : FrameworkElement {
    MX_TYPE(TextBlock, FrameworkElement, mx::Text0)
    hstring Text() const { return i()->text; }
    void Text(hstring const& t) const { if (i()->text != t) { i()->text = t; mx::changed(); } }
    void FontFamily(Media::FontFamily const& f) const { i()->family = f.source; mx::changed(); }
    MX_NUMBER(FontSize, size)
    void FontWeight(Windows::UI::Text::FontWeight w) const { i()->weight = w.Weight; mx::changed(); }
    MX_PROP(TextWrapping, Xaml::TextWrapping, wrapping)
    MX_PROP(TextAlignment, Xaml::TextAlignment, alignment)
    MX_PROP(TextTrimming, Xaml::TextTrimming, trimming)
    MX_PROP(MaxLines, int, maxLines)
    MX_REF(Foreground, Media::Brush, foreground)
    void IsTextSelectionEnabled(bool) const {}
    MX_IGNORED(LineHeight)
};
struct Control : FrameworkElement {
    MX_BASE(Control, FrameworkElement, mx::Element)
    Control() : FrameworkElement() {}
    MX_REF(Foreground, Media::Brush, foreground)
    MX_PROP(IsEnabled, bool, enabled)
    MX_IGNORED(IsTabStop)
    MX_IGNORED(UseSystemFocusVisuals)
};
struct ContentControl : Control {
    MX_TYPE(ContentControl, Control, mx::Content0)
    UIElement Content() const { return UIElement(i()->child, 0); }
    void Content(UIElement const& e) const { i()->set(e ? e.ptr() : nullptr); }
    MX_REF(Background, Media::Brush, background)
    MX_REF(BorderBrush, Media::Brush, borderBrush)
    MX_PROP(BorderThickness, Thickness, borderThickness)
    MX_PROP(Padding, Thickness, padding)
    MX_PROP(HorizontalContentAlignment, Xaml::HorizontalAlignment, contentH)
    MX_PROP(VerticalContentAlignment, Xaml::VerticalAlignment, contentV)
};
struct Button : ContentControl {
    using Impl = mx::Button0;
    Button() : ContentControl(make(), 0) {}
    Button(std::nullptr_t) : ContentControl(nullptr) {}
    Button(mx::Ptr p, int) : ContentControl(std::move(p), 0) {}
    mx::Button0* i() const { return static_cast<mx::Button0*>(ContentControl::i()); }
    std::shared_ptr<mx::Button0> ptr() const { return std::static_pointer_cast<mx::Button0>(n); }
    void Style(Xaml::Style const& s) const {
        const double r = s ? s.i()->radius : 0;
        i()->radius = {r, r, r, r};
        mx::changed();
    }
    MX_EVENT(Click, RoutedEventArgs, click)
private:
    static mx::Ptr make() {
        auto b = std::make_shared<mx::Button0>();
        b->contentH = Xaml::HorizontalAlignment::Stretch;
        b->contentV = Xaml::VerticalAlignment::Center;
        return b;
    }
};
struct ScrollViewer : ContentControl {
    using Impl = mx::Scroll0;
    ScrollViewer() : ContentControl(std::make_shared<mx::Scroll0>(), 0) {}
    ScrollViewer(std::nullptr_t) : ContentControl(nullptr) {}
    ScrollViewer(mx::Ptr p, int) : ContentControl(std::move(p), 0) {}
    mx::Scroll0* i() const { return static_cast<mx::Scroll0*>(ContentControl::i()); }
    void VerticalScrollBarVisibility(ScrollBarVisibility v) const { i()->vertical = v; }
    void HorizontalScrollBarVisibility(ScrollBarVisibility v) const { i()->horizontal = v; }
    double VerticalOffset() const { return i()->offset; }
    double ScrollableHeight() const { return std::max(0.f, i()->extent - i()->ht); }
};
struct ListView : Control {
    MX_TYPE(ListView, Control, mx::List0)
    void SelectionMode(ListViewSelectionMode) const {}
    void IsItemClickEnabled(bool) const {}
    MX_REF(Background, Media::Brush, background)
    MX_REF(ItemTemplate, DataTemplate, line)
    MX_REF(ItemContainerStyle, Style, container)
    void ItemsSource(Windows::Foundation::Collections::IObservableVector<Windows::Foundation::IInspectable> const& v) const { i()->use(v); }
    void ScrollIntoView(Windows::Foundation::IInspectable const&) const { i()->toEnd = true; mx::changed(); }
};
struct TextBox : Control {
    MX_TYPE(TextBox, Control, mx::Input0)
    hstring Text() const { return i()->text; }
    void Text(hstring const& t) const { i()->text = t; mx::changed(); }
    void FontFamily(Media::FontFamily const& f) const { i()->family = f.source; }
    MX_NUMBER(FontSize, size)
    MX_PROP(Padding, Thickness, padding)
    MX_PROP(TextWrapping, Xaml::TextWrapping, wrapping)
    MX_PROP(AcceptsReturn, bool, acceptsReturn)
    MX_PROP(IsReadOnly, bool, readOnly)
    MX_PROP(MaxLength, int, maxLength)
    void Style(Xaml::Style const&) const {}
    void SelectionHighlightColor(Media::SolidColorBrush const&) const {}
    void SelectAll() const {}
    MX_EVENT(TextChanged, RoutedEventArgs, textChanged)
    MX_EVENT(GotFocus, RoutedEventArgs, gotFocus)
    MX_EVENT(LostFocus, RoutedEventArgs, lostFocus)
};
struct PasswordBox : Control {
    MX_BASE(PasswordBox, Control, mx::Input0)
    PasswordBox() : Control(std::make_shared<mx::Input0>(), 0) { i()->secret = true; }
    hstring Password() const { return i()->text; }
    void Password(hstring const& t) const { i()->text = t; mx::changed(); }
    void FontFamily(Media::FontFamily const& f) const { i()->family = f.source; }
    MX_NUMBER(FontSize, size)
    MX_PROP(Padding, Thickness, padding)
    void Style(Xaml::Style const&) const {}
    void SelectionHighlightColor(Media::SolidColorBrush const&) const {}
    MX_EVENT(PasswordChanged, RoutedEventArgs, textChanged)
    MX_EVENT(GotFocus, RoutedEventArgs, gotFocus)
    MX_EVENT(LostFocus, RoutedEventArgs, lostFocus)
};
struct PathIcon : FrameworkElement {
    MX_BASE(PathIcon, FrameworkElement, mx::Path0)
    MX_REF(Foreground, Media::Brush, foreground)
};
struct Image : FrameworkElement {
    MX_TYPE(Image, FrameworkElement, mx::Picture0)
    MX_REF(Source, Media::ImageSource, source)
    void Stretch(Media::Stretch s) const { i()->stretch = s; mx::changed(); }
    template <class F> void ImageFailed(F f) const {
        if (i()->source) i()->source->failed.push_back([f, me = std::weak_ptr<mx::Node>(n)]() mutable { f(Object(me.lock(), 0), ExceptionRoutedEventArgs{}); });
    }
};
struct ProgressBar : Control {
    MX_TYPE(ProgressBar, Control, mx::Progress0)
    MX_NUMBER(Minimum, minimum)
    MX_NUMBER(Maximum, maximum)
    MX_NUMBER(Value, value)
    MX_PROP(IsIndeterminate, bool, running)
    MX_REF(Background, Media::Brush, background)
};
struct ProgressRing : Control {
    MX_BASE(ProgressRing, Control, mx::Progress0)
    ProgressRing() : Control(std::make_shared<mx::Progress0>(), 0) { i()->ring = true; }
    MX_PROP(IsActive, bool, running)
};

} // namespace Controls

namespace Shapes {
struct Shape : FrameworkElement {
    MX_BASE(Shape, FrameworkElement, mx::Shape0)
    Shape() : FrameworkElement() {}
    MX_REF(Fill, Media::Brush, fill)
    MX_REF(Stroke, Media::Brush, stroke)
    MX_NUMBER(StrokeThickness, thickness)
};
struct Ellipse : Shape { MX_TYPE(Ellipse, Shape, mx::Shape0) };
struct Rectangle : Shape {
    MX_BASE(Rectangle, Shape, mx::Shape0)
    Rectangle() : Shape(std::make_shared<mx::Shape0>(), 0) { i()->kind = 1; }
};
} // namespace Shapes

namespace Automation {
struct AutomationProperties {
    static void SetName(UIElement const&, hstring const&) {}
};
} // namespace Automation

struct DispatcherTimer : Object {
    MX_TYPE(DispatcherTimer, Object, mx::Timer0)
    void Interval(Windows::Foundation::TimeSpan t) const { i()->interval = t.count(); }
    void Start() const { i()->start(); }
    void Stop() const { i()->stop(); }
    bool IsEnabled() const { return i()->on; }
    MX_EVENT(Tick, RoutedEventArgs, tick)
};
struct Application {
    static Application Current() { return {}; }
    ResourceDictionary Resources() const { return ResourceDictionary(mx::applicationResources(), 0); }
};

} // namespace winrt::Windows::UI::Xaml

namespace winrt {
/// winrt::make_self of a panel of an app's own (PanelT).
template <class D> struct mx_self {
    std::shared_ptr<D> p;
    D* operator->() const { return p.get(); }
    template <class T> T as() const { return T(p, 0); }
};
template <typename D, typename... Args>
    requires std::is_base_of_v<mx::Panel0, D>
mx_self<D> make_self(Args&&... args) { return {std::make_shared<D>(std::forward<Args>(args)...)}; }
#define MX_WEAK(T)                                                                                                              \
    template <> struct weak_ref<Windows::UI::Xaml::Controls::T> {                                                               \
        std::weak_ptr<mx::Node> p;                                                                                              \
        weak_ref(std::nullptr_t = nullptr) {}                                                                                   \
        weak_ref(Windows::UI::Xaml::Controls::T const& t) : p(t.n) {}                                                           \
        Windows::UI::Xaml::Controls::T get() const { return Windows::UI::Xaml::Controls::T(p.lock(), 0); }                      \
    };
MX_WEAK(TextBox)
MX_WEAK(PasswordBox)
MX_WEAK(TextBlock)
MX_WEAK(Button)
MX_WEAK(Grid)
MX_WEAK(Border)
} // namespace winrt
