// Command-line mode, compatible with the macOS launcher:
//   --inspect <iso>     edition metadata as JSON
//   --plan <iso>        extract the ELF and print the launch command as JSON
//   --smoke-test <iso>  run 600 fields hidden and muted, then report
//   --resources <dir>   catalog folder (default: <exe dir>/Resources)
//   --extract-game <iso> <dir> [--skip NAME.BIN]...
//                       write the executable and the CodeWarrior (MWo3) modules
//                       of PRG/ to <dir>, named <load address>_<NAME>.bin, as
//                       the recompiler expects. Files are rewritten only if changed.
#include "cli.hpp"

#include <cstdio>
#include <iostream>
#include <set>

#include "core.hpp"

namespace nnl {

fs::path resourceRoot(const std::vector<std::string>& args) {
    for (size_t i = 0; i + 1 < args.size(); ++i)
        if (args[i] == "--resources") return pathFromUtf8(args[i + 1]);
    return executableDirectory() / "Resources";
}

static bool sameContent(const fs::path& path, const std::string& data) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec) || fs::file_size(path, ec) != data.size()) return false;
    try { return readWholeFile(path, data.size()) == data; } catch (...) { return false; }
}

static void printJson(const Json& value);

static int extractGame(const std::vector<std::string>& args, size_t i) {
    require(i + 2 < args.size(), "Uso: --extract-game <iso> <pasta> [--skip NOME.BIN]...");
    std::set<std::string> skip;
    for (size_t k = 0; k + 1 < args.size(); ++k)
        if (args[k] == "--skip") {
            std::string name = args[k + 1];
            for (char& c : name) if (c >= 'a' && c <= 'z') c = char(c - 32);
            skip.insert(name);
        }
    GameInspection game = inspectIso(pathFromUtf8(args[i + 1]));
    fs::path out = pathFromUtf8(args[i + 2]);
    fs::create_directories(out);
    IsoReader image(pathFromUtf8(game.path));
    Json written = Json::array();
    auto save = [&](const std::string& name, const std::string& data) {
        fs::path target = out / pathFromUtf8(name);
        bool changed = !sameContent(target, data);
        if (changed) writeFileAtomically(target, data);
        Json item = Json::object();
        item.set("file", name);
        item.set("bytes", uint64_t(data.size()));
        item.set("changed", changed);
        written.push(item);
    };
    save(game.serial, image.file(game.serial));
    for (const auto& [path, entry] : image.entries()) {
        if (path.rfind("PRG/", 0) != 0 || path.find('/', 4) != std::string::npos) continue;
        std::string name = path.substr(4);
        if (skip.count(name)) continue;
        std::string data = image.file(path, 64ull * 1024 * 1024);
        if (data.size() < 64 || data.compare(0, 4, "MWo3") != 0) continue;
        uint32_t base = uint32_t(uint8_t(data[8])) | uint32_t(uint8_t(data[9])) << 8 |
                        uint32_t(uint8_t(data[10])) << 16 | uint32_t(uint8_t(data[11])) << 24;
        char prefix[16];
        std::snprintf(prefix, sizeof prefix, "%08X_", base);
        std::string stem = name.substr(0, name.rfind('.'));
        save(prefix + stem + ".bin", data);
    }
    Json result = Json::object();
    result.set("serial", game.serial);
    result.set("isoSHA256", game.isoSHA256);
    result.set("elfSHA256", game.elfSHA256);
    result.set("files", written);
    printJson(result);
    return 0;
}

static void printJson(const Json& value) {
    std::string text = value.dump() + "\n";
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fflush(stdout);
}

int runCli(const std::vector<std::string>& args, bool& handled) {
    handled = false;
    size_t i = 0;
    std::string mode;
    for (; i < args.size(); ++i)
        if (args[i] == "--inspect" || args[i] == "--plan" || args[i] == "--smoke-test" || args[i] == "--extract-game") {
            mode = args[i];
            break;
        }
    if (mode.empty() || i + 1 >= args.size()) return 0;
    handled = true;
    try {
        for (size_t k = 0; k < args.size(); ++k)
            if (args[k] == "--video-mode")
                require(k + 1 < args.size() && args[k + 1] == "pal", "O inicializador usa apenas a cadência PAL original.");
        if (mode == "--extract-game") return extractGame(args, i);
        fs::path resources = resourceRoot(args);
        GameInspection game = inspectIso(pathFromUtf8(args[i + 1]));
        EngineCatalog catalog = readCatalog(resources);
        if (mode == "--inspect") {
            const EngineProfile* match = matchedProfile(game, catalog);
            Json out = Json::object();
            out.set("inspection", game.toJson());
            if (match) out.set("matchedProfile", match->id);
            out.set("originalEuropeanValidated", match && match->scope == "original-european" && match->videoMode == "pal");
            printJson(out);
            return 0;
        }
        const EngineProfile& profile = supportedGame(game, catalog);
        bool test = mode == "--smoke-test";
        fs::path destination = test ? supportRoot() / "Tests" / pathFromUtf8(randomHex(32))
                                    : supportRoot() / "Games" / pathFromUtf8(profile.id);
        LaunchPlan plan = makePlan(game, profile, resources, destination, 1, true);
        if (!test) { printJson(plan.toJson()); return 0; }

        // Bounded smoke test: private save folder, hidden, muted, one process.
        InstanceLock lock(supportRoot() / "game.lock");
        auto arguments = plan.arguments;
        arguments.insert(arguments.end(), {"--frames", "600", "--press", "300:cross:2"});
        auto env = plan.environment;
        env["PS2_TEST_WINDOW_HIDDEN"] = "1";
        env["SDL_WINDOW_NO_ACTIVATION_WHEN_SHOWN"] = "1";
        ChildProcess child(plan.executable, arguments, env, plan.workingDirectory, plan.log);
        bool exited = child.wait(60000);
        bool timedOut = !exited;
        if (timedOut) { child.terminate(); child.wait(5000); }
        std::string text = readWholeFile(plan.log, 256ull * 1024 * 1024);
        bool complete = !timedOut && child.exitCode() == 0 && text.find("frame limit reached") != std::string::npos;
        Json out = Json::object();
        out.set("complete", complete);
        out.set("timedOut", timedOut);
        out.set("exitCode", child.exitCode());
        out.set("log", pathToUtf8(plan.log));
        printJson(out);
        return complete ? 0 : 1;
    } catch (const std::exception& error) {
        std::string text = std::string(error.what()) + "\n";
        std::fwrite(text.data(), 1, text.size(), stderr);
        return 1;
    }
}

}  // namespace nnl
