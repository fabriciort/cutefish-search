#include "controller.h"

#include "apps.h"
#include "ipc.h"
#include "shortcuts.h"
#include "text.h"
#include "url.h"

#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

extern char** environ;

namespace spotlight {
namespace {

constexpr const char* kDefaultOverlay = "/usr/lib/cutefish-spotlight/overlay";

// Python's dict repr, which `print(reply)` produced for --bind and --unbind.
void repr_string(std::string& out, const std::string& text)
{
    const bool has_single = text.find('\'') != std::string::npos;
    const bool has_double = text.find('"') != std::string::npos;
    const char quote = (has_single && !has_double) ? '"' : '\'';
    out += quote;
    for (const char c : text) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c == quote) {
                out += '\\';
                out += c;
            } else if (static_cast<unsigned char>(c) < 0x20
                       || static_cast<unsigned char>(c) == 0x7f) {
                char buffer[8];
                std::snprintf(buffer, sizeof buffer, "\\x%02x", static_cast<unsigned char>(c));
                out += buffer;
            } else {
                out += c;
            }
        }
    }
    out += quote;
}

void python_repr(std::string& out, const Json& value)
{
    switch (value.type()) {
    case Json::Type::Null: out += "None"; return;
    case Json::Type::Bool: out += value.toBool() ? "True" : "False"; return;
    case Json::Type::Number: {
        const double number = value.toDouble();
        if (number == std::trunc(number) && std::abs(number) < 1e16) {
            out += std::to_string(static_cast<long long>(number));
        } else {
            char buffer[64];
            const auto result = std::to_chars(buffer, buffer + sizeof buffer, number);
            out.append(buffer, result.ptr);
        }
        return;
    }
    case Json::Type::String: repr_string(out, value.toString()); return;
    case Json::Type::Array: {
        out += '[';
        const auto& items = value.toArray();
        for (size_t i = 0; i < items.size(); ++i) {
            if (i)
                out += ", ";
            python_repr(out, items[i]);
        }
        out += ']';
        return;
    }
    case Json::Type::Object: {
        out += '{';
        const auto& members = value.toObject();
        for (size_t i = 0; i < members.size(); ++i) {
            if (i)
                out += ", ";
            repr_string(out, members[i].first);
            out += ": ";
            python_repr(out, members[i].second);
        }
        out += '}';
        return;
    }
    }
}

void dump_default_number(std::string& out, const Json& value, bool force_float)
{
    const double number = value.toDouble();
    if (!force_float && std::isfinite(number) && number == std::trunc(number) && std::abs(number) < 1e16) {
        out += std::to_string(static_cast<long long>(number));
        return;
    }
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof buffer, number);
    out.append(buffer, result.ptr);
    // Python distinguishes floats from ints: json.dumps(1.0) is "1.0".
    const std::string_view written(buffer, result.ptr - buffer);
    if (written.find_first_of(".eE") == std::string_view::npos
        && written.find("inf") == std::string_view::npos
        && written.find("nan") == std::string_view::npos)
        out += ".0";
}

// json.dumps(value, ensure_ascii=False): ", " and ": " separators.
void dump_default(std::string& out, const Json& value, bool force_float = false)
{
    switch (value.type()) {
    case Json::Type::Null: out += "null"; return;
    case Json::Type::Bool: out += value.toBool() ? "true" : "false"; return;
    case Json::Type::Number: dump_default_number(out, value, force_float); return;
    case Json::Type::String: out += json_dump_line(Json(value.toString())); return;
    case Json::Type::Array: {
        out += '[';
        const auto& items = value.toArray();
        for (size_t i = 0; i < items.size(); ++i) {
            if (i)
                out += ", ";
            dump_default(out, items[i]);
        }
        out += ']';
        return;
    }
    case Json::Type::Object: {
        out += '{';
        const auto& members = value.toObject();
        for (size_t i = 0; i < members.size(); ++i) {
            if (i)
                out += ", ";
            out += json_dump_line(Json(members[i].first));
            out += ": ";
            dump_default(out, members[i].second, members[i].first == "last_indexed");
        }
        out += '}';
        return;
    }
    }
}

std::string python_repr(const Json& value)
{
    std::string out;
    python_repr(out, value);
    return out;
}

std::string default_json(const Json& value)
{
    std::string out;
    dump_default(out, value);
    return out;
}

std::string self_executable()
{
    char buffer[4096];
    const ssize_t length = ::readlink("/proc/self/exe", buffer, sizeof buffer - 1);
    if (length > 0)
        return std::string(buffer, static_cast<size_t>(length));
    return "/usr/bin/cutefish-spotlight";
}

std::string path_with_suffix(const fs::path& path, const std::string& suffix)
{
    fs::path result = path;
    result.replace_extension(suffix);
    return result.string();
}

// The overlay child, with the same pipes subprocess.Popen opened.
class OverlayProcess
{
public:
    explicit OverlayProcess(const std::string& program)
    {
        int input[2] = {-1, -1};
        int output[2] = {-1, -1};
        if (::pipe(input) != 0 || ::pipe(output) != 0) {
            const std::string message = std::string("pipe: ") + std::strerror(errno);
            if (input[0] >= 0) {
                ::close(input[0]);
                ::close(input[1]);
            }
            throw std::runtime_error(message);
        }

        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_adddup2(&actions, input[0], 0);
        posix_spawn_file_actions_adddup2(&actions, output[1], 1);
        posix_spawn_file_actions_addclose(&actions, input[0]);
        posix_spawn_file_actions_addclose(&actions, input[1]);
        posix_spawn_file_actions_addclose(&actions, output[0]);
        posix_spawn_file_actions_addclose(&actions, output[1]);

        std::vector<std::string> argv_storage = {program};
        std::vector<char*> argv;
        for (std::string& argument : argv_storage)
            argv.push_back(argument.data());
        argv.push_back(nullptr);
        const int rc = posix_spawn(&m_pid, program.c_str(), &actions, nullptr, argv.data(), environ);
        posix_spawn_file_actions_destroy(&actions);
        ::close(input[0]);
        ::close(output[1]);
        if (rc != 0) {
            ::close(input[1]);
            ::close(output[0]);
            throw std::runtime_error("overlay: " + std::string(std::strerror(rc)));
        }
        m_input = ::fdopen(input[1], "w");
        m_output = ::fdopen(output[0], "r");
        if (!m_input || !m_output)
            throw std::runtime_error("fdopen failed");
    }

    ~OverlayProcess()
    {
        close_input();
        if (m_output)
            std::fclose(m_output);
        if (m_pid > 0) {
            int status = 0;
            ::waitpid(m_pid, &status, 0);
        }
    }

    OverlayProcess(const OverlayProcess&) = delete;
    OverlayProcess& operator=(const OverlayProcess&) = delete;

    void send(const std::string& line)
    {
        std::lock_guard<std::mutex> guard(m_lock);
        if (!m_input)
            return;
        std::fputs(line.c_str(), m_input);
        std::fputc('\n', m_input);
        std::fflush(m_input);
    }

    std::string read_line()
    {
        if (!m_output)
            return {};
        std::string line;
        int character = 0;
        while ((character = std::fgetc(m_output)) != EOF) {
            if (character == '\n')
                break;
            line += static_cast<char>(character);
        }
        if (character == EOF && line.empty())
            return {};
        return line;
    }

    bool exited(int& status)
    {
        if (m_pid <= 0)
            return true;
        int state = 0;
        const pid_t result = ::waitpid(m_pid, &state, WNOHANG);
        if (result == 0)
            return false;
        m_pid = -1;
        status = state;
        return true;
    }

    int wait()
    {
        if (m_pid <= 0)
            return 0;
        int status = 0;
        const pid_t result = ::waitpid(m_pid, &status, 0);
        m_pid = -1;
        if (result < 0)
            return 0;
        if (WIFEXITED(status))
            return WEXITSTATUS(status);
        if (WIFSIGNALED(status))
            return -WTERMSIG(status);
        return 0;
    }

    void close_input()
    {
        std::lock_guard<std::mutex> guard(m_lock);
        if (m_input) {
            std::fclose(m_input);
            m_input = nullptr;
        }
    }

private:
    pid_t m_pid = -1;
    FILE* m_input = nullptr;
    FILE* m_output = nullptr;
    std::mutex m_lock;
};

bool has_prefix_any(std::string_view text, const std::vector<std::string_view>& prefixes)
{
    for (const std::string_view prefix : prefixes) {
        if (starts_with(text, prefix))
            return true;
    }
    return false;
}

} // namespace

const std::vector<std::string> kModes = {"all", "apps", "files", "actions", "clipboard"};

std::string overlay_path()
{
    if (const auto override_path = env("SPOTLIGHT_OVERLAY"); override_path && !override_path->empty())
        return *override_path;
    return kDefaultOverlay;
}

Json row(const SearchResult& result, std::string_view text)
{
    std::string suffix;
    if (!text.empty()
        && (result.kind == "app" || result.kind == "action" || result.kind == "file"
            || result.kind == "folder")
        && starts_with(casefold(result.title), casefold(text))) {
        suffix = cp_slice(result.title, cp_length(text));
    }

    std::string fallback = "application-x-executable";
    if (result.kind == "clipboard")
        fallback = "text-x-generic";
    else if (result.kind == "web")
        fallback = "text-html";
    else if (result.kind == "action")
        fallback = "preferences-system";
    else if (result.kind == "file")
        fallback = "text-x-generic";
    else if (result.kind == "folder")
        fallback = "folder";

    Json data = Json::object();
    data.insert("title", result.title);
    data.insert("detail", result.subtitle);
    data.insert("icon", result.icon);
    data.insert("suffix", suffix);
    data.insert("fallback", fallback);
    data.insert("confirm", result.item_id == "action:shutdown"
                             || result.item_id == "action:reboot"
                             || result.item_id == "action:empty_trash"
                             || result.item_id == "action:clear_clipboard");

    if (result.kind == "app") {
        const Json& app = result.payload.contains("app") ? result.payload["app"] : result.payload;
        data.insert("path", json_string(app, "desktop_path"));
    } else if (result.kind == "action") {
        data.insert("action", true);
        data.insert("alias", json_string(result.payload, "alias"));
        data.insert("compose", result.item_id == "action:mail");
        data.insert("argument", json_string(result.payload, "argument"));
    } else if (result.kind == "filter") {
        data.insert("prefix", json_string(result.payload, "prefix"));
    } else if (result.kind == "file" || result.kind == "folder") {
        const std::string path = absolute_path(json_string(result.payload, "path"));
        data.insert("path", path);
        data.insert("uri", file_uri(path));
    } else if (result.kind == "url" || result.kind == "web") {
        data.insert("url", json_string(result.payload, "url"));
    } else if (result.kind == "conversion" || result.kind == "calc") {
        data.insert("copy", json_string(result.payload, "raw_value"));
    } else if (result.kind == "clipboard") {
        data.insert("copy", json_string(result.payload, "content"));
    } else if (result.kind == "dictionary") {
        data.insert("copy", json_string(result.payload, "definition"));
    }
    return data;
}

Json preview(const SearchResult& result)
{
    if (result.kind != "file") {
        const Json data = row(result, "");
        const std::string body = data.contains("copy") && data["copy"].isString()
            ? data["copy"].toString()
            : result.subtitle;
        Json reply = Json::object();
        reply.insert("body", cp_slice(body, 0, 2000));
        return reply;
    }

    const std::string path = json_string(result.payload, "path");
    const auto info = file_status(fs::path(path));
    if (!info)
        return Json::object({{"body", "Arquivo indisponível"}});
    if (!info->regular) {
        Json reply = Json::object();
        reply.insert("body", path);
        return reply;
    }

    std::string mime = json_string(result.payload, "mime");
    if (mime.empty())
        mime = "application/octet-stream";
    const std::string details =
        mime + "  ·  " + format_thousands(static_cast<long long>(info->size), ",")
        + " bytes\n" + path;

    const bool image = mime == "image/png" || mime == "image/jpeg" || mime == "image/webp"
        || mime == "image/gif" || mime == "image/bmp";
    if (image) {
        Json reply = Json::object();
        reply.insert("image", path);
        reply.insert("body", details);
        return reply;
    }

    const std::string suffix = lower(path_suffix(path));
    if (starts_with(mime, "text/") || suffix == ".json" || suffix == ".md" || suffix == ".yaml"
        || suffix == ".toml") {
        const int descriptor = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW);
        if (descriptor < 0)
            return Json::object({{"body", "Arquivo indisponível"}});
        struct stat status {};
        if (::fstat(descriptor, &status) == 0 && S_ISREG(status.st_mode)) {
            char buffer[4096];
            const ssize_t length = ::read(descriptor, buffer, sizeof buffer);
            ::close(descriptor);
            if (length > 0) {
                const std::string text =
                    utf8_sanitize(std::string(buffer, static_cast<size_t>(length)), true);
                if (!text.empty() && text.find('\0') == std::string::npos) {
                    Json reply = Json::object();
                    reply.insert("body", cp_slice(text, 0, 2000));
                    return reply;
                }
            }
        } else {
            ::close(descriptor);
        }
        return Json::object({{"body", details}});
    }

    Json reply = Json::object();
    reply.insert("body", details);
    return reply;
}

std::string mail_uri(const std::string& address, const std::string& subject,
                     const std::string& body)
{
    const std::string trimmed = strip(address);
    size_t at_count = 0;
    for (const char c : trimmed)
        at_count += c == '@' ? 1 : 0;
    const size_t at = trimmed.find('@');
    const bool split_ok = at != std::string::npos && at > 0 && at + 1 < trimmed.size();
    bool whitespace = false;
    for (const char32_t c : to_utf32(trimmed))
        whitespace = whitespace || is_space(c);
    if (at_count != 1 || !split_ok || whitespace)
        throw std::invalid_argument("Informe um endereço de e-mail");

    const QueryPairs params = {
        {"subject", join(splitlines(subject), " ")},
        {"body", body},
    };
    return "mailto:" + percent_encode(trimmed, "@") + "?" + urlencode(params);
}

int run_overlay()
{
    SpotlightEngine engine{SpotlightConfig::load()};
    std::mutex lock;
    OverlayProcess overlay(overlay_path());

    auto normalized_style = [](std::string_view raw) -> std::string {
        return raw == "golden-gate" ? "golden-gate" : "classic";
    };

    auto deliver = [&](const Json& message) -> Json {
        // Attach the configured visual_style to messages that open or reset
        // the overlay, without changing callers or the search engine.
        const std::string op = json_string(message, "op");
        if ((op == "show" || op == "toggle" || op == "reset") && !message.contains("visual_style")) {
            Json enriched = message;
            enriched.insert("visual_style", normalized_style(engine.config().visual_style));
            overlay.send(json_dump_line(enriched));
            return Json::object({{"ok", true}});
        }
        overlay.send(json_dump_line(message));
        return Json::object({{"ok", true}});
    };

    UnixIpcServer server(ui_socket_path(), deliver);
    server.start();

    Json last_id;
    bool has_last_id = false;
    std::vector<SearchResult> results;
    std::string text;
    auto refreshed = std::chrono::steady_clock::now();

    try {
        for (;;) {
            const std::string line = overlay.read_line();
            if (line.empty())
                break;
            const auto parsed = Json::parse(line);
            if (!parsed) {
                std::cerr << "overlay: invalid JSON: " << line << "\n";
                continue;
            }
            const Json& message = *parsed;
            const std::string op = json_string(message, "op");

            if (op == "query") {
                last_id = message["id"];
                has_last_id = true;
                text = json_string(message, "text");
                try {
                    if (std::chrono::steady_clock::now() - refreshed
                        > std::chrono::seconds(30)) {
                        engine.refresh_catalogs();
                        refreshed = std::chrono::steady_clock::now();
                    }
                    std::string source;
                    if (message.contains("filter") && json_truthy(message["filter"]))
                        source = message["filter"].toString();
                    else {
                        const int mode = static_cast<int>(message["mode"].toInt());
                        source = (mode >= 0 && mode < static_cast<int>(kModes.size()))
                            ? kModes[static_cast<size_t>(mode)]
                            : kModes[0];
                    }
                    results = engine.search(text, source);
                } catch (const std::exception& error) {
                    std::cerr << "Pesquisa: " << error.what() << "\n";
                    results.clear();
                }

                Json response = Json::object();
                response.insert("op", "results");
                response.insert("id", last_id);
                Json rows = Json(Json::Array{});
                for (const SearchResult& result : results)
                    rows.append(row(result, text));
                response.insert("rows", rows);

                if (text.empty() && message["mode"].toInt() == 1) {
                    // The Python code indexed result.payload["app"] directly, so
                    // anything else aborted the resident process.
                    std::vector<Json> apps;
                    apps.reserve(results.size());
                    for (const SearchResult& result : results) {
                        if (!result.payload.contains("app"))
                            throw std::runtime_error("app");
                        apps.push_back(result.payload["app"]);
                    }
                    Json sections = Json(Json::Array{});
                    for (const BrowseSection& section : browse_sections(apps))
                        sections.append(section.to_json());
                    response.insert("sections", sections);
                } else if (!text.empty()
                           && !(message.contains("filter") && json_truthy(message["filter"]))) {
                    const std::string lowered = lower(text);
                    const bool has_scope = has_prefix_any(
                        lowered, {"kind:", "tipo:", "nome:", "name:", "title:", "título:"});
                    if (has_scope || message["mode"].toInt() != 0)
                        response.insert("filters", Json(Json::Array{}));
                    else
                        response.insert("filters", contextual_filters(results));
                    response.insert("answer",
                                    !results.empty()
                                        && (results.front().kind == "calc"
                                            || results.front().kind == "conversion"));
                }
                deliver(response);
            } else if ((op == "assign" || op == "compose") && has_last_id
                       && message["id"] == last_id) {
                const int64_t index = message["index"].toInt(-1);
                if (index < 0 || static_cast<size_t>(index) >= results.size())
                    continue;
                const SearchResult& item = results[static_cast<size_t>(index)];
                std::string error;
                try {
                    if (op == "assign" && item.kind == "action") {
                        engine.usage_store().assign_key(item.item_id, json_string(message, "alias"));
                        engine.quick_keys() = engine.usage_store().quick_keys();
                    } else if (op == "compose" && item.item_id == "action:mail") {
                        const auto [ok, detail] =
                            engine.open_path(mail_uri(json_string(message, "address"),
                                                      json_string(message, "subject"),
                                                      json_string(message, "body")));
                        if (!ok)
                            error = detail;
                    } else {
                        error = "Ação indisponível";
                    }
                } catch (const std::exception& exception) {
                    error = exception.what();
                }
                Json reply = Json::object();
                reply.insert("op", "form");
                reply.insert("id", last_id);
                reply.insert("error", error);
                deliver(reply);
            } else if (op == "preview" && has_last_id && message["id"] == last_id) {
                const int64_t index = message["index"].toInt(-1);
                if (index < 0 || static_cast<size_t>(index) >= results.size())
                    continue;
                const Json extra = preview(results[static_cast<size_t>(index)]);
                Json reply = Json::object();
                for (const auto& [key, value] : message.toObject())
                    reply.insert(key, value);
                for (const auto& [key, value] : extra.toObject())
                    reply.insert(key, value);
                deliver(reply);
            } else if (op == "activate" && has_last_id && message["id"] == last_id) {
                const int64_t index = message["index"].toInt(-1);
                if (index < 0 || static_cast<size_t>(index) >= results.size())
                    continue;
                const bool secondary = json_truthy(message["secondary"]);
                const auto [ok, detail] =
                    engine.activate(results[static_cast<size_t>(index)], secondary);
                if (ok && !secondary)
                    engine.remember_choice(text, results[static_cast<size_t>(index)]);
                if (detail == "INTERNAL:open_settings") {
                    if (!path_exists(config_file()))
                        engine.config().save();
                    engine.open_path(config_file().string());
                } else if (detail == "INTERNAL:clear_clipboard"
                           || detail == "INTERNAL:reindex") {
                    send_ipc_message(daemon_socket_path(),
                                     Json::object({{"cmd", detail.substr(detail.find(':') + 1)}}));
                } else if (!ok) {
                    std::cerr << detail << "\n";
                }
            } else if (op == "history") {
                run_wait({"busctl", "--user", "call", "org.cutefish.ClipboardHistory",
                          "/ClipboardHistory", "org.cutefish.ClipboardHistory", "toggle"},
                         std::chrono::milliseconds(3000));
            }
        }
    } catch (...) {
        server.stop();
        overlay.close_input();
        throw;
    }

    server.stop();
    overlay.close_input();
    return overlay.wait();
}

int controller_main(int argc, char** argv)
{
    std::signal(SIGPIPE, SIG_IGN);

    bool background = false;
    bool close = false;
    bool reset_position = false;
    bool status = false;
    bool reindex = false;
    bool bind = false;
    bool unbind = false;
    std::string uri;

    bool positional_only = false;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (!positional_only && argument == "--") {
            positional_only = true;
            continue;
        }
        if (!positional_only && starts_with(argument, "--")) {
            const std::string name = argument.substr(2);
            if (name == "help") {
                std::cout << "usage: cutefish-spotlight [-h] [--background] [--toggle] [--close]\n"
                             "                          [--reset-position] [--status] [--reindex]\n"
                             "                          [--bind] [--unbind] [uri]\n";
                return 0;
            }
            // argparse accepts any unambiguous prefix of a long option.
            static const std::vector<std::string> options = {
                "background", "toggle", "close", "reset-position",
                "status", "reindex", "bind", "unbind",
            };
            std::vector<std::string> matches;
            for (const std::string& option : options) {
                if (starts_with(option, name))
                    matches.push_back(option);
            }
            if (matches.size() != 1) {
                std::cerr << "cutefish-spotlight: " << (matches.empty() ? "unrecognized" : "ambiguous")
                          << " arguments: " << argument << "\n";
                return 2;
            }
            const std::string& option = matches.front();
            if (option == "background")
                background = true;
            else if (option == "toggle")
                ; // the default message already toggles
            else if (option == "close")
                close = true;
            else if (option == "reset-position")
                reset_position = true;
            else if (option == "status")
                status = true;
            else if (option == "reindex")
                reindex = true;
            else if (option == "bind")
                bind = true;
            else if (option == "unbind")
                unbind = true;
            continue;
        }
        if (!positional_only && starts_with(argument, "-") && argument != "-") {
            std::cerr << "cutefish-spotlight: unrecognized arguments: " << argument << "\n";
            return 2;
        }
        if (!uri.empty()) {
            std::cerr << "cutefish-spotlight: unrecognized arguments: " << argument << "\n";
            return 2;
        }
        uri = argument;
    }

    if (bind || unbind) {
        try {
            const Json reply = shortcut(unbind);
            std::cout << python_repr(reply) << "\n";
            const std::string result = json_string(reply, "result");
            return (result == "success" || result == "registered" || result == "absent") ? 0 : 1;
        } catch (const std::exception& error) {
            std::cerr << "Atalho: " << error.what() << "\n";
            return 1;
        }
    }

    if (status || reindex) {
        const auto reply = send_ipc_message(daemon_socket_path(),
                                            Json::object({{"cmd", status ? "status" : "reindex"}}));
        std::cout << (reply ? default_json(*reply) : "null") << "\n";
        return (!reply || !json_truthy((*reply)["ok"])) ? 1 : 0;
    }

    Json message = Json::object({{"op", close ? "close" : "toggle"}});
    if (reset_position) {
        message = Json::object({{"op", "reset"}});
    } else if (!uri.empty()) {
        const auto [text, mode] = parse_spotlight_uri(uri);
        int index = 0;
        for (size_t i = 0; i < kModes.size(); ++i) {
            if (kModes[i] == mode)
                index = static_cast<int>(i);
        }
        message = Json::object();
        message.insert("op", "show");
        message.insert("text", cp_slice(text, 0, 1024));
        message.insert("mode", index);
    }

    const fs::path socket = ui_socket_path();
    if (!background) {
        const auto response = send_ipc_message(socket, message);
        if (response)
            return json_truthy((*response)["ok"]) ? 0 : 1;
        if (close)
            return 0;

        const std::string log_path = path_with_suffix(socket, ".log");
        const int log = ::open(log_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        pid_t resident = -1;
        if (log >= 0) {
            posix_spawn_file_actions_t actions;
            posix_spawn_file_actions_init(&actions);
            posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
            posix_spawn_file_actions_adddup2(&actions, log, 1);
            posix_spawn_file_actions_adddup2(&actions, log, 2);
            posix_spawnattr_t attributes;
            posix_spawnattr_init(&attributes);
            posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSID);
            const std::string executable = self_executable();
            std::vector<std::string> storage = {executable, "--background"};
            std::vector<char*> spawned;
            for (std::string& argument : storage)
                spawned.push_back(argument.data());
            spawned.push_back(nullptr);
            posix_spawn(&resident, executable.c_str(), &actions, &attributes, spawned.data(),
                        environ);
            posix_spawnattr_destroy(&attributes);
            posix_spawn_file_actions_destroy(&actions);
            ::close(log);
        }

        for (int attempt = 0; attempt < 120; ++attempt) {
            const auto probe = send_ipc_message(socket, message);
            if (probe)
                return json_truthy((*probe)["ok"]) ? 0 : 1;
            if (resident > 0) {
                int state = 0;
                const pid_t result = ::waitpid(resident, &state, WNOHANG);
                if (result == resident) {
                    resident = -1;
                    if (!(WIFEXITED(state) && WEXITSTATUS(state) == 0))
                        break;
                }
            }
            ::usleep(50000);
        }
        std::cerr << "Não foi possível iniciar o Spotlight. Consulte " << log_path << "\n";
        return 1;
    }

    const std::string lock_path = path_with_suffix(socket, ".lock");
    const int guard = ::open(lock_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (guard < 0)
        return 1;
    if (::flock(guard, LOCK_EX | LOCK_NB) != 0) {
        ::close(guard);
        return 0;
    }

    try {
        std::cout << python_repr(shortcut()) << "\n";
    } catch (const std::exception& error) {
        std::cerr << "Atalho: " << error.what() << "\n";
    }

    run_wait({"systemctl", "--user", "start", "--no-block", "cutefish-spotlightd.service"},
             std::chrono::milliseconds(30000));
    std::cerr.flush();
    const int result = run_overlay();
    ::close(guard);
    return result;
}

} // namespace spotlight
