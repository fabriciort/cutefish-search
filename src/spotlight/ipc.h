// Newline-delimited JSON over AF_UNIX sockets, matching
// cutefish_spotlight/ipc.py.
#pragma once

#include "json_util.h"
#include "platform.h"

#include <atomic>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace spotlight {

fs::path ui_socket_path();
fs::path daemon_socket_path();

// Sends one JSON line and reads the reply. Nullopt when the socket is absent,
// the exchange times out or the reply is not JSON.
std::optional<Json> send_ipc_message(const fs::path& path, const Json& payload, double timeout = 0.8);

class UnixIpcServer
{
public:
    using Handler = std::function<Json(const Json&)>;

    UnixIpcServer(fs::path path, Handler handler);
    ~UnixIpcServer();
    UnixIpcServer(const UnixIpcServer&) = delete;
    UnixIpcServer& operator=(const UnixIpcServer&) = delete;

    void start();
    void stop();

    const fs::path& path() const { return m_path; }

private:
    fs::path m_path;
    Handler m_handler;
    std::atomic<bool> m_stop{false};
    int m_socket = -1;
    std::thread m_thread;

    void serve();
};

// `spotlight://search?q=foo&mode=files` -> (query, mode).
std::pair<std::string, std::string> parse_spotlight_uri(std::string_view uri);

} // namespace spotlight
