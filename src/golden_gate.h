// Golden Gate visual style for cutefish-spotlight (docs/SPEC-golden-gate.md).
//
// Isolated from the classic Panel so the existing visual style, geometry,
// animations and search engine remain untouched. Selected when config.json sets
// "visual_style": "golden-gate" or when overlay is started with
// --style golden-gate.
#pragma once

#include <array>
#include <functional>
#include <string>
#include <vector>

#include <base/json.h>
#include <base/timer.h>
#include <ui/animation.h>
#include <ui/icon.h>
#include <ui/image_view.h>
#include <ui/label.h>
#include <ui/path.h>
#include <ui/window.h>

#include "app_grid.h"
#include "overlay_panel.h"

namespace golden_gate {

// Geometry metrics projected to H_pill = 64 px (ratio 6.00:1, SPEC §4).
struct Metrics {
    static constexpr double pillW = 384.0;
    static constexpr double pillH = 64.0;
    static constexpr double pillRadius = pillH / 2.0;  // 32 px full capsule
    static constexpr double gap = 8.0;                 // 0.125 * H_pill (transparent gap)
    static constexpr double cardRadius = 21.0;         // 0.328 * H_pill

    // Detached 4-row quick mode menu card (SPEC §4.1 / §4.2).
    static constexpr double menuW = pillW;
    static constexpr double menuPadY = 10.0;
    static constexpr double menuRowH = 35.0;
    static constexpr double menuH = menuPadY * 2.0 + 4.0 * menuRowH;  // 160 px

    // Detached list card (search results / actions, SPEC §4.1 / §4.2).
    static constexpr double listW = pillW;
    static constexpr double listMaxH = 361.0;
    static constexpr double listPadY = 8.0;
    static constexpr double listRowH = 46.0;
    static constexpr double listIconSize = 28.0;
    static constexpr double listSectionH = 26.0;
    static constexpr double filterBarH = 34.0;

    // Detached 7-column app grid card (SPEC §4.1 / §4.2).
    static constexpr int gridCols = 7;
    static constexpr int gridRows = 4;
    static constexpr int gridCapacity = gridCols * gridRows;  // 28 cells
    static constexpr double gridW = 628.0;                    // ~1.635 * pillW (even for exact centering)
    static constexpr double gridH = 383.0;
    static constexpr double gridChipStripH = 38.0;
    static constexpr double gridPadX = 20.0;
    static constexpr double gridCellW = (gridW - gridPadX * 2.0) / gridCols;  // 84 px
    static constexpr double gridCellH = 80.0;
    static constexpr double gridIconSize = 44.0;
    static constexpr double gridTopOffset = 44.0;

    // Scrollbar & badges (SPEC §4.2 / §5.1).
    static constexpr double scrollbarW = 5.0;
    static constexpr double scrollbarInset = 4.0;
    static constexpr double badgeH = 18.0;
    static constexpr double badgeMaxW = 104.0;

    // Field & glowing caret (SPEC §4.2 / §5.4).
    static constexpr double fieldLeftEmpty = 24.0;
    static constexpr double fieldLeftMode = 50.0;
    static constexpr double fieldRightReserve = 46.0;
    static constexpr double fieldFontSize = 21.0;
    static constexpr double caretHeight = 22.0;
    static constexpr double caretWidth = 2.0;
};

// Damped second-order harmonic oscillator evaluated at time t (seconds).
// Matches the fitted animation curves in SPEC §6.
double evaluateSpring(double omega0, double zeta, double timeSec);
double easeInOutCubic(double t);
double easeOutQuad(double t);

// Build the compositor Liquid Glass material tuned for Golden Gate (SPEC §3, §5.2).
cutefish::ui::GlassMaterial buildGlassMaterial(bool darkMode);

// Build a single- or two-subpath contour path covering the pill and, when
// cardRect is non-empty, the detached card below it separated by Metrics::gap.
cutefish::ui::Path buildOutline(const cutefish::ui::RectF& pillRect,
                                const cutefish::ui::RectF& cardRect);

// Paint the pill surface (vertical dark scrim gradient in dark mode, light
// translucent glass in light mode) and fallback border when glass is unavailable.
void paintPillSurface(cutefish::ui::Painter& p, const cutefish::ui::RectF& pillRect,
                      bool darkMode, bool nativeGlass);

// Paint the detached card surface (lighter tint than the pill) with subtle rim.
void paintCardSurface(cutefish::ui::Painter& p, const cutefish::ui::RectF& cardRect,
                      bool darkMode, bool nativeGlass);

// Vector glyph renderers matching the Golden Gate reference silhouette.
void drawModeIcon(cutefish::ui::Painter& p, int modeIndex, cutefish::ui::PointF center,
                  cutefish::ui::Color color, double size = 18.0);
void drawMicrophoneIcon(cutefish::ui::Painter& p, cutefish::ui::PointF center,
                        cutefish::ui::Color color);
void drawEllipsisIcon(cutefish::ui::Painter& p, cutefish::ui::PointF center,
                      cutefish::ui::Color color);

// Render the warm symmetric caret glow (core + inner halo + wide halo) clipped
// strictly to pillRect so no halo pixel escapes outside the capsule.
void drawCaretGlow(cutefish::ui::Painter& p, const cutefish::ui::RectF& caretRect,
                   const cutefish::ui::RectF& pillRect, bool darkMode);

} // namespace golden_gate

// Overlay panel implementation for visual_style = "golden-gate".
// Preserves the full JSON IPC protocol, keyboard shortcuts and pointer flows
// of the classic Panel while rendering the detached pill + card design.
class GoldenGatePanel final : public OverlayPanel {
public:
    using History = std::vector<std::string>;

    GoldenGatePanel(cutefish::ui::Window& window, int& serial, History& recent,
                    std::function<void()> closeCallback);

    void receive(const cutefish::base::json::Value& msg) override;
    void lostFocus() override;
    void motion(bool moved) override;
    bool isOpen() const override { return visible || closing; }

    // Exposed strictly for the offscreen --render-states mode so it can
    // deterministically display the detached 4-row quick menu.
    void setQuickMenuVisible(bool show);

private:
    using Json = cutefish::base::json::Value;

    class InputField;
    class CaretOverlay;
    class SurfaceLayer;

    enum class Form { None, Alias, Address, Subject, Body };
    enum class CardKind { None, Menu, List, Grid, Preview, Status, Form };

    struct RowWidgets {
        cutefish::ui::ThemeIcon* icon = nullptr;
        cutefish::ui::Label* title = nullptr;
        cutefish::ui::Label* detail = nullptr;
        cutefish::ui::Label* badge = nullptr;
        cutefish::ui::Label* section = nullptr;
    };

    struct CardSlot {
        int resultIndex = -1;
        double y = 0.0;
        bool hasSectionHeader = false;
        std::string sectionTitle;
    };

    template <class T>
    T* makeChild(cutefish::ui::View* parent, cutefish::ui::RectF frame);
    cutefish::ui::Label* makeLabel(cutefish::ui::View* parent, cutefish::ui::RectF frame,
                                   double size, int weight = 400);

    bool browsingApps() const;
    bool grid() const { return browsingApps() && !listApps; }
    bool groupedGrid() const { return grid() && !catalog.empty(); }
    bool filtered() const;
    bool showingMenu() const;

    // Target geometry computation for the current visual state.
    cutefish::ui::SizeF targetCardSize() const;
    CardKind currentCardKind() const;
    int listVisibleCapacity() const;
    int listContentRowCount() const;
    void buildListSlots();
    void buildGridCategories();
    double caretLogicalX() const;
    void syncCaretOverlay();
    void updateWindowGeometry(double w, double h, bool hasCard);
    void animateCardTo(double nextW, double nextH, CardKind nextKind);
    void applyGlassMaterial();

    // State transitions and protocol actions.
    void refresh();
    void search();
    void switchMode(int nextMode);
    void toggleLayout();
    void dismiss(bool immediate = false);
    void startFadeIn();
    void select(int index);
    void moveBy(int rowsDelta, int colsDelta = 0);
    void activate(bool secondary);
    void edit(Form step, const std::string& value = "");
    void finishForm();
    void selectGridCategory(size_t index);
    void layoutMenuRows(const cutefish::ui::RectF& cardRect);
    void layoutListRows(const cutefish::ui::RectF& cardRect);
    void layoutGridCells(const cutefish::ui::RectF& cardRect);
    void hideAllCardWidgets();

    // Input handlers.
    bool keyDown(const cutefish::ui::KeyEvent& e);
    bool acceptsPointer() const override { return true; }
    void pointerPress(const cutefish::ui::PointerEvent& e) override;
    bool scroll(const cutefish::ui::ScrollEvent& e) override;
    void paint(cutefish::ui::Painter& p) override;

    // Helpers for hit-testing inside the detached card.
    cutefish::ui::RectF pillRect() const;
    cutefish::ui::RectF cardRect() const;

    cutefish::ui::Window& host;
    History& history;
    int& generation;
    std::function<void()> closePanel;

    InputField* field = nullptr;
    CaretOverlay* caretOverlay = nullptr;
    cutefish::ui::Label* ghost = nullptr;
    cutefish::ui::View* cardContent = nullptr;
    cutefish::ui::Label* status = nullptr;
    cutefish::ui::Label* previewTitle = nullptr;
    cutefish::ui::Label* previewBody = nullptr;
    cutefish::ui::Label* previewHelp = nullptr;
    cutefish::ui::ImageView* picture = nullptr;
    mutable cutefish::ui::Label measure;

    // Detached 4-row quick menu widgets (Applications / Files / Actions / Clipboard).
    std::array<cutefish::ui::Label*, 4> menuTitles{};
    std::array<cutefish::ui::Label*, 4> menuHints{};

    // Contextual search filter chips and app category chips.
    std::array<cutefish::ui::Label*, 7> chips{};
    std::vector<std::string> gridCategories;
    int activeGridCategory = -1;

    // Shared pool of rows/cells inside the detached card.
    std::array<RowWidgets, golden_gate::Metrics::gridCapacity> rows{};
    std::vector<CardSlot> listSlots;

    // Query and UI state.
    Json::Array results;
    Json::Array facets;
    std::string facet;
    AppGrid catalog{golden_gate::Metrics::gridCols, 4, 4};
    int mode = 0;
    int selected = 0;
    int first = 0;
    int hoveredMenu = -1;
    int recalled = -1;
    bool visible = false;
    bool closing = false;
    bool pending = false;
    bool confirming = false;
    bool looking = false;
    bool navigated = false;
    bool answer = false;
    bool pathHeld = false;
    bool listApps = false;
    bool quickMenu = false;
    bool submitting = false;
    bool isDarkTheme = true;
    Form form = Form::None;
    std::string original;
    std::string address;
    std::string subject;
    std::string completion;
    double wheel = 0.0;

    // Current and animated detached-card dimensions (pill stays fixed at 384x64).
    double curCardW = 0.0;
    double curCardH = 0.0;
    double startCardW = 0.0;
    double startCardH = 0.0;
    double targetCardW = 0.0;
    double targetCardH = 0.0;
    double curWindowW = golden_gate::Metrics::pillW;
    double curWindowH = golden_gate::Metrics::pillH;
    double cardRevealAlpha = 0.0;
    double animDurationSec = 0.22;
    double animOmega = 20.5;
    double animZeta = 0.85;
    bool animUseSpring = false;
    bool animIsFadeExpand = false;
    CardKind activeCardKind = CardKind::None;
    CardKind targetCardKind = CardKind::None;

    cutefish::ui::Path outline;
    cutefish::ui::Animation cardAnim;
    cutefish::ui::Animation fadeAnim;
    cutefish::base::Timer debounce;
};
