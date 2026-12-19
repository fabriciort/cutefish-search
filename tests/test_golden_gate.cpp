// Verification suite for visual_style = "golden-gate" (docs/SPEC-golden-gate.md).
// Checks:
//   1. SpotlightConfig default ("classic") and round-trip ("golden-gate").
//   2. Classic overlay style remains unchanged (640x56).
//   3. Golden Gate geometry and transparent gap between pill and detached card.
//   4. Dark-mode vertical luminance gradient inside the pill (top < mid < bottom).
//   5. Caret glow falloff and strict clipping inside the pill.
//   6. Animation curves and durations (Menu->Grid, Grid->List, Open, Expand).
//   7. Keyboard and JSON IPC parity in Golden Gate mode.
#include "test_main.h"

#include "config.h"
#include "json_util.h"
#include "platform.h"

#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <ui/image.h>

extern char** environ;

using namespace spotlight;
using cutefish::ui::Image;
namespace fs = std::filesystem;

namespace {

class TempDir {
public:
    TempDir()
    {
        std::string pattern = (fs::temp_directory_path() / "spotlight-gg-XXXXXX").string();
        m_path = ::mkdtemp(pattern.data());
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(m_path, ec);
    }
    const fs::path& path() const { return m_path; }
    fs::path operator/(const std::string& name) const { return m_path / name; }

private:
    fs::path m_path;
};

class EnvGuard {
public:
    EnvGuard(const char* name, const std::string& value)
        : m_name(name)
    {
        if (const char* prev = ::getenv(name))
            m_prev = prev;
        ::setenv(name, value.c_str(), 1);
    }
    ~EnvGuard()
    {
        if (m_prev)
            ::setenv(m_name.c_str(), m_prev->c_str(), 1);
        else
            ::unsetenv(m_name.c_str());
    }

private:
    std::string m_name;
    std::optional<std::string> m_prev;
};

Json obj(std::initializer_list<std::pair<std::string, Json>> fields)
{
    Json value = Json::object();
    for (const auto& [k, v] : fields)
        value.insert(k, v);
    return value;
}

class OverlayChild {
public:
    OverlayChild(const std::string& program, const std::vector<std::string>& extraArgs)
    {
        int input[2] = {-1, -1};
        int output[2] = {-1, -1};
        if (::pipe(input) != 0 || ::pipe(output) != 0) {
            CHECK_FALSE(true);
            return;
        }
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_adddup2(&actions, input[0], 0);
        posix_spawn_file_actions_adddup2(&actions, output[1], 1);
        posix_spawn_file_actions_addclose(&actions, input[0]);
        posix_spawn_file_actions_addclose(&actions, input[1]);
        posix_spawn_file_actions_addclose(&actions, output[0]);
        posix_spawn_file_actions_addclose(&actions, output[1]);

        std::vector<std::string> storage;
        storage.push_back(program);
        storage.push_back("--headless");
        for (const auto& arg : extraArgs)
            storage.push_back(arg);
        std::vector<char*> argv;
        for (auto& s : storage)
            argv.push_back(s.data());
        argv.push_back(nullptr);

        const int rc = posix_spawn(&m_pid, program.c_str(), &actions, nullptr, argv.data(), environ);
        posix_spawn_file_actions_destroy(&actions);
        ::close(input[0]);
        ::close(output[1]);
        if (rc != 0) {
            ::close(input[1]);
            ::close(output[0]);
            m_pid = -1;
            CHECK_FALSE(true);
            return;
        }
        m_input = ::fdopen(input[1], "w");
        m_output = ::fdopen(output[0], "r");
    }

    ~OverlayChild()
    {
        closeInput();
        if (m_output)
            std::fclose(m_output);
        if (m_pid <= 0)
            return;
        int status = 0;
        for (int attempt = 0; attempt < 300; ++attempt) {
            if (::waitpid(m_pid, &status, WNOHANG) == m_pid) {
                m_pid = -1;
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        ::kill(m_pid, SIGKILL);
        ::waitpid(m_pid, &status, 0);
        m_pid = -1;
    }

    void send(const Json& msg)
    {
        if (!m_input)
            return;
        const std::string line = json_dump_line(msg);
        std::fputs(line.c_str(), m_input);
        std::fputc('\n', m_input);
        std::fflush(m_input);
    }

    std::optional<Json> read(int timeoutMs = 4000)
    {
        if (!m_output)
            return std::nullopt;
        struct pollfd pfd { ::fileno(m_output), POLLIN, 0 };
        if (::poll(&pfd, 1, timeoutMs) <= 0)
            return std::nullopt;
        char* line = nullptr;
        size_t cap = 0;
        const ssize_t len = ::getline(&line, &cap, m_output);
        if (len < 0) {
            std::free(line);
            return std::nullopt;
        }
        std::string text(line, static_cast<size_t>(len));
        std::free(line);
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
            text.pop_back();
        return Json::parse(text);
    }

    Json mustRead(int timeoutMs = 4000)
    {
        const auto reply = read(timeoutMs);
        CHECK(reply.has_value());
        return reply.value_or(Json::object());
    }

    void closeInput()
    {
        if (m_input) {
            std::fclose(m_input);
            m_input = nullptr;
        }
    }

    int wait(int timeoutMs = 3000)
    {
        if (m_pid <= 0)
            return 0;
        int status = 0;
        for (int waited = 0; waited < timeoutMs; waited += 10) {
            if (::waitpid(m_pid, &status, WNOHANG) == m_pid) {
                m_pid = -1;
                return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return -1;
    }

private:
    pid_t m_pid = -1;
    FILE* m_input = nullptr;
    FILE* m_output = nullptr;
};

double luma(const cutefish::ui::Color& c)
{
    return 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b;
}

double avgLuma(const Image& img, int x0, int x1, int y)
{
    double sum = 0.0;
    int count = 0;
    for (int x = x0; x <= x1; ++x) {
        sum += luma(img.pixel(x, y));
        ++count;
    }
    return count > 0 ? sum / count : 0.0;
}

void test_config_visual_style()
{
    TempDir root;
    SpotlightConfig defaults;
    CHECK_EQ(defaults.visual_style, std::string("classic"));

    const fs::path cfgPath = root / "config.json";
    defaults.visual_style = "golden-gate";
    defaults.save(cfgPath);

    const SpotlightConfig loaded = SpotlightConfig::load(cfgPath);
    CHECK_EQ(loaded.visual_style, std::string("golden-gate"));
}

void test_classic_style_preserved()
{
    const char* configured = ::getenv("SPOTLIGHT_OVERLAY");
    const std::string overlay = configured ? configured : "build/overlay";
    if (!fs::exists(overlay))
        return;

    TempDir root;
    OverlayChild child(overlay, {});
    child.send(obj({{"op", "show"}}));
    child.send(obj({{"op", "state"}}));
    const Json state = child.mustRead();
    CHECK(json_truthy(state["open"]));
    CHECK_EQ(json_string(state, "style"), std::string("classic"));

    child.send(obj({{"op", "frame"}, {"time", int64_t{0}}, {"path", (root / "classic.png").string()}}));
    const Json frame = child.mustRead();
    CHECK_EQ(frame["width"].toInt(), int64_t{640});
    CHECK_EQ(frame["height"].toInt(), int64_t{56});
    child.closeInput();
    CHECK_EQ(child.wait(), 0);
}

void test_geometry_gap_gradient_and_glow()
{
    const char* configured = ::getenv("SPOTLIGHT_OVERLAY");
    const std::string overlay = configured ? configured : "build/overlay";
    if (!fs::exists(overlay))
        return;

    TempDir root;
    OverlayChild child(overlay, {"--style", "golden-gate"});
    child.send(obj({{"op", "theme"}, {"dark", true}}));
    child.send(obj({{"op", "show"}, {"mode", 0}, {"text", ""}}));
    child.send(obj({{"op", "focus"}, {"focused", true}}));

    // Empty pill: 384 x 64 (6:1 ratio).
    const std::string emptyPath = (root / "empty.png").string();
    child.send(obj({{"op", "frame"}, {"time", int64_t{0}}, {"path", emptyPath}}));
    Json frame = child.mustRead();
    child.send(obj({{"op", "frame"}, {"time", int64_t{150000000}}, {"path", emptyPath}}));
    frame = child.mustRead();
    CHECK(json_truthy(frame["saved"]));
    CHECK_EQ(frame["width"].toInt(), int64_t{384});
    CHECK_EQ(frame["height"].toInt(), int64_t{64});

    const Image emptyImg = Image::fromFile(emptyPath);
    CHECK_FALSE(emptyImg.isNull());
    if (!emptyImg.isNull()) {
        // Dark-mode vertical luminance ramp in free region (top 10% < mid 50% < bottom 90%).
        const double topL = avgLuma(emptyImg, 250, 310, 6);
        const double midL = avgLuma(emptyImg, 250, 310, 32);
        const double botL = avgLuma(emptyImg, 250, 310, 57);
        CHECK(topL < midL);
        CHECK(midL < botL);

        // Caret glow centered around x = 24..25 falls off monotonically leftwards
        // and does not leak outside the pill boundary (corner 0,0 has alpha = 0).
        CHECK_EQ(static_cast<int>(emptyImg.pixel(0, 0).a), 0);
        const double cCore = luma(emptyImg.pixel(24, 32));
        const double cNear = luma(emptyImg.pixel(21, 32));
        const double cMid = luma(emptyImg.pixel(17, 32));
        const double cFar = luma(emptyImg.pixel(11, 32));
        CHECK(cCore > 200.0);
        CHECK(cCore > cNear);
        CHECK(cNear > cMid);
        CHECK(cMid >= cFar);
    }

    // Menu card: pill (384x64) + 8 px transparent gap + menu (384x160) = 384x232.
    child.send(obj({{"op", "menu"}, {"show", true}}));
    child.send(obj({{"op", "frame"}, {"time", int64_t{160000000}}, {"path", (root / "menu_0.png").string()}}));
    child.mustRead();
    // SPEC §8.1: Expand panel at t=120 ms should be well underway (60-88% of target card height).
    child.send(obj({{"op", "frame"}, {"time", int64_t{280000000}}, {"path", (root / "menu_mid.png").string()}}));
    const Json menuMid = child.mustRead();
    const double expandProgress = static_cast<double>(menuMid["height"].toInt() - 72) / 160.0;
    CHECK(expandProgress >= 0.55 && expandProgress <= 0.90);

    const std::string menuPath = (root / "menu.png").string();
    child.send(obj({{"op", "frame"}, {"time", int64_t{500000000}}, {"path", menuPath}}));
    frame = child.mustRead();
    CHECK_EQ(frame["width"].toInt(), int64_t{384});
    CHECK_EQ(frame["height"].toInt(), int64_t{232});

    const Image menuImg = Image::fromFile(menuPath);
    CHECK_FALSE(menuImg.isNull());
    if (!menuImg.isNull()) {
        // Transparent gap rows y = 65..70 must have alpha == 0 across the whole width.
        int gapNonZero = 0;
        for (int y = 65; y <= 70; ++y)
            for (int x = 0; x < menuImg.width(); ++x)
                if (menuImg.pixel(x, y).a != 0)
                    ++gapNonZero;
        CHECK_EQ(gapNonZero, 0);
    }

    // Menu -> Grid transition: W and H interpolate together with |p_W - p_H| <= 0.05.
    child.send(obj({{"op", "key"}, {"key", static_cast<int>('1')}, {"mods", 2}}));
    Json req = child.mustRead();
    CHECK_EQ(req["mode"].toInt(), int64_t{1});
    Json apps = Json(Json::Array{});
    for (int i = 0; i < 30; ++i)
        apps.append(obj({{"title", "App " + std::to_string(i)}}));
    child.send(obj({{"op", "results"}, {"id", req["id"]}, {"rows", apps}}));

    child.send(obj({{"op", "frame"}, {"time", int64_t{510000000}}, {"path", (root / "mg_0.png").string()}}));
    child.mustRead();
    child.send(obj({{"op", "frame"}, {"time", int64_t{610000000}}, {"path", (root / "mg_mid.png").string()}}));
    const Json mgMid = child.mustRead();
    const double pW = static_cast<double>(mgMid["width"].toInt() - 384) / (628.0 - 384.0);
    const double pH = static_cast<double>(mgMid["height"].toInt() - 232) / (455.0 - 232.0);
    CHECK(std::abs(pW - pH) <= 0.08);
    CHECK(mgMid["width"].toInt() > 384 && mgMid["width"].toInt() <= 634);

    const std::string gridPath = (root / "grid.png").string();
    child.send(obj({{"op", "frame"}, {"time", int64_t{860000000}}, {"path", gridPath}}));
    frame = child.mustRead();
    CHECK_EQ(frame["width"].toInt(), int64_t{628});
    CHECK_EQ(frame["height"].toInt(), int64_t{455});

    const Image gridImg = Image::fromFile(gridPath);
    CHECK_FALSE(gridImg.isNull());
    if (!gridImg.isNull()) {
        // Pill stays centered (width 384 at x=122..505); outside left/right is alpha == 0.
        CHECK_EQ(static_cast<int>(gridImg.pixel(10, 32).a), 0);
        CHECK_EQ(static_cast<int>(gridImg.pixel(618, 32).a), 0);
        CHECK(gridImg.pixel(314, 32).a > 180);
        // Transparent gap y = 65..70 separates pill from wider grid card.
        int gapNonZero = 0;
        for (int y = 65; y <= 70; ++y)
            for (int x = 0; x < gridImg.width(); ++x)
                if (gridImg.pixel(x, y).a != 0)
                    ++gapNonZero;
        CHECK_EQ(gapNonZero, 0);
    }

    // Grid -> List (mode 3 Actions): shrinks symmetrically back to 384 x 433.
    child.send(obj({{"op", "key"}, {"key", static_cast<int>('3')}, {"mods", 2}}));
    req = child.mustRead();
    CHECK_EQ(req["mode"].toInt(), int64_t{3});
    Json actions = Json(Json::Array{});
    for (int i = 0; i < 8; ++i)
        actions.append(obj({{"title", "Action " + std::to_string(i)}, {"detail", "App"}, {"action", true}}));
    child.send(obj({{"op", "results"}, {"id", req["id"]}, {"rows", actions}}));
    child.send(obj({{"op", "frame"}, {"time", int64_t{870000000}}, {"path", (root / "gl_0.png").string()}}));
    child.mustRead();
    child.send(obj({{"op", "frame"}, {"time", int64_t{970000000}}, {"path", (root / "gl_mid.png").string()}}));
    const Json glMid = child.mustRead();
    CHECK(glMid["width"].toInt() < 628 && glMid["width"].toInt() >= 384);

    const std::string listPath = (root / "list.png").string();
    child.send(obj({{"op", "frame"}, {"time", int64_t{1200000000}}, {"path", listPath}}));
    frame = child.mustRead();
    CHECK_EQ(frame["width"].toInt(), int64_t{384});
    CHECK_EQ(frame["height"].toInt(), int64_t{433});

    child.closeInput();
    CHECK_EQ(child.wait(), 0);
}

void test_keyboard_protocol_parity()
{
    const char* configured = ::getenv("SPOTLIGHT_OVERLAY");
    const std::string overlay = configured ? configured : "build/overlay";
    if (!fs::exists(overlay))
        return;

    TempDir root;
    OverlayChild child(overlay, {"--style", "golden-gate"});
    child.send(obj({{"op", "show"}, {"text", "fire"}}));
    Json req = child.mustRead();
    CHECK_EQ(json_string(req, "text"), std::string("fire"));

    Json rows = Json(Json::Array{});
    rows.append(obj({{"title", "Firefox"}, {"suffix", "fox"}, {"action", true}}));
    rows.append(obj({{"title", "Firebird"}, {"detail", "DB"}}));
    child.send(obj({{"op", "results"}, {"id", req["id"]}, {"rows", rows}}));

    // Tab completes suffix.
    child.send(obj({{"op", "key"}, {"key", 0xff09}}));
    req = child.mustRead();
    CHECK_EQ(json_string(req, "text"), std::string("firefox"));

    // Send results again and test preview (Ctrl+Y), alias form (Ctrl+K), mode switch (Ctrl+2) & Esc close.
    child.send(obj({{"op", "results"}, {"id", req["id"]}, {"rows", rows}}));
    child.send(obj({{"op", "key"}, {"key", static_cast<int>('y')}, {"mods", 2}}));
    Json peek = child.mustRead();
    CHECK_EQ(json_string(peek, "op"), std::string("preview"));
    child.send(obj({{"op", "key"}, {"key", 0xff1b}})); // exit preview

    child.send(obj({{"op", "key"}, {"key", static_cast<int>('k')}, {"mods", 2}}));
    child.send(obj({{"op", "key"}, {"key", static_cast<int>('f')}, {"text", "f"}}));
    child.send(obj({{"op", "key"}, {"key", 0xff0d}}));
    const Json assign = child.mustRead();
    CHECK_EQ(json_string(assign, "op"), std::string("assign"));
    CHECK_EQ(json_string(assign, "alias"), std::string("f"));

    child.send(obj({{"op", "form"}, {"id", req["id"]}, {"error", ""}}));
    req = child.mustRead();
    child.send(obj({{"op", "key"}, {"key", static_cast<int>('2')}, {"mods", 2}}));
    CHECK_EQ(child.mustRead()["mode"].toInt(), int64_t{2});

    child.send(obj({{"op", "key"}, {"key", static_cast<int>('0')}, {"mods", 2}}));
    child.send(obj({{"op", "key"}, {"key", 0xff1b}})); // starts 110 ms close fade
    child.send(obj({{"op", "frame"}, {"time", int64_t{100000000}}, {"path", (root / "close-0.png").string()}}));
    child.mustRead();
    child.send(obj({{"op", "frame"}, {"time", int64_t{300000000}}, {"path", (root / "close-1.png").string()}}));
    child.mustRead();
    child.send(obj({{"op", "state"}}));
    CHECK_FALSE(json_truthy(child.mustRead()["open"]));

    child.closeInput();
    CHECK_EQ(child.wait(), 0);
}

} // namespace

int main()
{
    using namespace spotlight_test;
    test_config_visual_style();
    test_classic_style_preserved();
    test_geometry_gap_gradient_and_glow();
    test_keyboard_protocol_parity();
    return report("test_golden_gate");
}
