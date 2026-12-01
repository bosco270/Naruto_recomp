// Portable launcher core: ISO9660 reader, edition identity, engine catalog and
// launch plan. Behaviour mirrors Sources/Core.swift; messages are identical.
#pragma once
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "json.hpp"
#include "platform.hpp"

namespace nnl {

struct IsoEntry {
    std::string path;
    uint64_t sector = 0;
    uint64_t size = 0;
    Json toJson() const;
};

class IsoReader {
public:
    explicit IsoReader(const fs::path& path);
    std::string fingerprint();  // SHA-256 of the whole image, identity-checked
    std::string read(uint64_t offset, uint64_t count);
    std::string file(const std::string& path, uint64_t maximum = 16ull * 1024 * 1024);
    const std::map<std::string, IsoEntry>& entries() const { return entries_; }
    uint64_t size() const { return file_.size(); }
    const std::string& volume() const { return volume_; }

private:
    void walk(uint64_t sector, uint64_t length, const std::string& prefix, int depth);
    ReadOnlyFile file_;
    std::string volume_;
    std::set<uint64_t> directories_;
    uint64_t directoryBytes_ = 0;
    int recordCount_ = 0;
    std::map<std::string, IsoEntry> entries_;
};

struct GameInspection {
    std::string path;  // UTF-8
    uint64_t bytes = 0;
    std::string volume, serial, videoMode, isoSHA256, elfSHA256;
    IsoEntry elfEntry;
    std::vector<std::string> modificationIndicators;
    Json toJson() const;
};

GameInspection inspectIso(const fs::path& selected);

struct EngineProfile {
    std::string id, title, scope, isoSHA256, elfSHA256, engine, engineSHA256, videoMode;
    std::map<std::string, std::string> libraries;
    std::string platform;       // e.g. "windows-x64"; empty means the macOS engine
    std::string minimumMacOS;   // kept for catalogs written by the macOS build
    bool hotKernels = false;
    std::optional<std::string> frameCounter;
};

struct EngineCatalog {
    int schema = 0;
    std::vector<EngineProfile> profiles;
};

EngineCatalog readCatalog(const fs::path& resources);
const EngineProfile* matchedProfile(const GameInspection& game, const EngineCatalog& catalog);
const EngineProfile& supportedGame(const GameInspection& game, const EngineCatalog& catalog);

struct LaunchPlan {
    fs::path executable;
    std::vector<std::string> arguments;
    std::map<std::string, std::string> environment;
    fs::path workingDirectory, log;
    std::string profile;
    Json toJson() const;
};

LaunchPlan makePlan(const GameInspection& game, const EngineProfile& profile, const fs::path& resources,
                    const fs::path& directory, int scale, bool muted);

std::string fileSha256(const fs::path& path);
fs::path resourceFile(const fs::path& resources, const std::string& relative);
fs::path executableDirectory();
std::string sanitizeUtf8(const std::string& bytes);

}  // namespace nnl
