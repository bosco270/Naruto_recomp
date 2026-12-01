// Thin OS layer: files, paths, locks and child processes.
// Everything above this layer is identical on Windows, Linux and macOS.
#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace nnl {

namespace fs = std::filesystem;

struct LauncherError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
inline void require(bool condition, const std::string& text) {
    if (!condition) throw LauncherError(text);
}

// UTF-8 <-> native path. All strings inside the launcher are UTF-8.
fs::path pathFromUtf8(const std::string& text);
std::string pathToUtf8(const fs::path& path);

// Read-only handle to a regular file. Refuses links, devices and pipes, never
// blocks on a FIFO, and can verify that the path still names the same file.
class ReadOnlyFile {
public:
    explicit ReadOnlyFile(const fs::path& path);
    ~ReadOnlyFile();
    ReadOnlyFile(const ReadOnlyFile&) = delete;
    ReadOnlyFile& operator=(const ReadOnlyFile&) = delete;
    uint64_t size() const { return size_; }
    // Reads exactly `count` bytes or fewer at end of file.
    size_t readAt(uint64_t offset, void* buffer, size_t count);
    // True when `path` still names the file that was opened, unchanged.
    bool unchangedSinceOpen() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    fs::path path_;
    uint64_t size_ = 0;
};

std::string readWholeFile(const fs::path& path, uint64_t maximum);
void writeFileAtomically(const fs::path& path, const std::string& data);

// Per-user data folder: <launcher folder>\dados-usuario on Windows (never %APPDATA%),
// ~/Library/Application Support/NarutoNativeLauncher on macOS,
// $XDG_DATA_HOME/NarutoNativeLauncher on Linux.
fs::path supportRoot();

// Environment for the game: only OS essentials, never tool credentials.
std::map<std::string, std::string> minimalEnvironment();

// Exclusive, single-instance lock held while the game runs.
class InstanceLock {
public:
    explicit InstanceLock(const fs::path& path);  // throws if already held
    ~InstanceLock();
    InstanceLock(const InstanceLock&) = delete;
    InstanceLock& operator=(const InstanceLock&) = delete;
private:
    intptr_t handle = -1;
};

// Child process with stdout/stderr redirected to a freshly created private log.
// On Windows the child is placed in a job object, so it never outlives us.
class ChildProcess {
public:
    ChildProcess(const fs::path& executable, const std::vector<std::string>& arguments,
                 const std::map<std::string, std::string>& environment,
                 const fs::path& workingDirectory, const fs::path& log);
    ~ChildProcess();
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;
    // Waits up to `milliseconds` (negative = forever). Returns true if exited.
    bool wait(int milliseconds);
    void terminate();
    int exitCode() const { return exitCode_; }
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    int exitCode_ = -1;
};

std::string randomHex(size_t characters);
std::string platformId();  // "windows-x64", "windows-arm64", "linux-x64", "macos-arm64"

}  // namespace nnl
