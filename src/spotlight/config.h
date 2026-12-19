// Configuration, XDG paths, privacy exclusions, search history and the
// frecency store, matching cutefish_spotlight/config.py.
#pragma once

#include "json_util.h"
#include "platform.h"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spotlight {

extern const std::vector<std::string> kDefaultExcludedDirs;
extern const std::vector<std::string> kDefaultExcludedExtensions;

// The XDG locations, computed the same way as the Python module constants.
fs::path config_dir();
fs::path data_dir();
fs::path cache_dir();
fs::path config_file();
fs::path actions_file();
fs::path index_db_file();
fs::path clipboard_db_file();
fs::path state_db_file();

struct SpotlightConfig {
    std::string theme = "auto";
    std::string surface_effect = "glass";
    // Visual style sent to the overlay: "classic" (default) or "golden-gate".
    std::string visual_style = "classic";
    std::string language = "auto";
    std::vector<std::string> indexed_dirs;
    std::vector<std::string> excluded_dirs;
    std::vector<std::string> excluded_paths;
    std::vector<std::string> excluded_extensions;
    bool index_hidden_files = false;
    bool index_file_contents = true;
    int max_content_file_kb = 256;
    int max_indexed_files = 120000;
    bool enable_plocate_fallback = true;
    bool enable_clipboard_history = true;
    int max_clipboard_items = 200;
    bool enable_web_search = true;
    std::string web_search_url = "https://duckduckgo.com/?q={query}";
    bool enable_dictionary_online = true;
    bool enable_reef_apps = true;
    std::string apps_view_mode = "grid";
    bool show_preview_pane = false;
    int window_width = 680;
    int window_height = 62;
    int max_results_per_category = 6;

    SpotlightConfig();

    static SpotlightConfig load(const fs::path& path = {});
    void save(const fs::path& path = {}) const;

    bool is_path_excluded(const fs::path& path) const;
};

class UsageStateStore
{
public:
    explicit UsageStateStore(const fs::path& db_path = {});
    ~UsageStateStore();
    UsageStateStore(const UsageStateStore&) = delete;
    UsageStateStore& operator=(const UsageStateStore&) = delete;

    std::map<std::string, std::string, std::less<>> quick_keys() const;
    // Throws ValueError for aliases that are not 1-8 ASCII letters or that
    // are already assigned to another action.
    void assign_key(const std::string& action, const std::string& alias);

    // `now` defaults to time.time(); tests pass a fixed value to stand in for
    // patching time.localtime in the Python suite.
    void record_use(const std::string& item_id, const std::string& category,
                    std::optional<double> now = std::nullopt);
    std::map<std::string, double, std::less<>> get_frecency_scores(
        bool contextual = false, std::optional<double> now = std::nullopt) const;

    void record_query(const std::string& query);
    std::vector<std::string> get_recent_queries(int limit = 20) const;

private:
    fs::path m_path;
    void init_db();
};

// The entries of actions.json that carry both a name and a command.
std::vector<Json> load_custom_actions(const fs::path& path = {});

} // namespace spotlight
