// Background indexing and clipboard daemon (cutefish-spotlightd), matching
// cutefish_spotlight/daemon.py.
#pragma once

#include "clipboard_store.h"
#include "config.h"
#include "indexer.h"
#include "ipc.h"
#include "json_util.h"

#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace spotlight {

class SpotlightDaemon
{
public:
    explicit SpotlightDaemon(std::optional<SpotlightConfig> config = std::nullopt);
    ~SpotlightDaemon();
    SpotlightDaemon(const SpotlightDaemon&) = delete;
    SpotlightDaemon& operator=(const SpotlightDaemon&) = delete;

    Json handle_ipc(const Json& request);
    void run();

private:
    SpotlightConfig m_config;
    FileIndexStore m_index_store;
    ClipboardStore m_clipboard_store;
    LinuxInotifyWatcher m_watcher;
    std::atomic<bool> m_stop{false};
    std::mutex m_reindex_lock;
    UnixIpcServer m_ipc;

    void run_reindex();
    void periodic_reindex_loop();
    void wait_stop(double seconds) const;
};

int daemon_main(int argc, char** argv);

} // namespace spotlight
