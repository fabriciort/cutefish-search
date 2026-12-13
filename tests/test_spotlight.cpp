// Port of tests/test_spotlight.py: the same assertions against the C++ core.
#include "test_main.h"

#include "apps.h"
#include "calculator.h"
#include "clipboard_store.h"
#include "config.h"
#include "controller.h"
#include "dictionary.h"
#include "engine.h"
#include "indexer.h"
#include "ipc.h"
#include "platform.h"
#include "text.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <unistd.h>

using namespace spotlight;
namespace fs = std::filesystem;

namespace {

class TempDir
{
public:
    TempDir()
    {
        std::string pattern = (fs::temp_directory_path() / "spotlight-test-XXXXXX").string();
        m_path = ::mkdtemp(pattern.data());
    }
    ~TempDir()
    {
        std::error_code error;
        fs::remove_all(m_path, error);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const fs::path& path() const { return m_path; }
    fs::path operator/(const std::string& name) const { return m_path / name; }

private:
    fs::path m_path;
};

void write_text(const fs::path& path, const std::string& contents)
{
    std::ofstream stream(path, std::ios::binary);
    stream << contents;
}

bool has_key(const Json& array, const std::string& key)
{
    for (const Json& item : array.toArray()) {
        if (json_string(item, "key") == key)
            return true;
    }
    return false;
}

std::vector<std::string> keys_of(const Json& array)
{
    std::vector<std::string> keys;
    for (const Json& item : array.toArray())
        keys.push_back(json_string(item, "key"));
    return keys;
}

std::vector<Json> app_payloads(const std::vector<SearchResult>& results)
{
    std::vector<Json> apps;
    for (const SearchResult& result : results)
        apps.push_back(result.payload["app"]);
    return apps;
}

double local_hour(int year, int month, int day, int hour)
{
    std::tm value {};
    value.tm_year = year - 1900;
    value.tm_mon = month - 1;
    value.tm_mday = day;
    value.tm_hour = hour;
    value.tm_isdst = -1;
    return static_cast<double>(std::mktime(&value));
}

void test_calculator_and_conversions()
{
    const auto math = evaluate_math("(250 * 2) + sqrt(144)");
    CHECK(math.has_value());
    if (math)
        CHECK_EQ(math->raw_value, std::string("512"));

    const auto percentage = evaluate_math("15% de 200");
    CHECK(percentage.has_value());
    if (percentage)
        CHECK_EQ(percentage->raw_value, std::string("30"));

    CHECK_FALSE(evaluate_math("__import__('os').system('id')").has_value());

    const auto distance = evaluate_conversion("100 km to miles");
    CHECK(distance.has_value());
    if (distance)
        CHECK(distance->formatted_value.find("62.137") != std::string::npos);

    const auto temperature = evaluate_conversion("30 c em f");
    CHECK(temperature.has_value());
    if (temperature)
        CHECK(temperature->formatted_value.find("86") != std::string::npos);

    const auto data = evaluate_conversion("2 gb para mb");
    CHECK(data.has_value());
    if (data)
        CHECK(data->formatted_value.find("2 048") != std::string::npos);
}

void test_indexer_and_search()
{
    TempDir tmp;
    const fs::path root = tmp / "docs";
    fs::create_directories(root);
    write_text(root / "relatorio_cutefish.md",
               "Arquitetura do CutefishOS 1.0 sobre Debian 13 Trixie com Wayland e Reef.");
    write_text(root / "orcamento_2026.txt", "Total mensal: 4500 reais");
    const fs::path ignored = root / "node_modules";
    fs::create_directories(ignored);
    write_text(ignored / "secret.js", "should be ignored");

    SpotlightConfig config;
    config.indexed_dirs = {root.string()};
    config.enable_plocate_fallback = false;
    config.enable_web_search = false;

    FileIndexStore store(config, tmp / "index.db");
    CHECK_EQ(store.rebuild_index(), 2);

    const auto hits_name = store.search("relatorio");
    CHECK_EQ(hits_name.size(), size_t{1});
    if (!hits_name.empty())
        CHECK_EQ(hits_name[0].name, std::string("relatorio_cutefish.md"));

    const auto hits_content = store.search("Trixie");
    CHECK_EQ(hits_content.size(), size_t{1});
    if (!hits_content.empty())
        CHECK_EQ(hits_content[0].name, std::string("relatorio_cutefish.md"));

    CHECK_EQ(store.search("secret").size(), size_t{0});
}

void test_desktop_parsing_and_engine()
{
    TempDir tmp;
    const fs::path desktop = tmp / "firefox.desktop";
    write_text(desktop,
               "[Desktop Entry]\n"
               "Type=Application\n"
               "Name=Firefox Web Browser\n"
               "Comment=Navegador Web\n"
               "Exec=firefox %u\n"
               "Icon=firefox\n"
               "Categories=Network;WebBrowser;\n"
               "Keywords=browser;internet;web;\n");

    const auto app = parse_desktop_file(desktop, "xdg");
    CHECK(app.has_value());
    if (app) {
        CHECK_EQ(app->name, std::string("Firefox Web Browser"));
        CHECK_EQ(app->source, std::string("xdg"));
    }

    SpotlightConfig config;
    config.indexed_dirs = {tmp.path().string()};
    config.enable_plocate_fallback = false;
    FileIndexStore index(config, tmp / "idx.db");
    ClipboardStore clipboard(config, tmp / "clip.db");
    UsageStateStore usage(tmp / "state.db");
    clipboard.add_text("sudo apt install ./cutefish-spotlight_1.0.0_all.deb");

    SpotlightEngine engine(config, &index, &clipboard, &usage);
    if (app)
        engine.apps() = {*app};

    const auto calculation = engine.search("12 * 12", "all");
    CHECK(!calculation.empty());
    if (!calculation.empty()) {
        CHECK_EQ(calculation[0].kind, std::string("calc"));
        CHECK_EQ(calculation[0].category, std::string("Melhor Resultado"));
    }

    const auto apps_result = engine.search("fire", "apps");
    CHECK(!apps_result.empty());
    if (!apps_result.empty()) {
        CHECK_EQ(apps_result[0].title, std::string("Firefox Web Browser"));
        CHECK_EQ(json_string(row(apps_result[0], "fire"), "suffix"), std::string("fox Web Browser"));
    }

    const auto clip_result = engine.search("cutefish-spotlight", "clipboard");
    CHECK_EQ(clip_result.size(), size_t{1});

    const auto action_result = engine.search("bloquear", "actions");
    bool found_lock = false;
    for (const SearchResult& result : action_result)
        found_lock = found_lock || result.title.find("Bloquear") != std::string::npos;
    CHECK(found_lock);

    // Preserved quirk: an invalid percentage raises inside evaluate_math and the
    // whole query fails, which the controller turns into an empty result list.
    CHECK_THROWS(engine.search("1.2.3% of 5", "all"));

    ActionItem empty_action;
    empty_action.name = "Vazio";
    const auto empty_execution = execute_action(empty_action);
    CHECK_FALSE(empty_execution.first);
    CHECK_EQ(empty_execution.second, std::string("Comando vazio"));
}

void test_filter_before_limit_and_preview()
{
    TempDir tmp;
    SpotlightConfig config;
    config.indexed_dirs = {tmp.path().string()};
    config.enable_plocate_fallback = false;
    FileIndexStore index(config, tmp / "index.db");
    ClipboardStore clipboard(config, tmp / "clips.db");
    UsageStateStore usage(tmp / "usage.db");
    SpotlightEngine engine(config, &index, &clipboard, &usage);

    for (const char* name : {"reunião.pdf", "reunião.md", "reunião.png", "notas.txt"}) {
        const fs::path path = tmp / name;
        write_text(path, "reunião sobre o Cutefish");
        engine.index_store().upsert_path(path);
    }

    const auto suggestion = engine.search("/PDF");
    CHECK(!suggestion.empty());
    if (!suggestion.empty())
        CHECK_EQ(json_string(row(suggestion[0], ""), "prefix"), std::string("kind:pdf "));

    std::vector<std::string> pdf_titles;
    for (const SearchResult& result : engine.search("kind:pdf reunião"))
        pdf_titles.push_back(result.title);
    CHECK_EQ(pdf_titles.size(), size_t{1});
    if (!pdf_titles.empty())
        CHECK_EQ(pdf_titles[0], std::string("reunião.pdf"));

    std::vector<std::string> image_titles;
    for (const SearchResult& result : engine.search("tipo:imagens"))
        image_titles.push_back(result.title);
    CHECK_EQ(image_titles.size(), size_t{1});
    if (!image_titles.empty())
        CHECK_EQ(image_titles[0], std::string("reunião.png"));

    CHECK_EQ(engine.search("name:reunião").size(), size_t{3});

    const auto text_hits = engine.search("kind:text Cutefish");
    CHECK(!text_hits.empty());
    if (!text_hits.empty()) {
        const std::string body = json_string(preview(text_hits[0]), "body");
        CHECK(body.find("reunião") != std::string::npos);
        std::error_code error;
        fs::remove(json_string(text_hits[0].payload, "path"), error);
        CHECK(json_string(preview(text_hits[0]), "body").find("indisponível") != std::string::npos);
    }
}

void test_quick_key_and_draft()
{
    TempDir tmp;
    SpotlightConfig config;
    config.indexed_dirs = {tmp.path().string()};
    config.enable_plocate_fallback = false;
    FileIndexStore index(config, tmp / "index.db");
    ClipboardStore clipboard(config, tmp / "clips.db");
    UsageStateStore usage(tmp / "usage.db");
    SpotlightEngine engine(config, &index, &clipboard, &usage);

    usage.assign_key("action:mail", "EM");
    CHECK_THROWS(usage.assign_key("action:lock", "em"));
    engine.quick_keys() = usage.quick_keys();

    const auto hits = engine.search("em ana@example.org");
    CHECK(!hits.empty());
    if (!hits.empty()) {
        const Json hit = row(hits[0], "");
        CHECK(json_truthy(hit["compose"]));
        CHECK_EQ(json_string(hit, "argument"), std::string("ana@example.org"));
    }
    CHECK_EQ(mail_uri("ana@example.org", "Oi & olá", "#1"),
             std::string("mailto:ana@example.org?subject=Oi%20%26%20ol%C3%A1&body=%231"));
    CHECK_THROWS(mail_uri("ana@example.org\nBcc:x", "", ""));
    usage.assign_key("action:mail", "");
    CHECK(usage.quick_keys().empty());
}

void test_grouping_ranking_and_settings()
{
    TempDir tmp;
    SpotlightConfig config;
    config.indexed_dirs = {tmp.path().string()};
    config.enable_plocate_fallback = false;
    FileIndexStore index(config, tmp / "index.db");
    ClipboardStore clipboard(config, tmp / "clips.db");
    UsageStateStore usage(tmp / "usage.db");
    SpotlightEngine engine(config, &index, &clipboard, &usage);

    std::vector<AppEntry> apps;
    for (int i = 0; i < 7; ++i) {
        AppEntry app;
        app.app_id = std::to_string(i);
        app.name = "Editor " + std::to_string(i);
        app.desktop_path = "/" + std::to_string(i) + ".desktop";
        app.categories = i < 6 ? std::vector<std::string>{"Office"}
                               : std::vector<std::string>{"Settings"};
        app.is_settings = i == 6;
        apps.push_back(std::move(app));
    }
    engine.apps() = apps;

    usage.record_use("app:4", "Aplicativos");
    const auto catalog = engine.search("", "apps");
    const auto groups = browse_sections(app_payloads(catalog));
    CHECK(!groups.empty());
    if (!groups.empty()) {
        CHECK(!groups[0].items.empty());
        if (!groups[0].items.empty())
            CHECK_EQ(catalog[groups[0].items[0]].title, std::string("Editor 4"));
    }
    CHECK(groups.size() >= 2);
    if (groups.size() >= 2)
        CHECK_EQ(groups[1].title, std::string("Produtividade"));

    std::vector<size_t> grouped;
    for (size_t g = 1; g < groups.size(); ++g) {
        for (const size_t item : groups[g].items)
            grouped.push_back(item);
    }
    std::sort(grouped.begin(), grouped.end());
    CHECK_EQ(grouped.size(), size_t{7});
    if (grouped.size() == 7) {
        for (size_t i = 0; i < grouped.size(); ++i)
            CHECK_EQ(grouped[i], i);
    }

    const auto settings = engine.search("editor", "settings");
    CHECK_EQ(settings.size(), size_t{1});
    if (!settings.empty())
        CHECK_EQ(settings[0].title, std::string("Editor 6"));
    engine.remember_choice("editor", settings[0]);

    const auto preferred = engine.search("EDITOR", "apps");
    CHECK(!preferred.empty());
    if (!preferred.empty())
        CHECK_EQ(preferred[0].title, std::string("Editor 6"));

    CHECK_EQ(keys_of(contextual_filters(settings)),
             (std::vector<std::string>{"all", "settings", "apps"}));
}

void test_file_context()
{
    TempDir tmp;
    SpotlightConfig config;
    config.indexed_dirs = {tmp.path().string()};
    config.enable_plocate_fallback = false;
    FileIndexStore index(config, tmp / "index.db");
    ClipboardStore clipboard(config, tmp / "clips.db");
    UsageStateStore usage(tmp / "usage.db");
    SpotlightEngine engine(config, &index, &clipboard, &usage);

    for (const char* name : {"relatorio.pdf", "relatorio.png"}) {
        const fs::path path = tmp / name;
        write_text(path, "");
        engine.index_store().upsert_path(path);
    }
    const auto hits = engine.search("relatorio", "files");
    const Json filters = contextual_filters(hits);
    CHECK(has_key(filters, "all"));
    CHECK(has_key(filters, "files"));
    CHECK(has_key(filters, "images"));
    CHECK(has_key(filters, "pdf"));
    CHECK_EQ(filters.toArray().size(), size_t{4});

    std::vector<std::string> image_titles;
    for (const SearchResult& result : engine.search("relatorio", "images"))
        image_titles.push_back(result.title);
    CHECK_EQ(image_titles.size(), size_t{1});
    if (!image_titles.empty())
        CHECK_EQ(image_titles[0], std::string("relatorio.png"));

    AppEntry agenda;
    agenda.app_id = "a";
    agenda.name = "Agenda";
    AppEntry preview_app;
    preview_app.app_id = "p";
    preview_app.name = "Prévia";
    preview_app.mime_types = {"application/pdf"};
    engine.apps() = {agenda, preview_app};

    const auto empty = engine.search("", "apps");
    CHECK(!empty.empty());
    if (!empty.empty())
        CHECK_EQ(empty[0].title, std::string("Agenda"));

    for (const SearchResult& result : hits) {
        if (ends_with(result.title, ".pdf")) {
            engine.remember_choice("relatorio", result);
            break;
        }
    }
    const auto after = engine.search("", "apps");
    CHECK(!after.empty());
    if (!after.empty())
        CHECK_EQ(after[0].title, std::string("Prévia"));
}

void test_suggestions_follow_usage_period()
{
    TempDir tmp;
    UsageStateStore usage(tmp / "usage.db");
    const double morning = local_hour(2026, 2, 10, 8);
    const double evening = local_hour(2026, 2, 10, 19);
    usage.record_use("app:morning", "Aplicativos", morning);
    usage.record_use("app:evening", "Aplicativos", evening);

    const auto night = usage.get_frecency_scores(true, evening);
    CHECK(night.at("app:evening") > night.at("app:morning"));
    const auto day = usage.get_frecency_scores(true, morning);
    CHECK(day.at("app:morning") > day.at("app:evening"));
}

void test_uri_and_helpers()
{
    const auto [query, mode] = parse_spotlight_uri("spotlight://search?q=notas&mode=files");
    CHECK_EQ(query, std::string("notas"));
    CHECK_EQ(mode, std::string("files"));

    const auto word = parse_define_query("define kernel");
    CHECK(word.has_value());
    if (word)
        CHECK_EQ(*word, std::string("kernel"));

    const auto url = is_direct_url("debian.org");
    CHECK(url.has_value());
    if (url)
        CHECK_EQ(*url, std::string("https://debian.org"));

    CHECK(fuzzy_score("spot", "Spotlight") > 80.0);
}

void test_unix_ipc_roundtrip()
{
    TempDir tmp;
    const fs::path path = tmp / "test.sock";
    UnixIpcServer server(path, [](const Json& request) {
        Json reply = Json::object();
        reply.insert("ok", true);
        reply.insert("echo", request.contains("cmd") ? request["cmd"] : Json());
        return reply;
    });
    server.start();
    const auto reply = send_ipc_message(path, Json::object({{"cmd", "toggle"}}), 2.0);
    server.stop();

    CHECK(reply.has_value());
    if (reply) {
        CHECK(json_truthy((*reply)["ok"]));
        CHECK_EQ(json_string(*reply, "echo"), std::string("toggle"));
    }
}

} // namespace

int main()
{
    using namespace spotlight_test;
    test_calculator_and_conversions();
    test_indexer_and_search();
    test_desktop_parsing_and_engine();
    test_filter_before_limit_and_preview();
    test_quick_key_and_draft();
    test_grouping_ranking_and_settings();
    test_file_context();
    test_suggestions_follow_usage_period();
    test_uri_and_helpers();
    test_unix_ipc_roundtrip();
    return report("test_spotlight");
}
