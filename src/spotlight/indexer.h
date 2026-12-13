// SQLite FTS5 filesystem index, XDG recent files and the Linux inotify
// watcher, matching cutefish_spotlight/indexer.py.
#pragma once

#include "config.h"
#include "json_util.h"
#include "sqlite.h"

#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace spotlight {

struct FileEntry {
    std::string path;
    std::string name;
    std::string parent_dir;
    bool is_dir = false;
    std::string ext;
    int64_t size = 0;
    double mtime = 0;
    std::string mime;
    std::string snippet;
    bool from_recent = false;
};

class FileIndexStore
{
public:
    explicit FileIndexStore(const SpotlightConfig& config = SpotlightConfig::load(),
                            const fs::path& db_path = {});
    ~FileIndexStore();
    FileIndexStore(const FileIndexStore&) = delete;
    FileIndexStore& operator=(const FileIndexStore&) = delete;

    bool is_indexing() const { return m_indexing.load(); }
    const fs::path& db_path() const { return m_db_path; }

    // The daemon reloads its configuration and swaps it in before a reindex.
    void set_config(const SpotlightConfig& config);
    const SpotlightConfig& config() const { return m_config; }

    Json get_stats() const;
    bool upsert_path(const fs::path& path);
    void remove_path(const std::string& path);
    // Full incremental walk; returns the number of entries visited. `stop`
    // stands in for the threading.Event the Python method received.
    int64_t rebuild_index(const std::atomic<bool>* stop = nullptr);

    std::vector<FileEntry> search(std::string_view query, size_t limit = 20, bool dirs_only = false,
                                  std::string_view mime_pattern = {}, bool names_only = false);
    std::vector<FileEntry> recent_files(size_t limit = 12);

private:
    SpotlightConfig m_config;
    fs::path m_db_path;
    mutable std::mutex m_lock;
    std::atomic<bool> m_indexing{false};
    int64_t m_indexed_count = 0;

    Database connect() const;
    void init_db();
    static void set_meta(Database& database, const std::string& key, const std::string& value);
    std::string read_text_snippet(const fs::path& path, int64_t size) const;
};

// Watches the indexed roots through the kernel inotify API and keeps the
// index current. start() returns false when inotify is unavailable.
class LinuxInotifyWatcher
{
public:
    explicit LinuxInotifyWatcher(FileIndexStore& store, size_t max_watches = 2048);
    ~LinuxInotifyWatcher();
    LinuxInotifyWatcher(const LinuxInotifyWatcher&) = delete;
    LinuxInotifyWatcher& operator=(const LinuxInotifyWatcher&) = delete;

    bool start();
    void stop();

private:
    FileIndexStore& m_store;
    size_t m_max_watches;
    std::atomic<int> m_fd{-1};
    std::atomic<bool> m_stop{false};
    std::thread m_thread;
    std::map<int, fs::path> m_watches;

    void add_watch(const fs::path& directory);
    void register_roots();
    void loop();
};

} // namespace spotlight
