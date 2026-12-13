// Process and path helpers that replace shutil.which, subprocess, pathlib
// and the XDG directory lookups.
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spotlight {

namespace fs = std::filesystem;
using Argv = std::vector<std::string>;

// shutil.which(): the full path of an executable on PATH, or nullopt.
std::optional<std::string> which(std::string_view name);

// Starts a process detached from Spotlight (stdout and stderr discarded, in
// its own session) and does not wait for it. False when it cannot start.
bool spawn_detached(const Argv& argv);
// The same through "/bin/sh -c" (subprocess.Popen(cmd, shell=True)).
bool spawn_shell(std::string_view command);

struct ProcessOutput {
    int status = -1; // exit status, or -signal when killed by a signal
    std::string out; // standard output
};
// Runs argv to completion, capturing standard output. Nullopt when the
// process cannot start or `timeout` expires (the process is then killed).
std::optional<ProcessOutput> run_capture(const Argv& argv, std::chrono::milliseconds timeout,
                                         std::string_view input = {});
// Runs argv to completion and returns its exit status, or nullopt on a
// launch failure or timeout.
std::optional<int> run_wait(const Argv& argv, std::chrono::milliseconds timeout);

// Home directory: $HOME, or the password database when it is unset.
const std::string& home_directory();
std::optional<std::string> env(const char* name);
std::string expand_user(std::string_view path);

// pathlib.PurePosixPath normalisation: "." is dropped, repeated separators
// collapse, a trailing separator is removed and ".." is kept.
std::string pure_path(std::string_view path);
bool is_absolute(std::string_view path);
// Path.absolute(): prefixes the working directory, without resolving links.
std::string absolute_path(std::string_view path);
std::string path_name(std::string_view path);
std::string path_parent(std::string_view path);
std::string path_stem(std::string_view path);
// Path.suffix: ".md" for "notes.md", empty for "notes" and ".bashrc".
std::string path_suffix(std::string_view path);
// Path.as_uri().
std::string file_uri(std::string_view path);

fs::path xdg_config_home();
fs::path xdg_data_home();
fs::path xdg_cache_home();
fs::path xdg_runtime_dir();

struct FileStatus {
    uint64_t size = 0;
    double mtime = 0; // seconds with the same rounding as os.stat().st_mtime
    bool directory = false; // follows symbolic links
    bool regular = false; // lstat: a regular file itself
    bool symlink = false;
};
std::optional<FileStatus> file_status(const fs::path& path);
// The same through stat(), following symbolic links (Path.stat()/exists()).
std::optional<FileStatus> follow_status(const fs::path& path);
bool path_exists(const fs::path& path);
bool path_is_dir(const fs::path& path);

std::optional<std::string> read_file(const fs::path& path);
bool write_file(const fs::path& path, std::string_view contents, fs::perms mode = fs::perms::unknown);

} // namespace spotlight
