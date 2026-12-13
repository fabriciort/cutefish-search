#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <sys/epoll.h>
#include <unistd.h>
#include <base/event_loop.h>
#include <base/json.h>
#include <base/timer.h>
#include <ui/animation.h>
#include <ui/application.h>
#include <ui/clipboard.h>
#include <ui/icon.h>
#include <ui/keys.h>
#include <ui/label.h>
#include <ui/painter.h>
#include <ui/path.h>
#include <ui/text_field.h>
#include <ui/test_input.h>
#include <ui/theme.h>
#include <ui/window.h>

using namespace cutefish;
using namespace cutefish::ui;
using namespace std::chrono_literals;
using Json = base::json::Value;

namespace {
constexpr int page = 7;
constexpr double pill = 640, header = 56, rowHeight = 54, extra = 228;
constexpr std::array hints{"Busca do Spotlight", "Aplicativos", "Arquivos", "Ações", "Área de transferência"};

void send(Json::Object fields)
{
    std::cout << Json::object(std::move(fields)).serialize() << std::endl;
}

class Field : public TextField {
public:
    std::function<bool(const KeyEvent&)> handle;
    bool keyPress(const KeyEvent& e) override { return handle(e) || TextField::keyPress(e); }
    void pointerPress(const PointerEvent& e) override
    {
        if (text().empty() && e.button == MouseButton::Left) {
            setFocus();
            window()->startMove();
        } else TextField::pointerPress(e);
    }
};

class Panel : public View {
    Window& host;
    Field* field;
    Label *ghost, *status;
    Label measure;
    struct Row { ThemeIcon* icon; Label *title, *detail; };
    std::array<Row, page> rows;
    Json::Array results;
    int mode = 0, selected = 0, first = 0;
    int& generation;
    std::function<void()> closePanel;
    bool visible = false, pending = false, confirming = false;
    std::string completion;
    double height = header, target = header, initial = header, wheel = 0;
    Animation expand, reveal;
    double progress = 0;
    base::Timer debounce;

    template<class T> T* child(RectF frame)
    {
        auto view = std::make_unique<T>();
        auto ptr = view.get();
        ptr->setGeometry(frame);
        addChild(std::move(view));
        return ptr;
    }

    Label* label(RectF frame, double size, int weight = 400)
    {
        auto text = child<Label>(frame);
        text->setFontSize(size);
        text->setWeight(weight);
        text->setVerticallyCentered(true);
        return text;
    }

    double buttonScale(int i) const
    {
        double t = std::clamp((progress - i * .085) / .745, 0., 1.);
        return 1 - std::pow(1 - t, 3) + .075 * std::sin(3.14159 * t);
    }

    RectF button(int i) const
    {
        double scale = buttonScale(i);
        return {pill + 35 + i*56 - 25*scale, header/2 - 25*scale, 50*scale, 50*scale};
    }

    void shape(double h)
    {
        height = h;
        const double width = pill + (progress > 0 ? extra : 0);
        host.resize({width, h});
        Path path;
        path.addRoundedRect({0, 0, pill, h}, header/2, header/2);
        for (int i = 0; i < 4; ++i)
            if (buttonScale(i) > .01) path.addEllipse(button(i));
        host.setBodyShape(path);
        host.setBackgroundBlur({0, 0, width, h}, 0);
        host.setBackgroundBlurShape(path);
        requestPaint();
    }

    void resizePanel(double h)
    {
        if (target == h) return;
        expand.stop();
        initial = height;
        target = h;
        expand.start();
    }

    void refresh()
    {
        const int count = results.size();
        first = std::clamp(first, std::max(0, selected - page + 1), selected);
        const Color ink = Color::rgb(Theme::current().darkMode ? 0xffffff : 0x18181c);
        for (int i = 0; i < page; ++i) {
            auto [icon, title, detail] = rows[i];
            int idx = first + i;
            icon->setVisible(idx < count);
            title->setVisible(idx < count);
            detail->setVisible(idx < count);
            if (idx >= count) continue;
            const auto& r = results[idx];
            icon->setIconName(r["icon"].toString());
            if (icon->path(1).empty())
                icon->setIconName(r["fallback"].toString("application-x-executable"));
            title->setText(r["title"].toString());
            const Color color = idx == selected ? Color::rgb(0xffffff) : ink;
            title->setColor(color);
            detail->setColor(color.withAlpha(idx == selected ? .85 : .65));
            detail->setText(idx == selected && confirming ? "Pressione Enter novamente para confirmar"
                                                           : r["detail"].toString());
        }
        completion = count ? results[selected]["suffix"].toString() : "";
        measure.setText(field->text());
        double offset = measure.sizeHint().width;
        ghost->setGeometry({60 + offset, 0, std::max(0., pill - 85 - offset), header});
        ghost->setText(completion);
        ghost->setColor(ink.withAlpha(.4));
        ghost->setVisible(!completion.empty() && offset < pill - 85);
        bool empty = !count && !pending && (mode || !field->text().empty());
        status->setVisible(empty);
        status->setText(mode == 4 && field->text().empty() ? "Abrir histórico do Cutefish ↵" : "Nenhum resultado");
        if (!pending) resizePanel(header + (count || empty ? 12 + rowHeight * std::max(1, std::min(page, count)) : 0));
        requestPaint();
    }

    void search()
    {
        ++generation;
        debounce.stop();
        confirming = false;
        selected = first = 0;
        results.clear();
        pending = mode || !field->text().empty();
        if (pending) debounce.start(24ms);
        refresh();
    }

    void switchMode(int next)
    {
        mode = next == mode ? 0 : next;
        field->setPlaceholder(hints[mode]);
        field->setFocus();
        search();
    }

    void dismiss()
    {
        if (!visible) return;
        visible = false;
        ++generation;
        debounce.stop();
        expand.stop();
        reveal.stop();
        // Wayland toplevels stay mapped on Window::hide() (embedded only).
        // Drop the window after the current input callback has unwound.
        closePanel();
    }

    void select(int index)
    {
        if (results.empty()) return;
        selected = std::clamp(index, 0, int(results.size()) - 1);
        confirming = false;
        refresh();
    }

    void activate(bool secondary)
    {
        if (pending) return;
        if (results.empty()) {
            if (mode == 4 && field->text().empty()) {
                dismiss();
                send({{"op", "history"}});
            }
            return;
        }
        auto& result = results[selected];
        if (!confirming && result["confirm"].toBool()) {
            confirming = true;
            refresh();
            return;
        }
        if (result["copy"].isString())
            Clipboard::setText(result["copy"].toString());
        else
            send({{"op", "activate"}, {"id", generation}, {"index", selected}, {"secondary", secondary}});
        dismiss();
    }

    bool keyDown(const KeyEvent& e)
    {
        bool ctrl = e.modifiers & (ControlModifier | SuperModifier);
        if (ctrl && e.key >= '0' && e.key <= '4') {
            switchMode(e.key - '0');
            return true;
        }
        if (ctrl && e.key == 'v' && mode == 4) {
            dismiss();
            send({{"op", "history"}});
            return true;
        }
        switch (e.key) {
        case key::Escape: dismiss(); return true;
        case key::Down: select(selected + 1); return true;
        case key::Up: select(selected - 1); return true;
        case key::Return: case key::KeypadEnter:
            if (!e.repeat) activate(ctrl);
            return true;
        case key::Tab: case key::Right:
            if (completion.empty() || field->hasSelection() || field->cursorPosition() != field->text().size())
                return false;
            field->setText(field->text() + completion);
            search();
            return true;
        default: return false;
        }
    }

    bool acceptsPointer() const override { return true; }
    void pointerPress(const PointerEvent& e) override
    {
        auto [x, y] = e.position;
        if (e.button != MouseButton::Left) return;
        for (int i = 0; i < 4; ++i)
            if (std::hypot(x - pill - 35 - 56*i, y - header/2) <= 25*buttonScale(i) && progress > 0) {
                switchMode(i + 1);
                return;
            }
        if (x >= pill) { dismiss(); return; }
        if (y < header) { field->setFocus(); host.startMove(); return; }
        int i = int((y - header - 4) / rowHeight);
        if (i < page && first + i < int(results.size())) {
            if (selected != first + i) select(first + i);
            activate(false);
        } else if (results.empty()) activate(false);
    }

    bool scroll(const ScrollEvent& e) override
    {
        wheel += e.deltaY;
        if (std::abs(wheel) >= 25) {
            select(selected + int(wheel / 25));
            wheel = std::fmod(wheel, 25.);
        }
        return true;
    }

    void paint(Painter& p) override
    {
        const bool dark = Theme::current().darkMode;
        Color ink = Color::rgb(dark ? 0xffffff : 0x15171a);
        Color glass = Color::rgb(dark ? 0x222327 : 0xfafaff).withAlpha(host.backgroundGlassAvailable() ? .32 : .88);
        auto surface = [&](RectF rect, double radius, bool active = false) {
            p.fillRoundedRect(rect, radius, active ? Color::rgb(0x087df6) : glass);
            p.strokeRoundedRect(rect, radius, Color{255,255,255,96});
        };
        surface({0, 0, pill, height}, header/2);
        Path lens;
        lens.addEllipse({21, 17, 17, 17});
        lens.moveTo(36, 32); lens.lineTo(42, 38);
        p.strokePath(lens, ink.withAlpha(.64), 2.3);
        for (int i = 0; i < 4; ++i) {
            double scale = buttonScale(i);
            if (scale <= .01) continue;
            surface(button(i), 25*scale, mode == i + 1);
            if (scale < .55) continue;
            Path glyph;
            if (!i) {
                for (int j = 0; j < 4; ++j)
                    glyph.addRoundedRect({2. + j%2 * 12, 2. + j/2 * 12, 8, 8}, 2, 2);
            } else if (i == 1) {
                glyph.addPolygon({{2,20},{2,5},{10,5},{13,8},{22,8},{22,20}});
                glyph.moveTo(2,11); glyph.lineTo(22,11);
            } else if (i == 2) {
                glyph.addPolygon({{14,1},{4,14},{11,14},{10,23},{20,10},{13,10}});
            } else {
                glyph.addRoundedRect({4,4,16,18}, 3, 3);
                glyph.addRoundedRect({8,1,8,6}, 2, 2);
                glyph.moveTo(8,12); glyph.lineTo(16,12);
                glyph.moveTo(8,16); glyph.lineTo(14,16);
            }
            glyph.translate(pill + 23 + i*56, header/2 - 12);
            p.strokePath(glyph, (mode == i + 1 ? Color::rgb(0xffffff) : ink)
                .withAlpha(std::clamp((scale-.55)/.45, 0., 1.)), 1.8);
        }
        if (height > header)
            p.drawHorizontalLine(18, header, pill - 36, ink.withAlpha(.14));
        if (!results.empty())
            p.fillRoundedRect({9, header + 4 + (selected-first)*rowHeight, pill-18, rowHeight}, 17, Color::rgb(0x087df6));
    }

public:
    Panel(Window& w, int& serial, std::function<void()> close)
        : host(w), generation(serial), closePanel(std::move(close)), expand(&w), reveal(&w)
    {
        host.setBackgroundColor(Color{0,0,0,0});
        host.setUserResizable(false);
        host.setSkipTaskbar(true);
        host.setLevel(WindowLevel::AboveDock);
        host.setResizeAroundCenter(false);
        host.setRestoreId("spotlight-panel");
        GlassMaterial material;
        material.blurSigma = 8;
        material.displacement = 22;
        material.saturation = 1.35;
        material.specularIntensity = .35;
        material.rim = 1;
        material.tintRed = material.tintGreen = material.tintBlue = Theme::current().darkMode ? .1 : .98;
        material.tintAlpha = .28;
        host.setBackgroundGlass(material);
        reveal.setDuration(235ms);
        reveal.setEasing(Animation::Easing::Linear);
        reveal.onUpdate = [this](double t) { progress = t; shape(height); };
        expand.setDuration(205ms);
        expand.setEasing(Animation::Easing::OutCubic);
        expand.onUpdate = [this](double t) { shape(std::round(initial + t*(target-initial))); };
        debounce.setSingleShot(true);
        debounce.onTimeout = [this] {
            send({{"op","query"}, {"id",generation}, {"mode",mode}, {"text",field->text()}});
        };
        field = child<Field>({60,0,pill-85,header});
        field->setFrameVisible(false);
        field->setTextMargins(0,0);
        field->setMaximumLength(1024);
        field->setFontSize(26);
        field->setCaretWidth(2);
        field->handle = [this](auto& e) { return keyDown(e); };
        field->onTextEdited = [this] { search(); };
        measure.setFontSize(26);
        ghost = label({},26);
        status = label({28,header,pill-56,54},16);
        for (int i = 0; i < page; ++i) {
            double y = header + 4 + i*rowHeight;
            rows[i] = {child<ThemeIcon>({22,y+10,34,34}), label({68,y+4,pill-100,24},16,550),
                       label({68,y+27,pill-100,19},13)};
            rows[i].detail->setElide(Label::Elide::Middle);
        }
        shape(header);
    }

    void receive(const Json& msg)
    {
        auto op = msg["op"].toString();
        if (op == "results") {
            if (!visible || msg["id"].toInt() != generation) return;
            pending = false;
            results = msg["rows"].toArray();
            refresh();
        } else if (op == "close") {
            dismiss();
        } else if (op == "show" || op == "toggle") {
            if (visible && op == "toggle") { dismiss(); return; }
            visible = true;
            field->setText(msg["text"].toString());
            mode = 0;
            switchMode(std::clamp<int>(msg["mode"].toInt(), 0, 4));
            host.show();
            field->setFocus();
        }
    }

    void lostFocus() { dismiss(); }
    void motion()
    {
        if (visible && progress == 0 && !reveal.isRunning()) reveal.start();
    }
    bool isOpen() const { return visible; }
};
} // namespace

int main(int argc, char** argv)
{
    bool test = argc == 2 && std::string_view(argv[1]) == "--headless";
    Application app(argc, argv, test ? Application::Platform::Headless : Application::Platform::Wayland);
    if (!test && !app.hasConnection()) return 1;
    app.setApplicationId("cutefish-spotlight");
    std::string buffer;
    auto loop = base::EventLoop::current();
    std::unique_ptr<Window> window;
    Panel* view = nullptr;
    int serial = 0;
    bool firstOpen = true;
    Window::setPointerMovedHandler([](Window* w, PointF from, bool wasInside) {
        auto point = w->pointerPosition();
        if (wasInside && w->pointerInside() && (point.x != from.x || point.y != from.y))
            if (auto panel = dynamic_cast<Panel*>(w->contentView())) panel->motion();
    });
    auto release = [&] {
        if (view && !view->isOpen()) {
            view = nullptr;
            window.reset();
        }
    };
    auto open = [&] {
        window = std::make_unique<Window>();
        auto panel = std::make_unique<Panel>(*window, serial, [&] { loop->post(release); });
        view = panel.get();
        window->setContentView(std::move(panel));
        window->onCloseRequested = [&] { if (view) view->lostFocus(); };
        window->onActiveChanged = [&] { if (view && !window->isActive()) view->lostFocus(); };
        if (firstOpen) {
            auto screens = app.screens();
            if (!screens.empty()) {
                auto primary = std::find_if(screens.begin(), screens.end(), [](const auto& s) { return s.primary; });
                auto r = (primary == screens.end() ? screens.front() : *primary).geometry;
                window->setPlacementAnchor(PlacementAnchor{
                    {r.x + r.width/2, r.y + .14*r.height, 1, 1}, PopupAnchor::Bottom, PopupAnchor::Bottom});
            }
            firstOpen = false;
        }
    };
    int watch = loop->watch(STDIN_FILENO, EPOLLIN, [&](uint32_t) {
        char bytes[16384];
        ssize_t n = read(STDIN_FILENO, bytes, sizeof bytes);
        if (n <= 0) { app.quit(); return; }
        buffer.append(bytes, n);
        for (auto end = buffer.find('\n'); end != std::string::npos; end = buffer.find('\n')) {
            if (auto msg = Json::parse(buffer.substr(0, end))) {
                auto op = (*msg)["op"].toString();
                release();
                if (op == "reset") {
                    if (view) view->lostFocus();
                    release();
                    firstOpen = true;
                    open();
                    view->receive(Json::object({{"op", "show"}}));
                } else if (!window && (op == "toggle" || op == "show")) open();
                if (test && op == "state") {
                    send({{"open", bool(window)}});
                } else if (!window) {
                    // Late results from a dismissed search.
                } else if (test && op == "frame") {
                    auto frame = window->grab((*msg)["time"].toInt());
                    send({{"width",frame.width()}, {"height",frame.height()},
                          {"saved",frame.savePng((*msg)["path"].toString())}});
                } else if (test && op == "move") {
                    TestInput::movePointer(*window, {(*msg)["x"].toDouble(), 25});
                } else if (test && op == "key") {
                    TestInput::typeKey(*window, (*msg)["key"].toInt(), (*msg)["mods"].toInt());
                } else view->receive(*msg);
            }
            buffer.erase(0, end+1);
        }
    });
    if (!watch) return 2;
    int code = app.run();
    loop->unwatch(watch);
    Window::setPointerMovedHandler(nullptr);
    window.reset();
    return code;
}
