#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>
#include <sys/epoll.h>
#include <unistd.h>
#include <base/event_loop.h>
#include <base/json.h>
#include <base/timer.h>
#include <ui/animation.h>
#include <ui/application.h>
#include <ui/clipboard.h>
#include <ui/icon.h>
#include <ui/image_view.h>
#include <ui/keys.h>
#include <ui/label.h>
#include <ui/painter.h>
#include <ui/path.h>
#include <ui/text_field.h>
#include <ui/test_input.h>
#include <ui/theme.h>
#include <ui/window.h>
#include "app_grid.h"
#include "golden_gate.h"
#include "overlay_panel.h"

using namespace cutefish;
using namespace cutefish::ui;
using namespace std::chrono_literals;
using Json = base::json::Value;

namespace {
constexpr int page = 7;
constexpr double pill = 640, header = 56, rowHeight = 54, pitch = 66;
constexpr int columns = AppGrid::cols, gridPage = columns * 4;
constexpr double cellWidth = 124, cellHeight = 96;
constexpr double center(int i) { return pill - header/2 - (3-i)*pitch; }
constexpr std::array hints{"Busca do Spotlight", "Aplicativos", "Arquivos", "Ações", "Área de transferência"};
constexpr double filterHeight = 40, sectionHeight = 156, sectionTitle = 48;
using History = std::vector<std::string>;

void send(Json::Object fields)
{
    std::cout << Json::object(std::move(fields)).serialize() << std::endl;
}

class Field : public TextField {
public:
    std::function<bool(const KeyEvent&)> handle;
    std::function<void(bool)> showPath;
    // XKB Control_L/R and Super_L/R, in the same namespace as KeyEvent::key.
    static bool pathKey(uint32_t key) { return key==0xffe3 || key==0xffe4 || key==0xffeb || key==0xffec; }
    bool keyRelease(const KeyEvent& e) override
    {
        if (pathKey(e.key)) showPath(false);
        return TextField::keyRelease(e);
    }
    bool keyPress(const KeyEvent& e) override { return handle(e) || TextField::keyPress(e); }
    void pointerPress(const PointerEvent& e) override
    {
        if (text().empty() && e.button == MouseButton::Left) {
            setFocus();
            window()->startMove();
        } else TextField::pointerPress(e);
    }
};

class Panel : public OverlayPanel {
    Window& host;
    Field* field;
    Label *ghost, *status, *shortcut;
    std::array<Label*, 6> chips;
    Json::Array facets;
    std::string facet;
    bool answer = false, pathHeld = false;
    AppGrid catalog;
    std::array<Label*,3> headings, links;
    Label *previewTitle, *previewBody, *previewHelp;
    ImageView* picture;
    History& history;
    int recalled = -1;
    enum class Form { None, Alias, Address, Subject, Body };
    Form form = Form::None;
    std::string original, address, subject;
    bool submitting = false;
    bool looking = false, navigated = false;
    bool filtered() const { return form==Form::None && !looking && !field->text().empty() && facets.size()>1; }
    double chipWidth() const { return std::min(124., (pill-20)/std::max<size_t>(1,facets.size())); }
    double chipLeft() const { return (pill-chipWidth()*facets.size())/2; }
    double chipTop() const { return header + (answer && first==0 ? rowHeight : 0); }
    double top() const { return header + (filtered() ? filterHeight : 0); }
    double rowTop(int i) const {
        if (grouped()) return header+sectionTitle+(i/columns)*(catalog.overview() ? sectionHeight : cellHeight);
        if (grid()) return header+4+i/columns*cellHeight;
        return (answer && first==0 && !i ? header : top())+4+i*rowHeight;
    }
    Label measure;
    struct Row { ThemeIcon* icon; Label *title, *detail; };
    std::array<Row, gridPage> rows;
    Json::Array results;
    int mode = 0, selected = 0, first = 0;
    int& generation;
    std::function<void()> closePanel;
    bool visible = false, pending = false, confirming = false;
    std::string completion;
    double height = header, target = header, initial = header, wheel = 0;
    Animation expand, reveal;
    Path outline;
    View* content = nullptr;
    double bodyWidth = pill;
    // Keyframes measured at 1/30 s intervals in Apple's 60 fps search demo.
    // Interpolate between samples instead of tying the motion to the refresh rate.
    template<size_t N> static double sample(const std::array<double,N>& values, double t)
    {
        double pos=std::clamp(t,0.,1.)*(N-1);
        int i=std::min(int(pos),int(N)-2);
        double u=pos-i;
        double a=values[i], b=values[i+1];
        double m=i ? (b-values[i-1])*.5 : 0;
        double n=i+2<int(N) ? (values[i+2]-a)*.5 : 0;
        return a+(b-a)*u*u*(3-2*u)+u*(1-u)*(m*(1-u)-n*u);
    }
    double progress = 0, startProgress = 0, endProgress = 0;
    int hovered = 0;
    bool listApps = false;
    bool browsingApps() const { return mode==1 && field->text().empty(); }
    bool grid() const { return browsingApps() && !listApps; }
    bool grouped() const { return grid() && !catalog.empty(); }
    void toggleLayout()
    {
        listApps=!listApps;
        if (grouped()) catalog.focus(selected);
        first=0;
        field->setGeometry({60,0,pill-152,header});
        refresh();
    }
    base::Timer debounce;

    template<class T> T* child(RectF frame)
    {
        auto view = std::make_unique<T>();
        auto ptr = view.get();
        ptr->setGeometry(frame);
        (content ? content : this)->addChild(std::move(view));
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

    double split(int i) const
    {
        double t = std::clamp((progress - (3-i)*.08) / .76, 0., 1.);
        return t*t*(3-2*t);
    }

    // The right-hand lobes contract towards the field as its body expands.
    // Trace both sides of the necks as one outline, avoiding overlapping
    // translucent surfaces where the circles rejoin the main panel.
    Path joining() const
    {
        Path path;
        constexpr double r=header/2, k=.552285*r;
        double w=bodyWidth;
        // The circles are absorbed before the edge reaches its resting width.
        // Do not stretch the last few pixels into a spur on the right.
        double extent=std::min(pill-w,std::max(0.,progress-.43)*496.);
        if (extent<8) {
            path.addRoundedRect({0,0,w,height},r,r);
            return path;
        }
        int lobes=std::clamp(int(std::round(extent/52)),1,4);
        double step=extent/lobes;
        double radius=std::min(24.,step*.49);
        double neck=radius*std::clamp(1.3-progress, .22, .98);
        double end=w+extent-step*.5;
        path.moveTo(r,0);
        path.lineTo(w-r,0);
        path.cubicTo(w-r+k,0,w-7,r-neck,w,r-neck);
        for (int i=0;i<lobes;++i) {
            double x=w+step*i;
            path.cubicTo(x+step*.2,r-neck,x+step*.2,r-radius,x+step*.5,r-radius);
            if (i+1<lobes) path.cubicTo(x+step*.8,r-radius,x+step*.8,r-neck,x+step,r-neck);
        }
        path.cubicTo(end+radius*.552,r-radius,end+radius,r-radius*.552,end+radius,r);
        path.cubicTo(end+radius,r+radius*.552,end+radius*.552,r+radius,end,r+radius);
        for (int i=lobes-1;i>=0;--i) {
            double x=w+step*i;
            if (i>0) {
                path.cubicTo(x+step*.2,r+radius,x+step*.2,r+neck,x,r+neck);
                path.cubicTo(x-step*.2,r+neck,x-step*.2,r+radius,x-step*.5,r+radius);
            } else {
                path.cubicTo(w+step*.18,r+radius,w,r+radius,w,header);
            }
        }
        path.lineTo(w,height-r);
        path.cubicTo(w,height-r+k,w-r+k,height,w-r,height);
        path.lineTo(r,height);
        path.cubicTo(r-k,height,0,height-r+k,0,height-r);
        path.lineTo(0,r);
        path.cubicTo(0,r-k,r-k,0,r,0);
        path.close();
        return path;
    }

    // Pinch the glass at four seams, then separate the rounded ends.
    // Painting, shadow and compositor blur all use this same contour.
    Path contour() const
    {
        Path path;
        constexpr double r = header/2, k = .552285*r;
        if (bodyWidth<pill && height>=header+r) return joining();
        if (progress == 0) {
            path.addRoundedRect({0,0,pill,height}, r,r);
            return path;
        }
        auto edge = [&](int i, bool bottom) {
            double x = center(i)-pitch/2, y = bottom ? header : 0;
            double dir = bottom ? -1 : 1;
            double t = split(i)/.75, depth = dir*r*t;
            double dx = dir*pitch/2, tangent = dir*10*(1-t*t);
            // Keep a horizontal tangent at the neck until it pinches off.
            double shoulder = y+depth*.58;
            path.lineTo(x-dx,y);
            path.cubicTo(x-dx+dir*k,y,x-tangent,shoulder,x-tangent*.6,y+depth*.87);
            path.cubicTo(x-tangent*.2,y+depth*1.043,x+tangent*.2,y+depth*1.043,x+tangent*.6,y+depth*.87);
            path.cubicTo(x+tangent,shoulder,x+dx-dir*k,y,x+dx,y);
        };
        double left = 0;
        int firstSeam = 0;
        for (int i=0; i<=4; ++i) {
            if (i<4 && split(i)<.75) continue;
            double gap = i==4 ? 0 : 5*(split(i)-.75)/.25;
            double right = i==4 ? pill : center(i)-pitch/2-gap;
            path.moveTo(left+r,0);
            for (int j=firstSeam; j<i; ++j) edge(j,false);
            path.lineTo(right-r,0);
            path.cubicTo(right-r+k,0,right,r-k,right,r);
            path.cubicTo(right,r+k,right-r+k,header,right-r,header);
            for (int j=i-1; j>=firstSeam; --j) edge(j,true);
            path.lineTo(left+r,header);
            path.cubicTo(left+r-k,header,left,r+k,left,r);
            path.cubicTo(left,r-k,left+r-k,0,left+r,0);
            path.close();
            firstSeam = i+1;
            left = right+2*gap;
        }
        return path;
    }

    void shape(double h)
    {
        height = h;
        bodyWidth = !endProgress && progress>0 && height>=header+header/2 ? pill-4*pitch*progress : pill;
        content->setGeometry({0,0,bodyWidth,progress>0 && bodyWidth==pill ? header : h});
        content->setOpacity(std::clamp((h-header)/32.,0.,1.));
        host.resize({pill, h});
        outline = contour();
        host.setBodyShape(outline);
        host.setBackgroundBlur({0, 0, pill, h}, 0);
        host.setBackgroundBlurShape(outline);
        field->setGeometry({60,0,pill-85-std::max(progress*4*pitch,browsingApps() ? 67. : 0.),header});
        requestPaint();
    }

    void morph(double to)
    {
        if (endProgress == to) return;
        startProgress = progress;
        endProgress = to;
        reveal.setDuration(to ? 210ms : 167ms);
        reveal.start();
    }

    void resizePanel(double h)
    {
        if (target == h) return;
        expand.stop();
        initial = height;
        target = h;
        expand.start();
    }

    void edit(Form step, const std::string& value = "")
    {
        if (form==Form::None) original=field->text();
        form=step;
        looking=confirming=false;
        for (auto* chip : chips) chip->setVisible(false);
        for (auto& r : rows) {
            r.icon->setVisible(false);
            r.title->setVisible(false);
            r.detail->setVisible(false);
        }
        for (Label* label : {ghost,previewTitle,previewBody,previewHelp}) label->setVisible(false);
        picture->setVisible(false);
        field->setText(value);
        field->selectAll();
        field->setPlaceholder(step==Form::Alias ? "Tecla rápida" : step==Form::Address ? "Destinatário" :
                              step==Form::Subject ? "Assunto" : "Mensagem");
        status->setGeometry({24,header,592,48});
        status->setVisible(true);
        status->setText(step==Form::Alias ? results[selected]["title"].toString()+"  ·  Enter salva, vazio remove" :
                        step==Form::Body ? "Enter abre o rascunho no cliente de e-mail  ·  Esc volta" :
                        "Enviar e-mail  ·  Tab ou Enter avança  ·  Esc volta");
        resizePanel(header+54);
        requestPaint();
    }

    void finishForm()
    {
        form=Form::None;
        submitting=false;
        field->setText(original);
        search();
    }

    void refresh()
    {
        const int count = results.size();
        const bool tiles = grid();
        int capacity = grouped() ? catalog.page()*columns : tiles ? gridPage : page;
        int stride = tiles ? columns : 1;
        first = stride * std::clamp(first/stride, std::max(0, selected/stride - capacity/stride + 1), selected/stride);
        for (size_t i=0; i<chips.size(); ++i) {
            bool show = filtered() && i<facets.size();
            chips[i]->setVisible(show);
            if (show) {
                chips[i]->setText(facets[i]["title"].toString());
                chips[i]->setGeometry({chipLeft()+i*chipWidth(),chipTop()+6,chipWidth(),27});
            }
        }
        for (int i=0; i<3; ++i) {
            bool show = grouped() && !looking && i<(catalog.overview() ? catalog.visibleLines() : 1);
            headings[i]->setVisible(show);
            links[i]->setVisible(show && (!catalog.overview() || catalog.more(i)));
            if (!show) continue;
            headings[i]->setText(catalog.title(i));
            links[i]->setText(!catalog.overview() ? "Voltar" :
                              catalog.title(i)=="Sugestões" ? "Mostrar Mais" : "Mostrar Tudo");
        }
        previewTitle->setVisible(looking);
        previewBody->setVisible(looking);
        previewHelp->setVisible(looking);
        picture->setVisible(false);
        picture->setSource("");
        if (looking) {
            previewTitle->setText(results[selected]["title"].toString());
            previewBody->setText("Carregando…");
            send({{"op","preview"},{"id",generation},{"index",selected}});
        }
        const Color ink = Color::rgb(Theme::current().darkMode ? 0xffffff : 0x18181c);
        for (int i = 0; i < gridPage; ++i) {
            auto [icon, title, detail] = rows[i];
            int idx = grouped() ? catalog.index(i) : first+i;
            bool show = !looking && i < capacity && idx>=0 && idx < count;
            icon->setVisible(show);
            title->setVisible(show);
            detail->setVisible(show && !tiles);
            if (!show) continue;
            double x = 10 + (i%columns)*cellWidth, y = rowTop(i);
            detail->setGeometry({68,y+27,pill-100,19});
            icon->setGeometry(tiles ? RectF{x+34,y+8,56,56} : RectF{22,y+10,34,34});
            icon->setSize(tiles ? 56 : 34);
            title->setGeometry(tiles ? RectF{x+4,y+66,cellWidth-8,22} : RectF{68,y+4,pill-100,24});
            title->setFontSize(tiles ? 13 : 16);
            title->setWeight(tiles ? 400 : 500);
            title->setTextAlignment(tiles ? Label::TextAlignment::Center : Label::TextAlignment::Left);
            const auto& r = results[idx];
            icon->setIconName(r["icon"].toString());
            if (icon->path(1).empty())
                icon->setIconName(r["fallback"].toString("application-x-executable"));
            title->setText(r["title"].toString());
            bool active = grouped() ? i==catalog.slot() : idx==selected;
            const Color color = active && navigated ? Color::rgb(0xffffff) : ink;
            title->setColor(color);
            detail->setColor(color.withAlpha(idx == selected ? .85 : .65));
            auto detailText = r["detail"].toString();
            if (pathHeld && active && r["path"].isString()) detailText=r["path"].toString();
            if (r["action"].toBool()) {
                auto alias = r["alias"].toString();
                detailText = (alias.empty() ? "Ctrl+K" : alias+" · Ctrl+K")+"  ·  "+detailText;
            }
            detail->setText(idx == selected && confirming ? "Pressione Enter novamente para confirmar" : detailText);
        }
        completion = count ? results[selected]["suffix"].toString() : "";
        measure.setText(field->text());
        double offset = measure.sizeHint().width;
        ghost->setGeometry({60 + offset, 0, std::max(0., pill - 85 - offset), header});
        ghost->setText(completion);
        ghost->setColor(ink.withAlpha(.4));
        ghost->setVisible(!looking && !completion.empty() && offset < pill - 85);
        bool empty = !count && !pending && (mode || !field->text().empty());
        status->setVisible(empty);
        status->setGeometry({28,top(),pill-56,54});
        status->setText(mode == 4 && field->text().empty() ? "Abrir histórico do Cutefish ↵" : "Nenhum resultado");
        int lines = (std::min(capacity,count)+stride-1)/stride;
        double h = top() + (count || empty ? 12 + (tiles && count ? cellHeight : rowHeight) * std::max(1,lines) : 0);
        if (grouped()) h = header+6+(catalog.overview() ? sectionHeight*catalog.visibleLines() :
                                   sectionTitle+cellHeight*catalog.visibleLines());
        if (!pending) resizePanel(looking ? 442 : h);
        requestPaint();
    }

    void search()
    {
        ++generation;
        debounce.stop();
        confirming = false;
        looking = navigated = false;
        selected = first = 0;
        catalog = {};
        answer = false;
        if (field->text().empty()) { facet.clear(); facets.clear(); }
        results.clear();
        pending = mode || !field->text().empty();
        hovered = 0;
        shortcut->setVisible(false);
        field->setPlaceholder(hints[mode]);
        morph(0);
        if (pending) debounce.start(field->text().empty() ? 1ms : 24ms);
        refresh();
    }

    void switchMode(int next)
    {
        facet.clear();
        mode = next == mode ? 0 : next;
        field->setFocus();
        search();
    }

    void dismiss()
    {
        if (!visible) return;
        auto text = field->text();
        if (form==Form::None && mode!=4 && facet!="clipboard" && !text.empty() && text!="/" && recalled<0) {
            std::erase(history,text);
            history.insert(history.begin(),text);
            if (history.size()>20) history.pop_back();
        }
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
        navigated = true;
        selected = std::clamp(index, 0, int(results.size()) - 1);
        confirming = false;
        refresh();
    }

    void moveBy(int lines, int cells=0)
    {
        if (grouped()) {
            catalog.move(lines,cells);
            select(catalog.current());
        } else select(selected + lines*(grid() ? columns : 1)+cells);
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
        if (result["compose"].toBool()) {
            address=result["argument"].toString();
            edit(address.empty() ? Form::Address : Form::Subject);
            return;
        }
        if (result["prefix"].isString()) {
            field->setText(result["prefix"].toString());
            search();
            return;
        }
        if (!confirming && result["confirm"].toBool()) {
            looking=false;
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
        if (Field::pathKey(e.key)) field->showPath(true);
        if (form!=Form::None) {
            if (submitting) return true;
            if (e.key==key::Escape) { finishForm(); return true; }
            if (e.key!=key::Return && e.key!=key::KeypadEnter && e.key!=key::Tab) return false;
            if (e.repeat) return true;
            if (form==Form::Address) {
                address=field->text();
                edit(Form::Subject);
            } else if (form==Form::Subject) {
                subject=field->text();
                edit(Form::Body);
            } else {
                submitting=true;
                if (form==Form::Alias)
                    send({{"op","assign"},{"id",generation},{"index",selected},{"alias",field->text()}});
                else send({{"op","compose"},{"id",generation},{"index",selected},{"address",address},
                           {"subject",subject},{"body",field->text()}});
            }
            return true;
        }
        if (ctrl && e.key >= '0' && e.key <= '4') {
            switchMode(e.key - '0');
            return true;
        }
        if (ctrl && e.key=='l' && browsingApps() && !looking) { toggleLayout(); return true; }
        if (ctrl && e.key==key::Down && grouped() && catalog.overview() && !looking) {
            auto line=catalog.slot()/columns;
            if (catalog.more(line)) { catalog.open(line); select(catalog.current()); }
            return true;
        }
        if (ctrl && e.key == 'v' && mode == 4) {
            dismiss();
            send({{"op", "history"}});
            return true;
        }
        if (ctrl && !results.empty()) {
            const auto& r = results[selected];
            if (e.key=='k' && r["action"].toBool()) { edit(Form::Alias,r["alias"].toString()); return true; }
            if (e.key=='r' && r["path"].isString()) { activate(true); return true; }
            if (e.key=='c' && !field->hasSelection()) {
                if (r["uri"].isString()) {
                    MimeData data;
                    data.setText(r["path"].toString());
                    data.setUrls({r["uri"].toString()});
                    Clipboard::setMimeData(data);
                } else Clipboard::setText(r["copy"].toString(r["url"].toString(r["title"].toString())));
                return true;
            }
        }
        if ((e.key==key::Space && (navigated || looking || grid())) || (ctrl && e.key=='y')) {
            if (!results.empty() && !results[selected]["prefix"].isString()) {
                if (!e.repeat) { looking = !looking; confirming = false; refresh(); }
                return true;
            }
        }
        if (!mode && !looking && !history.empty() &&
            ((e.key==key::Up && (field->text().empty() || recalled>=0)) ||
             (e.key==key::Down && recalled>=0))) {
            recalled = std::clamp(recalled+(e.key==key::Up ? 1 : -1),-1,int(history.size())-1);
            field->setText(recalled<0 ? "" : history[recalled]);
            search();
            return true;
        }
        switch (e.key) {
        case key::Escape:
            if (looking) { looking=false; confirming=false; refresh(); }
            else if (grouped() && !catalog.overview()) { catalog.back(); select(catalog.current()); }
            else if (!facet.empty()) { facet.clear(); search(); }
            else dismiss();
            return true;
        case key::BackSpace:
            if (!mode || !field->text().empty()) return false;
            switchMode(0); return true;
        case key::PageDown: moveBy(grouped() ? catalog.page() : grid() ? gridPage/columns : page); return true;
        case key::PageUp: moveBy(-(grouped() ? catalog.page() : grid() ? gridPage/columns : page)); return true;
        case key::Down: moveBy(1); return true;
        case key::Up: moveBy(-1); return true;
        case key::Left:
            if (!grid()) return false;
            moveBy(0,-1); return true;
        case key::Return: case key::KeypadEnter:
            if (!e.repeat) activate(ctrl);
            return true;
        case key::Tab: case key::Right:
            if (grid()) { moveBy(0,1); return true; }
            if (completion.empty() || field->hasSelection() || field->cursorPosition() != field->text().size())
                return false;
            field->setText(field->text() + completion);
            search();
            return true;
        default: return false;
        }
    }

    bool acceptsPointer() const override { return true; }
    int buttonAt(double x, double y) const
    {
        if (!endProgress) return 0;
        for (int i=0; i<4; ++i)
            if (split(i)>.65 && std::hypot(x-center(i), y-header/2)<=header/2) return i+1;
        return 0;
    }
    void pointerPress(const PointerEvent& e) override
    {
        auto [x, y] = e.position;
        if (e.button != MouseButton::Left) return;
        if (form!=Form::None) return;
        if (int next = buttonAt(x,y)) { switchMode(next); return; }
        if (browsingApps() && !looking && x>=pill-88 && y<header) { toggleLayout(); return; }
        if (mode && x<56 && y<header) { switchMode(0); return; }
        if (y < header) { field->setFocus(); host.startMove(); return; }
        if (looking) { looking=false; confirming=false; refresh(); return; }
        if (grouped()) {
            double dy=y-header;
            int line = catalog.overview() ? int(dy/sectionHeight) : 0;
            if (line>=catalog.visibleLines()) return;
            dy-=line*sectionHeight;
            if (dy<sectionTitle) {
                if (x<pill-150) return;
                if (!catalog.overview()) catalog.back();
                else if (catalog.more(line)) catalog.open(line);
                else return;
                select(catalog.current());
                return;
            }
            dy-=sectionTitle;
            if (x<10 || x>=pill-10 || (catalog.overview() && dy>=cellHeight)) return;
            int slot=(line+int(dy/cellHeight))*columns+int((x-10)/cellWidth);
            if (slot>=catalog.page()*columns || catalog.index(slot)<0) return;
            catalog.pick(slot);
            select(catalog.current());
            activate(false);
            return;
        }
        if (filtered() && y>=chipTop() && y<chipTop()+filterHeight) {
            if (x<chipLeft() || x>=pill-chipLeft()) return;
            auto index = size_t((x-chipLeft())/chipWidth());
            if (index>=facets.size()) return;
            auto next=facets[index]["key"].toString();
            facet=next=="all" || next==facet ? "" : next;
            mode=0;
            search();
            return;
        }
        double base = answer && y<chipTop() ? header : top();
        if (y<base+4) return;
        int i = int((y - base - 4) / rowHeight);
        if (grid()) {
            if (x<10 || x>=pill-10) return;
            i = int((y-header-4)/cellHeight)*columns + int((x-10)/cellWidth);
        }
        if (i < (grid() ? gridPage : page) && first + i < int(results.size())) {
            if (selected != first + i) select(first + i);
            activate(false);
        } else if (results.empty()) activate(false);
    }

    bool scroll(const ScrollEvent& e) override
    {
        if (form!=Form::None) return true;
        wheel += e.deltaY;
        if (std::abs(wheel) >= 25) {
            moveBy(int(wheel / 25));
            wheel = std::fmod(wheel, 25.);
        }
        return true;
    }

    void paint(Painter& p) override
    {
        const bool dark = Theme::current().darkMode;
        Color ink = Color::rgb(dark ? 0xffffff : 0x15171a);
        // The compositor already refracts, tints and lights this path, including
        // its rim. Keep only a light wash here, with a solid fallback off Wayland.
        bool native=host.backgroundGlassAvailable();
        Color glass=Color::rgb(dark ? 0x202226 : 0xf9fbff);
        p.fillPath(outline,LinearGradient::vertical({0,0,pill,height},
            glass.withAlpha(native ? .26 : .91),glass.withAlpha(native ? .17 : .86)));
        if (!native) p.strokePath(outline,Color{255,255,255,96},1);
        Path lens;
        lens.addEllipse({21, 17, 17, 17});
        lens.moveTo(36, 32); lens.lineTo(42, 38);
        if (!mode) p.strokePath(lens, ink.withAlpha(.64), 2.3);
        auto drawIcon = [&](int i, double x, double opacity) {
            Path glyph;
            if (!i) {
                for (int j = 0; j < 4; ++j)
                    glyph.addRoundedRect({2. + j%2 * 12, 2. + j/2 * 12, 8, 8}, 2, 2);
            } else if (i == 1) {
                glyph.addPolygon({{2,20},{2,5},{10,5},{13,8},{22,8},{22,20}});
                glyph.moveTo(2,11); glyph.lineTo(22,11);
            } else if (i == 2) {
                glyph.addPolygon({{12,1},{23,8},{12,15},{1,8}});
                glyph.moveTo(1,15); glyph.lineTo(12,22); glyph.lineTo(23,15);
            } else {
                glyph.addRoundedRect({4,4,16,18}, 3, 3);
                glyph.addRoundedRect({8,1,8,6}, 2, 2);
                glyph.moveTo(8,12); glyph.lineTo(16,12);
                glyph.moveTo(8,16); glyph.lineTo(14,16);
            }
            glyph.translate(x-12, header/2 - 12);
            p.strokePath(glyph, ink.withAlpha(opacity), 1.8);
        };
        if (mode) drawIcon(mode-1,32,.75);
        if (browsingApps() && !looking && !progress) {
            Path layout;
            if (listApps) {
                for (int i=0;i<3;++i) {
                    layout.moveTo(585,21+7*i);
                    layout.lineTo(603,21+7*i);
                }
            } else {
                for (int i=0;i<4;++i)
                    layout.addRoundedRect({585.+11*(i%2),19.+11*(i/2),7,7},1.5,1.5);
            }
            layout.moveTo(612,26); layout.lineTo(616,30); layout.lineTo(620,26);
            p.strokePath(layout,ink.withAlpha(.68),1.6);
        }
        for (int i=0; i<4; ++i) {
            if (split(i)==0) continue;
            if (hovered==i+1)
                p.fillRoundedRect({center(i)-26,2,52,52},26,ink.withAlpha(.07));
            double fade=endProgress ? split(i) : std::clamp((progress-.81)/.19,0.,1.);
            double x=bodyWidth<pill ? bodyWidth+(i+.5)*(pill-bodyWidth)/4 : center(i);
            if (fade>0) drawIcon(i,x,fade*.8);
        }
        p.save();
        p.clipRoundedRect({0,0,bodyWidth,height},header/2);
        if (filtered()) {
            for (size_t i=0; i<facets.size(); ++i)
                p.fillRoundedRect({chipLeft()+3+i*chipWidth(),chipTop()+6,chipWidth()-6,27},10,
                                  facets[i]["key"].toString()==facet ? Color::rgb(0x087df6).withAlpha(.26) :
                                  Color::rgb(0xffffff).withAlpha(.29));
        } else if (height > header)
            p.drawHorizontalLine(18, header, bodyWidth - 36, ink.withAlpha(.14));
        if (grouped() && catalog.overview() && !looking)
            for (int i=1; i<catalog.visibleLines(); ++i)
                p.drawHorizontalLine(20,header+i*sectionHeight,pill-40,ink.withAlpha(.12));
        if (!looking && form==Form::None && !results.empty() && (!grid() || navigated)) {
            int i = grouped() ? catalog.slot() : selected-first;
            RectF selection = grid() ? RectF{12+i%columns*cellWidth,rowTop(i),cellWidth-4,cellHeight}
                                     : RectF{9,rowTop(i),pill-18,rowHeight};
            p.fillRoundedRect(selection,17,navigated ? Color::rgb(0x087df6) : ink.withAlpha(.10));
        }
        p.restore();
    }

public:
    Panel(Window& w, int& serial, History& recent, std::function<void()> close)
        : host(w), history(recent), generation(serial), closePanel(std::move(close)), expand(&w), reveal(&w)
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
        reveal.setEasing(Animation::Easing::Linear);
        reveal.onUpdate = [this](double t) {
            constexpr std::array widths{0.,.21,.47,.78,.94,1.};
            double phase=endProgress ? t : sample(widths,t);
            progress = startProgress + (endProgress-startProgress)*phase;
            shape(height);
            preview();
        };
        expand.setDuration(366ms);
        expand.setEasing(Animation::Easing::Linear);
        expand.onUpdate = [this](double t) {
            constexpr std::array heights{0.,.184,.36,.65,.85,.95,.992,1.008,1.008,1.004,1.002,1.};
            double f=target>initial ? sample(heights,t) : 1-std::pow(1-std::min(1.,t*1.75),3);
            shape(std::round(initial+f*(target-initial)));
        };
        debounce.setSingleShot(true);
        debounce.onTimeout = [this] {
            send({{"op","query"}, {"id",generation}, {"mode",mode}, {"text",field->text()}, {"filter",facet}});
        };
        field = child<Field>({60,0,pill-85,header});
        field->setFrameVisible(false);
        field->setTextMargins(0,0);
        field->setMaximumLength(1024);
        field->setFontSize(26);
        field->setCaretWidth(2);
        field->handle = [this](auto& e) { return keyDown(e); };
        field->showPath = [this](bool down) {
            if (down==pathHeld) return;
            pathHeld=down;
            if (!looking && form==Form::None && !results.empty() && results[selected]["path"].isString())
                refresh();
        };
        field->onTextEdited = [this] {
            if (form==Form::None) { recalled=-1; search(); }
        };
        measure.setFontSize(26);
        ghost = label({},26);
        shortcut = label({pill-4*pitch-71,0,64,header},13,550);
        shortcut->setVisible(false);
        content=child<View>({0,0,pill,header});
        content->setClipsChildren(true);
        content->setChildClipRadius(header/2);
        status = label({28,header,pill-56,54},16);
        for (auto& chip : chips) {
            chip=label({},14,500);
            chip->setTextAlignment(Label::TextAlignment::Center);
        }
        for (int i=0; i<3; ++i) {
            double y=header+sectionHeight*i;
            headings[i]=label({20,y,440,sectionTitle},15,550);
            links[i]=label({pill-150,y,130,sectionTitle},13);
            links[i]->setTextAlignment(Label::TextAlignment::Right);
        }
        previewTitle=label({24,66,592,32},19,600);
        previewBody=label({24,104,592,290},15);
        previewBody->setWrap(true);
        previewBody->setVerticallyCentered(false);
        previewHelp=label({24,402,592,26},13);
        previewHelp->setText("↑ ↓  Navegar       Esc  Voltar       Ctrl+C  Copiar       Enter  Abrir");
        picture=child<ImageView>({24,102,592,244});
        picture->setFillMode(ImageView::FillMode::PreserveAspectFit);
        picture->setSourceSize({592,244});
        picture->setAutoTransform(true);
        for (int i = 0; i < gridPage; ++i) {
            double y = header + 4 + i*rowHeight;
            rows[i] = {child<ThemeIcon>({22,y+10,34,34}), label({68,y+4,pill-100,24},16,550),
                       label({68,y+27,pill-100,19},13)};
            rows[i].detail->setElide(Label::Elide::Middle);
            rows[i].title->setElide(Label::Elide::Right);
        }
        shape(header);
    }

    void receive(const Json& msg) override
    {
        auto op = msg["op"].toString();
        if (op == "form") {
            if (!submitting || msg["id"].toInt()!=generation) return;
            submitting=false;
            auto error=msg["error"].toString();
            if (!error.empty()) {
                if (form==Form::Body) edit(Form::Address,address);
                status->setText(error);
            } else if (form==Form::Alias) finishForm();
            else dismiss();
        } else if (op == "preview") {
            if (!looking || msg["id"].toInt()!=generation || msg["index"].toInt()!=selected) return;
            bool image = msg["image"].isString();
            picture->setSource(msg["image"].toString());
            picture->setVisible(image);
            previewBody->setGeometry(image ? RectF{24,352,592,46} : RectF{24,104,592,290});
            previewBody->setMaximumLineCount(image ? 2 : 14);
            previewBody->setText(msg["body"].toString());
        } else if (op == "results") {
            if (!visible || msg["id"].toInt() != generation) return;
            pending = false;
            results = msg["rows"].toArray();
            if (msg["filters"].isArray()) {
                facets=msg["filters"].toArray();
                if (facets.size()>chips.size()) facets.resize(chips.size());
            }
            answer=msg["answer"].toBool();
            if (browsingApps()) {
                catalog.load(msg["sections"],results.size());
                if (grouped()) selected=catalog.current();
            }
            refresh();
        } else if (op == "close") {
            dismiss();
        } else if (op == "show" || op == "toggle") {
            if (visible && op == "toggle") { dismiss(); return; }
            visible = true;
            form=Form::None;
            submitting=false;
            recalled = -1;
            field->setText(msg["text"].toString());
            mode = 0;
            switchMode(std::clamp<int>(msg["mode"].toInt(), 0, 4));
            host.show();
            field->setFocus();
        }
    }

    void lostFocus() override { dismiss(); }
    void preview()
    {
        auto point = host.pointerPosition();
        int next = host.pointerInside() ? buttonAt(point.x,point.y) : 0;
        if (next == hovered) return;
        hovered = next;
        field->setPlaceholder(hovered==4 ? "Histórico" : hints[hovered ? hovered : mode]);
        shortcut->setVisible(hovered!=0);
        if (hovered) shortcut->setText("Ctrl "+std::to_string(hovered));
        requestPaint();
    }
    void motion(bool moved) override
    {
        if (moved && visible && !mode && field->text().empty() && height==header && target==header)
            morph(1);
        preview();
    }
    bool isOpen() const override { return visible; }
};
} // namespace

// Offscreen snapshot mode (--render-states <dir>): deterministically renders
// empty, menu, typing, list and grid states as transparent RGBA PNGs so they
// can be checked against docs/SPEC-golden-gate.md and compared side-by-side
// with the reference frames.
int renderStates(const std::string& outputDir, const std::string& style, bool glassAvailable)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(outputDir, ec);
    Theme::setCurrent(Theme::dark());
    if (glassAvailable)
        TestInput::setGlassAvailable(true);

    int serial = 0;
    History history;
    std::unique_ptr<Window> window;
    OverlayPanel* view = nullptr;
    auto loop = base::EventLoop::current();
    auto release = [&] {
        if (view && !view->isOpen()) {
            view = nullptr;
            window.reset();
        }
    };
    auto create = [&] {
        view = nullptr;
        window = std::make_unique<Window>();
        std::unique_ptr<OverlayPanel> panel;
        if (style == "golden-gate")
            panel = std::make_unique<GoldenGatePanel>(*window, serial, history, [&] { loop->post(release); });
        else
            panel = std::make_unique<Panel>(*window, serial, history, [&] { loop->post(release); });
        view = panel.get();
        window->setContentView(std::move(panel));
    };

    auto capture = [&](const std::string& name, int64_t timeNs) {
        auto frame = window->grab(timeNs);
        const std::string path = (fs::path(outputDir) / (name + ".png")).string();
        const bool saved = frame.savePng(path);
        Json::Object report{
            {"state", name},
            {"style", style},
            {"width", frame.width()},
            {"height", frame.height()},
            {"path", path},
            {"saved", saved},
        };
        send(std::move(report));
        return saved;
    };

    auto makeRow = [](const std::string& title, const std::string& detail,
                      const std::string& icon, bool isAction = false,
                      const std::string& alias = "", const std::string& section = "") {
        Json::Object o{
            {"title", title},
            {"detail", detail},
            {"icon", icon},
            {"fallback", isAction ? "preferences-system" : "application-x-executable"},
        };
        if (isAction) {
            o.emplace_back("action", true);
            o.emplace_back("alias", alias);
        }
        if (!section.empty())
            o.emplace_back("section", section);
        return Json::object(std::move(o));
    };

    bool ok = true;

    // 1. Vazio (empty pill, glowing caret, placeholder, microphone).
    create();
    view->receive(Json::object({{"op", "show"}, {"mode", 0}, {"text", ""}}));
    TestInput::setKeyboardFocus(*window, true);
    window->grab(0);
    ok = capture("empty", 150000000LL) && ok;

    // 2. Menu (4 detached quick mode rows).
    if (auto* gg = dynamic_cast<GoldenGatePanel*>(view)) {
        gg->setQuickMenuVisible(true);
        window->grab(200000000LL);
        ok = capture("menu", 550000000LL) && ok;
    } else {
        TestInput::movePointer(*window, {120, 28});
        TestInput::movePointer(*window, {160, 28});
        window->grab(200000000LL);
        ok = capture("menu", 550000000LL) && ok;
    }

    // 3. Digitando ("new remind" matching V1 f_0010).
    create();
    view->receive(Json::object({{"op", "show"}, {"mode", 3}, {"text", "new remind"}}));
    TestInput::setKeyboardFocus(*window, true);
    Json::Array typingRows{
        makeRow("New Reminder", "Shortcuts", "cutefish-clock", true),
        makeRow("New Reminder", "Reminders", "preferences-desktop-notification", true),
    };
    view->receive(Json::object({{"op", "results"}, {"id", serial}, {"rows", typingRows}}));
    window->grab(600000000LL);
    ok = capture("typing", 950000000LL) && ok;

    // 4. Lista (grouped Actions list with badges + scrollbar matching V2 list).
    create();
    view->receive(Json::object({{"op", "show"}, {"mode", 3}, {"text", ""}}));
    TestInput::setKeyboardFocus(*window, true);
    Json::Array listRows{
        makeRow("Send Message", "Messages", "preferences-desktop-notification", true, "", "Suggestions"),
        makeRow("Start Timer", "Clock", "cutefish-clock", true, "", "Suggestions"),
        makeRow("Create Note", "Notes", "text-editor", true, "", "Suggestions"),
        makeRow("Send Email", "Mail", "preferences-system-network", true, "", "Suggestions"),
        makeRow("New Event", "Calendar", "office-calendar", true, "", "Suggestions"),
        makeRow("Open Settings", "System", "preferences-system", true, "", "System"),
        makeRow("Empty Trash", "Files", "system-file-manager", true, "", "System"),
        makeRow("Lock Screen", "Session", "system-lock-screen", true, "", "System"),
        makeRow("Restart", "Session", "preferences-desktop-screensaver", true, "", "System"),
    };
    view->receive(Json::object({{"op", "results"}, {"id", serial}, {"rows", listRows}}));
    window->grab(1000000000LL);
    ok = capture("list", 1350000000LL) && ok;

    // 5. Grade (7-column app grid with category strip + scrollbar matching V2 grid).
    create();
    view->receive(Json::object({{"op", "show"}, {"mode", 1}, {"text", ""}}));
    TestInput::setKeyboardFocus(*window, true);
    const std::vector<std::pair<std::string, std::string>> sampleApps = {
        // Row 1: Utilities
        {"Firefox", "firefox"}, {"Files", "system-file-manager"}, {"Videos", "cutefish-videoplayer"},
        {"Music", "cutefish-music"}, {"Settings", "preferences-system"}, {"Voice Memos", "cutefish-voice-memos"},
        {"Preview", "cutefish-preview"},
        // Row 2: Productivity
        {"Calculator", "cutefish-calculator"}, {"Calendar", "office-calendar"}, {"Clock", "cutefish-clock"},
        {"Notes", "text-editor"}, {"Documents", "folder-documents"}, {"PDF Viewer", "application-pdf"},
        {"Downloads", "folder-download"},
        // Row 3: Creativity
        {"Camera", "camera-photo"}, {"Photos", "folder-images"}, {"Screenshot", "cutefish-screenshot"},
        {"Colors", "preferences-color"}, {"Display", "preferences-desktop-display"}, {"Fonts", "preferences-desktop-font"},
        {"Chromium", "chromium"},
        // Row 4: Other
        {"Terminal", "utilities-terminal"}, {"Monitor", "utilities-system-monitor"}, {"Disks", "gnome-disks"},
        {"Bluetooth", "bluetooth"}, {"Network", "preferences-system-network"}, {"Printer", "printer"},
        {"Help", "help-browser"},
    };
    Json::Array gridRows;
    for (const auto& [name, icon] : sampleApps)
        gridRows.push_back(makeRow(name, "", icon));
    auto makeSec = [](const std::string& title, std::initializer_list<int> ids) {
        Json::Array items;
        for (int id : ids)
            items.push_back(id);
        return Json::object({{"title", title}, {"items", items}});
    };
    Json::Array sections{
        makeSec("Utilities", {0, 1, 2, 3, 4, 5, 6, 7}),
        makeSec("Productivity", {7, 8, 9, 10, 11, 12, 13}),
        makeSec("Creativity", {14, 15, 16, 17, 18, 19, 20}),
        makeSec("Other", {21, 22, 23, 24, 25, 26, 27}),
    };
    view->receive(Json::object({{"op", "results"}, {"id", serial}, {"rows", gridRows}, {"sections", sections}}));
    window->grab(1400000000LL);
    ok = capture("grid", 1800000000LL) && ok;

    window.reset();
    return ok ? 0 : 1;
}

std::string normalizeStyle(std::string_view raw)
{
    return raw == "golden-gate" ? "golden-gate" : "classic";
}

int main(int argc, char** argv)
{
    bool test = false;
    bool glassAvailable = false;
    std::string defaultStyle = "classic";
    std::string renderDir;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--headless") {
            test = true;
        } else if (arg == "--glass-available") {
            glassAvailable = true;
        } else if (arg == "--style" && i + 1 < argc) {
            defaultStyle = normalizeStyle(argv[++i]);
        } else if (arg == "--render-states" && i + 1 < argc) {
            renderDir = argv[++i];
            test = true;
        }
    }
    std::string activeStyle = defaultStyle;

    Application app(argc, argv, test ? Application::Platform::Headless : Application::Platform::Wayland);
    if (!test && !app.hasConnection()) return 1;
    app.setApplicationId("cutefish-spotlight");
    if (!renderDir.empty())
        return renderStates(renderDir, defaultStyle, glassAvailable);
    std::string buffer;
    auto loop = base::EventLoop::current();
    std::unique_ptr<Window> window;
    OverlayPanel* view = nullptr;
    int serial = 0;
    History history;
    bool firstOpen = true;
    Window::setPointerMovedHandler([](Window* w, PointF from, bool wasInside) {
        auto point = w->pointerPosition();
        if (auto panel = dynamic_cast<OverlayPanel*>(w->contentView()))
            panel->motion(wasInside && w->pointerInside() && (point.x != from.x || point.y != from.y));
    });
    auto release = [&] {
        if (view && !view->isOpen()) {
            view = nullptr;
            window.reset();
        }
    };
    auto open = [&] {
        window = std::make_unique<Window>();
        std::unique_ptr<OverlayPanel> panel;
        if (activeStyle == "golden-gate")
            panel = std::make_unique<GoldenGatePanel>(*window, serial, history, [&] { loop->post(release); });
        else
            panel = std::make_unique<Panel>(*window, serial, history, [&] { loop->post(release); });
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
                if ((*msg).contains("visual_style") && (*msg)["visual_style"].isString())
                    activeStyle = normalizeStyle((*msg)["visual_style"].toString());
                if (op == "reset") {
                    if (view) view->lostFocus();
                    release();
                    firstOpen = true;
                    open();
                    view->receive(Json::object({{"op", "show"}}));
                } else if (!window && (op == "toggle" || op == "show")) open();
                if (test && op == "theme") {
                    Theme::setCurrent((*msg)["dark"].toBool() ? Theme::dark() : Theme::light());
                } else if (test && op == "glass") {
                    TestInput::setGlassAvailable((*msg)["available"].toBool());
                } else if (test && op == "state") {
                    send({{"open", bool(window)}, {"style", activeStyle}});
                } else if (!window) {
                    // Late results from a dismissed search.
                } else if (test && op == "frame") {
                    auto frame = window->grab((*msg)["time"].toInt());
                    send({{"width",frame.width()}, {"height",frame.height()},
                          {"saved",frame.savePng((*msg)["path"].toString())}});
                } else if (test && op == "move") {
                    TestInput::movePointer(*window, {(*msg)["x"].toDouble(), (*msg).contains("y") ? (*msg)["y"].toDouble() : 25.0});
                } else if (test && op == "click") {
                    TestInput::click(*window, {(*msg)["x"].toDouble(), (*msg)["y"].toDouble()});
                } else if (test && op == "key") {
                    TestInput::typeKey(*window, (*msg)["key"].toInt(), (*msg)["mods"].toInt(), (*msg)["text"].toString());
                } else if (test && op == "focus") {
                    TestInput::setKeyboardFocus(*window, (*msg)["focused"].toBool());
                } else if (test && op == "menu") {
                    if (auto* gg = dynamic_cast<GoldenGatePanel*>(view))
                        gg->setQuickMenuVisible((*msg)["show"].toBool());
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
