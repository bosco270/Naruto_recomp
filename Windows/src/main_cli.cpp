// Console entry point (NarutoLauncherCli.exe on Windows).
#include <cstdio>
#include <string>
#include <vector>

#include "cli.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
std::string narrowArg(const wchar_t* text) {
    int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    std::string out(size_t(n > 0 ? n - 1 : 0), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), n, nullptr, nullptr);
    return out;
}
#endif

int main(int argc, char** argv) {
    std::vector<std::string> args;
#ifdef _WIN32
    (void)argc; (void)argv;
    SetConsoleOutputCP(CP_UTF8);
    int count = 0;
    wchar_t** wide = CommandLineToArgvW(GetCommandLineW(), &count);
    for (int i = 1; i < count; ++i) args.push_back(narrowArg(wide[i]));
    LocalFree(wide);
#else
    for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);
#endif
    bool handled = false;
    int code = nnl::runCli(args, handled);
    if (!handled) {
        std::fputs("Uso: NarutoLauncherCli --inspect|--plan|--smoke-test <iso> [--resources <pasta>]\n", stderr);
        return 2;
    }
    return code;
}
