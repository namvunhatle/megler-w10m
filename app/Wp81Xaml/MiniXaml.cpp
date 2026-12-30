// MiniXaml.h's layout, drawing and touch, on a CoreWindow: Direct3D 11 at feature level 9_3 (the Mi 4's), Direct2D, DirectWrite.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <unknwn.h>
#include <d2d1_1.h>
#include <d3d11.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <wincodec.h>

#include "MiniXaml.h"

#include <algorithm>
#include <cmath>
#include <map>

#include <winrt/Windows.ApplicationModel.Activation.h>
#include <winrt/Windows.ApplicationModel.Core.h>
#include <winrt/Windows.Graphics.Display.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.UI.Input.h>
#include <winrt/Windows.UI.ViewManagement.h>

namespace mx {

using winrt::check_hresult;
using winrt::com_ptr;
namespace WC = winrt::Windows::UI::Core;

namespace {

constexpr float kWidth = 360; // the width of the layout, as a phone of this size has it in Windows 10 Mobile
constexpr float kSlop = 8;    // how far a finger may move and still tap

struct Device {
    com_ptr<ID3D11DeviceContext> d3d;
    com_ptr<ID2D1Factory1> factory;
    com_ptr<ID2D1DeviceContext> ctx;
    com_ptr<ID2D1Bitmap1> target;
    com_ptr<IDXGISwapChain1> chain;
    com_ptr<ID2D1SolidColorBrush> brush;
    com_ptr<IDWriteFactory> write;
    com_ptr<IDWriteFontCollection> own, system;
    com_ptr<IWICImagingFactory> wic;
    float scale = 1, width = 0, height = 0; // pixels; the layout's units to them
    float touch = 1;                         // the window's units to the layout's
} dev;

bool layoutWanted = true, paintWanted = true, animating = false, running = true;
ElementPtr rootElement;
std::vector<std::weak_ptr<Timer0>> timers;
std::vector<std::pair<std::weak_ptr<Node>, bool>> resized; // told once the layout is done
std::weak_ptr<Node> focus;
std::function<void(const std::string&)> logTo;

void say(const std::string& s) { if (logTo) logTo(s); }
unsigned long long now() { return GetTickCount64(); }
float f(double v) { return float(v); }
double clampTo(double v, double lo, double hi) { return std::max(lo, std::min(v, hi)); }
D2D1_COLOR_F colour(Color c, double alpha) { return {c.R / 255.f, c.G / 255.f, c.B / 255.f, f(c.A / 255.0 * alpha)}; }

std::wstring filePath(std::wstring u) {
    auto starts = [&](const wchar_t* p) { return u.rfind(p, 0) == 0; };
    std::wstring base;
    if (starts(L"ms-appdata:///local/")) {
        base = std::wstring(winrt::Windows::Storage::ApplicationData::Current().LocalFolder().Path()) + L"\\";
        u = u.substr(20);
    } else if (starts(L"ms-appx:///")) {
        wchar_t b[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, b, MAX_PATH);
        base = b;
        base.resize(base.rfind(L'\\') + 1);
        u = u.substr(11);
    } else if (starts(L"file:///")) {
        u = u.substr(8);
    }
    if (auto q = u.find(L'?'); q != std::wstring::npos) u.resize(q);
    std::replace(u.begin(), u.end(), L'/', L'\\');
    return base + u;
}

} // namespace

// MARK: Fonts

namespace {

/// The package's own fonts (fonts\*.ttf) as a collection: DirectWrite of 8.1 makes one only through a loader of the app's.
struct FontFiles : winrt::implements<FontFiles, IDWriteFontFileEnumerator> {
    std::vector<com_ptr<IDWriteFontFile>> files;
    size_t at = size_t(-1);
    IFACEMETHODIMP MoveNext(BOOL* has) noexcept override { *has = ++at < files.size(); return S_OK; }
    IFACEMETHODIMP GetCurrentFontFile(IDWriteFontFile** file) noexcept override {
        if (at >= files.size()) return E_FAIL;
        files[at].copy_to(file);
        return S_OK;
    }
};
struct FontLoader : winrt::implements<FontLoader, IDWriteFontCollectionLoader> {
    IFACEMETHODIMP CreateEnumeratorFromKey(IDWriteFactory* factory, void const*, UINT32, IDWriteFontFileEnumerator** out) noexcept override {
        auto e = winrt::make_self<FontFiles>();
        for (auto name : {L"Roboto-Regular.ttf", L"Roboto-Medium.ttf", L"Roboto-Bold.ttf", L"DroidSansMono.ttf"}) {
            com_ptr<IDWriteFontFile> file;
            const std::wstring path = filePath(std::wstring(L"ms-appx:///fonts/") + name);
            if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
            if (SUCCEEDED(factory->CreateFontFileReference(path.c_str(), nullptr, file.put()))) e->files.push_back(file);
        }
        *out = e.as<IDWriteFontFileEnumerator>().detach();
        return S_OK;
    }
};

struct Family { std::wstring name; IDWriteFontCollection* in; };
/// "ms-appx:///fonts/Roboto-Regular.ttf#Roboto, Segoe UI": the first of them there is.
Family familyOf(std::wstring const& text) {
    static std::map<std::wstring, Family> known;
    if (auto k = known.find(text); k != known.end()) return k->second;
    Family found{L"Segoe WP", dev.system.get()};
    for (size_t at = 0; at <= text.size();) {
        size_t end = std::min(text.find(L',', at), text.size());
        std::wstring one = text.substr(at, end - at);
        at = end + 1;
        if (auto h = one.find(L'#'); h != std::wstring::npos) one = one.substr(h + 1);
        while (!one.empty() && one.front() == L' ') one.erase(0, 1);
        while (!one.empty() && one.back() == L' ') one.pop_back();
        // (DirectWrite has "Roboto Medium" as the family Roboto at that weight, which the text asks for by itself.)
        if (const std::wstring_view medium = L" Medium"; one.size() > medium.size() && one.ends_with(medium)) one.resize(one.size() - medium.size());
        bool done = false;
        for (auto c : {dev.own.get(), dev.system.get()}) {
            UINT32 index;
            BOOL exists = FALSE;
            if (!one.empty() && c && SUCCEEDED(c->FindFamilyName(one.c_str(), &index, &exists)) && exists) {
                found = {one, c};
                done = true;
                break;
            }
        }
        if (done) break;
    }
    return known[text] = found;
}

} // namespace

struct TextLayout {
    com_ptr<IDWriteTextLayout> d;
    std::wstring text, family;
    double size = 0;
    int weight = 0;
    float width = 0;
    X::TextWrapping wrapping{};
    X::TextAlignment alignment{};
    X::TextTrimming trimming{};
    int maxLines = 0;
    Size used{0, 0};
    float shown = 0; // the height of the lines shown (MaxLines)
};

namespace {

void layOut(Text0& t, std::wstring const& words, float width) {
    width = std::min(width, 100000.f);
    if (auto& l = t.layout; l && l->width == width && l->text == words && l->family == t.family && l->size == t.size && l->weight == t.weight &&
                            l->wrapping == t.wrapping && l->alignment == t.alignment && l->trimming == t.trimming && l->maxLines == t.maxLines)
        return;
    auto l = std::make_shared<TextLayout>();
    l->text = words, l->family = t.family, l->size = t.size, l->weight = t.weight, l->width = width, l->wrapping = t.wrapping;
    l->alignment = t.alignment, l->trimming = t.trimming, l->maxLines = t.maxLines;
    const Family family = familyOf(t.family);
    com_ptr<IDWriteTextFormat> format;
    check_hresult(dev.write->CreateTextFormat(family.name.c_str(), family.in, DWRITE_FONT_WEIGHT(t.weight), DWRITE_FONT_STYLE_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL, f(t.size), L"", format.put()));
    format->SetWordWrapping(t.wrapping == X::TextWrapping::NoWrap ? DWRITE_WORD_WRAPPING_NO_WRAP : DWRITE_WORD_WRAPPING_WRAP);
    format->SetTextAlignment(t.alignment == X::TextAlignment::Center  ? DWRITE_TEXT_ALIGNMENT_CENTER
                             : t.alignment == X::TextAlignment::Right ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                                                      : DWRITE_TEXT_ALIGNMENT_LEADING);
    if (t.trimming != X::TextTrimming::None && t.trimming != X::TextTrimming::Clip) {
        com_ptr<IDWriteInlineObject> dots;
        dev.write->CreateEllipsisTrimmingSign(format.get(), dots.put());
        const DWRITE_TRIMMING how{t.trimming == X::TextTrimming::WordEllipsis ? DWRITE_TRIMMING_GRANULARITY_WORD : DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        format->SetTrimming(&how, dots.get());
    }
    check_hresult(dev.write->CreateTextLayout(words.c_str(), UINT32(words.size()), format.get(), width, 100000, l->d.put()));
    DWRITE_TEXT_METRICS m{};
    l->d->GetMetrics(&m);
    l->shown = m.height;
    if (t.maxLines > 0 && m.lineCount > UINT32(t.maxLines)) {
        std::vector<DWRITE_LINE_METRICS> lines(m.lineCount);
        UINT32 n = 0;
        l->d->GetLineMetrics(lines.data(), m.lineCount, &n);
        l->shown = 0;
        for (int k = 0; k < t.maxLines; k++) l->shown += lines[k].height;
        l->d->SetMaxHeight(l->shown);
    }
    // (A hair more than the words, so that the same words given that width do not wrap.)
    l->used = {std::min(std::ceil(m.widthIncludingTrailingWhitespace * 2 + 0.2f) / 2, width), std::ceil(l->shown * 2) / 2};
    t.layout = l;
}

} // namespace

// MARK: Pictures

struct Picture {
    com_ptr<ID2D1Bitmap1> bitmap;
    float width = 0, height = 0;
};

namespace {

Picture* pictureOf(Image0& image, std::vector<std::function<void()>> const& alsoFailed = {}) {
    if (image.tried) return image.picture.get();
    image.tried = true;
    image.picture = nullptr;
    try {
        if (!dev.wic) {
            static const GUID factory = {0xcacaf262, 0x9370, 0x4615, {0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a}};
            check_hresult(CoCreateInstance(factory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), dev.wic.put_void()));
        }
        com_ptr<IWICBitmapDecoder> decoder;
        check_hresult(dev.wic->CreateDecoderFromFilename(filePath(image.path).c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.put()));
        com_ptr<IWICBitmapFrameDecode> frame;
        check_hresult(decoder->GetFrame(0, frame.put()));
        com_ptr<IWICBitmapSource> source = frame.as<IWICBitmapSource>();
        UINT w = 0, h = 0;
        source->GetSize(&w, &h);
        if (image.decodeWidth > 0 && w > UINT(image.decodeWidth * dev.scale)) {
            const UINT to = UINT(image.decodeWidth * dev.scale);
            com_ptr<IWICBitmapScaler> scaler;
            check_hresult(dev.wic->CreateBitmapScaler(scaler.put()));
            check_hresult(scaler->Initialize(source.get(), to, std::max(1u, h * to / w), WICBitmapInterpolationModeFant));
            source = scaler.as<IWICBitmapSource>();
        }
        static const GUID pbgra = {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x10}};
        com_ptr<IWICFormatConverter> converter;
        check_hresult(dev.wic->CreateFormatConverter(converter.put()));
        check_hresult(converter->Initialize(source.get(), pbgra, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
        auto p = std::make_shared<Picture>();
        check_hresult(dev.ctx->CreateBitmapFromWicBitmap(converter.get(), nullptr, p->bitmap.put()));
        converter->GetSize(&w, &h);
        p->width = float(w), p->height = float(h);
        image.picture = p;
    } catch (const winrt::hresult_error& e) {
        say("picture: " + winrt::to_string(image.path) + ": " + winrt::to_string(e.message()));
        auto failed = image.failed;
        failed.insert(failed.end(), alsoFailed.begin(), alsoFailed.end());
        for (auto& each : failed) each();
    }
    return image.picture.get();
}

} // namespace

// MARK: Drawing

struct Painter {
    ID2D1DeviceContext* c;
    double opacity = 1;
    std::vector<D2D1_MATRIX_3X2_F> stack;

    void push(D2D1::Matrix3x2F const& m) {
        D2D1_MATRIX_3X2_F was;
        c->GetTransform(&was);
        stack.push_back(was);
        c->SetTransform(m * *D2D1::Matrix3x2F::ReinterpretBaseType(&was));
    }
    void pop() { c->SetTransform(stack.back()); stack.pop_back(); }

    /// The brush to fill `box` with, null for nothing to see.
    com_ptr<ID2D1Brush> use(Brush0* b, D2D1_RECT_F box) {
        if (!b) return nullptr;
        if (b->image) {
            Picture* p = pictureOf(*b->image, b->failed);
            if (!p) return nullptr;
            com_ptr<ID2D1BitmapBrush1> fill;
            check_hresult(c->CreateBitmapBrush(p->bitmap.get(), D2D1::BitmapBrushProperties1(D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_INTERPOLATION_MODE_LINEAR),
                                               D2D1::BrushProperties(f(b->opacity * opacity)), fill.put()));
            fill->SetTransform(fit(*p, box, b->stretch));
            return fill.as<ID2D1Brush>();
        }
        if (!b->color.A) return nullptr;
        return use(b->color, b->opacity);
    }
    com_ptr<ID2D1Brush> use(Color colorOf, double alpha) {
        dev.brush->SetColor(colour(colorOf, alpha * opacity));
        return dev.brush.as<ID2D1Brush>();
    }
    static D2D1::Matrix3x2F fit(Picture const& p, D2D1_RECT_F box, X::Media::Stretch how) {
        const float w = box.right - box.left, h = box.bottom - box.top;
        const D2D1_SIZE_F size = p.bitmap->GetSize();
        float sx = w / size.width, sy = h / size.height;
        if (how == X::Media::Stretch::Uniform) sx = sy = std::min(sx, sy);
        if (how == X::Media::Stretch::UniformToFill) sx = sy = std::max(sx, sy);
        if (how == X::Media::Stretch::None) sx = sy = 1;
        return D2D1::Matrix3x2F::Scale(sx, sy) *
               D2D1::Matrix3x2F::Translation(box.left + (w - size.width * sx) / 2, box.top + (h - size.height * sy) / 2);
    }

    static com_ptr<ID2D1Geometry> rounded(D2D1_RECT_F r, X::CornerRadius k) {
        com_ptr<ID2D1PathGeometry1> path;
        check_hresult(dev.factory->CreatePathGeometry(path.put()));
        com_ptr<ID2D1GeometrySink> s;
        check_hresult(path->Open(s.put()));
        const float most = std::min(r.right - r.left, r.bottom - r.top) / 2;
        const float a = std::min(f(k.TopLeft), most), b = std::min(f(k.TopRight), most), d = std::min(f(k.BottomRight), most), e = std::min(f(k.BottomLeft), most);
        auto corner = [&](float x, float y, float radius) {
            if (radius > 0) s->AddArc(D2D1::ArcSegment({x, y}, {radius, radius}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
        };
        s->BeginFigure({r.left + a, r.top}, D2D1_FIGURE_BEGIN_FILLED);
        s->AddLine({r.right - b, r.top});
        corner(r.right, r.top + b, b);
        s->AddLine({r.right, r.bottom - d});
        corner(r.right - d, r.bottom, d);
        s->AddLine({r.left + e, r.bottom});
        corner(r.left, r.bottom - e, e);
        s->AddLine({r.left, r.top + a});
        corner(r.left + a, r.top, a);
        s->EndFigure(D2D1_FIGURE_END_CLOSED);
        check_hresult(s->Close());
        return path.as<ID2D1Geometry>();
    }
    static bool even(X::CornerRadius k) { return k.TopLeft == k.TopRight && k.TopLeft == k.BottomLeft && k.TopLeft == k.BottomRight; }

    void fill(D2D1_RECT_F r, X::CornerRadius k, ID2D1Brush* with) {
        if (!with || r.right <= r.left || r.bottom <= r.top) return;
        if (!even(k)) return c->FillGeometry(rounded(r, k).get(), with);
        const float radius = std::min(f(k.TopLeft), std::min(r.right - r.left, r.bottom - r.top) / 2);
        if (radius <= 0) c->FillRectangle(r, with);
        else c->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), with);
    }
    void box(float w, float h, Brush0* background, Brush0* line, X::Thickness t, X::CornerRadius k) {
        const D2D1_RECT_F all{0, 0, w, h};
        fill(all, k, use(background, all).get());
        auto with = use(line, all);
        if (!with) return;
        if (t.Left > 0 && t.Left == t.Top && t.Left == t.Right && t.Left == t.Bottom) {
            const float half = f(t.Left / 2);
            const D2D1_RECT_F in{half, half, w - half, h - half};
            if (!even(k)) c->DrawGeometry(rounded(in, k).get(), with.get(), half * 2);
            else c->DrawRoundedRectangle(D2D1::RoundedRect(in, std::max(0.f, f(k.TopLeft) - half), std::max(0.f, f(k.TopLeft) - half)), with.get(), half * 2);
            return;
        }
        if (t.Left > 0) c->FillRectangle({0, 0, f(t.Left), h}, with.get());
        if (t.Top > 0) c->FillRectangle({0, 0, w, f(t.Top)}, with.get());
        if (t.Right > 0) c->FillRectangle({w - f(t.Right), 0, w, h}, with.get());
        if (t.Bottom > 0) c->FillRectangle({0, h - f(t.Bottom), w, h}, with.get());
    }
};

// MARK: Element

void changed(bool layout) {
    paintWanted = true;
    if (layout) layoutWanted = true;
}

Element::~Element() = default;

void Element::adopt(Element* child) {
    child->parent = this;
}
void Element::letGo(Element* child) {
    if (child && child->parent == this) child->parent = nullptr;
}
Brush0* Element::ink() {
    for (Element* e = this; e; e = e->parent)
        if (e->foreground) return e->foreground.get();
    static Brush0 plain = [] { Brush0 b; b.color = {255, 255, 255, 255}; return b; }();
    return &plain;
}
bool Element::isEnabled() const {
    for (const Element* e = this; e; e = e->parent)
        if (!e->enabled) return false;
    return true;
}

Size Element::measure(Size available) {
    if (!visible) return desired = {0, 0};
    const double mw = margin.Left + margin.Right, mh = margin.Top + margin.Bottom;
    double aw = std::max(0.0, available.Width - mw), ah = std::max(0.0, available.Height - mh);
    const double loW = clampTo(std::isnan(width) ? 0 : width, minWidth, maxWidth), hiW = clampTo(std::isnan(width) ? INFINITY : width, minWidth, maxWidth);
    const double loH = clampTo(std::isnan(height) ? 0 : height, minHeight, maxHeight), hiH = clampTo(std::isnan(height) ? INFINITY : height, minHeight, maxHeight);
    const Size in = measureCore({f(clampTo(aw, loW, hiW)), f(clampTo(ah, loH, hiH))});
    double w = clampTo(in.Width, loW, hiW) + mw, hh = clampTo(in.Height, loH, hiH) + mh;
    return desired = {f(std::max(0.0, std::min(w, double(available.Width)))), f(std::max(0.0, std::min(hh, double(available.Height))))};
}

void Element::arrange(Rect slot) {
    if (!visible) return;
    const double aw = std::max(0.0, slot.Width - margin.Left - margin.Right), ah = std::max(0.0, slot.Height - margin.Top - margin.Bottom);
    double nw = h == X::HorizontalAlignment::Stretch ? aw : std::min(aw, std::max(0.0, desired.Width - margin.Left - margin.Right));
    double nh = v == X::VerticalAlignment::Stretch ? ah : std::min(ah, std::max(0.0, desired.Height - margin.Top - margin.Bottom));
    if (!std::isnan(width)) nw = width;
    if (!std::isnan(height)) nh = height;
    nw = clampTo(nw, minWidth, maxWidth), nh = clampTo(nh, minHeight, maxHeight);
    double ax = 0, ay = 0;
    if (h == X::HorizontalAlignment::Right) ax = aw - nw;
    else if (h != X::HorizontalAlignment::Left) ax = std::max(0.0, (aw - nw) / 2);
    if (v == X::VerticalAlignment::Bottom) ay = ah - nh;
    else if (v != X::VerticalAlignment::Top) ay = std::max(0.0, (ah - nh) / 2);
    const float ow = w, oh = ht;
    x = f(slot.X + margin.Left + ax), y = f(slot.Y + margin.Top + ay), w = f(nw), ht = f(nh);
    arrangeCore({w, ht});
    if ((ow != w || oh != ht) && !sizeChanged.empty()) resized.push_back({weak_from_this(), true});
    if (!loaded.empty()) resized.push_back({weak_from_this(), false});
}

void Element::paint(Painter& p) {
    if (!visible || opacity <= 0) return;
    D2D1::Matrix3x2F at = D2D1::Matrix3x2F::Translation(x, y);
    if (transform) {
        const D2D1_POINT_2F o{origin.X * w, origin.Y * ht};
        at = D2D1::Matrix3x2F::Scale(f(transform->scaleX), f(transform->scaleY), o) * D2D1::Matrix3x2F::Translation(f(transform->x), f(transform->y)) * at;
    }
    p.push(at);
    const double was = p.opacity;
    p.opacity *= opacity;
    // What lies wholly off the screen is not drawn.
    D2D1_MATRIX_3X2_F m;
    p.c->GetTransform(&m);
    const bool off = (m._32 > dev.height || m._32 + ht * m._22 < 0 || m._31 > dev.width || m._31 + w * m._11 < 0) && !dynamic_cast<Canvas0*>(this);
    if (!off) {
        paintCore(p);
        const bool cut = clips();
        if (cut) p.c->PushAxisAlignedClip({0, 0, w, ht}, D2D1_ANTIALIAS_MODE_ALIASED);
        const auto viewbox = dynamic_cast<Viewbox0*>(this);
        if (viewbox) p.push(D2D1::Matrix3x2F::Scale(viewbox->scale, viewbox->scale));
        if (auto panel = dynamic_cast<Panel0*>(this); panel && std::any_of(panel->children.begin(), panel->children.end(), [](auto& c) { return c->z; })) {
            auto order = panel->children;
            std::stable_sort(order.begin(), order.end(), [](auto& a, auto& b) { return a->z < b->z; });
            for (auto& c : order) c->paint(p);
        } else {
            each([&](Element& c) { c.paint(p); });
        }
        if (viewbox) p.pop();
        if (cut) p.c->PopAxisAlignedClip();
    }
    p.opacity = was;
    p.pop();
}

// MARK: Panels

namespace {
X::Thickness plus(X::Thickness a, X::Thickness b) { return {a.Left + b.Left, a.Top + b.Top, a.Right + b.Right, a.Bottom + b.Bottom}; }
Size less(Size s, X::Thickness t) { return {std::max(0.f, f(s.Width - t.Left - t.Right)), std::max(0.f, f(s.Height - t.Top - t.Bottom))}; }
Size more(Size s, X::Thickness t) { return {f(s.Width + t.Left + t.Right), f(s.Height + t.Top + t.Bottom)}; }
} // namespace

void Panel0::paintCore(Painter& p) { p.box(w, ht, background.get(), borderBrush.get(), borderThickness, radius); }

Size Stack0::measureCore(Size available) {
    const auto edge = plus(padding, borderThickness);
    const bool down = orientation == X::Controls::Orientation::Vertical;
    Size in = less(available, edge), used{0, 0};
    (down ? in.Height : in.Width) = INFINITY;
    for (auto& c : children) {
        const Size d = c->measure(in);
        used = down ? Size{std::max(used.Width, d.Width), used.Height + d.Height} : Size{used.Width + d.Width, std::max(used.Height, d.Height)};
    }
    return more(used, edge);
}
void Stack0::arrangeCore(Size size) {
    const auto edge = plus(padding, borderThickness);
    const bool down = orientation == X::Controls::Orientation::Vertical;
    const Size in = less(size, edge);
    float at = f(down ? edge.Top : edge.Left);
    for (auto& c : children) {
        const Size d = c->desired;
        c->arrange(down ? Rect{f(edge.Left), at, in.Width, d.Height} : Rect{at, f(edge.Top), d.Width, in.Height});
        if (c->visible) at += down ? d.Height : d.Width;
    }
}

Size Canvas0::measureCore(Size) {
    for (auto& c : children) c->measure({INFINITY, INFINITY});
    return {0, 0};
}
void Canvas0::arrangeCore(Size) {
    for (auto& c : children) c->arrange({f(c->canvasLeft), f(c->canvasTop), c->desired.Width, c->desired.Height});
}

namespace {

using Definitions = std::vector<std::shared_ptr<Definition0>>;
struct Track { X::GridUnitType kind; double star, lo, hi, size, content; };

std::vector<Track> tracksOf(Definitions const& d, bool endless) {
    std::vector<Track> t;
    for (auto& one : d) {
        auto kind = one->length.GridUnitType;
        t.push_back({kind, one->length.Value, one->min, one->max, kind == X::GridUnitType::Pixel ? clampTo(one->length.Value, one->min, one->max) : one->min, 0});
    }
    if (t.empty()) t.push_back({X::GridUnitType::Star, 1, 0, INFINITY, 0, 0});
    if (endless)
        for (auto& one : t) if (one.kind == X::GridUnitType::Star) one.kind = X::GridUnitType::Auto;
    return t;
}
void share(std::vector<Track>& t, double room) {
    double stars = 0;
    for (auto& one : t) one.kind == X::GridUnitType::Star ? void(stars += one.star) : void(room -= one.size);
    room = std::max(0.0, room);
    for (auto& one : t)
        if (one.kind == X::GridUnitType::Star) one.size = clampTo(stars > 0 ? room * one.star / stars : 0, one.lo, one.hi);
}
/// Where a child's cells begin and how wide they are together; whether one of them is of a kind.
struct Cells { int from, to; };
Cells cells(std::vector<Track> const& t, int at, int span) {
    const int n = int(t.size()), a = std::min(std::max(at, 0), n - 1);
    return {a, std::min(n, a + std::max(span, 1))};
}
double wide(std::vector<Track> const& t, Cells c) { double s = 0; for (int i = c.from; i < c.to; i++) s += t[i].size; return s; }
bool any(std::vector<Track> const& t, Cells c, X::GridUnitType k) { for (int i = c.from; i < c.to; i++) if (t[i].kind == k) return true; return false; }
void grow(std::vector<Track>& t, Cells c, double need) {
    // What a child of one cell needs; of several, what their last automatic one lacks.
    if (c.to - c.from == 1) {
        auto& one = t[c.from];
        one.content = std::max(one.content, need);
        if (one.kind == X::GridUnitType::Auto) one.size = clampTo(std::max(one.size, need), one.lo, one.hi);
        return;
    }
    for (int i = c.to - 1; i >= c.from; i--)
        if (t[i].kind == X::GridUnitType::Auto && !any(t, c, X::GridUnitType::Star)) {
            const double lacks = need - wide(t, c);
            if (lacks > 0) t[i].size += lacks;
            return;
        }
}
double total(std::vector<Track> const& t) {
    double s = 0;
    for (auto& one : t) s += one.kind == X::GridUnitType::Star ? clampTo(one.content, one.lo, one.hi) : one.size;
    return s;
}
void keep(Definitions& d, std::vector<Track> const& t) { for (size_t i = 0; i < d.size(); i++) d[i]->size = t[i].size; }

} // namespace

Size Grid0::measureCore(Size available) {
    const auto edge = plus(padding, borderThickness);
    const Size in = less(available, edge);
    auto cs = tracksOf(columns, std::isinf(in.Width)), rs = tracksOf(rows, std::isinf(in.Height));
    for (auto& c : children) { // the automatic columns, by what is in them
        const Cells at = cells(cs, c->column, c->columnSpan);
        if (any(cs, at, X::GridUnitType::Auto) && !any(cs, at, X::GridUnitType::Star)) grow(cs, at, c->measure({INFINITY, INFINITY}).Width);
    }
    share(cs, in.Width);
    for (int pass = 0; pass < 2; pass++) { // the rows that are not shares of the rest, then those that are
        for (auto& c : children) {
            const Cells col = cells(cs, c->column, c->columnSpan), row = cells(rs, c->row, c->rowSpan);
            const bool star = any(rs, row, X::GridUnitType::Star);
            if (star != (pass == 1)) continue;
            const Size d = c->measure({f(wide(cs, col)), any(rs, row, X::GridUnitType::Auto) && !star ? INFINITY : f(wide(rs, row))});
            grow(rs, row, d.Height);
            if (any(cs, col, X::GridUnitType::Star)) grow(cs, col, d.Width);
        }
        if (pass == 0) share(rs, in.Height);
    }
    keep(columns, cs), keep(rows, rs);
    return more({f(total(cs)), f(total(rs))}, edge);
}
void Grid0::arrangeCore(Size size) {
    const auto edge = plus(padding, borderThickness);
    const Size in = less(size, edge);
    auto cs = tracksOf(columns, false), rs = tracksOf(rows, false);
    for (size_t i = 0; i < columns.size(); i++) if (cs[i].kind == X::GridUnitType::Auto) cs[i].size = columns[i]->size;
    for (size_t i = 0; i < rows.size(); i++) if (rs[i].kind == X::GridUnitType::Auto) rs[i].size = rows[i]->size;
    share(cs, in.Width), share(rs, in.Height);
    for (auto& c : children) {
        const Cells col = cells(cs, c->column, c->columnSpan), row = cells(rs, c->row, c->rowSpan);
        c->arrange({f(edge.Left + wide(cs, {0, col.from})), f(edge.Top + wide(rs, {0, row.from})), f(wide(cs, col)), f(wide(rs, row))});
    }
}

// MARK: One child

void Single::set(ElementPtr c) {
    if (c == child) return;
    if (child) letGo(child.get());
    child = std::move(c);
    if (child) adopt(child.get());
    changed();
}
Size Single::measureCore(Size available) {
    const auto edge = plus(padding, borderThickness);
    return more(child ? child->measure(less(available, edge)) : Size{0, 0}, edge);
}
void Single::arrangeCore(Size size) {
    const auto edge = plus(padding, borderThickness);
    const Size in = less(size, edge);
    if (child) child->arrange({f(edge.Left), f(edge.Top), in.Width, in.Height});
}
void Single::paintCore(Painter& p) { p.box(w, ht, background.get(), borderBrush.get(), borderThickness, radius); }

void Content0::arrangeCore(Size size) {
    if (!child) return;
    const auto edge = plus(padding, borderThickness);
    const Size in = less(size, edge), d = child->desired;
    Rect slot{f(edge.Left), f(edge.Top), in.Width, in.Height};
    if (contentH != X::HorizontalAlignment::Stretch) {
        slot.Width = std::min(in.Width, d.Width);
        if (contentH == X::HorizontalAlignment::Center) slot.X += (in.Width - slot.Width) / 2;
        if (contentH == X::HorizontalAlignment::Right) slot.X += in.Width - slot.Width;
    }
    if (contentV != X::VerticalAlignment::Stretch) {
        slot.Height = std::min(in.Height, d.Height);
        if (contentV == X::VerticalAlignment::Center) slot.Y += (in.Height - slot.Height) / 2;
        if (contentV == X::VerticalAlignment::Bottom) slot.Y += in.Height - slot.Height;
    }
    child->arrange(slot);
}

void Button0::paintCore(Painter& p) {
    if (!isEnabled()) p.opacity *= 0.38;
    Single::paintCore(p);
    if (pressed) p.fill({0, 0, w, ht}, radius, p.use(ink()->color, 0.12).get());
}

Size Viewbox0::measureCore(Size available) {
    if (!child) return {0, 0};
    const Size d = child->measure({INFINITY, INFINITY});
    scale = std::min(d.Width > 0 ? available.Width / d.Width : INFINITY, d.Height > 0 ? available.Height / d.Height : INFINITY);
    if (std::isinf(scale) || direction == X::Controls::StretchDirection::DownOnly) scale = std::min(scale, 1.f);
    if (direction == X::Controls::StretchDirection::UpOnly) scale = std::max(scale, 1.f);
    return {d.Width * scale, d.Height * scale};
}
void Viewbox0::arrangeCore(Size size) {
    if (!child) return;
    const Size d = child->desired;
    if (d.Width <= 0 || d.Height <= 0) return;
    float to = std::min(size.Width / d.Width, size.Height / d.Height);
    if (direction == X::Controls::StretchDirection::DownOnly) to = std::min(to, 1.f);
    if (direction == X::Controls::StretchDirection::UpOnly) to = std::max(to, 1.f);
    scale = to > 0 ? to : 1;
    child->arrange({(size.Width / scale - d.Width) / 2, (size.Height / scale - d.Height) / 2, d.Width, d.Height});
}

Size Scroll0::measureCore(Size available) {
    const Size in = less(available, padding);
    const Size d = child ? child->measure({in.Width, vertical == X::Controls::ScrollBarVisibility::Disabled ? in.Height : INFINITY}) : Size{0, 0};
    return more({d.Width, std::min(d.Height, in.Height)}, padding);
}
void Scroll0::arrangeCore(Size size) {
    const Size in = less(size, padding);
    extent = child ? f(child->desired.Height + padding.Top + padding.Bottom) : 0;
    offset = std::max(0.f, std::min(offset, extent - ht));
    if (child) child->arrange({f(padding.Left), f(padding.Top) - offset, in.Width, std::max(in.Height, child->desired.Height)});
}
void Scroll0::scrollTo(float to) {
    to = std::max(0.f, std::min(to, extent - ht));
    if (to == offset) return;
    if (child) child->y += offset - to;
    offset = to;
    movedAt = now();
    changed(false);
}
void Scroll0::paintCore(Painter& p) {
    Single::paintCore(p);
}

// MARK: Text

Size Text0::measureCore(Size available) {
    layOut(*this, std::wstring(text), wrapping == X::TextWrapping::NoWrap && trimming == X::TextTrimming::None ? INFINITY : available.Width);
    return layout->used;
}
void Text0::arrangeCore(Size size) {
    // (Centred or trimmed text is laid out in the width it has; one line's own width otherwise will do.)
    if (alignment != X::TextAlignment::Left || layout == nullptr || size.Width < layout->used.Width) layOut(*this, std::wstring(text), size.Width);
}
void Text0::paintCore(Painter& p) {
    if (!layout || text.empty()) return;
    if (auto with = p.use(ink(), {0, 0, w, ht})) p.c->DrawTextLayout({0, 0}, layout->d.get(), with.get(), maxLines > 0 ? D2D1_DRAW_TEXT_OPTIONS_CLIP : D2D1_DRAW_TEXT_OPTIONS_NONE);
}

winrt::hstring Input0::shown() const { return secret ? winrt::hstring(std::wstring(text.size(), L'\u2022')) : text; }
Size Input0::measureCore(Size available) {
    const Size in = less(available, padding);
    layOut(*this, shown().empty() ? L" " : std::wstring(shown()), acceptsReturn ? in.Width : INFINITY);
    return more(layout->used, padding);
}
void Input0::paintCore(Painter& p) {
    if (!layout) return;
    p.c->PushAxisAlignedClip({0, 0, w, ht}, D2D1_ANTIALIAS_MODE_ALIASED);
    auto with = p.use(ink(), {0, 0, w, ht});
    float cx = 0, cy = 0;
    DWRITE_HIT_TEST_METRICS m{};
    layout->d->HitTestTextPosition(UINT32(text.size()), FALSE, &cx, &cy, &m);
    // (The end stays in sight, where the caret is.)
    const float room = f(w - padding.Left - padding.Right), left = f(padding.Left) - std::max(0.f, cx - room);
    if (with && !text.empty()) p.c->DrawTextLayout({left, f(padding.Top)}, layout->d.get(), with.get());
    if (focused && with) {
        animating = true;
        if (now() / 530 % 2 == 0) p.c->FillRectangle({left + cx, f(padding.Top) + cy, left + cx + 1.5f, f(padding.Top) + cy + m.height}, with.get());
    }
    p.c->PopAxisAlignedClip();
}
void Input0::type(wchar_t c) {
    if (readOnly) return;
    std::wstring t(text);
    if (c == 8) {
        if (t.empty()) return;
        t.pop_back();
        if (!t.empty() && t.back() >= 0xD800 && t.back() < 0xDC00) t.pop_back();
    } else {
        if (c == 13) c = L'\n';
        if ((c < 32 && !(c == L'\n' && acceptsReturn)) || (maxLength > 0 && int(t.size()) >= maxLength)) return;
        t += c;
    }
    text = winrt::hstring(t);
    changed();
    hold(shared_from_this(), textChanged);
}

// MARK: Pictures and shapes

namespace {

/// The path mini-language of SVG and XAML.
com_ptr<ID2D1PathGeometry1> parsePath(std::wstring const& d) {
    com_ptr<ID2D1PathGeometry1> path;
    check_hresult(dev.factory->CreatePathGeometry(path.put()));
    com_ptr<ID2D1GeometrySink> s;
    check_hresult(path->Open(s.put()));
    size_t i = 0;
    auto skip = [&] { while (i < d.size() && (iswspace(d[i]) || d[i] == L',')) i++; };
    auto more = [&] { skip(); return i < d.size() && (iswdigit(d[i]) || d[i] == L'-' || d[i] == L'+' || d[i] == L'.'); };
    auto number = [&]() -> float {
        skip();
        const size_t from = i;
        if (i < d.size() && (d[i] == L'-' || d[i] == L'+')) i++;
        bool dot = false;
        while (i < d.size() && (iswdigit(d[i]) || (d[i] == L'.' && !dot))) dot |= d[i++] == L'.';
        if (i < d.size() && (d[i] == L'e' || d[i] == L'E')) {
            i++;
            if (i < d.size() && (d[i] == L'-' || d[i] == L'+')) i++;
            while (i < d.size() && iswdigit(d[i])) i++;
        }
        if (i == from) { i = d.size(); return 0; }
        return wcstof(d.substr(from, i - from).c_str(), nullptr);
    };
    // (An arc's flags may stand together with what follows: "a2 2 0 012 2".)
    auto flag = [&] { skip(); return i < d.size() && d[i++] == L'1'; };
    D2D1_POINT_2F at{0, 0}, start{0, 0}, control{0, 0};
    wchar_t command = 0, before = 0;
    bool open = false;
    s->SetFillMode(D2D1_FILL_MODE_ALTERNATE);
    auto begin = [&] { if (!open) { s->BeginFigure(at, D2D1_FIGURE_BEGIN_FILLED); start = at; open = true; } };
    while (skip(), i < d.size()) {
        if (iswalpha(d[i])) command = d[i++];
        else if (!command) break;
        else if (command == L'M') command = L'L';
        else if (command == L'm') command = L'l';
        const bool relative = iswlower(command) != 0;
        const D2D1_POINT_2F from = at;
        auto point = [&]() -> D2D1_POINT_2F { const float px = number(), py = number(); return relative ? D2D1_POINT_2F{from.x + px, from.y + py} : D2D1_POINT_2F{px, py}; };
        const wchar_t c = wchar_t(towupper(command));
        if (c == L'F') {
            if (flag()) s->SetFillMode(D2D1_FILL_MODE_WINDING);
            command = 0;
            continue;
        }
        if (c == L'Z') {
            if (open) s->EndFigure(D2D1_FIGURE_END_CLOSED);
            open = false;
            at = start;
            command = 0;
            before = c;
            continue;
        }
        if (!more()) break;
        if (c == L'M') {
            if (open) s->EndFigure(D2D1_FIGURE_END_OPEN);
            open = false;
            at = point();
            begin();
        } else if (begin(), c == L'L') {
            s->AddLine(at = point());
        } else if (c == L'H') {
            at.x = number() + (relative ? from.x : 0);
            s->AddLine(at);
        } else if (c == L'V') {
            at.y = number() + (relative ? from.y : 0);
            s->AddLine(at);
        } else if (c == L'C' || c == L'S') {
            const D2D1_POINT_2F mirrored = before == L'C' || before == L'S' ? D2D1_POINT_2F{2 * from.x - control.x, 2 * from.y - control.y} : from;
            const D2D1_POINT_2F a = c == L'C' ? point() : mirrored;
            control = point();
            at = point();
            s->AddBezier(D2D1::BezierSegment(a, control, at));
        } else if (c == L'Q' || c == L'T') {
            const D2D1_POINT_2F mirrored = before == L'Q' || before == L'T' ? D2D1_POINT_2F{2 * from.x - control.x, 2 * from.y - control.y} : from;
            control = c == L'Q' ? point() : mirrored;
            at = point();
            s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(control, at));
        } else if (c == L'A') {
            const float rx = std::fabs(number()), ry = std::fabs(number()), turn = number();
            const bool large = flag(), sweep = flag();
            at = point();
            s->AddArc(D2D1::ArcSegment(at, {rx, ry}, turn, sweep ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                                       large ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
        } else {
            break;
        }
        before = c;
    }
    if (open) s->EndFigure(D2D1_FIGURE_END_OPEN);
    if (FAILED(s->Close())) say("path: not understood: " + winrt::to_string(d.substr(0, 60)));
    return path;
}

} // namespace

void Path0::paintCore(Painter& p) {
    // (One geometry for each icon, however many places show it.)
    static std::map<std::wstring, com_ptr<ID2D1PathGeometry1>> known;
    auto& g = known[data];
    if (!g) g = parsePath(data);
    if (auto with = p.use(ink(), {0, 0, w, ht})) p.c->FillGeometry(g.get(), with.get());
}

Size Shape0::measureCore(Size) {
    Size s{0, 0};
    for (auto& q : points) s = {std::max(s.Width, q.X), std::max(s.Height, q.Y)};
    return s;
}
void Shape0::paintCore(Painter& p) {
    const D2D1_RECT_F all{0, 0, w, ht};
    const float t = stroke ? f(thickness) : 0;
    const D2D1_ELLIPSE e{{w / 2, ht / 2}, (w - t) / 2, (ht - t) / 2};
    if (auto with = p.use(fill.get(), all)) kind == 0 ? p.c->FillEllipse(e, with.get()) : p.c->FillRectangle(all, with.get());
    if (auto with = p.use(stroke.get(), all)) {
        if (kind == 0) p.c->DrawEllipse(e, with.get(), t);
        else if (kind == 1) p.c->DrawRectangle({t / 2, t / 2, w - t / 2, ht - t / 2}, with.get(), t);
        else for (size_t k = 1; k < points.size(); k++) p.c->DrawLine({points[k - 1].X, points[k - 1].Y}, {points[k].X, points[k].Y}, with.get(), t);
    }
}

Size Picture0::measureCore(Size available) {
    Picture* p = source ? pictureOf(*source) : nullptr;
    if (!p) return {0, 0};
    float k = std::min(available.Width / p->width, available.Height / p->height);
    if (std::isinf(k)) k = 1;
    return {p->width * k, p->height * k};
}
void Picture0::paintCore(Painter& p) {
    Picture* shown = source ? pictureOf(*source) : nullptr;
    if (!shown) return;
    p.c->PushAxisAlignedClip({0, 0, w, ht}, D2D1_ANTIALIAS_MODE_ALIASED);
    p.push(Painter::fit(*shown, {0, 0, w, ht}, stretch));
    p.c->DrawBitmap(shown->bitmap.get(), nullptr, f(p.opacity), D2D1_INTERPOLATION_MODE_LINEAR);
    p.pop();
    p.c->PopAxisAlignedClip();
}

void Progress0::paintCore(Painter& p) {
    if (ring) {
        if (!running) return;
        animating = true;
        // Material's: an arc that turns and grows and shrinks.
        const double t = now() % 100000 / 1000.0, turn = t * 0.75, sweep = 0.4 + 0.3 * std::sin(t * 4.2);
        const float t2 = std::max(2.f, w / 12), r = (std::min(w, ht) - t2) / 2;
        auto on = [&](double a) { return D2D1_POINT_2F{f(w / 2 + r * std::cos(a * 6.28318531)), f(ht / 2 + r * std::sin(a * 6.28318531))}; };
        com_ptr<ID2D1PathGeometry1> path;
        check_hresult(dev.factory->CreatePathGeometry(path.put()));
        com_ptr<ID2D1GeometrySink> s;
        check_hresult(path->Open(s.put()));
        s->BeginFigure(on(turn), D2D1_FIGURE_BEGIN_HOLLOW);
        s->AddArc(D2D1::ArcSegment(on(turn + sweep), {r, r}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, sweep > 0.5 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
        s->EndFigure(D2D1_FIGURE_END_OPEN);
        s->Close();
        if (auto with = p.use(ink(), {0, 0, w, ht})) p.c->DrawGeometry(path.get(), with.get(), t2);
        return;
    }
    const X::CornerRadius round{0, 0, 0, 0};
    p.fill({0, 0, w, ht}, round, p.use(background.get(), {0, 0, w, ht}).get());
    if (!running) {
        const double part = maximum > minimum ? clampTo((value - minimum) / (maximum - minimum), 0, 1) : 0;
        p.fill({0, 0, f(w * part), ht}, round, p.use(ink(), {0, 0, w, ht}).get());
        return;
    }
    animating = true;
    const double t = now() % 2000 / 2000.0;
    const float a = f(w * clampTo(t * 1.5 - 0.5, 0, 1)), b = f(w * clampTo(t * 1.5, 0, 1));
    p.fill({a, 0, b, ht}, round, p.use(ink(), {0, 0, w, ht}).get());
}

// MARK: The list of lines

void List0::use(winrt::Windows::Foundation::Collections::IObservableVector<IInspectable> const& to) {
    if (items) items.VectorChanged(token);
    items = to;
    rows.clear();
    stale = true;
    changed();
    if (!items) return;
    token = items.VectorChanged([this](auto&&, winrt::Windows::Foundation::Collections::IVectorChangedEventArgs const& e) {
        using winrt::Windows::Foundation::Collections::CollectionChange;
        const auto what = e.CollectionChange();
        const size_t at = e.Index();
        if (!stale && what == CollectionChange::ItemInserted && at <= rows.size()) rows.insert(rows.begin() + at, nullptr);
        else if (!stale && what == CollectionChange::ItemRemoved && at < rows.size()) rows.erase(rows.begin() + at);
        else if (!stale && what == CollectionChange::ItemChanged && at < rows.size()) rows[at] = nullptr;
        else stale = true;
        changed();
    });
}
List0::~List0() { if (items) items.VectorChanged(token); }

Size List0::measureCore(Size available) {
    const uint32_t n = items ? items.Size() : 0;
    if (stale || rows.size() != n) rows.assign(n, nullptr);
    stale = false;
    const auto pad = container ? container->padding : X::Thickness{};
    double sum = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (!rows[i]) {
            auto t = std::make_shared<Text0>();
            t->text = winrt::unbox_value_or<winrt::hstring>(items.GetAt(i), L"");
            if (line) {
                t->family = line->family, t->size = line->size;
                t->foreground = std::make_shared<Brush0>();
                t->foreground->color = line->color;
            }
            t->wrapping = X::TextWrapping::Wrap;
            t->margin = pad;
            rows[i] = t;
        }
        sum += rows[i]->measure({available.Width, INFINITY}).Height;
    }
    extent = f(sum);
    return {available.Width, std::min(available.Height, extent)};
}
void List0::arrangeCore(Size size) {
    if (toEnd) offset = extent;
    toEnd = false;
    offset = std::max(0.f, std::min(offset, extent - ht));
    float at = 0;
    for (auto& r : rows) {
        r->arrange({0, at, size.Width, r->desired.Height});
        at += r->desired.Height;
    }
}
void List0::paintCore(Painter& p) {
    Single::paintCore(p);
    p.c->PushAxisAlignedClip({0, 0, w, ht}, D2D1_ANTIALIAS_MODE_ALIASED);
    p.push(D2D1::Matrix3x2F::Translation(0, -offset));
    for (auto& r : rows)
        if (r->y + r->ht >= offset && r->y <= offset + ht) r->paint(p);
    p.pop();
    p.c->PopAxisAlignedClip();
}

// MARK: Timers, resources, markup

void Timer0::start() {
    due = now() + std::max(1ll, interval / 10000);
    if (on) return;
    on = true;
    timers.push_back(std::static_pointer_cast<Timer0>(shared_from_this()));
}
void Timer0::stop() {
    on = false;
    std::erase_if(timers, [this](auto& t) { auto p = t.lock(); return !p || p.get() == this; });
}

std::shared_ptr<Dictionary0> applicationResources() {
    static auto all = std::make_shared<Dictionary0>();
    return all;
}

namespace {
std::wstring attribute(std::wstring const& in, const wchar_t* name, size_t from = 0) {
    const std::wstring key = std::wstring(name) + L"=\"";
    const size_t at = in.find(key, from);
    if (at == std::wstring::npos) return {};
    return in.substr(at + key.size(), in.find(L'"', at + key.size()) - at - key.size());
}
std::wstring setter(std::wstring const& in, const wchar_t* property) {
    const size_t at = in.find(std::wstring(L"Property=\"") + property + L"\"");
    return at == std::wstring::npos ? std::wstring() : attribute(in, L"Value", at);
}
X::Thickness thickness(std::wstring const& t) {
    std::vector<double> n;
    for (size_t at = 0; at < t.size();) {
        n.push_back(wcstod(t.c_str() + at, nullptr));
        at = t.find(L',', at);
        if (at == std::wstring::npos) break;
        at++;
    }
    if (n.size() == 4) return {n[0], n[1], n[2], n[3]};
    if (n.size() == 2) return {n[0], n[1], n[0], n[1]};
    return n.empty() ? X::Thickness{} : X::Thickness{n[0], n[0], n[0], n[0]};
}
} // namespace

Ptr readMarkup(std::wstring const& x) {
    const size_t at = x.find(L'<');
    auto is = [&](const wchar_t* tag) { return at != std::wstring::npos && x.compare(at + 1, wcslen(tag), tag) == 0; };
    if (is(L"PathIcon")) {
        auto p = std::make_shared<Path0>();
        p->data = attribute(x, L"Data");
        return p;
    }
    if (is(L"DataTemplate")) {
        auto t = std::make_shared<DataTemplate0>();
        t->family = attribute(x, L"FontFamily");
        t->size = wcstod(attribute(x, L"FontSize").c_str(), nullptr);
        std::wstring c = attribute(x, L"Foreground");
        unsigned long v = c.empty() ? 0xFFFFFFFF : wcstoul(c.c_str() + 1, nullptr, 16);
        if (c.size() == 7) v |= 0xFF000000;
        t->color = {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
        return t;
    }
    if (is(L"Style")) {
        auto s = std::make_shared<Style0>();
        s->padding = thickness(setter(x, L"Padding"));
        return s;
    }
    if (is(L"ResourceDictionary")) {
        auto d = std::make_shared<Dictionary0>();
        for (size_t from = x.find(L"<Style x:Key"); from != std::wstring::npos;) {
            const size_t next = x.find(L"<Style x:Key", from + 1);
            const std::wstring one = x.substr(from, next == std::wstring::npos ? next : next - from);
            auto s = std::make_shared<Style0>();
            s->radius = wcstod(attribute(one, L"CornerRadius").c_str(), nullptr);
            d->items.push_back({attribute(one, L"x:Key"), s});
            from = next;
        }
        return d;
    }
    throw winrt::hresult_not_implemented(L"MiniXaml: this markup is not one it reads");
}

// MARK: The window

namespace {

struct Touch {
    bool down = false, dragging = false;
    float x0 = 0, y0 = 0, x = 0, y = 0;
    unsigned long long at = 0;
    ElementPtr on;
    std::shared_ptr<Button0> button;
    std::shared_ptr<Scroll0> scroll;
} finger;

ElementPtr shared(Element* e) { return e ? std::static_pointer_cast<Element>(e->shared_from_this()) : nullptr; }

/// The element under a place given in `e`'s own coordinates.
Element* under(Element& e, float x, float y) {
    if (!e.visible || !e.hitTest || x < 0 || y < 0 || x >= e.w || y >= e.ht) return nullptr;
    Element* found = nullptr;
    int z = INT_MIN;
    const auto box = dynamic_cast<Viewbox0*>(&e);
    const float k = box ? box->scale : 1;
    e.each([&](Element& c) {
        if (c.z < z) return;
        if (Element* in = under(c, x / k - c.x, y / k - c.y)) found = in, z = c.z;
    });
    return found ? found : e.solid() ? &e : nullptr;
}

void showKeyboard(bool on) {
    try {
        auto pane = winrt::Windows::UI::ViewManagement::InputPane::GetForCurrentView();
        // (Windows Phone 8.1's IInputPaneControl became Windows 10's IInputPane2, with the same two methods.)
        winrt::Windows::UI::ViewManagement::IInputPane2 control{nullptr};
        static const winrt::guid ids[] = {winrt::guid_of<winrt::Windows::UI::ViewManagement::IInputPaneControl>(),
                                          winrt::guid_of<winrt::Windows::UI::ViewManagement::IInputPane2>()};
        for (auto& id : ids)
            if (!control) winrt::get_unknown(pane)->QueryInterface(id, winrt::put_abi(control));
        const bool ok = control && (on ? control.TryShow() : control.TryHide());
        say(std::string("keyboard: ") + (on ? "show " : "hide ") + (ok ? "ok" : "refused"));
    } catch (const winrt::hresult_error& e) {
        say("keyboard: " + winrt::to_string(e.message()));
    }
}
void focusOn(std::shared_ptr<Input0> to) {
    auto was = std::dynamic_pointer_cast<Input0>(focus.lock());
    if (was == to) return;
    focus = to;
    if (was) {
        was->focused = false;
        was->hold(was, was->lostFocus);
    }
    if (to) {
        to->focused = true;
        to->hold(to, to->gotFocus);
    }
    showKeyboard(bool(to));
    changed();
}

void pressed(float x, float y) {
    finger = {};
    finger.down = true;
    finger.x0 = finger.x = x, finger.y0 = finger.y = y, finger.at = now();
    finger.on = shared(under(*rootElement, x, y));
    for (Element* e = finger.on.get(); e; e = e->parent) {
        if (!finger.button && !finger.scroll)
            if (auto b = dynamic_cast<Button0*>(e); b && b->isEnabled()) finger.button = std::static_pointer_cast<Button0>(b->shared_from_this());
        if (auto s = dynamic_cast<Scroll0*>(e); s && !finger.scroll && s->extent > s->ht) finger.scroll = std::static_pointer_cast<Scroll0>(s->shared_from_this());
    }
    if (finger.scroll) finger.scroll->speed = 0;
    if (finger.button) finger.button->pressed = true, changed(false);
}
void moved(float x, float y) {
    if (!finger.down) return;
    if (!finger.dragging && (std::fabs(x - finger.x0) > kSlop || std::fabs(y - finger.y0) > kSlop)) {
        finger.dragging = true;
        if (finger.button) finger.button->pressed = false, changed(false);
    }
    const auto t = now();
    if (finger.dragging && finger.scroll) {
        finger.scroll->scrollTo(finger.scroll->offset + finger.y - y);
        if (t > finger.at) finger.scroll->speed = finger.scroll->speed * 0.4f + (finger.y - y) / float(t - finger.at) * 0.6f; // units a millisecond
    }
    if (t > finger.at || !finger.dragging) finger.at = t;
    finger.x = x, finger.y = y;
}
void released(bool counts) {
    if (!finger.down) return;
    const Touch was = finger;
    finger = {};
    if (was.button) was.button->pressed = false, changed(false);
    if (was.dragging) {
        if (was.scroll && now() - was.at > 60) was.scroll->speed = 0; // held still before it was let go
        return;
    }
    if (!counts) return;
    auto input = std::dynamic_pointer_cast<Input0>(was.on);
    if (!was.button || input) focusOn(input);
    if (was.button) return was.button->hold(was.button, was.button->click);
    for (ElementPtr e = was.on; e; e = shared(e->parent))
        if (!e->tapped.empty()) return e->hold(e, e->tapped);
}

/// The scrolling that goes on after the finger.
void coast(Element& e, float ms) {
    if (!e.visible) return;
    if (auto s = dynamic_cast<Scroll0*>(&e); s && s->speed != 0 && !(finger.down && finger.scroll.get() == s)) {
        const float was = s->offset;
        s->scrollTo(s->offset + s->speed * ms);
        s->speed *= std::pow(0.997f, ms);
        if (s->offset == was || std::fabs(s->speed) < 0.02f) s->speed = 0;
        else animating = true;
    }
    e.each([ms](Element& c) { coast(c, ms); });
}

void makeDevice(WC::CoreWindow const& window) {
    com_ptr<ID3D11Device> d3d;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0, D3D_FEATURE_LEVEL_9_3};
    D3D_FEATURE_LEVEL level{};
    check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 3, D3D11_SDK_VERSION, d3d.put(), &level, nullptr));
    d3d->GetImmediateContext(dev.d3d.put());
    auto dxgi = d3d.as<IDXGIDevice>();
    D2D1_FACTORY_OPTIONS options{};
    check_hresult(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &options, dev.factory.put_void()));
    com_ptr<ID2D1Device> d2d;
    check_hresult(dev.factory->CreateDevice(dxgi.get(), d2d.put()));
    check_hresult(d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, dev.ctx.put()));
    com_ptr<IDXGIAdapter> adapter;
    check_hresult(dxgi->GetAdapter(adapter.put()));
    com_ptr<IDXGIFactory2> factory;
    check_hresult(adapter->GetParent(__uuidof(IDXGIFactory2), factory.put_void()));
    const auto bounds = window.Bounds();
    DXGI_SWAP_CHAIN_DESC1 desc{};
    // (The window is told in view pixels, 480 wide on the Mi 4: the screen has ResolutionScale as many.)
    // DisplayInformation is refused a native XAP (E_FAIL): DisplayProperties, Windows Phone 8's, then the screen itself.
    float raw = 0;
    try {
        raw = int(winrt::Windows::Graphics::Display::DisplayProperties::ResolutionScale()) / 100.f;
        say("resolution scale " + std::to_string(raw));
    } catch (const winrt::hresult_error& e) {
        say("resolution scale: " + std::to_string(unsigned(e.code())));
    }
    com_ptr<IDXGIOutput> output;
    DXGI_OUTPUT_DESC screen{};
    if (SUCCEEDED(adapter->EnumOutputs(0, output.put())) && SUCCEEDED(output->GetDesc(&screen))) {
        const auto& r = screen.DesktopCoordinates;
        say("the screen: " + std::to_string(r.right - r.left) + "x" + std::to_string(r.bottom - r.top));
        if (raw < 1) raw = std::min(r.right - r.left, r.bottom - r.top) / bounds.Width;
    }
    if (raw < 1 || raw > 4) raw = 1;
    dev.touch = kWidth / bounds.Width;
    desc.Width = UINT(std::lround(bounds.Width * raw)), desc.Height = UINT(std::lround(bounds.Height * raw));
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    HRESULT hr = factory->CreateSwapChainForCoreWindow(d3d.get(), winrt::get_unknown(window), &desc, nullptr, dev.chain.put());
    if (FAILED(hr)) { // Windows Phone 8's own way
        say("swap chain: flip refused, " + std::to_string(unsigned(hr)));
        desc.BufferCount = 1;
        desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        check_hresult(factory->CreateSwapChainForCoreWindow(d3d.get(), winrt::get_unknown(window), &desc, nullptr, dev.chain.put()));
    }
    com_ptr<IDXGISurface> surface;
    check_hresult(dev.chain->GetBuffer(0, __uuidof(IDXGISurface), surface.put_void()));
    const auto how = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
    check_hresult(dev.ctx->CreateBitmapFromDxgiSurface(surface.get(), &how, dev.target.put()));
    dev.ctx->SetTarget(dev.target.get());
    dev.ctx->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    check_hresult(dev.ctx->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1), dev.brush.put()));
    dev.width = float(desc.Width), dev.height = float(desc.Height);
    dev.scale = dev.width / kWidth;
    check_hresult(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dev.write.put_void())));
    check_hresult(dev.write->GetSystemFontCollection(dev.system.put()));
    auto loader = winrt::make<FontLoader>();
    dev.write->RegisterFontCollectionLoader(loader.get());
    hr = dev.write->CreateCustomFontCollection(loader.get(), L"m", 2, dev.own.put());
    char b[200];
    sprintf_s(b, "screen: %.0fx%.0f, scale %.2f, level %x, own fonts %08x: %u families", dev.width, dev.height, dev.scale, unsigned(level), unsigned(hr),
              dev.own ? dev.own->GetFontFamilyCount() : 0);
    say(b);
}

void layout() {
    for (int pass = 0; pass < 4 && layoutWanted; pass++) {
        layoutWanted = false;
        const Size all{dev.width / dev.scale, dev.height / dev.scale};
        rootElement->measure(all);
        rootElement->arrange({0, 0, all.Width, all.Height});
        auto tell = std::move(resized);
        resized.clear();
        for (auto& [who, size] : tell)
            if (auto e = std::static_pointer_cast<Element>(who.lock())) {
                if (size) e->hold(e, e->sizeChanged);
                else e->hold(e, std::exchange(e->loaded, {}));
            }
    }
}

void frame() {
    layout();
    paintWanted = false;
    animating = false;
    dev.ctx->BeginDraw();
    dev.ctx->SetTransform(D2D1::Matrix3x2F::Scale(dev.scale, dev.scale));
    dev.ctx->Clear(D2D1::ColorF(0, 0, 0));
    Painter p{dev.ctx.get()};
    rootElement->paint(p);
    check_hresult(dev.ctx->EndDraw());
    // (A flip chain takes its target off after each frame.)
    const HRESULT hr = dev.chain->Present(1, 0);
    if (FAILED(hr)) winrt::throw_hresult(hr);
}

} // namespace

bool screenshot(std::wstring const& file) {
    if (!rootElement) return false;
    const auto how = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
    const auto back = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, how.pixelFormat);
    const D2D1_SIZE_U size{UINT(dev.width), UINT(dev.height)};
    com_ptr<ID2D1Bitmap1> drawn, read;
    HRESULT hr = dev.ctx->CreateBitmap(size, nullptr, 0, &how, drawn.put());
    if (SUCCEEDED(hr)) hr = dev.ctx->CreateBitmap(size, nullptr, 0, &back, read.put());
    if (FAILED(hr)) { say("screenshot: " + std::to_string(unsigned(hr))); return false; }
    layout();
    dev.ctx->SetTarget(drawn.get());
    dev.ctx->BeginDraw();
    dev.ctx->SetTransform(D2D1::Matrix3x2F::Scale(dev.scale, dev.scale));
    Painter p{dev.ctx.get()};
    rootElement->paint(p);
    hr = dev.ctx->EndDraw();
    dev.ctx->SetTarget(dev.target.get());
    D2D1_MAPPED_RECT m{};
    if (SUCCEEDED(hr)) hr = read->CopyFromBitmap(nullptr, drawn.get(), nullptr);
    if (SUCCEEDED(hr)) hr = read->Map(D2D1_MAP_OPTIONS_READ, &m);
    if (FAILED(hr)) { say("screenshot: " + std::to_string(unsigned(hr))); return false; }
    BITMAPFILEHEADER fh{0x4D42, DWORD(54 + size.width * size.height * 4), 0, 0, 54};
    BITMAPINFOHEADER ih{40, LONG(size.width), -LONG(size.height), 1, 32, 0, 0, 0, 0, 0, 0};
    HANDLE out = CreateFile2(file.c_str(), GENERIC_WRITE, 0, CREATE_ALWAYS, nullptr);
    DWORD n;
    if (out != INVALID_HANDLE_VALUE) {
        WriteFile(out, &fh, 14, &n, nullptr);
        WriteFile(out, &ih, 40, &n, nullptr);
        for (UINT y = 0; y < size.height; y++) WriteFile(out, m.bits + y * m.pitch, size.width * 4, &n, nullptr);
        CloseHandle(out);
    }
    read->Unmap();
    return out != INVALID_HANDLE_VALUE;
}

void touch(float x, float y, float toX, float toY) {
    layout();
    pressed(x, y);
    if (x != toX || y != toY) moved((x + toX) / 2, (y + toY) / 2), moved(toX, toY);
    released(true);
}

void run(std::function<ElementPtr()> root, std::function<bool()> back, std::function<void(const std::string&)> log) {
    logTo = std::move(log);
    auto window = WC::CoreWindow::GetForCurrentThread();
    makeDevice(window);
    rootElement = root();
    auto place = [](WC::PointerEventArgs const& e) {
        const auto p = e.CurrentPoint().Position();
        return winrt::Windows::Foundation::Point{p.X * dev.touch, p.Y * dev.touch};
    };
    const auto e1 = window.PointerPressed([=](auto&&, WC::PointerEventArgs const& e) { const auto p = place(e); pressed(p.X, p.Y); });
    const auto e2 = window.PointerMoved([=](auto&&, WC::PointerEventArgs const& e) { const auto p = place(e); moved(p.X, p.Y); });
    const auto e3 = window.PointerReleased([=](auto&&, WC::PointerEventArgs const& e) { const auto p = place(e); moved(p.X, p.Y); released(true); });
    const auto e4 = window.PointerCaptureLost([=](auto&&, auto&&) { released(false); });
    const auto e5 = window.CharacterReceived([](auto&&, WC::CharacterReceivedEventArgs const& e) {
        if (auto in = std::dynamic_pointer_cast<Input0>(focus.lock())) in->type(wchar_t(e.KeyCode()));
    });
    window.Closed([](auto&&, auto&&) { running = false; });
    const auto e6 = window.VisibilityChanged([](auto&&, auto&&) { changed(false); });
    const auto e7 = window.Dispatcher().AcceleratorKeyActivated([back](auto&&, WC::AcceleratorKeyEventArgs const& e) {
        if (e.VirtualKey() == winrt::Windows::System::VirtualKey::GoBack && e.EventType() == WC::CoreAcceleratorKeyEventType::KeyDown && back) e.Handled(back());
    });
    auto last = now();
    unsigned frames = 0;
    while (running) {
        const bool visible = window.Visible();
        window.Dispatcher().ProcessEvents(visible ? WC::CoreProcessEventsOption::ProcessAllIfPresent : WC::CoreProcessEventsOption::ProcessOneAndAllPending);
        const auto t = now();
        for (auto& weak : std::vector<std::weak_ptr<Timer0>>(timers))
            if (auto timer = weak.lock(); timer && timer->on && t >= timer->due) {
                timer->due = t + std::max(1ll, timer->interval / 10000);
                for (auto& f : std::vector<Handler>(timer->tick)) f(timer);
            }
        if (visible && rootElement) coast(*rootElement, float(std::min(t - last, 50ull)));
        last = t;
        if (visible && (paintWanted || layoutWanted || animating)) {
            frame();
            if (++frames == 1) say("first frame");
        } else {
            Sleep(8);
        }
    }
    window.PointerPressed(e1), window.PointerMoved(e2), window.PointerReleased(e3), window.PointerCaptureLost(e4);
    window.CharacterReceived(e5), window.VisibilityChanged(e6), window.Dispatcher().AcceleratorKeyActivated(e7);
    rootElement.reset();
    // (A window has one swap chain: this one is gone only once nothing holds its buffer and the device has let go of it.)
    dev.ctx->SetTarget(nullptr);
    dev.target = nullptr, dev.brush = nullptr, dev.ctx = nullptr, dev.chain = nullptr;
    dev.d3d->ClearState();
    dev.d3d->Flush();
}

void stop() { running = false; }

} // namespace mx
