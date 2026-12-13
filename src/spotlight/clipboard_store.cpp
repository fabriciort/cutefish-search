#include "clipboard_store.h"

#include "json_util.h"
#include "sha256.h"
#include "sqlite.h"
#include "text.h"

#include <cctype>
#include <fstream>
#include <limits>

namespace spotlight {
namespace {

constexpr const char* clipboard_schema = R"(
                CREATE TABLE IF NOT EXISTS clipboard_history (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    content TEXT NOT NULL,
                    preview TEXT NOT NULL,
                    content_hash TEXT UNIQUE NOT NULL,
                    created_at REAL NOT NULL,
                    char_count INTEGER NOT NULL
                )
            )";

Database connect_database(const fs::path& path)
{
    Database database = Database::open(path.string(), 5.0);
    database.exec("PRAGMA journal_mode=WAL;");
    return database;
}

double current_time()
{
    struct timespec now {};
    clock_gettime(CLOCK_REALTIME, &now);
    return static_cast<double>(now.tv_sec) + static_cast<double>(now.tv_nsec) * 1e-9;
}

// io.BufferedReader.readline(size): at most `size` bytes, through the newline.
std::string read_line(std::ifstream& stream, size_t size)
{
    std::string line;
    while (line.size() < size) {
        const int c = stream.get();
        if (c == std::char_traits<char>::eof())
            break;
        line += static_cast<char>(c);
        if (c == '\n')
            break;
    }
    return line;
}

// int(bytes) for the decimal sizes in the MIME body.
std::optional<long long> parse_decimal(std::string_view text)
{
    size_t at = 0;
    while (at < text.size() && std::isspace(static_cast<unsigned char>(text[at])))
        ++at;
    bool negative = false;
    if (at < text.size() && (text[at] == '+' || text[at] == '-')) {
        negative = text[at] == '-';
        ++at;
    }
    const size_t digits_start = at;
    long long value = 0;
    bool overflow = false;
    while (at < text.size() && text[at] >= '0' && text[at] <= '9') {
        const int digit = text[at] - '0';
        if (value > (std::numeric_limits<long long>::max() - digit) / 10)
            overflow = true;
        else
            value = value * 10 + digit;
        ++at;
    }
    if (at == digits_start)
        return std::nullopt;
    while (at < text.size() && std::isspace(static_cast<unsigned char>(text[at])))
        ++at;
    if (at != text.size())
        return std::nullopt;
    if (overflow)
        return negative ? std::numeric_limits<long long>::min() : std::numeric_limits<long long>::max();
    return negative ? -value : value;
}

bool valid_key(std::string_view key)
{
    if (key.size() != 64)
        return false;
    for (const char c : key) {
        if (!std::isxdigit(static_cast<unsigned char>(c)))
            return false;
    }
    return true;
}

bool is_text_mime(std::string_view mime)
{
    return mime == "text/plain" || mime == "text/plain;charset=utf-8" || mime == "UTF8_STRING"
        || mime == "STRING" || mime == "TEXT";
}

bool native_history_enabled(const fs::path& path)
{
    return path == clipboard_db_file();
}

} // namespace

std::vector<ClipboardEntry> cutefish_history(std::string_view query, size_t limit)
{
    const fs::path folder = xdg_data_home() / "cutefish" / "clipboard-history";
    const auto index_contents = read_file(folder / "index.json");
    if (!index_contents)
        return {};
    const auto data = Json::parse(*index_contents);
    if (!data || !data->isArray())
        return {};

    std::vector<ClipboardEntry> entries;
    for (const Json& item : data->toArray()) {
        if (!item.isObject())
            continue;
        const Json& kind = item["kind"];
        const bool kind_zero = (kind.isNumber() && kind.toDouble() == 0) || (kind.isBool() && !kind.toBool());
        if (!kind_zero)
            continue;
        const std::string key = item["key"].toString();
        if (!valid_key(key))
            continue;
        const std::string text = item["text"].toString();
        if (casefold(text).find(casefold(query)) == std::string::npos)
            continue;

        std::ifstream body(folder / key, std::ios::binary);
        if (!body)
            continue;
        for (;;) {
            const std::string mime = read_line(body, 256);
            if (mime.empty())
                break;
            const auto size_text = read_line(body, 20);
            const auto size = parse_decimal(size_text);
            if (!size)
                break; // ValueError: Python skips the whole entry
            const std::string trimmed = strip(mime);
            if (*size < 0 || *size > 100000 || !is_text_mime(trimmed)) {
                if (*size < 0)
                    break;
                body.seekg(*size, std::ios::cur);
                continue;
            }
            std::string raw(static_cast<size_t>(*size), '\0');
            body.read(raw.data(), static_cast<std::streamsize>(*size));
            if (body.gcount() != *size)
                break;
            const std::string decoded = trimmed == "STRING" ? raw
                                                             : utf8_sanitize(raw, false);
            if (trimmed != "STRING" && decoded.size() != raw.size())
                break; // UnicodeDecodeError: Python skips this entry
            ClipboardEntry entry;
            entry.id = static_cast<int64_t>(entries.size());
            entry.content = decoded;
            entry.preview = cp_slice(join(splitlines(decoded), " "), 0, 140);
            entry.content_hash = key;
            entry.created_at = 0;
            entry.char_count = cp_length(decoded);
            entries.push_back(std::move(entry));
            break;
        }
        if (entries.size() >= limit)
            break;
    }
    return entries;
}

std::optional<std::string> read_system_clipboard()
{
    const bool wayland = env("WAYLAND_DISPLAY").has_value() && !env("WAYLAND_DISPLAY")->empty();
    std::vector<Argv> commands;
    if (wayland && which("wl-paste"))
        commands.push_back({"wl-paste", "--no-newline", "--type", "text"});
    if (which("xclip"))
        commands.push_back({"xclip", "-selection", "clipboard", "-o"});
    if (which("xsel"))
        commands.push_back({"xsel", "--clipboard", "--output"});
    if (which("pbpaste"))
        commands.push_back({"pbpaste"});
    for (const Argv& command : commands) {
        const auto output = run_capture(command, std::chrono::milliseconds(600));
        if (output && output->status == 0 && !output->out.empty())
            return output->out;
    }
    return std::nullopt;
}

bool write_system_clipboard(std::string_view text)
{
    const bool wayland = env("WAYLAND_DISPLAY").has_value() && !env("WAYLAND_DISPLAY")->empty();
    std::vector<Argv> commands;
    if (wayland && which("wl-copy"))
        commands.push_back({"wl-copy"});
    if (which("xclip"))
        commands.push_back({"xclip", "-selection", "clipboard"});
    if (which("xsel"))
        commands.push_back({"xsel", "--clipboard", "--input"});
    if (which("pbcopy"))
        commands.push_back({"pbcopy"});
    for (const Argv& command : commands) {
        const auto output = run_capture(command, std::chrono::milliseconds(1000), text);
        if (output && output->status == 0)
            return true;
    }
    return false;
}

ClipboardStore::ClipboardStore(const SpotlightConfig& config, const fs::path& db_path)
    : m_config(config)
    , m_path(db_path.empty() ? clipboard_db_file() : db_path)
{
    std::error_code error;
    fs::create_directories(m_path.parent_path(), error);
    init_db();
}

ClipboardStore::~ClipboardStore() = default;

void ClipboardStore::init_db() const
{
    Database database = connect_database(m_path);
    database.exec(clipboard_schema);
    database.exec("CREATE INDEX IF NOT EXISTS idx_clip_time ON clipboard_history(created_at DESC);");
}

bool ClipboardStore::add_text(std::string_view text)
{
    if (!m_config.enable_clipboard_history)
        return false;
    const std::string cleaned = strip(text);
    if (cleaned.empty() || cp_length(text) > 100000)
        return false;
    const std::string digest = sha256(utf8_sanitize(text, true)).hex();
    const std::string preview = cp_slice(join(splitlines(cleaned), " "), 0, 140);
    const double now = current_time();
    Database database = connect_database(m_path);
    Statement insert = database.prepare(R"(
                INSERT INTO clipboard_history(content, preview, content_hash, created_at, char_count)
                VALUES (?, ?, ?, ?, ?)
                ON CONFLICT(content_hash) DO UPDATE SET created_at = excluded.created_at
                )");
    insert.bind(1, text);
    insert.bind(2, preview);
    insert.bind(3, digest);
    insert.bind(4, now);
    insert.bind(5, static_cast<int64_t>(cp_length(text)));
    insert.step();
    Statement prune = database.prepare(R"(
                DELETE FROM clipboard_history
                WHERE id NOT IN (
                    SELECT id FROM clipboard_history ORDER BY created_at DESC LIMIT ?
                )
                )");
    prune.bind(1, static_cast<int64_t>(m_config.max_clipboard_items));
    prune.step();
    return true;
}

std::vector<ClipboardEntry> ClipboardStore::search(std::string_view query, size_t limit) const
{
    if (!m_config.enable_clipboard_history)
        return {};
    const std::string q = strip(query);
    if (native_history_enabled(m_path)) {
        std::vector<ClipboardEntry> native = cutefish_history(q, limit);
        if (!native.empty())
            return native;
    }
    try {
        Database database = connect_database(m_path);
        Statement select = database.prepare(q.empty()
                ? "SELECT id, content, preview, content_hash, created_at, char_count FROM clipboard_history "
                  "ORDER BY created_at DESC LIMIT ?"
                : "SELECT id, content, preview, content_hash, created_at, char_count FROM clipboard_history "
                  "WHERE content LIKE ? COLLATE NOCASE ORDER BY created_at DESC LIMIT ?");
        int parameter = 1;
        if (!q.empty())
            select.bind(parameter++, "%" + q + "%");
        select.bind(parameter, static_cast<int64_t>(limit));
        std::vector<ClipboardEntry> entries;
        while (select.step()) {
            ClipboardEntry entry;
            entry.id = select.column_int(0);
            entry.content = select.column_text(1);
            entry.preview = select.column_text(2);
            entry.content_hash = select.column_text(3);
            entry.created_at = select.column_double(4);
            entry.char_count = static_cast<size_t>(select.column_int(5));
            entries.push_back(std::move(entry));
        }
        return entries;
    } catch (const SqliteError&) {
        return {};
    }
}

void ClipboardStore::clear()
{
    Database database = connect_database(m_path);
    database.exec("DELETE FROM clipboard_history");
}

} // namespace spotlight
