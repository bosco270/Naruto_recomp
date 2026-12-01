#include "core.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>

#include "sha256.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif

namespace nnl {

namespace {

uint32_t le32(const std::string& d, size_t at) {
    return uint32_t(uint8_t(d[at])) | uint32_t(uint8_t(d[at + 1])) << 8 | uint32_t(uint8_t(d[at + 2])) << 16 |
           uint32_t(uint8_t(d[at + 3])) << 24;
}
uint32_t be32(const std::string& d, size_t at) {
    return uint32_t(uint8_t(d[at])) << 24 | uint32_t(uint8_t(d[at + 1])) << 16 | uint32_t(uint8_t(d[at + 2])) << 8 |
           uint32_t(uint8_t(d[at + 3]));
}
std::string trim(const std::string& s) {
    const char* space = " \t\r\n\v\f";
    size_t a = s.find_first_not_of(space);
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(space) - a + 1);
}
std::string upper(std::string s) {
    for (char& c : s)
        if (c >= 'a' && c <= 'z') c = char(c - 32);
    return s;
}
bool startsWith(const std::string& s, const std::string& prefix) { return s.compare(0, prefix.size(), prefix) == 0; }
std::vector<std::string> lines(const std::string& text) {
    std::vector<std::string> out{""};
    for (char c : text) {
        if (c == '\n' || c == '\r') out.emplace_back();
        else out.back() += c;
    }
    return out;
}
std::vector<std::string> split(const std::string& s, char separator) {
    std::vector<std::string> out{""};
    for (char c : s) {
        if (c == separator) out.emplace_back();
        else out.back() += c;
    }
    return out;
}
bool isSerial(const std::string& s) {  // ^[A-Z]{4}_[0-9]{3}\.[0-9]{2}$
    if (s.size() != 11) return false;
    for (int i = 0; i < 4; ++i) if (s[i] < 'A' || s[i] > 'Z') return false;
    if (s[4] != '_' || s[8] != '.') return false;
    for (int i : {5, 6, 7, 9, 10}) if (s[i] < '0' || s[i] > '9') return false;
    return true;
}
bool isProfileId(const std::string& s) {  // ^[a-z0-9-]+$
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
    });
}
bool isHex(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return isxdigit(static_cast<unsigned char>(c)); });
}
bool isFrameCounter(const std::string& s) {  // ^[0-9a-fA-F]+,[0-9a-fA-F]+$
    auto parts = split(s, ',');
    return parts.size() == 2 && isHex(parts[0]) && isHex(parts[1]);
}
}  // namespace

std::string sanitizeUtf8(const std::string& in) {
    std::string out;
    size_t i = 0;
    while (i < in.size()) {
        unsigned char c = static_cast<unsigned char>(in[i]);
        size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        bool ok = n && i + n <= in.size();
        for (size_t k = 1; ok && k < n; ++k) ok = (static_cast<unsigned char>(in[i + k]) & 0xC0) == 0x80;
        if (ok) { out.append(in, i, n); i += n; }
        else { out += "\xEF\xBF\xBD"; ++i; }
    }
    return out;
}

Json IsoEntry::toJson() const {
    Json j = Json::object();
    j.set("path", path);
    j.set("sector", sector);
    j.set("size", size);
    return j;
}

IsoReader::IsoReader(const fs::path& path) : file_(path) {
    uint64_t size = file_.size();
    require(size >= 17 * 2048 && size <= 16ull * 1024 * 1024 * 1024, "Tamanho de imagem ISO inválido.");
    std::string pvd(2048, '\0');
    pvd.resize(file_.readAt(16 * 2048, pvd.data(), 2048));
    static const char magic[7] = {1, 'C', 'D', '0', '0', '1', 1};
    require(pvd.size() == 2048 && std::memcmp(pvd.data(), magic, 7) == 0,
            "O arquivo não é uma ISO9660 de 2048 bytes por setor.");
    volume_ = sanitizeUtf8(trim(pvd.substr(40, 32)));
    require(le32(pvd, 80) == be32(pvd, 84), "A estrutura da ISO está inconsistente.");
    require(uint64_t(le32(pvd, 80)) * 2048 <= size, "A ISO está truncada.");
    require(le32(pvd, 158) == be32(pvd, 162) && le32(pvd, 166) == be32(pvd, 170), "Diretório raiz da ISO inválido.");
    walk(le32(pvd, 158), le32(pvd, 166), "", 0);
}

std::string IsoReader::fingerprint() {
    Sha256 hash;
    std::string buffer(4 * 1024 * 1024, '\0');
    uint64_t offset = 0;
    while (true) {
        size_t n = file_.readAt(offset, buffer.data(), buffer.size());
        if (n == 0) break;
        hash.update(buffer.data(), n);
        offset += n;
    }
    std::string digest = hash.hexDigest();
    require(offset == file_.size() && file_.unchangedSinceOpen(), "A ISO mudou durante a leitura. Tente novamente.");
    return digest;
}

std::string IsoReader::read(uint64_t offset, uint64_t count) {
    uint64_t size = file_.size();
    require(count <= 16ull * 1024 * 1024 && offset <= size && count <= size - offset, "Leitura fora dos limites da ISO.");
    std::string data(size_t(count), '\0');
    require(file_.readAt(offset, data.data(), data.size()) == data.size(), "Não foi possível ler a ISO por completo.");
    return data;
}

void IsoReader::walk(uint64_t sector, uint64_t length, const std::string& prefix, int depth) {
    require(depth <= 8 && length > 0 && length <= 4 * 1024 * 1024 && directories_.insert(sector).second,
            "Diretório inválido, repetido ou cíclico na ISO.");
    directoryBytes_ += length;
    require(directoryBytes_ <= 32 * 1024 * 1024, "Diretórios da ISO excedem o limite de leitura.");
    std::string data = read(sector * 2048, length);
    size_t offset = 0;
    uint64_t size = file_.size();
    while (offset < data.size()) {
        size_t n = uint8_t(data[offset]);
        if (n == 0) { offset = (offset / 2048 + 1) * 2048; continue; }
        ++recordCount_;
        require(recordCount_ <= 20000 && n >= 34 && n <= data.size() - offset && n <= 2048 - offset % 2048,
                "Registro de diretório ISO inválido ou excessivo.");
        std::string record = data.substr(offset, n);
        offset += n;
        size_t nameLength = uint8_t(record[32]);
        require(nameLength > 0 && nameLength <= n - 33, "Nome de arquivo ISO inválido.");
        std::string nameBytes = record.substr(33, nameLength);
        if (nameBytes == std::string(1, '\0') || nameBytes == std::string(1, '\1')) continue;
        require(std::all_of(nameBytes.begin(), nameBytes.end(), [](char c) { return c >= 32 && c < 127; }),
                "Nome de arquivo não suportado na ISO.");
        std::string name = upper(split(nameBytes, ';')[0]);
        require(!name.empty() && name != "." && name != ".." && name.find('/') == std::string::npos &&
                    name.find('\\') == std::string::npos,
                "Caminho inválido na ISO.");
        require(le32(record, 2) == be32(record, 6) && le32(record, 10) == be32(record, 14),
                "Registro ISO com tamanhos inconsistentes.");
        require(record[26] == 0 && record[27] == 0 && (uint8_t(record[25]) & 0x80) == 0,
                "Imagem ISO com arquivos fragmentados não suportada.");
        uint64_t lba = le32(record, 2), count = le32(record, 10);
        require(lba * 2048 <= size && count <= size - lba * 2048, "Arquivo excede o tamanho da ISO.");
        std::string path = prefix + name;
        require(entries_.size() < 10000 && !entries_.count(path), "Diretório ISO duplicado ou excessivamente grande.");
        if (uint8_t(record[25]) & 2) walk(lba, count, path + "/", depth + 1);
        else entries_[path] = IsoEntry{path, lba, count};
    }
}

std::string IsoReader::file(const std::string& path, uint64_t maximum) {
    auto it = entries_.find(path);
    require(it != entries_.end(), "Arquivo ausente na ISO: " + path);
    require(it->second.size <= maximum, "Arquivo da ISO excede o limite esperado: " + path);
    return read(it->second.sector * 2048, it->second.size);
}

Json GameInspection::toJson() const {
    Json j = Json::object();
    j.set("path", path);
    j.set("bytes", bytes);
    j.set("volume", volume);
    j.set("serial", serial);
    j.set("videoMode", videoMode);
    j.set("isoSHA256", isoSHA256);
    j.set("elfSHA256", elfSHA256);
    j.set("elfEntry", elfEntry.toJson());
    Json indicators = Json::array();
    for (const auto& i : modificationIndicators) indicators.push(i);
    j.set("modificationIndicators", indicators);
    return j;
}

GameInspection inspectIso(const fs::path& selected) {
    std::error_code ec;
    fs::path url = fs::canonical(selected, ec);
    if (ec) url = fs::absolute(selected).lexically_normal();
    IsoReader image(url);
    std::string config = image.file("SYSTEM.CNF", 4096);
    std::optional<std::string> bootLine;
    for (const auto& line : lines(config))
        if (startsWith(upper(trim(line)), "BOOT2")) { bootLine = line; break; }
    require(bootLine && bootLine->find('=') != std::string::npos, "SYSTEM.CNF não informa o jogo de PS2.");
    std::string boot = upper(trim(bootLine->substr(bootLine->find('=') + 1)));
    require(startsWith(boot, "CDROM0:\\"), "Caminho de inicialização de PS2 não suportado.");
    std::string serial = split(boot.substr(8), ';')[0];
    require(isSerial(serial), "Identificação de jogo inválida.");
    auto entry = image.entries().find(serial);
    require(entry != image.entries().end(), "Executável informado em SYSTEM.CNF não foi encontrado.");
    std::string elf = image.file(serial);
    static const char elfMagic[6] = {0x7f, 'E', 'L', 'F', 1, 1};
    require(elf.size() >= 52 && std::memcmp(elf.data(), elfMagic, 6) == 0, "Executável PS2 inválido.");
    require(elf[18] == 8 && elf[19] == 0 && le32(elf, 20) == 1, "O executável não é MIPS de PS2.");
    std::string mode = "AUTO";
    for (const auto& line : lines(config))
        if (startsWith(upper(trim(line)), "VMODE")) { mode = upper(trim(split(line, '=').back())); break; }
    GameInspection game;
    if (upper(image.volume()).find("PLUS") != std::string::npos) game.modificationIndicators.push_back("volume-plus");
    if (image.entries().count("PRG/TEXTBRA.BIN")) game.modificationIndicators.push_back("textbra");
    if (image.entries().count("PRG/MOD.BIN")) game.modificationIndicators.push_back("mod-module");
    game.isoSHA256 = image.fingerprint();
    game.path = pathToUtf8(url);
    game.bytes = image.size();
    game.volume = image.volume();
    game.serial = serial;
    game.videoMode = sanitizeUtf8(mode);
    game.elfSHA256 = sha256Hex(elf);
    game.elfEntry = entry->second;
    return game;
}

static std::string requiredString(const Json& object, const char* key) {
    return object[key].asString("Catálogo de versões inválido.");
}

EngineCatalog readCatalog(const fs::path& resources) {
    Json root = Json::parse(readWholeFile(resources / "engines.json", 1024 * 1024));
    EngineCatalog catalog;
    double schema = root["schema"].asNumber("Catálogo de versões inválido.");
    require(schema == 1, "Catálogo de versões incompatível.");
    catalog.schema = 1;
    for (const Json& p : root["profiles"].asArray("Catálogo de versões inválido.")) {
        EngineProfile profile;
        profile.id = requiredString(p, "id");
        profile.title = requiredString(p, "title");
        profile.scope = requiredString(p, "scope");
        profile.isoSHA256 = requiredString(p, "isoSHA256");
        profile.elfSHA256 = requiredString(p, "elfSHA256");
        profile.engine = requiredString(p, "engine");
        profile.engineSHA256 = requiredString(p, "engineSHA256");
        profile.videoMode = requiredString(p, "videoMode");
        profile.hotKernels = p["hotKernels"].asBool("Catálogo de versões inválido.");
        for (const auto& [path, hash] : p["libraries"].asObject("Catálogo de versões inválido."))
            profile.libraries[path] = hash.asString("Catálogo de versões inválido.");
        if (!p["platform"].isNull()) profile.platform = requiredString(p, "platform");
        if (!p["minimumMacOS"].isNull()) profile.minimumMacOS = requiredString(p, "minimumMacOS");
        if (!p["frameCounter"].isNull()) profile.frameCounter = requiredString(p, "frameCounter");
        catalog.profiles.push_back(profile);
    }
    return catalog;
}

const EngineProfile* matchedProfile(const GameInspection& game, const EngineCatalog& catalog) {
    for (const auto& p : catalog.profiles)
        if (p.isoSHA256 == game.isoSHA256 && p.elfSHA256 == game.elfSHA256) return &p;
    return nullptr;
}

const EngineProfile& supportedGame(const GameInspection& game, const EngineCatalog& catalog) {
    require(game.serial == "SLES_556.05",
            "Esta imagem é de outro jogo ou região. Selecione Ultimate Ninja 5 europeu (SLES-55605).");
    const EngineProfile* profile = matchedProfile(game, catalog);
    require(profile != nullptr,
            "Ultimate Ninja 5 europeu identificado. Esta edição ainda precisa de adaptação e validação do motor "
            "nativo. A execução não foi liberada para esta ISO.");
    require(profile->scope == "original-european" && profile->videoMode == "pal",
            "Este pacote precisa de um motor validado para a edição europeia PAL.");
    return *profile;
}

std::string fileSha256(const fs::path& path) {
    ReadOnlyFile file(path);
    Sha256 hash;
    std::string buffer(4 * 1024 * 1024, '\0');
    uint64_t offset = 0;
    while (size_t n = file.readAt(offset, buffer.data(), buffer.size())) {
        hash.update(buffer.data(), n);
        offset += n;
    }
    return hash.hexDigest();
}

fs::path resourceFile(const fs::path& resources, const std::string& relative) {
    fs::path rel = pathFromUtf8(relative);
    require(!rel.empty() && rel.is_relative() && !rel.has_root_name(), "Caminho inválido no pacote do inicializador.");
    std::error_code ec;
    fs::path root = fs::weakly_canonical(resources, ec);
    require(!ec, "Caminho inválido no pacote do inicializador.");
    fs::path result = fs::weakly_canonical(root / rel, ec);
    require(!ec, "Caminho inválido no pacote do inicializador.");
    std::string r = pathToUtf8(root), s = pathToUtf8(result);
    std::string separator = pathToUtf8(fs::path("/").make_preferred());
    require(startsWith(s, r + separator) && s.size() > r.size() + 1, "Caminho inválido no pacote do inicializador.");
    return result;
}

Json LaunchPlan::toJson() const {
    Json j = Json::object();
    j.set("executable", pathToUtf8(executable));
    Json args = Json::array();
    for (const auto& a : arguments) args.push(a);
    j.set("arguments", args);
    Json env = Json::object();
    for (const auto& [k, v] : environment) env.set(k, v);
    j.set("environment", env);
    j.set("workingDirectory", pathToUtf8(workingDirectory));
    j.set("log", pathToUtf8(log));
    j.set("profile", profile);
    return j;
}

LaunchPlan makePlan(const GameInspection& game, const EngineProfile& profile, const fs::path& resources,
                    const fs::path& directory, int scale, bool muted) {
    require(game.isoSHA256 == profile.isoSHA256 && game.elfSHA256 == profile.elfSHA256,
            "Esta ISO não corresponde ao motor selecionado.");
    require(scale >= 1 && scale <= 6, "Escolha resolução de 1× a 6×.");
    require(isProfileId(profile.id), "Perfil de jogo inválido.");
    // The recompiled engine is a native binary for one OS and CPU. A catalog
    // entry without "platform" is the macOS Apple Silicon engine.
    std::string target = profile.platform.empty() ? "macos-arm64" : profile.platform;
    require(target == platformId(), "Este motor foi gerado para " + target + " e não roda em " + platformId() +
                                        ". Gere o motor para este sistema.");
    fs::path engine = resourceFile(resources, profile.engine);
    require(fileSha256(engine) == profile.engineSHA256, "O motor do jogo foi alterado. Reinstale este pacote.");
    for (const auto& [path, expected] : profile.libraries)
        require(fileSha256(resourceFile(resources, path)) == expected, "Uma biblioteca do motor foi alterada.");
    fs::create_directories(directory);
    fs::path elfPath = directory / pathFromUtf8(game.serial);
    std::string data = IsoReader(pathFromUtf8(game.path)).file(game.serial);
    require(sha256Hex(data) == game.elfSHA256 && game.elfSHA256 == profile.elfSHA256,
            "O executável da ISO mudou. Selecione a imagem novamente.");
    std::error_code ec;
    bool exists = fs::is_regular_file(elfPath, ec);
    if (!exists || fileSha256(elfPath) != game.elfSHA256) writeFileAtomically(elfPath, data);
    auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch());
    fs::path log = directory / pathFromUtf8("session-" + std::to_string(now.count()) + "-" + randomHex(8) + ".log");

    auto env = minimalEnvironment();
    env["PS2_SCALE"] = std::to_string(scale);
    env["PS2_PACING"] = "original";
    // No PS2_GPU_LOW_POWER: on laptops it would pick the integrated GPU.
    env["PS2_VU_STREAM_KICK"] = "1";
    env["PS2_SPEED_LOG"] = "1";
    if (profile.hotKernels) env["PS2_VU_HOT_COMPILED"] = "1";
    if (profile.frameCounter) {
        require(isFrameCounter(*profile.frameCounter), "Contador de desempenho inválido.");
        env["PS2_GAME_FRAME_COUNTER"] = *profile.frameCounter;
    }
    if (muted) env["PS2_TEST_MUTE"] = "1";

    LaunchPlan plan;
    plan.executable = engine;
    plan.arguments = {pathToUtf8(elfPath), "--disc", game.path, "--pal", "--fullscreen", "--memcard",
                      pathToUtf8(directory / "memory-card.ps2"), "--misses",
                      pathToUtf8(directory / "missing-code.txt")};
    // Tela 16:9 (do NUN5-Recomp): com Resources/tela-16x9.txt o motor estica a imagem e o ajuste
    // de memoria do arquivo abre o campo de visao da camera do jogo.
    fs::path wide = resources / "tela-16x9.txt";
    if (fs::is_regular_file(wide, ec)) {
        plan.arguments.push_back("--widescreen");
        plan.arguments.push_back("--patches");
        plan.arguments.push_back(pathToUtf8(wide));
    }
    plan.environment = env;
    plan.workingDirectory = directory;
    plan.log = log;
    plan.profile = profile.id;
    return plan;
}

fs::path executableDirectory() {
#ifdef _WIN32
    std::wstring buffer(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, buffer.data(), DWORD(buffer.size()));
    buffer.resize(n);
    return fs::path(buffer).parent_path();
#elif defined(__APPLE__)
    char buffer[4096];
    uint32_t size = sizeof buffer;
    if (_NSGetExecutablePath(buffer, &size) == 0) return fs::canonical(buffer).parent_path();
    return fs::current_path();
#else
    std::error_code ec;
    fs::path self = fs::read_symlink("/proc/self/exe", ec);
    return ec ? fs::current_path() : self.parent_path();
#endif
}

}  // namespace nnl
