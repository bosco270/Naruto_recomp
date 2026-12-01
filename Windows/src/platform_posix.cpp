#ifndef _WIN32
#include "platform.hpp"

#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <random>
#include <thread>

extern char** environ;

namespace nnl {

fs::path pathFromUtf8(const std::string& text) { return fs::path(text); }
std::string pathToUtf8(const fs::path& path) { return path.string(); }

struct ReadOnlyFile::Impl {
    int fd = -1;
    struct stat info {};
};

static bool sameTime(const struct stat& a, const struct stat& b) {
#ifdef __APPLE__
    return a.st_mtimespec.tv_sec == b.st_mtimespec.tv_sec && a.st_mtimespec.tv_nsec == b.st_mtimespec.tv_nsec &&
           a.st_ctimespec.tv_sec == b.st_ctimespec.tv_sec && a.st_ctimespec.tv_nsec == b.st_ctimespec.tv_nsec;
#else
    return a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec &&
           a.st_ctim.tv_sec == b.st_ctim.tv_sec && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
#endif
}

ReadOnlyFile::ReadOnlyFile(const fs::path& path) : impl(new Impl), path_(path) {
    impl->fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    require(impl->fd >= 0, "Não foi possível abrir o arquivo ISO.");
    require(fstat(impl->fd, &impl->info) == 0 && S_ISREG(impl->info.st_mode), "Selecione um arquivo ISO regular.");
    size_ = uint64_t(impl->info.st_size > 0 ? impl->info.st_size : 0);
}
ReadOnlyFile::~ReadOnlyFile() {
    if (impl->fd >= 0) ::close(impl->fd);
}
size_t ReadOnlyFile::readAt(uint64_t offset, void* buffer, size_t count) {
    size_t done = 0;
    while (done < count) {
        ssize_t n = ::pread(impl->fd, static_cast<char*>(buffer) + done, count - done, off_t(offset + done));
        if (n < 0 && errno == EINTR) continue;
        require(n >= 0, "Não foi possível ler a ISO por completo.");
        if (n == 0) break;
        done += size_t(n);
    }
    return done;
}
bool ReadOnlyFile::unchangedSinceOpen() const {
    struct stat now {};
    return lstat(path_.c_str(), &now) == 0 && S_ISREG(now.st_mode) && now.st_dev == impl->info.st_dev &&
           now.st_ino == impl->info.st_ino && now.st_size == impl->info.st_size && sameTime(now, impl->info);
}

std::string readWholeFile(const fs::path& path, uint64_t maximum) {
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    require(fd >= 0, "Não foi possível ler " + path.filename().string() + ".");
    struct stat info {};
    bool ok = fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && uint64_t(info.st_size) <= maximum;
    std::string out(ok ? size_t(info.st_size) : 0, '\0');
    size_t done = 0;
    while (ok && done < out.size()) {
        ssize_t n = ::read(fd, out.data() + done, out.size() - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) ok = false; else done += size_t(n);
    }
    ::close(fd);
    require(ok, "Não foi possível ler " + path.filename().string() + ".");
    return out;
}

void writeFileAtomically(const fs::path& path, const std::string& data) {
    fs::path temporary = path;
    temporary += "." + randomHex(8) + ".tmp";
    int fd = ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    require(fd >= 0, "Não foi possível gravar o executável extraído.");
    size_t done = 0;
    bool ok = true;
    while (ok && done < data.size()) {
        ssize_t n = ::write(fd, data.data() + done, data.size() - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) ok = false; else done += size_t(n);
    }
    ok = ok && ::fsync(fd) == 0;
    ::close(fd);
    ok = ok && ::rename(temporary.c_str(), path.c_str()) == 0;
    if (!ok) ::unlink(temporary.c_str());
    require(ok, "Não foi possível gravar o executável extraído.");
}

fs::path supportRoot() {
    const char* home = getenv("HOME");
    require(home && *home, "Pasta de dados do usuário indisponível.");
#ifdef __APPLE__
    return fs::path(home) / "Library/Application Support/NarutoNativeLauncher";
#else
    const char* data = getenv("XDG_DATA_HOME");
    fs::path base = data && *data == '/' ? fs::path(data) : fs::path(home) / ".local/share";
    return base / "NarutoNativeLauncher";
#endif
}

std::map<std::string, std::string> minimalEnvironment() {
    static const char* allowed[] = {"HOME", "TMPDIR", "USER", "LOGNAME", "LANG", "LC_ALL", "LC_CTYPE",
                                    "__CF_USER_TEXT_ENCODING", "XDG_CACHE_HOME", "XDG_DATA_HOME",
                                    "XDG_RUNTIME_DIR", "DISPLAY", "WAYLAND_DISPLAY"};
    std::map<std::string, std::string> env;
    for (const char* name : allowed)
        if (const char* value = getenv(name)) env[name] = value;
    env["PATH"] = "/usr/bin:/bin:/usr/sbin:/sbin";
    return env;
}

InstanceLock::InstanceLock(const fs::path& path) {
    fs::create_directories(path.parent_path());
    int fd = ::open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) != 0) { ::close(fd); fd = -1; }
    require(fd >= 0, "Já existe um jogo aberto neste inicializador.");
    handle = fd;
}
InstanceLock::~InstanceLock() {
    if (handle >= 0) ::close(int(handle));
}

struct ChildProcess::Impl {
    pid_t pid = -1;
};

ChildProcess::ChildProcess(const fs::path& executable, const std::vector<std::string>& arguments,
                           const std::map<std::string, std::string>& environment,
                           const fs::path& workingDirectory, const fs::path& log)
    : impl(new Impl) {
    int out = ::open(log.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    require(out >= 0, "Não foi possível criar um log privado para esta sessão.");
    std::vector<std::string> argStorage{executable.string()};
    argStorage.insert(argStorage.end(), arguments.begin(), arguments.end());
    std::vector<std::string> envStorage;
    for (const auto& [k, v] : environment) envStorage.push_back(k + "=" + v);
    std::vector<char*> argv, envp;
    for (auto& a : argStorage) argv.push_back(a.data());
    for (auto& e : envStorage) envp.push_back(e.data());
    argv.push_back(nullptr);
    envp.push_back(nullptr);
    pid_t pid = fork();
    if (pid == 0) {
        int devnull = ::open("/dev/null", O_RDONLY);
        if (devnull >= 0) dup2(devnull, 0);
        dup2(out, 1);
        dup2(out, 2);
        if (chdir(workingDirectory.c_str()) != 0) _exit(126);
        execve(executable.c_str(), argv.data(), envp.data());
        _exit(127);
    }
    ::close(out);
    require(pid > 0, "Não foi possível iniciar o motor do jogo.");
    impl->pid = pid;
}
ChildProcess::~ChildProcess() {
    if (impl->pid > 0 && exitCode_ < 0 && !wait(0)) { terminate(); wait(-1); }
}
bool ChildProcess::wait(int milliseconds) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds < 0 ? 0 : milliseconds);
    for (;;) {
        int status = 0;
        pid_t r = waitpid(impl->pid, &status, milliseconds < 0 ? 0 : WNOHANG);
        if (r == impl->pid) {
            exitCode_ = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
            return true;
        }
        if (milliseconds >= 0 && std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}
void ChildProcess::terminate() {
    ::kill(impl->pid, SIGTERM);
    if (!wait(2000)) ::kill(impl->pid, SIGKILL);
}

std::string randomHex(size_t characters) {
    std::random_device device;
    static const char* digits = "0123456789ABCDEF";
    std::string out;
    while (out.size() < characters) out.push_back(digits[device() & 15]);
    return out;
}

std::string platformId() {
#if defined(__APPLE__)
    return "macos-arm64";
#elif defined(__aarch64__)
    return "linux-arm64";
#else
    return "linux-x64";
#endif
}

}  // namespace nnl
#endif
