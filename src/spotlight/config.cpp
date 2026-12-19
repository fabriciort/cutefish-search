#include "config.h"

#include "errors.h"
#include "sqlite.h"
#include "text.h"

#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <ctime>

namespace spotlight {
namespace {

constexpr auto quick_keys_schema = "CREATE TABLE IF NOT EXISTS quick_keys (action TEXT PRIMARY KEY, alias TEXT UNIQUE)";
constexpr auto app_periods_schema = R"(
                CREATE TABLE IF NOT EXISTS app_periods (
                    item_id TEXT NOT NULL, period INTEGER NOT NULL,
                    uses INTEGER NOT NULL, last_used REAL NOT NULL,
                    PRIMARY KEY (item_id, period)
                )
            )";
constexpr auto frecency_schema = R"(
                CREATE TABLE IF NOT EXISTS frecency (
                    item_id TEXT PRIMARY KEY,
                    category TEXT NOT NULL,
                    use_count INTEGER NOT NULL DEFAULT 0,
                    last_used REAL NOT NULL DEFAULT 0
                )
            )";
constexpr auto search_history_schema = R"(
                CREATE TABLE IF NOT EXISTS search_history (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    query TEXT UNIQUE NOT NULL,
                    last_used REAL NOT NULL
                )
            )";

Database open_database(const fs::path& path, double timeout)
{
    Database database = Database::open(path.string(), timeout);
    database.exec("PRAGMA journal_mode=WAL;");
    return database;
}

double current_time()
{
    struct timespec now {};
    clock_gettime(CLOCK_REALTIME, &now);
    return static_cast<double>(now.tv_sec) + static_cast<double>(now.tv_nsec) * 1e-9;
}

int local_hour(double at)
{
    const std::time_t seconds = static_cast<std::time_t>(at);
    struct tm parts {};
    localtime_r(&seconds, &parts);
    return parts.tm_hour;
}

// Path.parts: the root component first for absolute paths, "." dropped and
// ".." kept, as pathlib does.
std::vector<std::string> path_parts(std::string_view path)
{
    const std::string normalized = pure_path(path);
    std::vector<std::string> parts;
    if (normalized.empty() || normalized == ".")
        return parts;
    if (normalized.front() == '/')
        parts.emplace_back("/");
    for (const std::string& part : split(normalized, "/")) {
        if (part.empty() || part == ".")
            continue;
        parts.push_back(part);
    }
    return parts;
}

Json config_to_json(const SpotlightConfig& cfg)
{
    auto list_json = [](const std::vector<std::string>& values) {
        Json array = Json(Json::Array{});
        for (const auto& value : values)
            array.append(value);
        return array;
    };
    Json root = Json::object();
    root.insert("theme", cfg.theme);
    root.insert("surface_effect", cfg.surface_effect);
    root.insert("visual_style", cfg.visual_style);
    root.insert("language", cfg.language);
    root.insert("indexed_dirs", list_json(cfg.indexed_dirs));
    root.insert("excluded_dirs", list_json(cfg.excluded_dirs));
    root.insert("excluded_paths", list_json(cfg.excluded_paths));
    root.insert("excluded_extensions", list_json(cfg.excluded_extensions));
    root.insert("index_hidden_files", cfg.index_hidden_files);
    root.insert("index_file_contents", cfg.index_file_contents);
    root.insert("max_content_file_kb", cfg.max_content_file_kb);
    root.insert("max_indexed_files", cfg.max_indexed_files);
    root.insert("enable_plocate_fallback", cfg.enable_plocate_fallback);
    root.insert("enable_clipboard_history", cfg.enable_clipboard_history);
    root.insert("max_clipboard_items", cfg.max_clipboard_items);
    root.insert("enable_web_search", cfg.enable_web_search);
    root.insert("web_search_url", cfg.web_search_url);
    root.insert("enable_dictionary_online", cfg.enable_dictionary_online);
    root.insert("enable_reef_apps", cfg.enable_reef_apps);
    root.insert("apps_view_mode", cfg.apps_view_mode);
    root.insert("show_preview_pane", cfg.show_preview_pane);
    root.insert("window_width", cfg.window_width);
    root.insert("window_height", cfg.window_height);
    root.insert("max_results_per_category", cfg.max_results_per_category);
    return root;
}

void assign_field(SpotlightConfig& cfg, const std::string& key, const Json& value)
{
    auto set_string = [&](std::string& field) {
        if (value.isString())
            field = value.toString();
    };
    auto set_bool = [&](bool& field) {
        if (value.isBool())
            field = value.toBool();
    };
    auto set_int = [&](int& field) {
        if (value.isNumber())
            field = static_cast<int>(value.toInt());
    };
    auto set_list = [&](std::vector<std::string>& field) {
        if (value.isArray())
            field = json_string_list(value);
    };

    if (key == "theme") set_string(cfg.theme);
    else if (key == "surface_effect") set_string(cfg.surface_effect);
    else if (key == "visual_style") set_string(cfg.visual_style);
    else if (key == "language") set_string(cfg.language);
    else if (key == "indexed_dirs") set_list(cfg.indexed_dirs);
    else if (key == "excluded_dirs") set_list(cfg.excluded_dirs);
    else if (key == "excluded_paths") set_list(cfg.excluded_paths);
    else if (key == "excluded_extensions") set_list(cfg.excluded_extensions);
    else if (key == "index_hidden_files") set_bool(cfg.index_hidden_files);
    else if (key == "index_file_contents") set_bool(cfg.index_file_contents);
    else if (key == "max_content_file_kb") set_int(cfg.max_content_file_kb);
    else if (key == "max_indexed_files") set_int(cfg.max_indexed_files);
    else if (key == "enable_plocate_fallback") set_bool(cfg.enable_plocate_fallback);
    else if (key == "enable_clipboard_history") set_bool(cfg.enable_clipboard_history);
    else if (key == "max_clipboard_items") set_int(cfg.max_clipboard_items);
    else if (key == "enable_web_search") set_bool(cfg.enable_web_search);
    else if (key == "web_search_url") set_string(cfg.web_search_url);
    else if (key == "enable_dictionary_online") set_bool(cfg.enable_dictionary_online);
    else if (key == "enable_reef_apps") set_bool(cfg.enable_reef_apps);
    else if (key == "apps_view_mode") set_string(cfg.apps_view_mode);
    else if (key == "show_preview_pane") set_bool(cfg.show_preview_pane);
    else if (key == "window_width") set_int(cfg.window_width);
    else if (key == "window_height") set_int(cfg.window_height);
    else if (key == "max_results_per_category") set_int(cfg.max_results_per_category);
}

bool ascii_alpha(std::string_view text)
{
    if (text.empty())
        return false;
    for (const unsigned char c : text) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')))
            return false;
    }
    return true;
}

} // namespace

const std::vector<std::string> kDefaultExcludedDirs = {
    ".git", ".hg", ".svn", "node_modules", "__pycache__", ".venv", "venv", ".cache",
    ".local", ".config", ".npm", ".cargo", ".gradle", ".mozilla", ".minecraft",
    "plugins", "logs", "crash-reports", "target/debug", "target/release", ".snapshots",
};

const std::vector<std::string> kDefaultExcludedExtensions = {
    ".o", ".pyc", ".pyo", ".so", ".a", ".class", ".tmp", ".swp", ".lock", ".db",
    ".db-wal", ".db-shm", ".sqlite", ".sqlite-wal", ".sqlite-shm", ".wal", ".shm",
    ".journal", ".jar", ".dat", ".mca", ".pak", ".log",
};

fs::path config_dir() { return xdg_config_home() / "cutefish-spotlight"; }
fs::path data_dir() { return xdg_data_home() / "cutefish-spotlight"; }
fs::path cache_dir() { return xdg_cache_home() / "cutefish-spotlight"; }
fs::path config_file() { return config_dir() / "config.json"; }
fs::path actions_file() { return config_dir() / "actions.json"; }
fs::path index_db_file() { return data_dir() / "index.db"; }
fs::path clipboard_db_file() { return data_dir() / "clipboard.db"; }
fs::path state_db_file() { return data_dir() / "state.db"; }

SpotlightConfig::SpotlightConfig()
    : indexed_dirs{home_directory()}
    , excluded_dirs(kDefaultExcludedDirs)
    , excluded_extensions(kDefaultExcludedExtensions)
{
}

SpotlightConfig SpotlightConfig::load(const fs::path& path)
{
    const fs::path cfg_path = path.empty() ? config_file() : path;
    SpotlightConfig cfg;
    if (!path_exists(cfg_path))
        return cfg;
    const auto contents = read_file(cfg_path);
    if (!contents)
        return cfg;
    const auto parsed = Json::parse(*contents);
    if (!parsed || !parsed->isObject())
        return cfg;
    for (const auto& [key, value] : parsed->toObject())
        assign_field(cfg, key, value);
    return cfg;
}

void SpotlightConfig::save(const fs::path& path) const
{
    const fs::path cfg_path = path.empty() ? config_file() : path;
    std::error_code error;
    fs::create_directories(cfg_path.parent_path(), error);
    write_file(cfg_path, json_dump_python(config_to_json(*this), 2) + "\n");
}

bool SpotlightConfig::is_path_excluded(const fs::path& path) const
{
    const std::string path_str = pure_path(path.string());
    for (const std::string& part : path_parts(path_str)) {
        if (!index_hidden_files && starts_with(part, ".") && part != "." && part != "..")
            return true;
        if (std::ranges::find(excluded_dirs, part) != excluded_dirs.end())
            return true;
    }
    for (const std::string& excluded : excluded_dirs) {
        if (excluded.find('/') == std::string::npos)
            continue;
        if (path_str.find("/" + excluded + "/") != std::string::npos)
            return true;
        if (ends_with(path_str, "/" + excluded))
            return true;
    }
    for (const std::string& excluded : excluded_paths) {
        const std::string expanded = expand_user(excluded);
        std::string prefix = expanded;
        while (!prefix.empty() && prefix.back() == '/')
            prefix.pop_back();
        if (path_str == expanded || starts_with(path_str, prefix + "/"))
            return true;
    }
    const std::string suffix = lower(path_suffix(path_str));
    return std::ranges::find(excluded_extensions, suffix) != excluded_extensions.end();
}

UsageStateStore::UsageStateStore(const fs::path& db_path)
    : m_path(db_path.empty() ? state_db_file() : db_path)
{
    std::error_code error;
    fs::create_directories(m_path.parent_path(), error);
    init_db();
}

UsageStateStore::~UsageStateStore() = default;

void UsageStateStore::init_db()
{
    Database database = open_database(m_path, 5.0);
    database.exec(quick_keys_schema);
    database.exec(app_periods_schema);
    database.exec(frecency_schema);
    database.exec(search_history_schema);
}

std::map<std::string, std::string, std::less<>> UsageStateStore::quick_keys() const
{
    std::map<std::string, std::string, std::less<>> keys;
    Database database = open_database(m_path, 5.0);
    Statement select = database.prepare("SELECT action, alias FROM quick_keys");
    while (select.step())
        keys[select.column_text(0)] = select.column_text(1);
    return keys;
}

void UsageStateStore::assign_key(const std::string& action, const std::string& alias_text)
{
    const std::string alias = lower(strip(alias_text));
    if (!alias.empty() && !(ascii_alpha(alias) && (cp_length(alias) <= 8)))
        throw ValueError("Use de 1 a 8 letras (a–z)");
    Database database = open_database(m_path, 5.0);
    if (alias.empty()) {
        Statement remove = database.prepare("DELETE FROM quick_keys WHERE action=?");
        remove.bind(1, action);
        remove.step();
        return;
    }
    Statement insert = database.prepare(
        "INSERT INTO quick_keys VALUES (?,?) ON CONFLICT(action) DO UPDATE SET alias=excluded.alias");
    insert.bind(1, action);
    insert.bind(2, alias);
    try {
        insert.step();
    } catch (const SqliteError&) {
        throw ValueError("Atalho já atribuído a outra ação");
    }
}

void UsageStateStore::record_use(const std::string& item_id, const std::string& category, std::optional<double> now)
{
    const double at = now.value_or(current_time());
    Database database = open_database(m_path, 5.0);
    if (starts_with(item_id, "app:")) {
        Statement period = database.prepare(R"(
                    INSERT INTO app_periods VALUES (?, ?, 1, ?)
                    ON CONFLICT(item_id, period) DO UPDATE SET
                        uses = min(uses + 1, 20), last_used = excluded.last_used
                )");
        period.bind(1, item_id);
        period.bind(2, static_cast<int64_t>(local_hour(at) / 6));
        period.bind(3, at);
        period.step();
    }
    Statement insert = database.prepare(R"(
                INSERT INTO frecency(item_id, category, use_count, last_used)
                VALUES (?, ?, 1, ?)
                ON CONFLICT(item_id) DO UPDATE SET
                    use_count = use_count + 1,
                    last_used = excluded.last_used
                )");
    insert.bind(1, item_id);
    insert.bind(2, category);
    insert.bind(3, at);
    insert.step();
}

std::map<std::string, double, std::less<>> UsageStateStore::get_frecency_scores(bool contextual, std::optional<double> now) const
{
    const double at = now.value_or(current_time());
    std::map<std::string, double, std::less<>> scores;
    try {
        Database database = open_database(m_path, 5.0);
        {
            Statement select = database.prepare("SELECT item_id, use_count, last_used FROM frecency");
            while (select.step()) {
                const std::string item_id = select.column_text(0);
                const double use_count = static_cast<double>(select.column_int(1));
                const double last_used = select.column_double(2);
                const double age_hours = std::max(0.1, (at - last_used) / 3600.0);
                const double recency_weight = 1.0 / (1.0 + age_hours / 48.0);
                scores[item_id] = std::min(40.0, (use_count * 4.0) * (0.5 + recency_weight));
            }
        }
        if (contextual) {
            Statement select = database.prepare("SELECT item_id, uses, last_used FROM app_periods WHERE period=?");
            select.bind(1, static_cast<int64_t>(local_hour(at) / 6));
            while (select.step()) {
                const std::string item_id = select.column_text(0);
                const int64_t uses = select.column_int(1);
                const double last_used = select.column_double(2);
                const double age_days = std::max(0.0, at - last_used) / 86400;
                scores[item_id] += std::min<int64_t>(12, uses * 2) / (1 + age_days / 14);
            }
        }
    } catch (const SqliteError&) {
        return {};
    }
    return scores;
}

void UsageStateStore::record_query(const std::string& query)
{
    const std::string q = strip(query);
    if (cp_length(q) < 2)
        return;
    const double at = current_time();
    Database database = open_database(m_path, 5.0);
    Statement insert = database.prepare(R"(
                INSERT INTO search_history(query, last_used)
                VALUES (?, ?)
                ON CONFLICT(query) DO UPDATE SET last_used = excluded.last_used
                )");
    insert.bind(1, q);
    insert.bind(2, at);
    insert.step();
    database.exec(R"(
                DELETE FROM search_history
                WHERE id NOT IN (
                    SELECT id FROM search_history ORDER BY last_used DESC LIMIT 50
                )
                )");
}

std::vector<std::string> UsageStateStore::get_recent_queries(int limit) const
{
    std::vector<std::string> queries;
    try {
        Database database = open_database(m_path, 5.0);
        Statement select = database.prepare("SELECT query FROM search_history ORDER BY last_used DESC LIMIT ?");
        select.bind(1, static_cast<int64_t>(limit));
        while (select.step())
            queries.push_back(select.column_text(0));
    } catch (const SqliteError&) {
        return {};
    }
    return queries;
}

std::vector<Json> load_custom_actions(const fs::path& path)
{
    const fs::path actions_path = path.empty() ? actions_file() : path;
    if (!path_exists(actions_path))
        return {};
    const auto contents = read_file(actions_path);
    if (!contents)
        return {};
    const auto data = Json::parse(*contents);
    if (!data || !data->isArray())
        return {};
    std::vector<Json> actions;
    for (const Json& item : data->toArray()) {
        if (!item.isObject())
            continue;
        const Json& name = item["name"];
        const Json& command = item["command"];
        if (json_truthy(name) && json_truthy(command))
            actions.push_back(item);
    }
    return actions;
}

} // namespace spotlight
