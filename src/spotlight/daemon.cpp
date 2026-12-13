#include "daemon.h"

#include <csignal>
#include <chrono>
#include <iostream>
#include <thread>
#include <utility>

namespace spotlight {
namespace {

std::atomic<bool>* g_stop = nullptr;

void on_signal(int)
{
    if (g_stop)
        *g_stop = true;
}

} // namespace

SpotlightDaemon::SpotlightDaemon(std::optional<SpotlightConfig> config)
    : m_config(config.value_or(SpotlightConfig::load()))
    , m_index_store(m_config)
    , m_clipboard_store(m_config)
    , m_watcher(m_index_store)
    , m_ipc(daemon_socket_path(), [this](const Json& request) { return handle_ipc(request); })
{
}

SpotlightDaemon::~SpotlightDaemon()
{
    m_stop = true;
    m_ipc.stop();
    m_watcher.stop();
}

Json SpotlightDaemon::handle_ipc(const Json& request)
{
    std::string command = "status";
    if (request.isObject() && request.contains("cmd"))
        command = request["cmd"].toString();
    if (command == "ping") {
        Json reply = Json::object();
        reply.insert("ok", true);
        reply.insert("service", "cutefish-spotlightd");
        return reply;
    }
    if (command == "status") {
        Json reply = Json::object();
        reply.insert("ok", true);
        reply.insert("stats", m_index_store.get_stats());
        return reply;
    }
    if (command == "reindex") {
        std::thread([this] { run_reindex(); }).detach();
        Json reply = Json::object();
        reply.insert("ok", true);
        reply.insert("started", true);
        return reply;
    }
    if (command == "clear_clipboard") {
        m_clipboard_store.clear();
        return Json::object({{"ok", true}});
    }
    Json reply = Json::object();
    reply.insert("ok", false);
    reply.insert("error", "Unknown command: " + command);
    return reply;
}

void SpotlightDaemon::run_reindex()
{
    std::unique_lock<std::mutex> guard(m_reindex_lock, std::try_to_lock);
    if (!guard.owns_lock())
        return;
    m_config = SpotlightConfig::load();
    m_index_store.set_config(m_config);
    m_index_store.rebuild_index(&m_stop);
}

void SpotlightDaemon::wait_stop(double seconds) const
{
    const auto deadline = std::chrono::steady_clock::now()
        + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(seconds));
    while (!m_stop && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
}

void SpotlightDaemon::periodic_reindex_loop()
{
    run_reindex();
    // Refresh every 30 minutes to catch anything missed outside the watch limits.
    for (;;) {
        wait_stop(1800.0);
        if (m_stop)
            return;
        run_reindex();
    }
}

void SpotlightDaemon::run()
{
    m_ipc.start();
    m_watcher.start();
    std::thread([this] { periodic_reindex_loop(); }).detach();

    g_stop = &m_stop;
    struct sigaction action {};
    action.sa_handler = on_signal;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, nullptr);
    sigaction(SIGTERM, &action, nullptr);

    while (!m_stop)
        std::this_thread::sleep_for(std::chrono::milliseconds(500));

    m_watcher.stop();
    m_ipc.stop();
    g_stop = nullptr;
}

int daemon_main(int argc, char** argv)
{
    std::signal(SIGPIPE, SIG_IGN);
    bool once = false;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument == "--once")
            once = true;
        else if (argument == "--help" || argument == "-h") {
            std::cout << "usage: cutefish-spotlightd [-h] [--once]\n";
            return 0;
        } else {
            std::cerr << "cutefish-spotlightd: unrecognized arguments: " << argument << "\n";
            return 2;
        }
    }

    if (once) {
        SpotlightConfig config = SpotlightConfig::load();
        FileIndexStore store(config);
        const int64_t count = store.rebuild_index();
        std::cout << "Indexed " << count << " entries into " << store.db_path().string() << "\n";
        return 0;
    }

    SpotlightDaemon daemon;
    daemon.run();
    return 0;
}

} // namespace spotlight
