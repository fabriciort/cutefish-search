// Unified search engine: fuzzy scoring, frecency ranking, filters and
// category grouping, matching cutefish_spotlight/engine.py.
#pragma once

#include "actions.h"
#include "apps.h"
#include "calculator.h"
#include "clipboard_store.h"
#include "config.h"
#include "indexer.h"
#include "json_util.h"

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace spotlight {

struct SearchResult {
    std::string item_id;
    std::string category;
    std::string title;
    std::string subtitle;
    std::string icon;
    double score = 0;
    std::string kind;
    Json payload = Json::object();

    Json to_json() const;
    static SearchResult from_json(const Json& value);
};

// The macOS Spotlight-style prefix, word-boundary and subsequence score.
double fuzzy_score(std::string_view query, std::string_view target);

// Filters ordered by the best matching result, keeping the first occurrence.
Json contextual_filters(const std::vector<SearchResult>& results);

class SpotlightEngine
{
public:
    // Stores are borrowed when provided, otherwise the engine owns copies
    // that share `config` (the Python constructor injected them the same way).
    explicit SpotlightEngine(const SpotlightConfig& config, FileIndexStore* index_store = nullptr,
                             ClipboardStore* clipboard_store = nullptr,
                             UsageStateStore* usage_store = nullptr);
    ~SpotlightEngine();
    SpotlightEngine(const SpotlightEngine&) = delete;
    SpotlightEngine& operator=(const SpotlightEngine&) = delete;

    const SpotlightConfig& config() const { return m_config; }
    FileIndexStore& index_store() { return *m_index_store; }
    ClipboardStore& clipboard_store() { return *m_clipboard_store; }
    UsageStateStore& usage_store() { return *m_usage_store; }

    void refresh_catalogs();
    std::vector<AppEntry> get_all_apps() const { return m_apps; }

    // The application list is public in the Python implementation and the
    // tests replace it directly.
    std::vector<AppEntry>& apps() { return m_apps; }
    std::map<std::string, std::string, std::less<>>& quick_keys() { return m_quick_keys; }

    void remember_choice(std::string_view query, const SearchResult& result);
    std::vector<SearchResult> search(std::string_view query, std::string mode = "all");
    std::pair<bool, std::string> activate(const SearchResult& result, bool secondary = false);

    std::pair<bool, std::string> open_path(const std::string& target);

private:
    SpotlightConfig m_config;
    std::unique_ptr<FileIndexStore> m_owned_index;
    std::unique_ptr<ClipboardStore> m_owned_clipboard;
    std::unique_ptr<UsageStateStore> m_owned_usage;
    FileIndexStore* m_index_store = nullptr;
    ClipboardStore* m_clipboard_store = nullptr;
    UsageStateStore* m_usage_store = nullptr;

    std::vector<AppEntry> m_apps;
    std::vector<ActionItem> m_actions;
    std::map<std::string, std::string, std::less<>> m_quick_keys;
    std::vector<std::pair<std::string, std::string>> m_choices; // insertion order
    std::vector<std::string> m_recent_types;

    SearchResult app_to_result(const AppEntry& app, double score) const;
    SearchResult file_to_result(const FileEntry& file, double score) const;
    SearchResult action_to_result(const ActionItem& action, double score) const;
    SearchResult clip_to_result(const ClipboardEntry& entry, double score) const;
};

} // namespace spotlight
