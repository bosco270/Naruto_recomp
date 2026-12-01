#ifdef _WIN32
#include "platform.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>

#include <algorithm>
#include <cstring>

namespace nnl {

std::wstring widen(const std::string& text) {
    if (text.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), int(text.size()), nullptr, 0);
    require(n > 0, "Texto UTF-8 inválido.");
    std::wstring out(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), int(text.size()), out.data(), n);
    return out;
}
std::string narrow(const std::wstring& text) {
    if (text.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), out.data(), n, nullptr, nullptr);
    return out;
}

fs::path pathFromUtf8(const std::string& text) { return fs::path(widen(text)); }
std::string pathToUtf8(const fs::path& path) { return narrow(path.wstring()); }

struct ReadOnlyFile::Impl {
    HANDLE handle = INVALID_HANDLE_VALUE;
    BY_HANDLE_FILE_INFORMATION info{};
    FILE_BASIC_INFO basic{};
};

static bool identify(HANDLE h, BY_HANDLE_FILE_INFORMATION& info, FILE_BASIC_INFO& basic) {
    return GetFileInformationByHandle(h, &info) &&
           GetFileInformationByHandleEx(h, FileBasicInfo, &basic, sizeof basic);
}

static HANDLE openNoFollow(const fs::path& path, DWORD share) {
    // FILE_FLAG_OPEN_REPARSE_POINT opens a symlink/junction itself instead of
    // its target, so the attribute check below can reject it (like O_NOFOLLOW).
    return CreateFileW(path.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN,
                       nullptr);
}

ReadOnlyFile::ReadOnlyFile(const fs::path& path) : impl(new Impl), path_(path) {
    // Deny writers while the image is open: stronger than the macOS check alone.
    impl->handle = openNoFollow(path, FILE_SHARE_READ);
    if (impl->handle == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        require(error != ERROR_SHARING_VIOLATION,
                "A ISO está aberta para escrita por outro programa. Feche-o e tente novamente.");
        throw LauncherError("Não foi possível abrir o arquivo ISO.");
    }
    require(GetFileType(impl->handle) == FILE_TYPE_DISK && identify(impl->handle, impl->info, impl->basic) &&
                !(impl->info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT |
                                                 FILE_ATTRIBUTE_DEVICE)),
            "Selecione um arquivo ISO regular.");
    size_ = (uint64_t(impl->info.nFileSizeHigh) << 32) | impl->info.nFileSizeLow;
}
ReadOnlyFile::~ReadOnlyFile() {
    if (impl->handle != INVALID_HANDLE_VALUE) CloseHandle(impl->handle);
}
size_t ReadOnlyFile::readAt(uint64_t offset, void* buffer, size_t count) {
    size_t done = 0;
    while (done < count) {
        OVERLAPPED at{};
        uint64_t position = offset + done;
        at.Offset = DWORD(position);
        at.OffsetHigh = DWORD(position >> 32);
        DWORD want = DWORD(std::min<size_t>(count - done, 1u << 30)), got = 0;
        if (!ReadFile(impl->handle, static_cast<char*>(buffer) + done, want, &got, &at)) {
            if (GetLastError() == ERROR_HANDLE_EOF) break;
            throw LauncherError("Não foi possível ler a ISO por completo.");
        }
        if (got == 0) break;
        done += got;
    }
    return done;
}
bool ReadOnlyFile::unchangedSinceOpen() const {
    HANDLE again = openNoFollow(path_, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE);
    if (again == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION info{};
    FILE_BASIC_INFO basic{};
    bool ok = identify(again, info, basic);
    CloseHandle(again);
    return ok && !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
           info.dwVolumeSerialNumber == impl->info.dwVolumeSerialNumber &&
           info.nFileIndexHigh == impl->info.nFileIndexHigh && info.nFileIndexLow == impl->info.nFileIndexLow &&
           info.nFileSizeHigh == impl->info.nFileSizeHigh && info.nFileSizeLow == impl->info.nFileSizeLow &&
           basic.LastWriteTime.QuadPart == impl->basic.LastWriteTime.QuadPart &&
           basic.ChangeTime.QuadPart == impl->basic.ChangeTime.QuadPart;
}

std::string readWholeFile(const fs::path& path, uint64_t maximum) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    require(h != INVALID_HANDLE_VALUE, "Não foi possível ler " + pathToUtf8(path.filename()) + ".");
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(h, &size) && uint64_t(size.QuadPart) <= maximum;
    std::string out(ok ? size_t(size.QuadPart) : 0, '\0');
    DWORD got = 0;
    ok = ok && (out.empty() || (ReadFile(h, out.data(), DWORD(out.size()), &got, nullptr) && got == out.size()));
    CloseHandle(h);
    require(ok, "Não foi possível ler " + pathToUtf8(path.filename()) + ".");
    return out;
}

void writeFileAtomically(const fs::path& path, const std::string& data) {
    fs::path temporary = path;
    temporary += L"." + widen(randomHex(8)) + L".tmp";
    HANDLE h = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    require(h != INVALID_HANDLE_VALUE, "Não foi possível gravar o executável extraído.");
    DWORD wrote = 0;
    bool ok = WriteFile(h, data.data(), DWORD(data.size()), &wrote, nullptr) && wrote == data.size() &&
              FlushFileBuffers(h);
    CloseHandle(h);
    ok = ok && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok) DeleteFileW(temporary.c_str());
    require(ok, "Não foi possível gravar o executável extraído.");
}

fs::path supportRoot() {
    // Everything the launcher writes (saves, logs, the instance lock, temporary
    // files) stays next to the launcher, on the drive the project lives on.
    // Never %APPDATA%: the system drive may be full or off limits.
    std::wstring buffer(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, buffer.data(), DWORD(buffer.size()));
    require(n > 0 && n < buffer.size(), "Não foi possível localizar o inicializador.");
    buffer.resize(n);
    fs::path root = fs::path(buffer).parent_path() / L"dados-usuario";
    fs::create_directories(root);
    return root;
}

std::map<std::string, std::string> minimalEnvironment() {
    // Windows needs a handful of variables for DLL loading, sockets used by
    // the C runtime and temporary files. Nothing else is passed through.
    static const char* allowed[] = {"SYSTEMROOT", "WINDIR", "SYSTEMDRIVE", "TEMP", "TMP", "USERPROFILE",
                                    "APPDATA", "LOCALAPPDATA", "USERNAME", "HOMEDRIVE", "HOMEPATH",
                                    "PROCESSOR_ARCHITECTURE", "NUMBER_OF_PROCESSORS", "OS"};
    std::map<std::string, std::string> env;
    for (const char* name : allowed) {
        std::wstring key = widen(name);
        DWORD n = GetEnvironmentVariableW(key.c_str(), nullptr, 0);
        if (!n) continue;
        std::wstring value(n, L'\0');
        n = GetEnvironmentVariableW(key.c_str(), value.data(), n);
        value.resize(n);
        env[name] = narrow(value);
    }
    std::string root = env.count("SYSTEMROOT") ? env["SYSTEMROOT"] : "C:\\Windows";
    env["PATH"] = root + "\\System32;" + root;
    // Temporary files of the game go next to the launcher too, not to C:.
    fs::path temp = supportRoot() / L"tmp";
    fs::create_directories(temp);
    env["TEMP"] = env["TMP"] = narrow(temp.wstring());
    return env;
}

InstanceLock::InstanceLock(const fs::path& path) {
    fs::create_directories(path.parent_path());
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    require(h != INVALID_HANDLE_VALUE, "Já existe um jogo aberto neste inicializador.");
    handle = reinterpret_cast<intptr_t>(h);
}
InstanceLock::~InstanceLock() {
    if (handle != -1) CloseHandle(reinterpret_cast<HANDLE>(handle));
}

// Quote one argument following the rules of CommandLineToArgvW / the CRT.
static std::wstring quoteArgument(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) return arg;
    std::wstring out = L"\"";
    for (size_t i = 0;; ++i) {
        size_t slashes = 0;
        while (i < arg.size() && arg[i] == L'\\') { ++i; ++slashes; }
        if (i == arg.size()) { out.append(slashes * 2, L'\\'); break; }
        if (arg[i] == L'"') { out.append(slashes * 2 + 1, L'\\'); out.push_back(L'"'); }
        else { out.append(slashes, L'\\'); out.push_back(arg[i]); }
    }
    out.push_back(L'"');
    return out;
}

struct ChildProcess::Impl {
    HANDLE process = nullptr;
    HANDLE job = nullptr;
};

ChildProcess::ChildProcess(const fs::path& executable, const std::vector<std::string>& arguments,
                           const std::map<std::string, std::string>& environment,
                           const fs::path& workingDirectory, const fs::path& log)
    : impl(new Impl) {
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    // CREATE_NEW is the equivalent of O_CREAT|O_EXCL: never reuse a log file.
    HANDLE out = CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_NEW,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    require(out != INVALID_HANDLE_VALUE, "Não foi possível criar um log privado para esta sessão.");

    std::wstring commandLine = quoteArgument(executable.wstring());
    for (const auto& arg : arguments) commandLine += L" " + quoteArgument(widen(arg));

    // Environment block: sorted, case-insensitive, double-NUL terminated.
    std::vector<std::wstring> entries;
    for (const auto& [key, value] : environment) entries.push_back(widen(key) + L"=" + widen(value));
    std::sort(entries.begin(), entries.end(), [](const std::wstring& a, const std::wstring& b) {
        return _wcsicmp(a.c_str(), b.c_str()) < 0;
    });
    std::wstring block;
    for (const auto& entry : entries) { block += entry; block.push_back(L'\0'); }
    block.push_back(L'\0');

    // Only the log handle is inherited, nothing else from the launcher.
    SIZE_T attributeSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeSize);
    std::vector<unsigned char> attributeStorage(attributeSize);
    auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeStorage.data());
    HANDLE inherited[1] = {out};
    bool ok = InitializeProcThreadAttributeList(attributes, 1, 0, &attributeSize) &&
              UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                                        sizeof inherited, nullptr, nullptr);

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof startup;
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = nullptr;
    startup.StartupInfo.hStdOutput = out;
    startup.StartupInfo.hStdError = out;
    startup.lpAttributeList = attributes;
    PROCESS_INFORMATION info{};

    impl->job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (impl->job) SetInformationJobObject(impl->job, JobObjectExtendedLimitInformation, &limits, sizeof limits);

    std::wstring directory = workingDirectory.wstring();
    ok = ok && CreateProcessW(executable.c_str(), commandLine.data(), nullptr, nullptr, TRUE,
                              CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED |
                                  CREATE_NO_WINDOW,
                              block.data(), directory.c_str(), &startup.StartupInfo, &info);
    DeleteProcThreadAttributeList(attributes);
    CloseHandle(out);
    require(ok, "Não foi possível iniciar o motor do jogo.");
    if (impl->job) AssignProcessToJobObject(impl->job, info.hProcess);
    ResumeThread(info.hThread);
    CloseHandle(info.hThread);
    impl->process = info.hProcess;
}
ChildProcess::~ChildProcess() {
    if (impl->process) CloseHandle(impl->process);
    if (impl->job) CloseHandle(impl->job);  // kills anything still running
}
bool ChildProcess::wait(int milliseconds) {
    DWORD r = WaitForSingleObject(impl->process, milliseconds < 0 ? INFINITE : DWORD(milliseconds));
    if (r != WAIT_OBJECT_0) return false;
    DWORD code = 0;
    GetExitCodeProcess(impl->process, &code);
    exitCode_ = int(code);
    return true;
}
void ChildProcess::terminate() {
    if (impl->job) TerminateJobObject(impl->job, 1);
    else TerminateProcess(impl->process, 1);
}

std::string randomHex(size_t characters) {
    std::string bytes((characters + 1) / 2, '\0');
    BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(bytes.data()), ULONG(bytes.size()),
                    BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    static const char* digits = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : bytes) { out.push_back(digits[c >> 4]); out.push_back(digits[c & 15]); }
    out.resize(characters);
    return out;
}

std::string platformId() {
#if defined(_M_ARM64) || defined(__aarch64__)
    return "windows-arm64";
#else
    return "windows-x64";
#endif
}

}  // namespace nnl
#endif
