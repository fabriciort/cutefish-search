// Dependency-free side-by-side comparison generator for Golden Gate.
//
// Composites each offscreen PNG rendered by `overlay --style golden-gate
// --render-states <dir> --glass-available` over the clean V2 wallpaper using
// Cutefish::Toolkit's Canvas2D::blurBackdrop (sigma = 10, saturation = 1.38)
// and a soft outer shadow matching SPEC §5.3, then places it beside the
// corresponding V1/V2 reference frame.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include <ui/application.h>
#include <ui/bitmap.h>
#include <ui/canvas_2d.h>
#include <ui/path.h>
#include <ui/text_layout.h>

namespace fs = std::filesystem;
using cutefish::ui::Application;
using cutefish::ui::Bitmap;
using cutefish::ui::Canvas2D;
using cutefish::ui::FontSpec;
using cutefish::ui::Path;
using cutefish::ui::RectF;
using cutefish::ui::TextLayout;

namespace {

constexpr double kPillW = 384.0;
constexpr double kPillH = 64.0;
constexpr double kPillR = 32.0;
constexpr double kGap = 8.0;
constexpr double kCardR = 21.0;

struct CompareSpec {
    std::string state;
    std::string refFile;
    std::string leftLabel;
    std::string rightLabel;
    double blurSigma = 10.0;
};

Path makeOverlayPath(int fgW, int fgH, double ox, double oy)
{
    Path path;
    const double pillX = ox + (fgW - kPillW) * 0.5;
    path.addRoundedRect({pillX, oy, kPillW, kPillH}, kPillR, kPillR);
    const double cardH = fgH - kPillH - kGap;
    if (cardH > 4.0) {
        const double r = std::min({kCardR, fgW * 0.5, cardH * 0.5});
        path.addRoundedRect({ox, oy + kPillH + kGap, static_cast<double>(fgW), cardH}, r, r);
    }
    return path;
}

Bitmap compositeOnWallpaper(const Bitmap& fg, const Bitmap& wallpaper, double blurSigma)
{
    const int padX = 52;
    const int padTop = 44;
    const int padBot = 58;
    const int cw = fg.width() + padX * 2;
    const int ch = fg.height() + padTop + padBot;

    Bitmap out(cw, ch, Bitmap::Format::Argb32Premultiplied);
    out.fill(0xff2a1e18);

    Canvas2D c(out);
    if (!wallpaper.isNull()) {
        // Use the clean wallpaper region (excluding the presenter PiP on the
        // far right of V2/f_0010.png) so the diagonal fold sits behind the UI.
        const int cleanW = std::min(wallpaper.width(), static_cast<int>(wallpaper.width() * 0.72));
        const Bitmap cleanWall = wallpaper.copy({0, 0, cleanW, wallpaper.height()});
        const double scale = std::max(static_cast<double>(cw) / cleanWall.width(),
                                      static_cast<double>(ch) / cleanWall.height()) * 1.12;
        const double sw = cleanWall.width() * scale;
        const double sh = cleanWall.height() * scale;
        const double dx = (cw - sw) * 0.52;
        const double dy = (ch - sh) * 0.42;
        c.setImageSmoothing(Canvas2D::Smoothing::High);
        c.drawBitmap(cleanWall, {dx, dy, sw, sh});
    }

    const Path shape = makeOverlayPath(fg.width(), fg.height(), padX, padTop);

    // Outer drop shadow matching SPEC §5.3 (vertical offset +4 px, soft blur).
    c.save();
    c.setShadow({0.0, 4.0}, 18.0, {0.0, 0.0, 0.0, 0.34});
    c.setFillColor({0.0, 0.0, 0.0, 0.01});
    c.fillPath(shape);
    c.restore();

    // Real Gaussian backdrop blur + saturation boost inside the pill/card paths.
    // The 8 px gap between the two subpaths remains completely unblurred.
    c.save();
    c.blurBackdrop(shape, blurSigma, 1.38);
    c.restore();

    // Composite the transparent RGBA overlay pixels on top.
    c.drawBitmap(fg, {static_cast<double>(padX), static_cast<double>(padTop),
                      static_cast<double>(fg.width()), static_cast<double>(fg.height())});
    return out;
}

Bitmap makeSideBySide(const Bitmap& ref, const Bitmap& comp,
                      const std::string& leftLabel, const std::string& rightLabel)
{
    const int targetH = std::max(ref.height(), comp.height());
    const int refW = static_cast<int>(std::lround(static_cast<double>(ref.width()) * targetH / ref.height()));
    const int compW = static_cast<int>(std::lround(static_cast<double>(comp.width()) * targetH / comp.height()));
    const int headerH = 38;
    const int gutter = 12;

    Bitmap canvas(refW + gutter + compW, targetH + headerH, Bitmap::Format::Argb32Premultiplied);
    canvas.fill(0xff141418);

    Canvas2D c(canvas);
    c.setImageSmoothing(Canvas2D::Smoothing::High);
    c.drawBitmap(ref, {0.0, static_cast<double>(headerH), static_cast<double>(refW), static_cast<double>(targetH)});
    c.drawBitmap(comp, {static_cast<double>(refW + gutter), static_cast<double>(headerH),
                        static_cast<double>(compW), static_cast<double>(targetH)});

    FontSpec font;
    font.pointSize = 11.0;
    font.bold = true;
    TextLayout leftText(leftLabel, font, 1.0, true);
    TextLayout rightText(rightLabel, font, 1.0, true);
    c.setFillColor({0.93, 0.93, 0.96, 1.0});
    c.drawText(leftText, {12.0, 10.0});
    c.drawText(rightText, {static_cast<double>(refW + gutter + 12), 10.0});
    return canvas;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 4) {
        std::cerr << "usage: compare_golden_gate <raw_glass_dir> <ref_dir> <out_dir>\n";
        return 2;
    }
    const fs::path rawDir = argv[1];
    const fs::path refDir = argv[2];
    const fs::path outDir = argv[3];
    std::error_code ec;
    fs::create_directories(outDir, ec);

    Application app(argc, argv, Application::Platform::Headless);

    const Bitmap wallpaper = Bitmap::decodeFile((refDir / "v2/f_0010.png").string());
    if (wallpaper.isNull())
        std::cerr << "warning: wallpaper not found at " << (refDir / "v2/f_0010.png") << "\n";

    const std::vector<CompareSpec> specs = {
        {"empty", "sheets/v2_pill_crop.png", "Ref: V2 Pill (Empty)", "Golden Gate (Empty 384x64, glass+blur)", 10.0},
        {"menu", "sheets/v2_menu_crop.png", "Ref: V2 Menu (4 rows)", "Golden Gate (Menu 384x232, glass+blur)", 10.0},
        {"typing", "sheets/v1_0010.png", "Ref: V1 Typing (new remind)", "Golden Gate (Typing 384x180, glass+blur)", 10.0},
        {"list", "sheets/v2_list_crop.png", "Ref: V2 List (Actions)", "Golden Gate (List 384x433, glass+blur)", 10.0},
        {"grid", "sheets/v2_grid_crop.png", "Ref: V2 Grid (7 col.)", "Golden Gate (Grid 628x455, glass+blur)", 10.0},
    };

    std::vector<Bitmap> rows;
    int maxW = 0;
    int totalH = 0;
    for (const auto& s : specs) {
        const fs::path fgPath = rawDir / (s.state + ".png");
        const fs::path refPath = refDir / s.refFile;
        const Bitmap fg = Bitmap::decodeFile(fgPath.string());
        const Bitmap ref = Bitmap::decodeFile(refPath.string());
        if (fg.isNull() || ref.isNull()) {
            std::cerr << "skipping " << s.state << ": missing " << fgPath << " or " << refPath << "\n";
            continue;
        }
        const Bitmap comp = compositeOnWallpaper(fg, wallpaper, s.blurSigma);
        comp.savePng((outDir / (s.state + "_composited.png")).string());
        const Bitmap sbs = makeSideBySide(ref, comp, s.leftLabel, s.rightLabel);
        const fs::path outPath = outDir / ("compare_" + s.state + ".png");
        sbs.savePng(outPath.string());
        std::cout << "Saved " << outPath << " (" << sbs.width() << "x" << sbs.height() << ")\n";
        maxW = std::max(maxW, sbs.width());
        totalH += sbs.height();
        rows.push_back(sbs);
    }

    if (!rows.empty()) {
        const int spacing = 14;
        totalH += spacing * static_cast<int>(rows.size() - 1);
        Bitmap sheet(maxW, totalH, Bitmap::Format::Argb32Premultiplied);
        sheet.fill(0xff0d0d10);
        Canvas2D c(sheet);
        int y = 0;
        for (const auto& r : rows) {
            const double x = (maxW - r.width()) * 0.5;
            c.drawBitmap(r, {x, static_cast<double>(y), static_cast<double>(r.width()), static_cast<double>(r.height())});
            y += r.height() + spacing;
        }
        const fs::path sheetPath = outDir / "comparison_sheet.png";
        sheet.savePng(sheetPath.string());
        std::cout << "Saved " << sheetPath << " (" << sheet.width() << "x" << sheet.height() << ")\n";
    }
    return 0;
}
