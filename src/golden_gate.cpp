#include "golden_gate.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>

#include <ui/canvas_2d.h>
#include <ui/clipboard.h>
#include <ui/icon.h>
#include <ui/keys.h>
#include <ui/painter.h>
#include <ui/text_field.h>
#include <ui/theme.h>

using namespace cutefish;
using namespace cutefish::ui;
using namespace std::chrono_literals;
using Json = base::json::Value;

namespace {

constexpr std::array<const char*, 5> kModeHints = {
    "Busque ou pergunte",
    "Aplicativos",
    "Arquivos",
    "Ações",
    "Área de transferência",
};

constexpr std::array<const char*, 4> kMenuLabels = {
    "Aplicativos",
    "Arquivos",
    "Ações",
    "Área de transferência",
};

constexpr std::array<const char*, 4> kMenuShortcuts = {
    "Ctrl+1",
    "Ctrl+2",
    "Ctrl+3",
    "Ctrl+4",
};

// Emit one JSON line to the resident controller on stdout.
void sendIpc(Json::Object fields)
{
    std::cout << Json::object(std::move(fields)).serialize() << std::endl;
}

// Compute a proportional pill badge width for action quick-key hints.
double badgeWidthFor(const std::string& text)
{
    if (text == "Add quick keys")
        return 98.0;
    return std::clamp(24.0 + static_cast<double>(text.size()) * 7.2, 42.0, golden_gate::Metrics::badgeMaxW);
}

// Vertical padding inside the detached list card.
double listTopInset(bool hasFilters)
{
    return golden_gate::Metrics::listPadY + (hasFilters ? golden_gate::Metrics::filterBarH : 0.0);
}

// Draw a rounded pill scrollbar inside the right edge of cardRect.
void drawScrollbar(Painter& p, const RectF& cardRect, double topPad, double bottomPad,
                   int firstItem, int visibleItems, int totalItems, bool darkMode)
{
    if (totalItems <= visibleItems || visibleItems <= 0)
        return;
    const double trackH = std::max(24.0, cardRect.height - topPad - bottomPad);
    const double fraction = std::clamp(static_cast<double>(visibleItems) / totalItems, 0.14, 1.0);
    const double thumbH = std::max(24.0, trackH * fraction);
    const double maxOffset = static_cast<double>(totalItems - visibleItems);
    const double ratio = maxOffset > 0.0 ? std::clamp(static_cast<double>(firstItem) / maxOffset, 0.0, 1.0) : 0.0;
    const double thumbY = cardRect.y + topPad + ratio * (trackH - thumbH);
    const double thumbX = cardRect.right() - golden_gate::Metrics::scrollbarInset - golden_gate::Metrics::scrollbarW;
    const Color color = darkMode ? Color::rgb(0xffffff).withAlpha(0.36) : Color::rgb(0x15171a).withAlpha(0.28);
    p.fillRoundedRect({thumbX, thumbY, golden_gate::Metrics::scrollbarW, thumbH},
                     golden_gate::Metrics::scrollbarW * 0.5, color);
}

// Compute the active chip highlight fill color matching SPEC §5.1.
Color chipFillColor(bool active, bool darkMode)
{
    if (darkMode)
        return Color::rgb(0xffffff).withAlpha(active ? 0.20 : 0.0);
    return Color::rgb(0x15171a).withAlpha(active ? 0.14 : 0.0);
}

} // namespace

namespace golden_gate {

double evaluateSpring(double omega0, double zeta, double timeSec)
{
    if (timeSec <= 0.0)
        return 0.0;
    if (zeta < 1.0) {
        // Underdamped oscillator: reproduces the subtle ~1.1% overshoot measured in V2.
        const double omegaD = omega0 * std::sqrt(1.0 - zeta * zeta);
        const double decay = std::exp(-zeta * omega0 * timeSec);
        const double cosTerm = std::cos(omegaD * timeSec);
        const double sinTerm = (zeta * omega0 / omegaD) * std::sin(omegaD * timeSec);
        return 1.0 - decay * (cosTerm + sinTerm);
    }
    if (zeta == 1.0) {
        const double decay = std::exp(-omega0 * timeSec);
        return 1.0 - decay * (1.0 + omega0 * timeSec);
    }
    // Overdamped oscillator.
    const double root = std::sqrt(zeta * zeta - 1.0);
    const double r1 = -omega0 * (zeta - root);
    const double r2 = -omega0 * (zeta + root);
    const double c1 = r2 / (r2 - r1);
    const double c2 = -r1 / (r2 - r1);
    return 1.0 - (c1 * std::exp(r1 * timeSec) + c2 * std::exp(r2 * timeSec));
}

double easeInOutCubic(double t)
{
    const double u = std::clamp(t, 0.0, 1.0);
    return u < 0.5 ? 4.0 * u * u * u : 1.0 - std::pow(-2.0 * u + 2.0, 3.0) / 2.0;
}

double easeOutQuad(double t)
{
    const double u = std::clamp(t, 0.0, 1.0);
    return 1.0 - (1.0 - u) * (1.0 - u);
}

GlassMaterial buildGlassMaterial(bool darkMode)
{
    // Tune all cutefish_surface_blur_v1 parameters documented in SPEC §3 / §5.2.
    GlassMaterial material;
    material.blurSigma = 10.0;
    material.bevel = 14.0;
    material.depth = 16.0;
    material.ior = 1.7;
    material.profile = 2.5;
    material.displacement = 26.0;
    material.chroma = 0.05;
    material.lightAngle = 50.0;
    material.specularIntensity = darkMode ? 0.42 : 0.36;
    material.shininess = 46.0;
    material.sheen = darkMode ? 0.12 : 0.08;
    material.ambientOcclusion = darkMode ? 0.12 : 0.06;
    material.ambientOcclusionRadius = 5.0;
    material.saturation = darkMode ? 1.38 : 1.25;
    material.rim = 1.0;
    if (darkMode) {
        material.tintRed = 0.118;   // #1E1E22 base glass tint (pill scrim drawn in Skia)
        material.tintGreen = 0.118;
        material.tintBlue = 0.133;
        material.tintAlpha = 0.24;
    } else {
        material.tintRed = 0.965;
        material.tintGreen = 0.976;
        material.tintBlue = 0.996;
        material.tintAlpha = 0.26;
    }
    return material;
}

Path buildOutline(const RectF& pillRect, const RectF& cardRect)
{
    Path path;
    path.addRoundedRect(pillRect, Metrics::pillRadius, Metrics::pillRadius);
    if (cardRect.width > 1.0 && cardRect.height > 1.0) {
        const double radius = std::min({Metrics::cardRadius, cardRect.width * 0.5, cardRect.height * 0.5});
        path.addRoundedRect(cardRect, radius, radius);
    }
    return path;
}

void paintPillSurface(Painter& p, const RectF& pillRect, bool darkMode, bool nativeGlass)
{
    Path pillPath;
    pillPath.addRoundedRect(pillRect, Metrics::pillRadius, Metrics::pillRadius);

    // Signature Golden Gate vertical scrim: nearly opaque black at the top
    // fading into warm translucent glass along the lower edge (SPEC §5.1).
    if (darkMode) {
        Canvas2D c(p);
        c.save();
        c.clipToPath(pillPath);
        if (nativeGlass) {
            c.fillLinearGradient(
                {
                    {0.00, {0.0, 0.0, 0.0, 0.86}},
                    {0.15, {0.0, 0.0, 0.0, 0.82}},
                    {0.50, {0.0, 0.0, 0.0, 0.62}},
                    {0.88, {0.04, 0.03, 0.03, 0.39}},
                    {1.00, {0.06, 0.04, 0.04, 0.34}},
                },
                {pillRect.x, pillRect.y}, {pillRect.x, pillRect.bottom()}, true, true);
        } else {
            // Headless / non-Wayland fallback keeps a strictly monotonic vertical
            // luminance ramp (top 10% < mid 50% < bottom 90%, SPEC §8.1).
            c.fillLinearGradient(
                {
                    {0.00, {0.02, 0.02, 0.02, 0.96}},
                    {0.12, {0.03, 0.03, 0.035, 0.95}},
                    {0.50, {0.09, 0.085, 0.095, 0.92}},
                    {0.88, {0.20, 0.175, 0.165, 0.88}},
                    {1.00, {0.24, 0.21, 0.195, 0.86}},
                },
                {pillRect.x, pillRect.y}, {pillRect.x, pillRect.bottom()}, true, true);
        }
        c.restore();

        // Crisp subtle rim highlight (stronger bottom lip matches measured +20..45 L).
        if (!nativeGlass) {
            p.strokePath(pillPath, Color::rgb(0xffffff).withAlpha(0.11), 0.9);
        } else {
            p.strokePath(pillPath, Color::rgb(0xffffff).withAlpha(0.08), 0.75);
        }
        RectF innerRim = pillRect.adjusted(0.8, 0.8, -0.8, -0.8);
        Path lipClip;
        lipClip.addRoundedRect(innerRim, Metrics::pillRadius - 0.8, Metrics::pillRadius - 0.8);
        p.save();
        p.clip({pillRect.x, pillRect.bottom() - Metrics::pillRadius * 0.55, pillRect.width, Metrics::pillRadius * 0.55});
        p.strokePath(lipClip, Color::rgb(0xffffff).withAlpha(nativeGlass ? 0.14 : 0.15), 0.9);
        p.restore();
    } else {
        // Light mode counterpart (no dark scrim, translucent frosted pill).
        p.fillPath(pillPath, LinearGradient::vertical(
            pillRect,
            Color::rgb(0xf8faff).withAlpha(nativeGlass ? 0.62 : 0.92),
            Color::rgb(0xeef2f8).withAlpha(nativeGlass ? 0.48 : 0.86)));
        p.strokePath(pillPath, Color::rgb(0xffffff).withAlpha(nativeGlass ? 0.55 : 0.80), 1.0);
    }
}

void paintCardSurface(Painter& p, const RectF& cardRect, bool darkMode, bool nativeGlass)
{
    if (cardRect.width <= 1.0 || cardRect.height <= 1.0)
        return;
    const double radius = std::min({Metrics::cardRadius, cardRect.width * 0.5, cardRect.height * 0.5});
    Path cardPath;
    cardPath.addRoundedRect(cardRect, radius, radius);

    if (darkMode) {
        // Lighter tint than the pill so the detached card reads as thinner glass (SPEC §5.1).
        p.fillPath(cardPath, LinearGradient::vertical(
            cardRect,
            Color::rgb(0x1f1f24).withAlpha(nativeGlass ? 0.30 : 0.84),
            Color::rgb(0x282423).withAlpha(nativeGlass ? 0.25 : 0.80)));
        // Delicate specular rim along all edges, slightly brighter on top/bottom.
        p.strokePath(cardPath, Color::rgb(0xffffff).withAlpha(nativeGlass ? 0.15 : 0.20), 1.0);
    } else {
        p.fillPath(cardPath, LinearGradient::vertical(
            cardRect,
            Color::rgb(0xfafcff).withAlpha(nativeGlass ? 0.56 : 0.92),
            Color::rgb(0xf1f4fa).withAlpha(nativeGlass ? 0.48 : 0.88)));
        p.strokePath(cardPath, Color::rgb(0x15171a).withAlpha(nativeGlass ? 0.10 : 0.14), 1.0);
    }
}

void drawModeIcon(Painter& p, int modeIndex, PointF center, Color color, double size)
{
    const double s = size / 24.0;
    Path glyph;
    if (modeIndex == 0) {
        // Applications: clean 2x2 rounded grid silhouette.
        for (int j = 0; j < 4; ++j)
            glyph.addRoundedRect({(3.0 + (j % 2) * 10.5) * s, (3.0 + (j / 2) * 10.5) * s, 7.5 * s, 7.5 * s}, 2.0 * s, 2.0 * s);
    } else if (modeIndex == 1) {
        // Files: minimal folder outline.
        glyph.addPolygon({{2.5 * s, 19.5 * s}, {2.5 * s, 5.5 * s}, {9.5 * s, 5.5 * s},
                          {12.2 * s, 8.2 * s}, {21.5 * s, 8.2 * s}, {21.5 * s, 19.5 * s}});
        glyph.moveTo(2.5 * s, 11.0 * s);
        glyph.lineTo(21.5 * s, 11.0 * s);
    } else if (modeIndex == 2) {
        // Actions: stacked diamonds matching I1/I2/V2.
        glyph.addPolygon({{12.0 * s, 2.0 * s}, {22.0 * s, 8.2 * s}, {12.0 * s, 14.4 * s}, {2.0 * s, 8.2 * s}});
        glyph.moveTo(2.0 * s, 14.2 * s);
        glyph.lineTo(12.0 * s, 20.4 * s);
        glyph.lineTo(22.0 * s, 14.2 * s);
    } else {
        // Clipboard: rounded board with top clip and two content strokes.
        glyph.addRoundedRect({4.5 * s, 4.5 * s, 15.0 * s, 17.0 * s}, 2.8 * s, 2.8 * s);
        glyph.addRoundedRect({8.5 * s, 1.8 * s, 7.0 * s, 5.2 * s}, 1.8 * s, 1.8 * s);
        glyph.moveTo(8.5 * s, 11.8 * s);
        glyph.lineTo(15.5 * s, 11.8 * s);
        glyph.moveTo(8.5 * s, 15.8 * s);
        glyph.lineTo(13.5 * s, 15.8 * s);
    }
    glyph.translate(center.x - 12.0 * s, center.y - 12.0 * s);
    p.strokePath(glyph, color, std::max(1.2, 1.65 * s));
}

void drawMicrophoneIcon(Painter& p, PointF center, Color color)
{
    Path glyph;
    // Capsule body.
    glyph.addRoundedRect({-3.6, -8.5, 7.2, 11.2}, 3.6, 3.6);
    // U-shaped cradle around the bottom half of the capsule.
    glyph.arcTo({-6.2, -5.2, 12.4, 10.6}, 180.0, 180.0);
    // Stem and foot.
    glyph.moveTo(0.0, 5.4);
    glyph.lineTo(0.0, 8.5);
    glyph.moveTo(-3.2, 8.5);
    glyph.lineTo(3.2, 8.5);
    glyph.translate(center.x, center.y);
    p.strokePath(glyph, color, 1.45);
}

void drawEllipsisIcon(Painter& p, PointF center, Color color)
{
    constexpr double r = 1.65;
    for (int i = -1; i <= 1; ++i)
        p.fillEllipse({center.x + i * 5.6 - r, center.y - r, r * 2.0, r * 2.0}, color);
}

void drawCaretGlow(Painter& p, const RectF& caretRect, const RectF& pillRect, bool darkMode)
{
    Path pillClip;
    pillClip.addRoundedRect(pillRect, Metrics::pillRadius, Metrics::pillRadius);

    Path caretPath;
    const double rx = caretRect.width * 0.5;
    caretPath.addRoundedRect(caretRect, rx, rx);

    Canvas2D c(p);
    c.save();
    c.clipToPath(pillClip);
    if (darkMode) {
        // Warm additive/Screen halo layers + crisp white core (SPEC §5.4).
        // Canvas2D::setShadow takes blur diameter (~2 * sigma), so radii are
        // scaled to reproduce the ~10-12 px falloff measured in I3/I4 at H=64.
        c.setComposite(Canvas2D::Composite::Screen);
        c.setFillColor({1.0, 0.945, 0.840, 0.58});
        c.setShadow({0.0, 0.0}, 11.0, {1.0, 0.945, 0.840, 0.62});
        c.fillPath(caretPath);
        c.setFillColor({1.0, 0.965, 0.885, 0.82});
        c.setShadow({0.0, 0.0}, 6.0, {1.0, 0.965, 0.885, 0.88});
        c.fillPath(caretPath);
        c.setFillColor({1.0, 0.985, 0.940, 0.94});
        c.setShadow({0.0, 0.0}, 2.8, {1.0, 0.985, 0.940, 0.96});
        c.fillPath(caretPath);
        // Solid bright core.
        c.setShadow({0.0, 0.0}, 0.0, {0.0, 0.0, 0.0, 0.0});
        c.setComposite(Canvas2D::Composite::SourceOver);
        c.setFillColor({1.0, 1.0, 1.0, 1.0});
        c.fillPath(caretPath);
    } else {
        // Subtle cool glow + dark crisp core for light mode.
        c.setFillColor({0.25, 0.52, 0.96, 0.28});
        c.setShadow({0.0, 0.0}, 3.2, {0.25, 0.52, 0.96, 0.32});
        c.fillPath(caretPath);
        c.setShadow({0.0, 0.0}, 0.0, {0.0, 0.0, 0.0, 0.0});
        c.setFillColor({0.09, 0.10, 0.13, 0.92});
        c.fillPath(caretPath);
    }
    c.restore();
}

} // namespace golden_gate

// --- GoldenGatePanel helper views -------------------------------------------

class GoldenGatePanel::InputField final : public TextField {
public:
    std::function<bool(const KeyEvent&)> handle;
    std::function<void(bool)> showPath;
    std::function<void()> onCaretMoved;

    static bool pathKey(uint32_t key)
    {
        return key == 0xffe3 || key == 0xffe4 || key == 0xffeb || key == 0xffec;
    }

    bool keyPress(const KeyEvent& e) override
    {
        const bool handled = handle(e) || TextField::keyPress(e);
        if (onCaretMoved)
            onCaretMoved();
        return handled;
    }

    bool keyRelease(const KeyEvent& e) override
    {
        if (pathKey(e.key))
            showPath(false);
        const bool handled = TextField::keyRelease(e);
        if (onCaretMoved)
            onCaretMoved();
        return handled;
    }

    void pointerPress(const PointerEvent& e) override
    {
        if (text().empty() && e.button == MouseButton::Left) {
            setFocus();
            window()->startMove();
        } else {
            TextField::pointerPress(e);
        }
        if (onCaretMoved)
            onCaretMoved();
    }
};

bool GoldenGatePanel::browsingApps() const
{
    return mode == 1 && field->text().empty() && !quickMenu;
}

bool GoldenGatePanel::filtered() const
{
    return form == Form::None && !looking && !quickMenu && !field->text().empty() && facets.size() > 1;
}

bool GoldenGatePanel::showingMenu() const
{
    return quickMenu && form == Form::None && !looking && !mode && field->text().empty();
}

// Transparent, click-through sibling view stacked above the TextField so the
// glowing caret paints symmetrically over both the pill fill and the edge of
// the placeholder text without intercepting input events.
class GoldenGatePanel::CaretOverlay final : public View {
public:
    std::function<RectF()> caretRectFn;
    std::function<RectF()> pillRectFn;
    std::function<bool()> darkFn;
    std::function<bool()> activeFn;

    bool acceptsPointer() const override { return false; }
    bool acceptsFocus() const override { return false; }

protected:
    void paint(Painter& p) override
    {
        if (!activeFn || !activeFn())
            return;
        const RectF caret = caretRectFn();
        const RectF pill = pillRectFn();
        if (caret.height <= 0.0 || pill.width <= 0.0)
            return;
        golden_gate::drawCaretGlow(p, caret, pill, darkFn());
    }
};

// --- GoldenGatePanel implementation -----------------------------------------

template <class T>
T* GoldenGatePanel::makeChild(View* parent, RectF frame)
{
    auto view = std::make_unique<T>();
    T* ptr = view.get();
    ptr->setGeometry(frame);
    parent->addChild(std::move(view));
    return ptr;
}

Label* GoldenGatePanel::makeLabel(View* parent, RectF frame, double size, int weight)
{
    auto* lbl = makeChild<Label>(parent, frame);
    lbl->setFontSize(size);
    lbl->setWeight(weight);
    lbl->setVerticallyCentered(true);
    return lbl;
}

GoldenGatePanel::GoldenGatePanel(Window& window, int& serial, History& recent,
                                 std::function<void()> closeCallback)
    : host(window)
    , history(recent)
    , generation(serial)
    , closePanel(std::move(closeCallback))
    , isDarkTheme(Theme::current().darkMode)
    , cardAnim(&window)
    , fadeAnim(&window)
{
    host.setBackgroundColor(Color{0, 0, 0, 0});
    host.setUserResizable(false);
    host.setSkipTaskbar(true);
    host.setLevel(WindowLevel::AboveDock);
    host.setResizeAroundCenter(false);
    host.setRestoreId("spotlight-panel");
    applyGlassMaterial();

    // Card size & reveal animation driven by the exact SPEC §6 curves.
    cardAnim.setEasing(Animation::Easing::Linear);
    cardAnim.onUpdate = [this](double t) {
        double p = 0.0;
        if (animUseSpring) {
            p = (t >= 1.0) ? 1.0 : golden_gate::evaluateSpring(animOmega, animZeta, t * animDurationSec);
        } else {
            p = golden_gate::easeOutQuad(t);
        }
        const double w = std::max(0.0, startCardW + p * (targetCardW - startCardW));
        const double h = std::max(0.0, startCardH + p * (targetCardH - startCardH));
        cardRevealAlpha = animIsFadeExpand ? std::clamp(t >= 1.0 ? 1.0 : golden_gate::easeOutQuad(t), 0.0, 1.0) : 1.0;
        curCardW = w;
        curCardH = h;
        const bool hasCard = curCardH > 0.5 && curCardW > 0.5;
        const double winW = hasCard ? std::max(golden_gate::Metrics::pillW, std::ceil(curCardW))
                                    : golden_gate::Metrics::pillW;
        const double winH = hasCard ? golden_gate::Metrics::pillH + golden_gate::Metrics::gap + std::ceil(curCardH)
                                    : golden_gate::Metrics::pillH;
        updateWindowGeometry(winW, winH, hasCard);
        cardContent->setOpacity(cardRevealAlpha);
        if (activeCardKind == CardKind::Menu)
            layoutMenuRows(cardRect());
        else if (activeCardKind == CardKind::Grid)
            layoutGridCells(cardRect());
        else if (activeCardKind == CardKind::List)
            layoutListRows(cardRect());
        requestPaint();
    };

    // Open (~95 ms InOutCubic) and close (~110 ms InOutCubic) window opacity fades.
    fadeAnim.setEasing(Animation::Easing::Linear);
    fadeAnim.onUpdate = [this](double t) {
        const double p = golden_gate::easeInOutCubic(t);
        if (closing) {
            host.setOpacity(1.0 - p);
            if (t >= 1.0) {
                closing = false;
                closePanel();
            }
        } else {
            host.setOpacity(p);
        }
    };

    debounce.setSingleShot(true);
    debounce.onTimeout = [this] {
        sendIpc({{"op", "query"}, {"id", generation}, {"mode", mode}, {"text", field->text()}, {"filter", facet}});
    };

    // Main input field inside the pill.
    field = makeChild<InputField>(this, {golden_gate::Metrics::fieldLeftEmpty, 0.0,
                                         golden_gate::Metrics::pillW - golden_gate::Metrics::fieldLeftEmpty - golden_gate::Metrics::fieldRightReserve,
                                         golden_gate::Metrics::pillH});
    field->setFrameVisible(false);
    field->setTextMargins(0, 0);
    field->setMaximumLength(1024);
    field->setFontSize(golden_gate::Metrics::fieldFontSize);
    field->setCaretWidth(1.0);  // Merged cleanly under our glowing caret core.
    field->setPlaceholder(kModeHints[0]);
    field->handle = [this](const KeyEvent& e) { return keyDown(e); };
    field->showPath = [this](bool down) {
        if (down == pathHeld)
            return;
        pathHeld = down;
        if (!looking && form == Form::None && !results.empty() && results[selected]["path"].isString())
            refresh();
    };
    field->onTextEdited = [this] {
        if (form == Form::None) {
            recalled = -1;
            quickMenu = false;
            search();
        }
        syncCaretOverlay();
    };
    field->onCaretMoved = [this] { syncCaretOverlay(); };

    measure.setFontSize(golden_gate::Metrics::fieldFontSize);
    ghost = makeLabel(this, {}, golden_gate::Metrics::fieldFontSize);

    // Detached card container clipped cleanly to the animated card rectangle.
    cardContent = makeChild<View>(this, {});
    cardContent->setClipsChildren(true);
    cardContent->setChildClipRadius(golden_gate::Metrics::cardRadius);
    cardContent->setVisible(false);

    status = makeLabel(cardContent, {}, 14.5);
    status->setTextAlignment(Label::TextAlignment::Center);

    for (size_t i = 0; i < menuTitles.size(); ++i) {
        menuTitles[i] = makeLabel(cardContent, {}, 15.0, 500);
        menuTitles[i]->setText(kMenuLabels[i]);
        menuHints[i] = makeLabel(cardContent, {}, 12.5, 450);
        menuHints[i]->setText(kMenuShortcuts[i]);
        menuHints[i]->setTextAlignment(Label::TextAlignment::Right);
    }

    for (auto& chip : chips) {
        chip = makeLabel(cardContent, {}, 11.5, 500);
        chip->setTextAlignment(Label::TextAlignment::Center);
        chip->setElide(Label::Elide::Right);
    }

    previewTitle = makeLabel(cardContent, {}, 17.5, 600);
    previewBody = makeLabel(cardContent, {}, 14.0);
    previewBody->setWrap(true);
    previewBody->setVerticallyCentered(false);
    previewHelp = makeLabel(cardContent, {}, 11.5);
    previewHelp->setText("↑ ↓  Navegar     Esc  Voltar     Ctrl+C  Copiar     Enter  Abrir");
    picture = makeChild<ImageView>(cardContent, {});
    picture->setFillMode(ImageView::FillMode::PreserveAspectFit);
    picture->setAutoTransform(true);

    for (int i = 0; i < golden_gate::Metrics::gridCapacity; ++i) {
        RowWidgets rw;
        rw.section = makeLabel(cardContent, {}, 11.5, 600);
        rw.icon = makeChild<ThemeIcon>(cardContent, {});
        rw.title = makeLabel(cardContent, {}, 14.0, 500);
        rw.title->setElide(Label::Elide::Right);
        rw.detail = makeLabel(cardContent, {}, 11.5, 400);
        rw.detail->setElide(Label::Elide::Middle);
        rw.badge = makeLabel(cardContent, {}, 10.5, 500);
        rw.badge->setTextAlignment(Label::TextAlignment::Center);
        rows[i] = rw;
    }

    // Transparent overlay stacked on top of the field for the glowing caret.
    caretOverlay = makeChild<CaretOverlay>(this, {0, 0, golden_gate::Metrics::pillW, golden_gate::Metrics::pillH});
    caretOverlay->pillRectFn = [this] { return pillRect(); };
    caretOverlay->darkFn = [this] { return isDarkTheme; };
    caretOverlay->activeFn = [this] {
        return visible && !closing && form == Form::None && !looking;
    };
    caretOverlay->caretRectFn = [this] {
        const RectF pr = pillRect();
        const double x = pr.x + caretLogicalX();
        const double y = pr.y + (golden_gate::Metrics::pillH - golden_gate::Metrics::caretHeight) * 0.5;
        return RectF{x, y, golden_gate::Metrics::caretWidth, golden_gate::Metrics::caretHeight};
    };

    updateWindowGeometry(golden_gate::Metrics::pillW, golden_gate::Metrics::pillH, false);
}

void GoldenGatePanel::applyGlassMaterial()
{
    isDarkTheme = Theme::current().darkMode;
    host.setBackgroundGlass(golden_gate::buildGlassMaterial(isDarkTheme));
}

RectF GoldenGatePanel::pillRect() const
{
    return {(curWindowW - golden_gate::Metrics::pillW) * 0.5, 0.0,
            golden_gate::Metrics::pillW, golden_gate::Metrics::pillH};
}

RectF GoldenGatePanel::cardRect() const
{
    if (curCardH <= 0.5 || curCardW <= 0.5)
        return {};
    return {(curWindowW - curCardW) * 0.5,
            golden_gate::Metrics::pillH + golden_gate::Metrics::gap,
            curCardW, curCardH};
}

double GoldenGatePanel::caretLogicalX() const
{
    const double baseX = (mode > 0 && form == Form::None)
        ? golden_gate::Metrics::fieldLeftMode
        : golden_gate::Metrics::fieldLeftEmpty;
    const std::string& full = field->text();
    if (full.empty())
        return baseX;
    const size_t pos = std::min(field->cursorPosition(), full.size());
    measure.setText(full.substr(0, pos));
    const double maxOffset = field->geometry().width - 2.0;
    return baseX + std::clamp(measure.sizeHint().width, 0.0, std::max(0.0, maxOffset));
}

void GoldenGatePanel::syncCaretOverlay()
{
    if (caretOverlay)
        caretOverlay->requestPaint();
}

void GoldenGatePanel::updateWindowGeometry(double w, double h, bool hasCard)
{
    curWindowW = w;
    curWindowH = h;
    const RectF pr = pillRect();
    const RectF cr = hasCard ? cardRect() : RectF{};

    host.resize({w, h});
    outline = golden_gate::buildOutline(pr, cr);
    host.setBodyShape(outline);
    host.setBackgroundBlur({0, 0, w, h}, 0);
    host.setBackgroundBlurShape(outline);

    const double fieldLeft = (mode > 0 && form == Form::None)
        ? golden_gate::Metrics::fieldLeftMode
        : golden_gate::Metrics::fieldLeftEmpty;
    const double fieldWidth = golden_gate::Metrics::pillW - fieldLeft - golden_gate::Metrics::fieldRightReserve;
    field->setGeometry({pr.x + fieldLeft, 0.0, fieldWidth, golden_gate::Metrics::pillH});
    caretOverlay->setGeometry({0.0, 0.0, w, h});

    if (hasCard) {
        const double radius = std::min({golden_gate::Metrics::cardRadius, cr.width * 0.5, cr.height * 0.5});
        cardContent->setGeometry(cr);
        cardContent->setChildClipRadius(radius);
        cardContent->setVisible(true);
    } else {
        cardContent->setVisible(false);
    }
    syncCaretOverlay();
}

void GoldenGatePanel::animateCardTo(double nextW, double nextH, CardKind nextKind)
{
    if (std::abs(targetCardW - nextW) < 0.5 && std::abs(targetCardH - nextH) < 0.5 && targetCardKind == nextKind) {
        if (!cardAnim.isRunning() && nextKind != CardKind::None) {
            curCardW = nextW;
            curCardH = nextH;
            activeCardKind = nextKind;
            cardRevealAlpha = 1.0;
            const double winW = std::max(golden_gate::Metrics::pillW, std::ceil(curCardW));
            const double winH = golden_gate::Metrics::pillH + golden_gate::Metrics::gap + std::ceil(curCardH);
            updateWindowGeometry(winW, winH, true);
            cardContent->setOpacity(1.0);
        }
        return;
    }

    const CardKind prevKind = activeCardKind;
    const bool openingFromNone = (curCardH < 1.0 || prevKind == CardKind::None) && nextH > 1.0;
    const bool closingToNone = nextH < 1.0 || nextKind == CardKind::None;

    cardAnim.stop();
    startCardW = openingFromNone ? nextW : curCardW;
    startCardH = openingFromNone ? 0.0 : curCardH;
    targetCardW = closingToNone ? curCardW : nextW;
    targetCardH = closingToNone ? 0.0 : nextH;
    targetCardKind = nextKind;
    activeCardKind = closingToNone ? prevKind : nextKind;
    animIsFadeExpand = openingFromNone;

    // Select animation curve & duration from SPEC §6 measurements.
    if (openingFromNone) {
        // Pill -> detached card expand: OutQuad(220 ms), progress ~0.79 at 120 ms.
        animUseSpring = false;
        animDurationSec = 0.220;
        cardAnim.setDuration(220ms);
    } else if (prevKind == CardKind::Menu && nextKind == CardKind::Grid) {
        // Menu -> Grid: Spring(ω0=22.0, ζ=0.82), W and H driven together (~1.1% overshoot).
        animUseSpring = true;
        animOmega = 22.0;
        animZeta = 0.82;
        animDurationSec = 0.290;
        cardAnim.setDuration(290ms);
    } else if (prevKind == CardKind::Grid && (nextKind == CardKind::List || nextKind == CardKind::Menu)) {
        // Grid -> List (or Ctrl+L): Spring(ω0=20.5, ζ=0.85), symmetric W+H morph (~240 ms).
        animUseSpring = true;
        animOmega = 20.5;
        animZeta = 0.85;
        animDurationSec = 0.250;
        cardAnim.setDuration(250ms);
    } else if (closingToNone) {
        animUseSpring = false;
        animDurationSec = 0.140;
        cardAnim.setDuration(140ms);
    } else {
        // List height resize / clear search: Spring(ω0=19.0, ζ=0.87) (~240 ms).
        animUseSpring = true;
        animOmega = 19.0;
        animZeta = 0.87;
        animDurationSec = 0.250;
        cardAnim.setDuration(250ms);
    }
    cardAnim.start();
}

void GoldenGatePanel::startFadeIn()
{
    closing = false;
    fadeAnim.stop();
    host.setOpacity(0.0);
    fadeAnim.setDuration(95ms);  // SPEC §6 open pill: InOutCubic(95 ms)
    fadeAnim.start();
}

void GoldenGatePanel::dismiss(bool immediate)
{
    if (!visible && !closing)
        return;
    const auto text = field->text();
    if (form == Form::None && mode != 4 && facet != "clipboard" && !text.empty() && text != "/" && recalled < 0) {
        std::erase(history, text);
        history.insert(history.begin(), text);
        if (history.size() > 20)
            history.pop_back();
    }
    visible = false;
    ++generation;
    debounce.stop();
    cardAnim.stop();
    fadeAnim.stop();
    if (immediate) {
        closing = false;
        host.setOpacity(0.0);
        closePanel();
        return;
    }
    closing = true;
    fadeAnim.setDuration(110ms);  // SPEC §9.5 close inverse: ~110 ms fade-out
    fadeAnim.start();
}

GoldenGatePanel::CardKind GoldenGatePanel::currentCardKind() const
{
    if (form != Form::None)
        return CardKind::Form;
    if (looking)
        return CardKind::Preview;
    if (showingMenu())
        return CardKind::Menu;
    if (grid() && !results.empty())
        return CardKind::Grid;
    if (!results.empty())
        return CardKind::List;
    if (!pending && (mode != 0 || !field->text().empty()))
        return CardKind::Status;
    return CardKind::None;
}

int GoldenGatePanel::listVisibleCapacity() const
{
    const double usable = golden_gate::Metrics::listMaxH - listTopInset(filtered()) - golden_gate::Metrics::listPadY;
    return std::max(1, static_cast<int>(usable / golden_gate::Metrics::listRowH));
}

int GoldenGatePanel::listContentRowCount() const
{
    return static_cast<int>(results.size());
}

void GoldenGatePanel::buildListSlots()
{
    listSlots.clear();
    const int count = static_cast<int>(results.size());
    if (count == 0)
        return;
    const bool hasFilters = filtered();
    const double top = listTopInset(hasFilters);
    const int maxVisible = std::min(7, count);
    first = std::clamp(first, std::max(0, selected - maxVisible + 1), selected);
    first = std::clamp(first, 0, std::max(0, count - 1));

    // Reserve a clean section header in Actions browse mode (matches V2 list card).
    const bool showSectionHeader = (mode == 3 && field->text().empty() && !hasFilters);
    double y = top;
    std::string lastSection;
    int shown = 0;
    for (int idx = first; idx < count && shown < golden_gate::Metrics::gridCapacity; ++idx) {
        std::string sec;
        if (results[idx].contains("section") && results[idx]["section"].isString())
            sec = results[idx]["section"].toString();
        else if (showSectionHeader && idx == 0)
            sec = "Sugestões";
        else if (showSectionHeader && idx == 5)
            sec = "Ações do sistema";

        const bool addHeader = !sec.empty() && sec != lastSection;
        if (addHeader && y + golden_gate::Metrics::listSectionH + golden_gate::Metrics::listRowH > golden_gate::Metrics::listMaxH)
            break;
        if (!addHeader && y + golden_gate::Metrics::listRowH > golden_gate::Metrics::listMaxH - golden_gate::Metrics::listPadY + 2.0)
            break;
        if (addHeader) {
            lastSection = sec;
            y += golden_gate::Metrics::listSectionH;
        }
        listSlots.push_back({idx, y, addHeader, sec});
        y += golden_gate::Metrics::listRowH;
        ++shown;
    }
}

void GoldenGatePanel::buildGridCategories()
{
    gridCategories.clear();
    activeGridCategory = -1;
    if (!groupedGrid())
        return;
    const int count = std::min(7, static_cast<int>(chips.size()));
    for (int i = 0; i < count; ++i) {
        // AppGrid only exposes titles for visible overview rows; store unique titles via catalog.
        if (catalog.overview()) {
            if (i < catalog.visibleLines())
                gridCategories.push_back(catalog.title(i));
        } else {
            gridCategories.push_back(catalog.title(0));
            activeGridCategory = 0;
            break;
        }
    }
}

SizeF GoldenGatePanel::targetCardSize() const
{
    switch (currentCardKind()) {
    case CardKind::Menu:
        return {golden_gate::Metrics::menuW, golden_gate::Metrics::menuH};
    case CardKind::Grid:
        return {golden_gate::Metrics::gridW, golden_gate::Metrics::gridH};
    case CardKind::List: {
        if (listSlots.empty())
            return {golden_gate::Metrics::listW, 64.0};
        const double bottom = listSlots.back().y + golden_gate::Metrics::listRowH + golden_gate::Metrics::listPadY;
        const double h = std::min(golden_gate::Metrics::listMaxH, bottom);
        // Full browse list fills the canonical 361 px card height from SPEC §4.1.
        if (mode == 3 && field->text().empty() && results.size() >= 6)
            return {golden_gate::Metrics::listW, golden_gate::Metrics::listMaxH};
        return {golden_gate::Metrics::listW, h};
    }
    case CardKind::Preview:
        return {golden_gate::Metrics::listW, golden_gate::Metrics::listMaxH};
    case CardKind::Status:
    case CardKind::Form:
        return {golden_gate::Metrics::listW, 64.0};
    case CardKind::None:
        return {0.0, 0.0};
    }
    return {0.0, 0.0};
}

void GoldenGatePanel::hideAllCardWidgets()
{
    status->setVisible(false);
    previewTitle->setVisible(false);
    previewBody->setVisible(false);
    previewHelp->setVisible(false);
    picture->setVisible(false);
    for (size_t i = 0; i < menuTitles.size(); ++i) {
        menuTitles[i]->setVisible(false);
        menuHints[i]->setVisible(false);
    }
    for (auto* chip : chips)
        chip->setVisible(false);
    for (auto& rw : rows) {
        rw.section->setVisible(false);
        rw.icon->setVisible(false);
        rw.title->setVisible(false);
        rw.detail->setVisible(false);
        rw.badge->setVisible(false);
    }
}

void GoldenGatePanel::layoutMenuRows(const RectF& cr)
{
    const Color primary = isDarkTheme ? Color::rgb(0xffffff).withAlpha(0.95) : Color::rgb(0x15171a).withAlpha(0.95);
    const Color hintColor = isDarkTheme ? Color::rgb(0xffffff).withAlpha(0.56) : Color::rgb(0x15171a).withAlpha(0.54);
    for (size_t i = 0; i < menuTitles.size(); ++i) {
        const double y = golden_gate::Metrics::menuPadY + static_cast<double>(i) * golden_gate::Metrics::menuRowH;
        menuTitles[i]->setGeometry({52.0, y, cr.width - 134.0, golden_gate::Metrics::menuRowH});
        menuTitles[i]->setColor(primary);
        menuTitles[i]->setVisible(true);
        menuHints[i]->setGeometry({cr.width - 82.0, y, 60.0, golden_gate::Metrics::menuRowH});
        menuHints[i]->setColor(hintColor);
        menuHints[i]->setVisible(true);
    }
}

void GoldenGatePanel::layoutListRows(const RectF& cr)
{
    const Color primary = isDarkTheme ? Color::rgb(0xffffff).withAlpha(0.95) : Color::rgb(0x15171a).withAlpha(0.95);
    const Color secondary = isDarkTheme ? Color::rgb(0xffffff).withAlpha(0.56) : Color::rgb(0x15171a).withAlpha(0.58);
    const Color sectionColor = isDarkTheme ? Color::rgb(0xffffff).withAlpha(0.62) : Color::rgb(0x15171a).withAlpha(0.60);
    const Color badgeTextColor = isDarkTheme ? Color::rgb(0xffffff).withAlpha(0.80) : Color::rgb(0x15171a).withAlpha(0.80);

    // Optional contextual filter chips strip above search results.
    const bool hasFilters = filtered();
    if (hasFilters) {
        const size_t n = std::min(chips.size(), facets.size());
        const double chipW = std::min(88.0, (cr.width - 24.0) / std::max<size_t>(1, n));
        const double left = (cr.width - chipW * static_cast<double>(n)) * 0.5;
        for (size_t i = 0; i < n; ++i) {
            const bool active = facets[i]["key"].toString() == facet || (facet.empty() && i == 0);
            chips[i]->setText(facets[i]["title"].toString());
            chips[i]->setGeometry({left + i * chipW + 2.0, 6.0, chipW - 4.0, 22.0});
            chips[i]->setColor(isDarkTheme ? Color::rgb(0xffffff).withAlpha(active ? 0.96 : 0.68)
                                           : Color::rgb(0x15171a).withAlpha(active ? 0.95 : 0.65));
            chips[i]->setVisible(true);
        }
    }

    const bool hasScrollbar = static_cast<int>(results.size()) > static_cast<int>(listSlots.size());
    const double rightMargin = hasScrollbar ? 16.0 : 12.0;

    for (size_t i = 0; i < listSlots.size() && i < rows.size(); ++i) {
        const auto& slot = listSlots[i];
        const auto& r = results[slot.resultIndex];
        auto& rw = rows[i];
        if (slot.hasSectionHeader) {
            rw.section->setText(slot.sectionTitle);
            rw.section->setGeometry({16.0, slot.y - golden_gate::Metrics::listSectionH + 4.0, cr.width - 36.0, 20.0});
            rw.section->setColor(sectionColor);
            rw.section->setVisible(true);
        }

        const bool isAction = r["action"].toBool();
        const std::string alias = r["alias"].toString();
        const bool showBadge = isAction;
        const std::string badgeLabel = alias.empty() ? "Add quick keys" : alias;
        const double badgeW = showBadge ? badgeWidthFor(badgeLabel) : 0.0;
        const double textWidth = std::max(80.0, cr.width - 56.0 - rightMargin - (showBadge ? badgeW + 10.0 : 0.0));

        rw.icon->setGeometry({16.0, slot.y + (golden_gate::Metrics::listRowH - golden_gate::Metrics::listIconSize) * 0.5,
                              golden_gate::Metrics::listIconSize, golden_gate::Metrics::listIconSize});
        rw.icon->setSize(static_cast<int>(golden_gate::Metrics::listIconSize));
        rw.icon->setIconName(r["icon"].toString());
        if (rw.icon->path(1).empty())
            rw.icon->setIconName(r["fallback"].toString("application-x-executable"));
        rw.icon->setVisible(true);

        const bool active = slot.resultIndex == selected;
        const Color titleColor = (active && navigated) ? Color::rgb(0xffffff) : primary;
        const Color detailColor = (active && navigated) ? Color::rgb(0xffffff).withAlpha(0.84) : secondary;

        auto detailText = r["detail"].toString();
        if (pathHeld && active && r["path"].isString())
            detailText = r["path"].toString();
        if (active && confirming)
            detailText = "Pressione Enter novamente para confirmar";

        const bool hasDetail = !detailText.empty();
        rw.title->setFontSize(14.0);
        rw.title->setWeight(500);
        rw.title->setTextAlignment(Label::TextAlignment::Left);
        rw.title->setGeometry({54.0, hasDetail ? slot.y + 6.0 : slot.y, textWidth, hasDetail ? 19.0 : golden_gate::Metrics::listRowH});
        rw.title->setText(r["title"].toString());
        rw.title->setColor(titleColor);
        rw.title->setVisible(true);

        rw.detail->setGeometry({54.0, slot.y + 24.0, textWidth, 16.0});
        rw.detail->setText(detailText);
        rw.detail->setColor(detailColor);
        rw.detail->setVisible(hasDetail);

        if (showBadge) {
            rw.badge->setText(badgeLabel);
            rw.badge->setGeometry({cr.width - rightMargin - badgeW,
                                   slot.y + (golden_gate::Metrics::listRowH - golden_gate::Metrics::badgeH) * 0.5,
                                   badgeW, golden_gate::Metrics::badgeH});
            rw.badge->setColor(badgeTextColor);
            rw.badge->setVisible(true);
        }
    }
}

void GoldenGatePanel::layoutGridCells(const RectF& cr)
{
    const Color primary = isDarkTheme ? Color::rgb(0xffffff).withAlpha(0.92) : Color::rgb(0x15171a).withAlpha(0.92);
    const int count = static_cast<int>(results.size());
    const int cols = golden_gate::Metrics::gridCols;
    const double cellW = (cr.width - golden_gate::Metrics::gridPadX * 2.0) / cols;
    const double cellH = golden_gate::Metrics::gridCellH;

    // Category chips strip across the top of the grid card (SPEC §4.2 / §5.1).
    if (!gridCategories.empty()) {
        const size_t n = std::min(chips.size(), gridCategories.size());
        double x = golden_gate::Metrics::gridPadX;
        const double maxChipTotalW = cr.width - golden_gate::Metrics::gridPadX * 2.0;
        const double gap = 6.0;
        for (size_t i = 0; i < n; ++i) {
            const bool active = (activeGridCategory == static_cast<int>(i)) || (activeGridCategory < 0 && i == 0);
            const double w = std::min(138.0, std::max(58.0, 22.0 + static_cast<double>(gridCategories[i].size()) * 6.5));
            if (x - golden_gate::Metrics::gridPadX + w > maxChipTotalW)
                break;
            chips[i]->setText(gridCategories[i]);
            chips[i]->setGeometry({x, 9.0, w, 24.0});
            chips[i]->setColor(isDarkTheme ? Color::rgb(0xffffff).withAlpha(active ? 0.94 : 0.68)
                                           : Color::rgb(0x15171a).withAlpha(active ? 0.94 : 0.66));
            chips[i]->setVisible(true);
            x += w + gap;
        }
    }

    const int capacity = golden_gate::Metrics::gridCapacity;
    const int stride = cols;
    first = stride * std::clamp(first / stride, std::max(0, selected / stride - golden_gate::Metrics::gridRows + 1),
                                std::max(0, selected / stride));

    const double topY = gridCategories.empty() ? 18.0 : golden_gate::Metrics::gridTopOffset;
    for (int i = 0; i < capacity; ++i) {
        const int idx = groupedGrid() ? catalog.index(i) : first + i;
        if (idx < 0 || idx >= count)
            continue;
        const auto& r = results[idx];
        auto& rw = rows[i];
        const double x = golden_gate::Metrics::gridPadX + (i % cols) * cellW;
        const double y = topY + (i / cols) * cellH;
        const double iconSz = golden_gate::Metrics::gridIconSize;
        rw.icon->setGeometry({x + (cellW - iconSz) * 0.5, y + 6.0, iconSz, iconSz});
        rw.icon->setSize(static_cast<int>(iconSz));
        rw.icon->setIconName(r["icon"].toString());
        if (rw.icon->path(1).empty())
            rw.icon->setIconName(r["fallback"].toString("application-x-executable"));
        rw.icon->setVisible(true);

        rw.title->setFontSize(11.5);
        rw.title->setWeight(400);
        rw.title->setTextAlignment(Label::TextAlignment::Center);
        rw.title->setGeometry({x + 2.0, y + 54.0, cellW - 4.0, 18.0});
        rw.title->setText(r["title"].toString());
        rw.title->setColor(primary);
        rw.title->setVisible(true);
    }
}

void GoldenGatePanel::refresh()
{
    applyGlassMaterial();
    const Color fieldInk = isDarkTheme ? Color::rgb(0xffffff).withAlpha(0.96) : Color::rgb(0x15171a).withAlpha(0.96);
    const Color placeholderInk = isDarkTheme ? Color::rgb(0xffffff).withAlpha(0.58) : Color::rgb(0x15171a).withAlpha(0.52);
    field->setTextColor(fieldInk);
    field->setPlaceholderColor(placeholderInk);
    field->setSelectionColors(isDarkTheme ? Color::rgb(0xffffff).withAlpha(0.24) : Color::rgb(0x087df6).withAlpha(0.22),
                              fieldInk);

    hideAllCardWidgets();

    if (form == Form::None) {
        if (groupedGrid())
            buildGridCategories();
        else if (!grid())
            buildListSlots();
    }

    const CardKind kind = currentCardKind();
    const SizeF targetSz = targetCardSize();
    const RectF targetCr = {0.0, 0.0, targetSz.width, targetSz.height};

    switch (kind) {
    case CardKind::Menu:
        layoutMenuRows(targetCr);
        break;
    case CardKind::Grid:
        layoutGridCells(targetCr);
        break;
    case CardKind::List:
        layoutListRows(targetCr);
        break;
    case CardKind::Preview:
        previewTitle->setGeometry({20.0, 16.0, targetSz.width - 40.0, 28.0});
        previewTitle->setColor(fieldInk);
        previewTitle->setText(results[selected]["title"].toString());
        previewTitle->setVisible(true);
        previewBody->setGeometry({20.0, 52.0, targetSz.width - 40.0, targetSz.height - 96.0});
        previewBody->setColor(fieldInk.withAlpha(0.84));
        previewBody->setText("Carregando…");
        previewBody->setVisible(true);
        previewHelp->setGeometry({20.0, targetSz.height - 34.0, targetSz.width - 40.0, 22.0});
        previewHelp->setColor(placeholderInk);
        previewHelp->setVisible(true);
        picture->setGeometry({20.0, 50.0, targetSz.width - 40.0, 190.0});
        picture->setSourceSize({targetSz.width - 40.0, 190.0});
        picture->setSource("");
        sendIpc({{"op", "preview"}, {"id", generation}, {"index", selected}});
        break;
    case CardKind::Status:
        status->setGeometry({20.0, 8.0, targetSz.width - 40.0, 48.0});
        status->setColor(placeholderInk);
        status->setText(mode == 4 && field->text().empty() ? "Abrir histórico do Cutefish ↵" : "Nenhum resultado");
        status->setVisible(true);
        break;
    case CardKind::Form:
        status->setGeometry({20.0, 8.0, targetSz.width - 40.0, 48.0});
        status->setColor(fieldInk.withAlpha(0.85));
        status->setVisible(true);
        break;
    case CardKind::None:
        break;
    }

    // Inline ghost completion suffix right after the typed text inside the pill.
    completion = (!results.empty() && form == Form::None && !looking) ? results[selected]["suffix"].toString() : "";
    const RectF pr = pillRect();
    const double fieldLeft = (mode > 0 && form == Form::None)
        ? golden_gate::Metrics::fieldLeftMode
        : golden_gate::Metrics::fieldLeftEmpty;
    measure.setText(field->text());
    const double offset = measure.sizeHint().width;
    const double maxGhostW = golden_gate::Metrics::pillW - fieldLeft - golden_gate::Metrics::fieldRightReserve - offset;
    ghost->setGeometry({pr.x + fieldLeft + offset, 0.0, std::max(0.0, maxGhostW), golden_gate::Metrics::pillH});
    ghost->setText(completion);
    ghost->setColor(placeholderInk.withAlpha(0.75));
    ghost->setVisible(!looking && !completion.empty() && maxGhostW > 4.0);

    if (!pending || kind == CardKind::Menu)
        animateCardTo(targetSz.width, targetSz.height, kind);
    syncCaretOverlay();
    requestPaint();
}

void GoldenGatePanel::search()
{
    ++generation;
    debounce.stop();
    confirming = false;
    looking = navigated = false;
    selected = first = 0;
    catalog = AppGrid{golden_gate::Metrics::gridCols, 4, 4};
    answer = false;
    if (field->text().empty()) {
        facet.clear();
        facets.clear();
    }
    results.clear();
    listSlots.clear();
    gridCategories.clear();
    pending = mode != 0 || !field->text().empty();
    field->setPlaceholder(kModeHints[mode]);
    if (pending) {
        quickMenu = false;
        debounce.start(field->text().empty() ? 1ms : 24ms);
    }
    refresh();
}

void GoldenGatePanel::switchMode(int nextMode)
{
    facet.clear();
    quickMenu = false;
    mode = (nextMode == mode) ? 0 : nextMode;
    field->setFocus();
    search();
}

void GoldenGatePanel::toggleLayout()
{
    listApps = !listApps;
    if (groupedGrid())
        catalog.focus(selected);
    first = 0;
    refresh();
}

void GoldenGatePanel::setQuickMenuVisible(bool show)
{
    quickMenu = show;
    hoveredMenu = -1;
    refresh();
}

void GoldenGatePanel::select(int index)
{
    if (results.empty())
        return;
    navigated = true;
    selected = std::clamp(index, 0, static_cast<int>(results.size()) - 1);
    confirming = false;
    refresh();
}

void GoldenGatePanel::moveBy(int rowsDelta, int colsDelta)
{
    if (groupedGrid()) {
        catalog.move(rowsDelta, colsDelta);
        select(catalog.current());
    } else {
        select(selected + rowsDelta * (grid() ? golden_gate::Metrics::gridCols : 1) + colsDelta);
    }
}

void GoldenGatePanel::edit(Form step, const std::string& value)
{
    if (form == Form::None)
        original = field->text();
    form = step;
    looking = confirming = quickMenu = false;
    field->setText(value);
    field->selectAll();
    field->setPlaceholder(step == Form::Alias ? "Tecla rápida"
                        : step == Form::Address ? "Destinatário"
                        : step == Form::Subject ? "Assunto" : "Mensagem");
    status->setText(step == Form::Alias
                        ? results[selected]["title"].toString() + "  ·  Enter salva, vazio remove"
                        : step == Form::Body
                        ? "Enter abre o rascunho  ·  Esc volta"
                        : "Enviar e-mail  ·  Tab ou Enter avança  ·  Esc volta");
    refresh();
}

void GoldenGatePanel::finishForm()
{
    form = Form::None;
    submitting = false;
    field->setText(original);
    search();
}

void GoldenGatePanel::activate(bool secondary)
{
    if (pending)
        return;
    if (results.empty()) {
        if (mode == 4 && field->text().empty()) {
            dismiss(true);
            sendIpc({{"op", "history"}});
        }
        return;
    }
    auto& result = results[selected];
    if (result["compose"].toBool()) {
        address = result["argument"].toString();
        edit(address.empty() ? Form::Address : Form::Subject);
        return;
    }
    if (result["prefix"].isString()) {
        field->setText(result["prefix"].toString());
        search();
        return;
    }
    if (!confirming && result["confirm"].toBool()) {
        looking = false;
        confirming = true;
        refresh();
        return;
    }
    if (result["copy"].isString())
        Clipboard::setText(result["copy"].toString());
    else
        sendIpc({{"op", "activate"}, {"id", generation}, {"index", selected}, {"secondary", secondary}});
    dismiss(true);
}

void GoldenGatePanel::selectGridCategory(size_t index)
{
    if (!groupedGrid() || index >= gridCategories.size())
        return;
    if (catalog.overview()) {
        catalog.open(static_cast<int>(index));
        activeGridCategory = static_cast<int>(index);
    } else {
        catalog.back();
        activeGridCategory = -1;
    }
    select(catalog.current());
}

bool GoldenGatePanel::keyDown(const KeyEvent& e)
{
    const bool ctrl = e.modifiers & (ControlModifier | SuperModifier);
    if (InputField::pathKey(e.key))
        field->showPath(true);

    if (form != Form::None) {
        if (submitting)
            return true;
        if (e.key == key::Escape) {
            finishForm();
            return true;
        }
        if (e.key != key::Return && e.key != key::KeypadEnter && e.key != key::Tab)
            return false;
        if (e.repeat)
            return true;
        if (form == Form::Address) {
            address = field->text();
            edit(Form::Subject);
        } else if (form == Form::Subject) {
            subject = field->text();
            edit(Form::Body);
        } else {
            submitting = true;
            if (form == Form::Alias)
                sendIpc({{"op", "assign"}, {"id", generation}, {"index", selected}, {"alias", field->text()}});
            else
                sendIpc({{"op", "compose"}, {"id", generation}, {"index", selected},
                         {"address", address}, {"subject", subject}, {"body", field->text()}});
        }
        return true;
    }

    if (ctrl && e.key >= '0' && e.key <= '4') {
        switchMode(e.key - '0');
        return true;
    }
    if (ctrl && e.key == 'l' && browsingApps() && !looking) {
        toggleLayout();
        return true;
    }
    if (ctrl && e.key == key::Down && groupedGrid() && catalog.overview() && !looking) {
        const int line = catalog.slot() / golden_gate::Metrics::gridCols;
        if (catalog.more(line)) {
            catalog.open(line);
            select(catalog.current());
        }
        return true;
    }
    if (ctrl && e.key == 'v' && mode == 4) {
        dismiss(true);
        sendIpc({{"op", "history"}});
        return true;
    }
    if (ctrl && !results.empty()) {
        const auto& r = results[selected];
        if (e.key == 'k' && r["action"].toBool()) {
            edit(Form::Alias, r["alias"].toString());
            return true;
        }
        if (e.key == 'r' && r["path"].isString()) {
            activate(true);
            return true;
        }
        if (e.key == 'c' && !field->hasSelection()) {
            if (r["uri"].isString()) {
                MimeData data;
                data.setText(r["path"].toString());
                data.setUrls({r["uri"].toString()});
                Clipboard::setMimeData(data);
            } else {
                Clipboard::setText(r["copy"].toString(r["url"].toString(r["title"].toString())));
            }
            return true;
        }
    }
    if ((e.key == key::Space && (navigated || looking || grid())) || (ctrl && e.key == 'y')) {
        if (!results.empty() && !results[selected]["prefix"].isString()) {
            if (!e.repeat) {
                looking = !looking;
                confirming = false;
                refresh();
            }
            return true;
        }
    }
    if (!mode && !looking && !history.empty() &&
        ((e.key == key::Up && (field->text().empty() || recalled >= 0)) ||
         (e.key == key::Down && recalled >= 0))) {
        recalled = std::clamp(recalled + (e.key == key::Up ? 1 : -1), -1, static_cast<int>(history.size()) - 1);
        field->setText(recalled < 0 ? "" : history[recalled]);
        search();
        return true;
    }

    switch (e.key) {
    case key::Escape:
        if (looking) {
            looking = confirming = false;
            refresh();
        } else if (groupedGrid() && !catalog.overview()) {
            catalog.back();
            select(catalog.current());
        } else if (!facet.empty()) {
            facet.clear();
            search();
        } else if (quickMenu) {
            quickMenu = false;
            refresh();
        } else {
            dismiss();
        }
        return true;
    case key::BackSpace:
        if (!mode || !field->text().empty())
            return false;
        switchMode(0);
        return true;
    case key::PageDown:
        moveBy(grid() ? golden_gate::Metrics::gridRows : 7);
        return true;
    case key::PageUp:
        moveBy(-(grid() ? golden_gate::Metrics::gridRows : 7));
        return true;
    case key::Down:
        if (showingMenu()) {
            switchMode(1);
            return true;
        }
        moveBy(1);
        return true;
    case key::Up:
        moveBy(-1);
        return true;
    case key::Left:
        if (!grid())
            return false;
        moveBy(0, -1);
        return true;
    case key::Return:
    case key::KeypadEnter:
        if (!e.repeat)
            activate(ctrl);
        return true;
    case key::Tab:
    case key::Right:
        if (grid()) {
            moveBy(0, 1);
            return true;
        }
        if (completion.empty() || field->hasSelection() || field->cursorPosition() != field->text().size())
            return false;
        field->setText(field->text() + completion);
        search();
        return true;
    default:
        return false;
    }
}

void GoldenGatePanel::pointerPress(const PointerEvent& e)
{
    if (e.button != MouseButton::Left || form != Form::None)
        return;
    const auto [x, y] = e.position;
    const RectF pr = pillRect();
    const RectF cr = cardRect();

    // Pill interactions: drag area, mode return icon, and ellipsis layout toggle.
    if (pr.contains({x, y})) {
        if (browsingApps() && !looking && x >= pr.right() - 48.0) {
            toggleLayout();
            return;
        }
        if (mode != 0 && x <= pr.x + 48.0) {
            switchMode(0);
            return;
        }
        field->setFocus();
        host.startMove();
        return;
    }

    if (!cr.contains({x, y}))
        return;
    const double cx = x - cr.x;
    const double cy = y - cr.y;

    if (looking) {
        looking = confirming = false;
        refresh();
        return;
    }

    if (showingMenu()) {
        const int idx = static_cast<int>((cy - golden_gate::Metrics::menuPadY) / golden_gate::Metrics::menuRowH);
        if (idx >= 0 && idx < 4)
            switchMode(idx + 1);
        return;
    }

    if (grid()) {
        // Check top category chip strip first.
        if (!gridCategories.empty() && cy < golden_gate::Metrics::gridChipStripH) {
            double chipX = golden_gate::Metrics::gridPadX;
            for (size_t i = 0; i < gridCategories.size() && i < chips.size(); ++i) {
                const double w = std::min(138.0, std::max(58.0, 22.0 + static_cast<double>(gridCategories[i].size()) * 6.5));
                if (cx >= chipX && cx <= chipX + w) {
                    selectGridCategory(i);
                    return;
                }
                chipX += w + 6.0;
            }
            return;
        }
        const double topY = gridCategories.empty() ? 18.0 : golden_gate::Metrics::gridTopOffset;
        if (cy < topY || cx < golden_gate::Metrics::gridPadX || cx >= cr.width - golden_gate::Metrics::gridPadX)
            return;
        const int cols = golden_gate::Metrics::gridCols;
        const double cellW = (cr.width - golden_gate::Metrics::gridPadX * 2.0) / cols;
        const int row = static_cast<int>((cy - topY) / golden_gate::Metrics::gridCellH);
        const int col = static_cast<int>((cx - golden_gate::Metrics::gridPadX) / cellW);
        const int slot = row * cols + col;
        if (slot < 0 || slot >= golden_gate::Metrics::gridCapacity)
            return;
        if (groupedGrid()) {
            const int idx = catalog.index(slot);
            if (idx >= 0) {
                catalog.pick(slot);
                select(idx);
                activate(false);
            }
        } else if (first + slot < static_cast<int>(results.size())) {
            select(first + slot);
            activate(false);
        }
        return;
    }

    // Contextual filter chips above search results.
    if (filtered() && cy < golden_gate::Metrics::filterBarH) {
        const size_t n = std::min(chips.size(), facets.size());
        const double chipW = std::min(88.0, (cr.width - 24.0) / std::max<size_t>(1, n));
        const double left = (cr.width - chipW * static_cast<double>(n)) * 0.5;
        if (cx >= left && cx < left + chipW * static_cast<double>(n)) {
            const size_t idx = static_cast<size_t>((cx - left) / chipW);
            const auto next = facets[idx]["key"].toString();
            facet = (next == "all" || next == facet) ? "" : next;
            mode = 0;
            search();
        }
        return;
    }

    for (const auto& slot : listSlots) {
        if (cy >= slot.y && cy < slot.y + golden_gate::Metrics::listRowH) {
            if (selected != slot.resultIndex)
                select(slot.resultIndex);
            activate(false);
            return;
        }
    }
    if (results.empty())
        activate(false);
}

bool GoldenGatePanel::scroll(const ScrollEvent& e)
{
    if (form != Form::None)
        return true;
    wheel += e.deltaY;
    if (std::abs(wheel) >= 25.0) {
        moveBy(static_cast<int>(wheel / 25.0));
        wheel = std::fmod(wheel, 25.0);
    }
    return true;
}

void GoldenGatePanel::motion(bool moved)
{
    if (!visible || closing)
        return;
    const PointF pt = host.pointerPosition();
    const RectF pr = pillRect();
    const RectF cr = cardRect();

    // Moving the pointer over the empty pill reveals the detached 4-row quick menu.
    if (moved && !mode && field->text().empty() && form == Form::None && pr.contains(pt) && !quickMenu) {
        quickMenu = true;
        refresh();
        return;
    }

    if (showingMenu() && cr.contains(pt)) {
        const double cy = pt.y - cr.y - golden_gate::Metrics::menuPadY;
        const int idx = (cy >= 0.0) ? static_cast<int>(cy / golden_gate::Metrics::menuRowH) : -1;
        const int clamped = (idx >= 0 && idx < 4) ? idx : -1;
        if (clamped != hoveredMenu) {
            hoveredMenu = clamped;
            requestPaint();
        }
    } else if (hoveredMenu != -1) {
        hoveredMenu = -1;
        requestPaint();
    }
}

void GoldenGatePanel::receive(const Json& msg)
{
    const auto op = msg["op"].toString();
    if (op == "form") {
        if (!submitting || msg["id"].toInt() != generation)
            return;
        submitting = false;
        const auto error = msg["error"].toString();
        if (!error.empty()) {
            if (form == Form::Body)
                edit(Form::Address, address);
            status->setText(error);
        } else if (form == Form::Alias) {
            finishForm();
        } else {
            dismiss(true);
        }
    } else if (op == "preview") {
        if (!looking || msg["id"].toInt() != generation || msg["index"].toInt() != selected)
            return;
        const bool image = msg["image"].isString();
        picture->setSource(msg["image"].toString());
        picture->setVisible(image);
        const double h = targetCardSize().height;
        previewBody->setGeometry(image ? RectF{20.0, 248.0, golden_gate::Metrics::listW - 40.0, 68.0}
                                       : RectF{20.0, 52.0, golden_gate::Metrics::listW - 40.0, h - 96.0});
        previewBody->setMaximumLineCount(image ? 3 : 13);
        previewBody->setText(msg["body"].toString());
    } else if (op == "results") {
        if (!visible || msg["id"].toInt() != generation)
            return;
        pending = false;
        results = msg["rows"].toArray();
        if (msg["filters"].isArray()) {
            facets = msg["filters"].toArray();
            if (facets.size() > chips.size())
                facets.resize(chips.size());
        }
        answer = msg["answer"].toBool();
        if (browsingApps()) {
            catalog.load(msg["sections"], static_cast<int>(results.size()));
            if (groupedGrid())
                selected = catalog.current();
        }
        refresh();
    } else if (op == "close") {
        dismiss();
    } else if (op == "show" || op == "toggle") {
        if (visible && !closing && op == "toggle") {
            dismiss();
            return;
        }
        visible = true;
        closing = false;
        form = Form::None;
        submitting = false;
        quickMenu = false;
        hoveredMenu = -1;
        recalled = -1;
        field->setText(msg["text"].toString());
        mode = 0;
        switchMode(std::clamp<int>(msg["mode"].toInt(), 0, 4));
        host.show();
        field->setFocus();
        startFadeIn();
        syncCaretOverlay();
    }
}

void GoldenGatePanel::lostFocus()
{
    dismiss();
}

void GoldenGatePanel::paint(Painter& p)
{
    const bool nativeGlass = host.backgroundGlassAvailable();
    const RectF pr = pillRect();
    const RectF cr = cardRect();
    const Color iconInk = isDarkTheme ? Color::rgb(0xffffff).withAlpha(0.62) : Color::rgb(0x15171a).withAlpha(0.58);

    // 1. Pill surface (always fixed width 384 x 64 centered at y = 0).
    golden_gate::paintPillSurface(p, pr, isDarkTheme, nativeGlass);

    // Left mode icon (hidden in mode 0 to match Golden Gate's clean pill).
    if (mode > 0 && form == Form::None)
        golden_gate::drawModeIcon(p, mode - 1, {pr.x + 28.0, pr.y + golden_gate::Metrics::pillH * 0.5},
                                  iconInk.withAlpha(0.76), 19.0);

    // Right decorative microphone (mode 0/2/3/4) or ellipsis layout toggle (Applications).
    if (browsingApps() && !looking) {
        golden_gate::drawEllipsisIcon(p, {pr.right() - 26.0, pr.y + golden_gate::Metrics::pillH * 0.5}, iconInk);
    } else {
        golden_gate::drawMicrophoneIcon(p, {pr.right() - 26.0, pr.y + golden_gate::Metrics::pillH * 0.5}, iconInk);
    }

    // 2. Detached glass card below the transparent 8 px gap.
    if (cr.width <= 1.0 || cr.height <= 1.0)
        return;

    p.save();
    p.multiplyOpacity(cardRevealAlpha);
    golden_gate::paintCardSurface(p, cr, isDarkTheme, nativeGlass);

    const double radius = std::min({golden_gate::Metrics::cardRadius, cr.width * 0.5, cr.height * 0.5});
    p.save();
    p.clipRoundedRect(cr, radius);

    const CardKind kind = activeCardKind;
    if (kind == CardKind::Menu) {
        for (int i = 0; i < 4; ++i) {
            const double rowY = cr.y + golden_gate::Metrics::menuPadY + i * golden_gate::Metrics::menuRowH;
            if (hoveredMenu == i) {
                p.fillRoundedRect({cr.x + 10.0, rowY + 2.0, cr.width - 20.0, golden_gate::Metrics::menuRowH - 4.0},
                                  10.0, isDarkTheme ? Color::rgb(0xffffff).withAlpha(0.11)
                                                    : Color::rgb(0x15171a).withAlpha(0.08));
            }
            golden_gate::drawModeIcon(p, i, {cr.x + 30.0, rowY + golden_gate::Metrics::menuRowH * 0.5},
                                      isDarkTheme ? Color::rgb(0xffffff).withAlpha(0.84) : Color::rgb(0x15171a).withAlpha(0.80),
                                      18.0);
        }
    } else if (kind == CardKind::List) {
        // Contextual filter chips background pills.
        if (filtered()) {
            const size_t n = std::min(chips.size(), facets.size());
            const double chipW = std::min(88.0, (cr.width - 24.0) / std::max<size_t>(1, n));
            const double left = cr.x + (cr.width - chipW * static_cast<double>(n)) * 0.5;
            for (size_t i = 0; i < n; ++i) {
                const bool active = facets[i]["key"].toString() == facet || (facet.empty() && i == 0);
                p.fillRoundedRect({left + i * chipW + 2.0, cr.y + 6.0, chipW - 4.0, 22.0}, 11.0,
                                  chipFillColor(active, isDarkTheme));
                if (active)
                    p.strokeRoundedRect({left + i * chipW + 2.0, cr.y + 6.0, chipW - 4.0, 22.0}, 11.0,
                                        Color::rgb(0xffffff).withAlpha(isDarkTheme ? 0.14 : 0.10), 1);
            }
        }

        const bool hasScrollbar = static_cast<int>(results.size()) > static_cast<int>(listSlots.size());
        const double rightMargin = hasScrollbar ? 16.0 : 12.0;

        for (size_t i = 0; i < listSlots.size(); ++i) {
            const auto& slot = listSlots[i];
            const auto& r = results[slot.resultIndex];
            const double rowY = cr.y + slot.y;
            if (slot.hasSectionHeader && i > 0) {
                p.drawHorizontalLine(cr.x + 16.0, rowY - golden_gate::Metrics::listSectionH - 1.0,
                                     cr.width - 32.0,
                                     isDarkTheme ? Color::rgb(0xffffff).withAlpha(0.11)
                                                 : Color::rgb(0x15171a).withAlpha(0.10));
            }
            if (slot.resultIndex == selected && navigated) {
                p.fillRoundedRect({cr.x + 8.0, rowY + 2.0, cr.width - 16.0, golden_gate::Metrics::listRowH - 4.0},
                                  12.0, Color::rgb(0x087df6).withAlpha(0.72));
            }
            if (r["action"].toBool()) {
                const std::string alias = r["alias"].toString();
                const std::string badgeLabel = alias.empty() ? "Add quick keys" : alias;
                const double badgeW = badgeWidthFor(badgeLabel);
                const RectF br{cr.right() - rightMargin - badgeW,
                               rowY + (golden_gate::Metrics::listRowH - golden_gate::Metrics::badgeH) * 0.5,
                               badgeW, golden_gate::Metrics::badgeH};
                p.fillRoundedRect(br, golden_gate::Metrics::badgeH * 0.5,
                                  isDarkTheme ? Color::rgb(0xffffff).withAlpha(alias.empty() ? 0.16 : 0.24)
                                              : Color::rgb(0x15171a).withAlpha(alias.empty() ? 0.10 : 0.16));
            }
        }
        drawScrollbar(p, cr, 14.0, 14.0, first, static_cast<int>(listSlots.size()), static_cast<int>(results.size()), isDarkTheme);
    } else if (kind == CardKind::Grid) {
        if (!gridCategories.empty()) {
            double x = cr.x + golden_gate::Metrics::gridPadX;
            const double maxChipTotalW = cr.width - golden_gate::Metrics::gridPadX * 2.0;
            for (size_t i = 0; i < gridCategories.size() && i < chips.size(); ++i) {
                const bool active = (activeGridCategory == static_cast<int>(i)) || (activeGridCategory < 0 && i == 0);
                const double w = std::min(138.0, std::max(58.0, 22.0 + static_cast<double>(gridCategories[i].size()) * 6.5));
                if (x - cr.x - golden_gate::Metrics::gridPadX + w > maxChipTotalW)
                    break;
                if (active) {
                    p.fillRoundedRect({x, cr.y + 9.0, w, 24.0}, 12.0, chipFillColor(true, isDarkTheme));
                    p.strokeRoundedRect({x, cr.y + 9.0, w, 24.0}, 12.0,
                                        Color::rgb(0xffffff).withAlpha(isDarkTheme ? 0.14 : 0.10), 1);
                }
                x += w + 6.0;
            }
        }
        if (navigated && !results.empty()) {
            const int cols = golden_gate::Metrics::gridCols;
            const double cellW = (cr.width - golden_gate::Metrics::gridPadX * 2.0) / cols;
            const double topY = gridCategories.empty() ? 18.0 : golden_gate::Metrics::gridTopOffset;
            const int slot = groupedGrid() ? catalog.slot() : selected - first;
            if (slot >= 0 && slot < golden_gate::Metrics::gridCapacity) {
                const double sx = cr.x + golden_gate::Metrics::gridPadX + (slot % cols) * cellW;
                const double sy = cr.y + topY + (slot / cols) * golden_gate::Metrics::gridCellH;
                p.fillRoundedRect({sx + 4.0, sy, cellW - 8.0, golden_gate::Metrics::gridCellH - 4.0},
                                  12.0, isDarkTheme ? Color::rgb(0xffffff).withAlpha(0.14)
                                                    : Color::rgb(0x087df6).withAlpha(0.18));
            }
        }
        const int cols = golden_gate::Metrics::gridCols;
        const int totalRows = (static_cast<int>(results.size()) + cols - 1) / cols;
        drawScrollbar(p, cr, 44.0, 18.0, first / cols, golden_gate::Metrics::gridRows, totalRows, isDarkTheme);
    }

    p.restore();
    p.restore();
}
