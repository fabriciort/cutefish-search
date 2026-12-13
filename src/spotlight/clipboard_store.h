// Clipboard history store and the Wayland/X11 clipboard readers and writers,
// matching cutefish_spotlight/clipboard_store.py.
#pragma once

#include "config.h"
#include "platform.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spotlight {

struct ClipboardEntry {
    int64_t id = 0;
    std::string content;
    std::string preview;
    std::string content_hash;
    double created_at = 0;
    size_t char_count = 0;
};

// Reads the compositor's text entries in place, without mirroring history.
std::vector<ClipboardEntry> cutefish_history(std::string_view query, size_t limit);

std::optional<std::string> read_system_clipboard();
bool write_system_clipboard(std::string_view text);

class ClipboardStore
{
public:
    explicit ClipboardStore(const SpotlightConfig& config, const fs::path& db_path = {});
    ~ClipboardStore();
    ClipboardStore(const ClipboardStore&) = delete;
    ClipboardStore& operator=(const ClipboardStore&) = delete;

    bool add_text(std::string_view text);
    std::vector<ClipboardEntry> search(std::string_view query = {}, size_t limit = 20) const;
    void clear();

    const fs::path& path() const { return m_path; }

private:
    SpotlightConfig m_config;
    fs::path m_path;
    void init_db() const;
};

} // namespace spotlight
