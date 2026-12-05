#include "mods.hpp"

#include "ps2/cpu.hpp"

#include "ps2/disc.hpp"
#include "ps2/memory.hpp"
#include "ps2/system.hpp"
#include "watch.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include <memory>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

namespace ps2::mods {
namespace {

constexpr std::uint32_t kEntry = 48;      // bytes per entry of a CVM folder table
constexpr std::uint32_t kNameAt = 14;     // name offset inside an entry
constexpr std::uint32_t kNameLen = 34;
constexpr std::uint32_t kVolumeStart = 3; // a file at volume sector s starts at CVM sector s + 3
// Areas for the mods: Master Mode scenes, never read in battle mode (largest first). A mod
// file has to fit whole in one of them.
constexpr const char *kDonors[] = {"PPT2260_ST00.CCS", "PPT2265_ST00.CCS", "PPT2205_2M01.CCS", "PPT2285_ST00.CCS",
                                   "PPT3240_ST00.CCS"};

struct Mod {
    std::string name;      // upper case, as in the tables
    std::string template_; // existing file it joins: same name with the model character's code
    std::vector<std::uint8_t> data;
    std::uint32_t lba = 0;  // volume sector
    bool placed = false, announced = false;
    bool sized = false;     // entered in the game's list of unpacked sizes (gzlist)
    bool scene = false;     // ultimate scene "Dnn_..": its template comes from the numbers
    std::atomic<bool> read{false};
    // reload while the game runs (painel F1): the file it came from, and what it replaced
    std::filesystem::path path;
    std::filesystem::file_time_type when{};
    std::uintmax_t bytes = 0;
    bool retired = false;                  // a newer copy took its place (still served: a read may be under way)
    bool orig = false;                     // original folder entry known (to put back if the file goes away)
    std::uint32_t orig_size = 0, orig_lba = 0;
    std::uint32_t gz_node = 0, gz_orig = 0; // the gzlist node it sized and the size it had
};

std::vector<std::unique_ptr<Mod>> g_mods;
std::mutex g_mods_mx;  // serve() may run on the disc thread while a reload adds a copy
std::vector<std::pair<std::string, std::string>> g_codes;  // personagens.txt (new code, template code)
// Past the end of the disc image: room for the files that do not fit in the Master Mode areas
// and for every reloaded copy (the overlay answers those sectors; see disc::read).
std::uint32_t g_virtual_abs = 0;  // first disc sector of that room (0 = not set yet)
std::uint32_t g_virtual_next = 0; // next free volume sector there
// DATA.CVM is made that much longer at start (the game takes its size once, at boot, and does
// not read past it): 256 MB of room for files and reloaded copies
constexpr std::uint32_t kVirtualRoom = 0x20000;
std::atomic<bool> g_reload{false};
bool g_placed = false;  // place_mods ran (the Master Mode areas were found)
// files that left the folder: entries to put back, gzlist sizes to put back
struct Restore { std::string name; std::uint32_t size, lba, gz_node, gz_size; };
std::vector<Restore> g_restore;
bool g_started = false, g_on = false;
std::uint32_t g_cvm = 0;  // disc sector of DATA/DATA.CVM
std::atomic<std::uint32_t> g_first{0}, g_end{0};  // disc sectors spanned by the mods' areas
std::vector<std::uint32_t> g_tables;
std::uint64_t g_frame = 0;
std::vector<std::string> g_new_codes;   // characters the mods bring (first code of each personagens.txt line)
std::vector<std::uint32_t> g_new_ids;   // their ids in the game's code table, once found
std::vector<std::string> g_tpl_codes;   // the character each one is built on (second code of the line)
std::vector<std::uint32_t> g_tpl_ids;
bool g_ids_done = false;
// jutsus.txt: "kks 16 143" = the character's two jutsu slots, as indices of the game's table of
// jutsu files (0x5AC2E0; two per character: 2*id is its cha0, 2*id+1 its cha1). Without a
// line, a new character gets its own two. Any character's index works: the Customize Jutsu
// screen does the same (Kakashi Shippuden with Itachi's Fireball = 140 and 143).
std::map<std::string, std::pair<std::uint32_t, std::uint32_t>> g_jutsus;
// itens.txt: "irk 15" = the character's own throwing item, the infinite one on L2 in battle
// (mods\lista-itens.txt lists them). Without a line, the template's item.
std::map<std::string, std::uint32_t> g_items;
// Sound banks of new characters: mods\<code>.som, an "IECS" bank (header and data) as in
// DATA\SNDDATA.BIN. The game keeps per character (offset in SNDDATA.BIN, header size, data size)
// in the table 0x4156B0 and the sound processor reads the bank from the disc at that offset.
// The banks are served past the end of the disc image, and the offset points there.
struct Bank {
    std::string code;
    std::vector<std::uint8_t> data;
    std::uint32_t lba = 0, head = 0, body = 0;
};
std::vector<Bank> g_banks;
std::uint32_t g_snd_lba = 0;
constexpr std::uint32_t kSoundTable = 0x4156B0;
// personagens.txt, third word "aceita": where the template's code checks that its owner is
// the template (by number), the new character passes too (see on_probe).
std::set<std::string> g_accepts;
// personagens.txt, a number among the words: the character's number, for one whose code in
// the game's table is the template's own (files with the template's internal names).
std::map<std::string, std::uint32_t> g_fixed_ids;
// personagens.txt, word "sem-cena": the character's ultimate has no scene, so it does not get
// the template's cut-in byte (see cutin_flags); otherwise the fight would wait for a
// cutin/1<code>cutin.ccs it does not have (the Iruka of the custom: "Chakra Release" only).
std::set<std::string> g_no_scene;

// PS2_MODS_LOG=1: names every file of the loaded folders the game reads, once each,
// to learn what a character needs. Off by default; nothing of it runs then.
bool g_log = false;
std::mutex g_log_mu;
std::map<std::uint32_t, std::pair<std::uint32_t, std::string>> g_files;  // first disc sector -> (end, name)
std::set<std::uint32_t> g_logged;
std::uint32_t g_unknown_next = 0, g_unknown_lines = 0;
std::atomic<std::uint32_t> g_frame_now{0};

std::uint32_t rd32(std::uint32_t a) {
    std::uint32_t v;
    std::memcpy(&v, g_ram + a, 4);
    return v;
}
void wr32(std::uint32_t a, std::uint32_t v) { std::memcpy(g_ram + a, &v, 4); }

std::string entry_name(std::uint32_t e) {
    const char *p = reinterpret_cast<const char *>(g_ram + e + kNameAt);
    return std::string(p, strnlen(p, kNameLen));
}

bool name_is(std::uint32_t e, const std::string &name) {
    const char *p = reinterpret_cast<const char *>(g_ram + e + kNameAt);
    return std::memcmp(p, name.data(), name.size()) == 0 && p[name.size()] == 0;
}



// A folder table: "VOL" and 8 zero bytes, then the entries "." and "..".
bool is_table(std::uint32_t t) {
    if (t < 64 || t + 2 * kEntry > kRamSize) return false;
    if (std::memcmp(g_ram + t - 12, "VOL\0\0\0\0\0\0\0\0\0", 12) != 0) return false;
    return g_ram[t + 12] == 2 && std::memcmp(g_ram + t + kNameAt, ".\0", 2) == 0 && g_ram[t + kEntry + 12] == 2 &&
           std::memcmp(g_ram + t + kEntry + kNameAt, "..\0", 3) == 0;
}

void find_tables() {
    g_tables.clear();
    const std::uint8_t *base = g_ram;
    const std::uint8_t *p = base, *end = base + kRamSize - 64;
    static const char kVol[] = "VOL\0\0\0\0\0\0\0\0\0";
    while (p < end) {
        p = static_cast<const std::uint8_t *>(std::memchr(p, 'V', static_cast<std::size_t>(end - p)));
        if (!p) break;
        if (std::memcmp(p, kVol, 12) == 0) {
            const std::uint32_t t = static_cast<std::uint32_t>(p - base) + 12;
            if (is_table(t)) g_tables.push_back(t);
        }
        ++p;
    }
}

void index_files() {
    std::map<std::uint32_t, std::pair<std::uint32_t, std::string>> files;
    for (std::uint32_t t : g_tables) {
        const std::uint32_t count = rd32(t - 24);
        if (count > 4096) continue;
        for (std::uint32_t i = 2; i < count; ++i) {
            const std::uint32_t e = t + i * kEntry;
            const std::uint32_t size = rd32(e), lba = rd32(e + 8);
            if (!size) continue;
            const std::uint32_t first = g_cvm + lba + kVolumeStart;
            files[first] = {first + (size + disc::kSector - 1) / disc::kSector, entry_name(e)};
        }
    }
    const std::lock_guard<std::mutex> lock(g_log_mu);
    g_files.swap(files);
}

void note_read(std::uint32_t sector) {
    const std::lock_guard<std::mutex> lock(g_log_mu);
    auto it = g_files.upper_bound(sector);
    if (it != g_files.begin() && sector < (--it)->second.first) {
        if (g_logged.insert(it->first).second)
            std::fprintf(stderr, "[leitura] quadro %u: %s\n", g_frame_now.load(std::memory_order_relaxed), it->second.second.c_str());
        return;
    }
    if (sector != g_unknown_next && g_unknown_lines < 300) {
        ++g_unknown_lines;
        std::fprintf(stderr, "[leitura] quadro %u: setor %u (fora das pastas carregadas)\n", g_frame_now.load(std::memory_order_relaxed), sector);
    }
    g_unknown_next = sector + 1;
}

// The donor file gives the sectors the mods are served from.
// The game names every character id in a pointer table (id -> "nrt", "ssk", ...).
constexpr std::uint32_t kCodeTable = 0x419550;
constexpr std::uint32_t kCodeCount = 96;
// Save data: *(gp - 0x1F0) is the save object, its word +4 the save block; one byte per
// character id at +0x908, bit 0 = unlocked (the game writes 3 for an unlocked one).
constexpr std::uint32_t kSaveObject = 0x617EF0 - 0x1F0;
constexpr std::uint32_t kUnlockAt = 0x908;
constexpr std::uint32_t kJutsuBits = 0x38, kJutsuBytes = 24, kJutsuChars = 94;
std::set<std::uint32_t> g_jutsu_logged;
constexpr std::uint32_t kRam = 64u << 20;  // with the engine's extra memory (memory.hpp)

bool in_ram(std::uint32_t a, std::uint32_t n) { a &= 0x1FFFFFFFu; return a < kRam && n <= kRam - a; }

std::uint32_t id_of(const std::string &code) {
    for (std::uint32_t id = 1; id < kCodeCount; ++id) {
        const std::uint32_t p = rd32(kCodeTable + 4 * id) & 0x1FFFFFFFu;
        if (!in_ram(p, 4)) continue;
        const char *c = reinterpret_cast<const char *>(g_ram + p);
        bool same = c[3] == 0;
        for (int k = 0; k < 3 && same; ++k) same = std::toupper(static_cast<unsigned char>(c[k])) == code[k];
        if (same) return id;
    }
    return 0;
}

void find_ids() {
    g_new_ids.clear();
    g_tpl_ids.clear();
    for (std::size_t i = 0; i < g_new_codes.size(); ++i) {
        const auto fixed = g_fixed_ids.find(g_new_codes[i]);
        const std::uint32_t id = fixed != g_fixed_ids.end() ? fixed->second : id_of(g_new_codes[i]), tpl = id_of(g_tpl_codes[i]);
        if (!id || !tpl) continue;
        g_new_ids.push_back(id);
        g_tpl_ids.push_back(tpl);
    }
    // the table is in the game's data, there from the first frames; give up after ~10 s
    g_ids_done = g_new_ids.size() == g_new_codes.size() || g_frame > 500;
    if (g_ids_done)
        for (std::size_t i = 0; i < g_new_ids.size(); ++i)
            std::fprintf(stderr, "[mods] personagem novo numero %u (feito sobre o %u)\n", g_new_ids[i], g_tpl_ids[i]);
}

// Fighter entity. The game creates each fighter from a table (0x5AC8C0, 8 bytes per character:
// the function that builds it, and the character's data block). The block starts with the
// character number (names like "OBJ_1%s00t0 body" are built from its code) and the name of
// its animation file (+8). The Kakashi Shippuden builder (0x2D0350) does not take the block
// from the table: it reads a fixed record (0x5326A0) that points at the block, and copies the
// block's start into the fighter. So a new character made on it gets a block of its own (a
// copy, number and animation file changed), and while the builder runs for that character
// the record points at the copy (a probe at the builder's entry: the battle module calls the
// builder with the character number in s1, which the builder keeps until it saves it).
// The copy lives in the bytes of the function at 0x1FE500 (the list of characters missing
// from this game): its code runs translated, so those bytes are never executed or read, and
// nothing calls it through a pointer. Room for one character.
constexpr std::uint32_t kFighterTable = 0x5AC8C0;
constexpr std::uint32_t kFighterBlock = 0xE0;
constexpr std::uint32_t kCloneArea = 0x1FE500;    // 0x100 bytes up to the next function
constexpr std::uint32_t kAnimNames = 0x418170;    // per character: its 2xxxbod1.ccs name
// Characters a new one can be built on. Their builders do not take the block from the table:
// the constructor reads a fixed record that points at it, so while it runs for a new
// character the record points at the new block (probe at the constructor's entry; the battle
// module calls the builder with the character number in s1, untouched until then).
struct Template { std::uint32_t id, ctor, record; };
constexpr Template kTemplates[] = {
    {70, 0x2D0350, 0x5326A0},  // Kakashi Shippuden
    {57, 0x29F530, 0x4E9410},  // Naruto Shippuden
};
std::uint32_t g_tpl_block = 0;  // first new character's template block (copy path)
std::uint32_t g_new_block = 0;  // first new character's block (copy path)
std::map<std::uint32_t, std::uint32_t> g_new_blocks;  // new character -> its block

// Ported fighter data (mods\<code>.lutador): a character's fighter block and the tables it
// points to, taken from another game of the series and already relocated for this one.
// Header "LUTA", version 1, load address, size, block address, character number; then the
// bytes. Version 2 adds the address of the function that builds the fighter: the character
// brings its own code too (kit-mods\portar_codigo.py), translated for this game and placed
// in the same bytes; the translator knows it as a code window (dados-locais\<addr>_<name>.bin). They go into the engine's extra memory
// (0x2000000..0x3FFFFFF, memory.hpp), past the game's 32 MB: the game never uses it, so nothing
// has to be taken from the game's own memory.
struct Fighter {
    std::uint32_t load = 0, block = 0, id = 0, builder = 0;
    std::vector<std::uint8_t> data;
    bool written = false;
};
std::vector<Fighter> g_fighters;
constexpr std::uint32_t kFreeStart = 0x2000000, kFreeEnd = 0x4000000;

void load_fighter(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    std::vector<std::uint8_t> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::uint32_t h[7] = {};
    if (raw.size() < 24) return;
    std::memcpy(h, raw.data(), std::min<std::size_t>(sizeof h, raw.size()));
    const std::size_t head = h[1] == 2 ? 28 : 24;
    Fighter f;
    f.load = h[2];
    f.block = h[4];
    f.id = h[5];
    f.builder = h[1] == 2 ? h[6] : 0;
    const std::uint32_t size = h[3];
    if (std::memcmp(raw.data(), "LUTA", 4) != 0 || (h[1] != 1 && h[1] != 2) || raw.size() < head || raw.size() - head < size ||
        f.load < kFreeStart || f.load + size > kFreeEnd || f.block < f.load || f.block >= f.load + size ||
        (f.builder && (f.builder < f.load || f.builder >= f.load + size))) {
        std::fprintf(stderr, "[mods] ignorado %s: dados de lutador invalidos\n", path.filename().string().c_str());
        return;
    }
    f.data.assign(raw.begin() + head, raw.begin() + head + size);
    std::fprintf(stderr, "[mods] dados de lutador do personagem %u: %u bytes em 0x%X (bloco 0x%X)%s\n", f.id, size, f.load, f.block,
                 f.builder ? ", com codigo proprio" : "");
    g_fighters.push_back(std::move(f));
}

void write_fighters() {
    if (g_fighters.empty()) return;
    for (Fighter &f : g_fighters) {
        // Written once. The fighter's builder writes into the block afterwards (pointers to the
        // fighter's parts at +0x30, +0x40, +0x4C...), so the data must not be restored over
        // that; only a wiped area (its first bytes gone) is written again.
        if (f.written && std::memcmp(g_ram + f.load, f.data.data(), 16) == 0) continue;
        std::memcpy(g_ram + f.load, f.data.data(), f.data.size());
        reaplicar_patches(f.load, f.load + static_cast<std::uint32_t>(f.data.size()));  // mudancas do painel na ficha
        std::fprintf(stderr, "[mods] dados de lutador do personagem %u %s\n", f.id, f.written ? "gravados de novo" : "carregados");
        f.written = true;
    }
}

std::uint32_t ported_block(std::uint32_t id) {
    for (const Fighter &f : g_fighters)
        if (f.id == id && f.written) return f.block;
    return 0;
}
// the character's own builder (translated code that came with its data), or 0
std::uint32_t ported_builder(std::uint32_t id) {
    for (const Fighter &f : g_fighters)
        if (f.id == id && f.written) return f.builder;
    return 0;
}
bool g_builds_logged = false;

void entities() {
    for (std::size_t k = 0; k < g_new_ids.size(); ++k) {
        const std::uint32_t id = g_new_ids[k], tpl = g_tpl_ids[k];
        const std::uint32_t builder = rd32(kFighterTable + 8 * tpl);
        const std::uint32_t block = rd32(kFighterTable + 8 * tpl + 4) & 0x1FFFFFFFu;
        const std::uint32_t anim = rd32(kAnimNames + 4 * id);
        if (!builder || !in_ram(block, kFighterBlock) || !anim) continue;
        if (const std::uint32_t mine = ported_block(id)) {
            // the character brings its own fighter data: its block, not a copy of the template's
            const std::uint32_t own = ported_builder(id);
            if (g_new_blocks[id] != mine) {
                if (own)
                    std::fprintf(stderr, "[mods] lutador %u: dados e codigo proprios (bloco 0x%X, construtor 0x%X)\n", id, mine, own);
                else
                    std::fprintf(stderr, "[mods] lutador %u: dados proprios (bloco 0x%X), criado pela funcao do %u\n", id, mine, tpl);
            }
            g_new_blocks[id] = mine;
            wr32(kFighterTable + 8 * id, own ? own : builder);
            wr32(kFighterTable + 8 * id + 4, mine);
            continue;
        }
        if (k != 0) continue;  // one copy area: only the first character can be a plain copy
        if (!g_tpl_block) {
            // copied once, from the game's static data; afterwards the builder writes into it
            std::memcpy(g_ram + kCloneArea, g_ram + block, kFighterBlock);
            wr32(kCloneArea, id);
            wr32(kCloneArea + 8, anim);
            g_tpl_block = block;
            g_new_block = kCloneArea;
            std::fprintf(stderr, "[mods] lutador %u: entidade propria sobre o %u (dados em 0x%X, animacoes \"%s\")\n", id,
                         tpl, kCloneArea, reinterpret_cast<const char *>(g_ram + (anim & 0x1FFFFFFFu)));
        }
        g_new_blocks[id] = g_new_block;
        wr32(kFighterTable + 8 * id, builder);
        wr32(kFighterTable + 8 * id + 4, g_new_block);
    }
}

// Marks the mods' characters as unlocked in the loaded save, so the select grid shows
// them instead of "?". Only a zero byte is touched: the game's own progress is kept.
void unlock() {
    const std::uint32_t obj = rd32(kSaveObject) & 0x1FFFFFFFu;
    if (!obj || !in_ram(obj + 4, 4)) return;
    const std::uint32_t save = rd32(obj + 4) & 0x1FFFFFFFu;
    if (!save || !in_ram(save + kUnlockAt, kCodeCount)) return;
    for (std::uint32_t id : g_new_ids) {
        std::uint8_t &flag = g_ram[save + kUnlockAt + id];
        if (flag == 0) {
            flag = 3;
            std::fprintf(stderr, "[mods] personagem %u liberado na selecao\n", id);
        }
    }
    // Jutsus que cada personagem pode escolher na tela Customize Jutsu: 24 bytes por personagem em
    // save + 0x38 + 24*numero, um bit por casa da tabela de jutsus 0x5AC2E0 (188 casas; a funcao
    // 0x1FDC00 confere). Um personagem novo so tinha os 2 dele: ganha tambem os do personagem em que
    // foi feito (o 8 os do Kakashi Shippuden).
    if (!in_ram(save + kJutsuBits, kJutsuBytes * kJutsuChars)) return;
    for (std::size_t k = 0; k < g_new_ids.size(); ++k) {
        const std::uint32_t id = g_new_ids[k], tpl = g_tpl_ids[k];
        if (id >= kJutsuChars || tpl >= kJutsuChars) continue;  // 94 registros, logo antes de +0x908
        std::uint8_t *mine = g_ram + save + kJutsuBits + kJutsuBytes * id;
        const std::uint8_t *theirs = g_ram + save + kJutsuBits + kJutsuBytes * tpl;
        bool changed = false;
        for (std::uint32_t b = 0; b < kJutsuBytes; ++b) {
            const std::uint8_t v = static_cast<std::uint8_t>(mine[b] | theirs[b]);
            changed = changed || v != mine[b];
            mine[b] = v;
        }
        if (changed && g_jutsu_logged.insert(id).second)
            std::fprintf(stderr, "[mods] personagem %u: jutsus liberados no Customize como os do %u\n", id, tpl);
    }
}

void virtual_start() {
    if (g_virtual_abs) return;
    std::uint64_t past = disc::sector_count() + 0x100;
    for (const Bank &b : g_banks) past = std::max<std::uint64_t>(past, b.lba + (b.data.size() + disc::kSector - 1) / disc::kSector);
    g_virtual_abs = static_cast<std::uint32_t>((past + 0x10000) & ~0xFFFFull);
    g_virtual_next = g_virtual_abs - g_cvm - kVolumeStart;
}

// a file that does not fit in the Master Mode areas (or a reloaded copy): past the end of the disc
void place_virtual(Mod &m) {
    virtual_start();
    const std::uint32_t need = static_cast<std::uint32_t>((m.data.size() + disc::kSector - 1) / disc::kSector);
    if (g_cvm + kVolumeStart + g_virtual_next + need > g_virtual_abs + kVirtualRoom) {
        std::fprintf(stderr, "[mods] sem espaco para %s (%u setores)\n", m.name.c_str(), need);
        return;
    }
    m.lba = g_virtual_next;
    g_virtual_next += need + 16;
    m.placed = true;
    std::fprintf(stderr, "[mods] %s fora das areas: setor virtual %u (%u setores)\n", m.name.c_str(), g_cvm + kVolumeStart + m.lba, need);
}

void place_mods() {
    struct Area { std::uint32_t lba, sectors, used; const char *name; };
    std::vector<Area> areas;
    for (const char *donor : kDonors)
        for (std::uint32_t t : g_tables) {
            const std::uint32_t count = rd32(t - 24);
            bool got = false;
            for (std::uint32_t i = 0; i < count && i < 4096 && !got; ++i) {
                const std::uint32_t e = t + i * kEntry;
                if (!name_is(e, donor)) continue;
                areas.push_back({rd32(e + 8), (rd32(e) + disc::kSector - 1) / disc::kSector, 0, donor});
                got = true;
            }
            if (got) break;
        }
    if (areas.empty()) return;  // the folder with them is not loaded yet
    // biggest files first, each in the first area with room
    std::vector<Mod *> order;
    for (auto &mp : g_mods) order.push_back(mp.get());
    std::stable_sort(order.begin(), order.end(), [](const Mod *a, const Mod *b) { return a->data.size() > b->data.size(); });
    for (Mod *m : order) {
        const std::uint32_t need = static_cast<std::uint32_t>((m->data.size() + disc::kSector - 1) / disc::kSector);
        for (Area &a : areas) {
            if (a.used + need > a.sectors) continue;
            m->lba = a.lba + a.used;
            a.used += need;
            m->placed = true;
            break;
        }
        if (!m->placed) place_virtual(*m);
    }
    g_placed = true;
    std::uint32_t first = ~0u, end = 0;
    for (const Area &a : areas) {
        if (!a.used) continue;
        first = std::min(first, a.lba);
        end = std::max(end, a.lba + a.used);
        std::fprintf(stderr, "[mods] area %s: %u de %u setores usados\n", a.name, a.used, a.sectors);
    }
    if (!end) return;
    g_first.store(g_cvm + kVolumeStart + first);
    g_end.store(g_cvm + kVolumeStart + end);
}

// Folder entries that battle mode never reads: models of characters that only appear in
// Master Mode (no fighter in this game). When a folder has no free entry left, one of these
// leaves to make room for a mod file (the disc itself is not touched; only the loaded table).
// The portrait folder (3eye/...) has the portraits of characters that are not in this game (shown
// as "?" in the grid): Guy, Itachi and Kisame of the first series (20, 23, 24).
constexpr const char *kSpareEntries[] = {
    "1ASMBOD1.CCS", "1JRYBOD1.CCS", "1KRNBOD1.CCS", "1ORCBOD1.CCS",
    "1SZNBOD1.CCS", "1TNDBOD1.CCS", "1KBTBOD1.CCS", "2KBTCHA0.CCS",
    "3GUY3EYE.CCS", "3GUY3PCT.CCS", "3ITC3EYE.CCS", "3ITC3PCT.CCS", "3KSM3EYE.CCS", "3KSM3PCT.CCS",
    // 1/12/2026: a vaga 27 (szn) esta na lista de personagens que nao existem, e o 1nwxbod1 nenhuma
    // tabela do jogo cita: nenhum dos dois e lido na luta
    "2SZNBOD1.CCS", "1NWXBOD1.CCS",
};

// Removes one spare entry from the table; returns false if none is there.
bool free_entry(std::uint32_t t, std::uint32_t &count) {
    for (const char *spare : kSpareEntries)
        for (std::uint32_t i = 2; i < count; ++i) {
            const std::uint32_t e = t + i * kEntry;
            if (!name_is(e, spare)) continue;
            std::memmove(g_ram + e, g_ram + e + kEntry, static_cast<std::size_t>(count - i - 1) * kEntry);
            std::memset(g_ram + t + (count - 1) * kEntry, 0, kEntry);
            wr32(t - 24, --count);
            std::fprintf(stderr, "[mods] vaga aberta na pasta em 0x%X: %s saiu (so o Master Mode usa)\n", t, spare);
            return true;
        }
    return false;
}

void apply(std::uint32_t t) {
    std::uint32_t count = rd32(t - 24);
    // The table is a block of the game's heap: its size (t-32) covers a 24-byte header
    // (count at t-24, capacity at t-20, ...) and the entries. The capacity is the number of
    // whole entries after the header; an entry past it overwrites the next block's header.
    const std::uint32_t limit = std::min(rd32(t - 20), (rd32(t - 32) - 24) / kEntry);
    if (count < 2 || count > 4096 || limit < count || limit > 4096) return;
    for (const Restore &r : g_restore)
        for (std::uint32_t i = 2; i < count; ++i) {
            const std::uint32_t e = t + i * kEntry;
            if (name_is(e, r.name) && (rd32(e) != r.size || rd32(e + 8) != r.lba)) {
                wr32(e, r.size);
                wr32(e + 8, r.lba);
            }
        }
    for (auto &mp : g_mods) {
        Mod &m = *mp;
        if (!m.placed || m.retired) continue;
        const std::uint32_t size = static_cast<std::uint32_t>(m.data.size());
        std::uint32_t found = 0, kind = 0;
        for (std::uint32_t i = 2; i < count; ++i) {
            const std::uint32_t e = t + i * kEntry;
            if (name_is(e, m.name)) found = e;
            else if (!kind && !m.template_.empty() && name_is(e, m.template_)) kind = e;
        }
        if (found) {
            if (!m.orig && rd32(found + 8) != m.lba) {
                m.orig = true;
                m.orig_size = rd32(found);
                m.orig_lba = rd32(found + 8);
            }
            if (rd32(found) != size || rd32(found + 8) != m.lba) {
                wr32(found, size);
                wr32(found + 8, m.lba);
                if (!m.announced) std::fprintf(stderr, "[mods] %s substituido (pasta em 0x%X)\n", m.name.c_str(), t);
                m.announced = true;
            }
            continue;
        }
        if (!kind) continue;
        if (count >= limit) {
            if (!free_entry(t, count)) {
                if (!m.announced) std::fprintf(stderr, "[mods] sem vaga para %s na pasta em 0x%X\n", m.name.c_str(), t);
                m.announced = true;
                continue;
            }
            // the entries after the one that left moved up: find the template's entry again
            kind = 0;
            for (std::uint32_t i = 2; i < count && !kind; ++i)
                if (name_is(t + i * kEntry, m.template_)) kind = t + i * kEntry;
            if (!kind) continue;
        }
        // The game finds names by binary search (folders are sorted), so the new entry goes
        // in its alphabetical place and the ones after it move down one slot.
        const std::uint8_t attr0 = g_ram[kind + 12], attr1 = g_ram[kind + 13];
        const std::string like = entry_name(kind);
        std::uint32_t pos = 2;
        while (pos < count && entry_name(t + pos * kEntry) < m.name) ++pos;
        std::memmove(g_ram + t + (pos + 1) * kEntry, g_ram + t + pos * kEntry, static_cast<std::size_t>(count - pos) * kEntry);
        const std::uint32_t e = t + pos * kEntry;
        std::memset(g_ram + e, 0, kEntry);
        wr32(e, size);
        wr32(e + 8, m.lba);
        g_ram[e + 12] = attr0;
        g_ram[e + 13] = attr1;
        std::memcpy(g_ram + e + kNameAt, m.name.data(), std::min<std::size_t>(m.name.size(), kNameLen - 1));
        wr32(t - 24, ++count);
        std::fprintf(stderr, "[mods] %s acrescentado (pasta em 0x%X, posicao %u, como %s)\n", m.name.c_str(), t, pos, like.c_str());
        m.announced = true;
    }
}

bool serve_bank(std::uint32_t sector, void *out) {
    for (Bank &b : g_banks) {
        const std::uint32_t sectors = static_cast<std::uint32_t>((b.data.size() + disc::kSector - 1) / disc::kSector);
        if (sector < b.lba || sector >= b.lba + sectors) continue;
        const std::size_t from = static_cast<std::size_t>(sector - b.lba) * disc::kSector;
        const std::size_t n = std::min<std::size_t>(disc::kSector, b.data.size() - from);
        std::memcpy(out, b.data.data() + from, n);
        std::memset(static_cast<std::uint8_t *>(out) + n, 0, disc::kSector - n);
        return true;
    }
    return false;
}

bool serve(std::uint32_t sector, void *out) {
    if (!g_banks.empty() && serve_bank(sector, out)) return true;
    if (g_log) note_read(sector);
    const bool virt = g_virtual_abs && sector >= g_virtual_abs;
    if (!virt && (sector < g_first.load(std::memory_order_relaxed) || sector >= g_end.load(std::memory_order_relaxed))) return false;
    const std::uint32_t lba = sector - g_cvm - kVolumeStart;
    const std::lock_guard<std::mutex> lock(g_mods_mx);
    for (auto &mp : g_mods) {
        Mod &m = *mp;
        if (!m.placed) continue;
        const std::uint32_t sectors = static_cast<std::uint32_t>((m.data.size() + disc::kSector - 1) / disc::kSector);
        if (lba < m.lba || lba >= m.lba + sectors) continue;
        const std::size_t from = static_cast<std::size_t>(lba - m.lba) * disc::kSector;
        const std::size_t n = std::min<std::size_t>(disc::kSector, m.data.size() - from);
        std::memcpy(out, m.data.data() + from, n);
        std::memset(static_cast<std::uint8_t *>(out) + n, 0, disc::kSector - n);
        if (!m.read.exchange(true)) std::fprintf(stderr, "[mods] o jogo leu %s\n", m.name.c_str());
        return true;
    }
    return false;  // between or inside the areas but not a mod: the disc's own data
}

// jutsus.txt and itens.txt (read at start and again when the painel F1 saves abilities)
void read_abilities(const char *dir) {
    g_jutsus.clear();
    g_items.clear();
    {
        std::ifstream list(std::filesystem::path(dir) / "jutsus.txt");
        for (std::string line; std::getline(list, line);) {
            if (const auto hash = line.find('#'); hash != std::string::npos) line.resize(hash);
            std::istringstream words(line);
            std::string code;
            std::uint32_t j1 = 0, j2 = 0;
            if (!(words >> code >> j1 >> j2) || code.size() != 3 || j1 >= 2 * kCodeCount || j2 >= 2 * kCodeCount) continue;
            for (char &c : code) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            g_jutsus[code] = {j1, j2};
            std::fprintf(stderr, "[mods] jutsus do %s: %u e %u\n", code.c_str(), j1, j2);
        }
    }
    {
        std::ifstream list(std::filesystem::path(dir) / "itens.txt");
        for (std::string line; std::getline(list, line);) {
            if (const auto hash = line.find('#'); hash != std::string::npos) line.resize(hash);
            std::istringstream words(line);
            std::string code;
            std::uint32_t item = 0;
            if (!(words >> code >> item) || code.size() != 3 || item == 0 || item > 0x7F) continue;
            for (char &c : code) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            g_items[code] = item;
            std::fprintf(stderr, "[mods] item do %s: %u\n", code.c_str(), item);
        }
    }
}

void start() {
    g_started = true;
    const char *dir = std::getenv("PS2_MODS");
    if (!dir || !*dir) return;
    std::error_code ec;
    std::vector<std::filesystem::path> files;
    for (const auto &it : std::filesystem::directory_iterator(dir, ec))
        if (it.is_regular_file(ec)) files.push_back(it.path());
    std::sort(files.begin(), files.end());
    // personagens.txt: "kks kkw" = files of character kks go into every folder that has the
    // same file of kkw (2KKSBOD1.CCS next to 2KKWBOD1.CCS).
    std::vector<std::pair<std::string, std::string>> codes;
    {
        std::ifstream list(std::filesystem::path(dir) / "personagens.txt");
        for (std::string line; std::getline(list, line);) {
            if (const auto hash = line.find('#'); hash != std::string::npos) line.resize(hash);
            std::istringstream words(line);
            std::string a, b, opt;
            if (!(words >> a >> b)) continue;
            std::vector<std::string> extra;
            while (words >> opt) extra.push_back(opt);
            for (char &c : a) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            for (char &c : b) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            if (a.size() == 3 && b.size() == 3) {
                codes.emplace_back(a, b);
                g_new_codes.push_back(a);
                g_tpl_codes.push_back(b);
                for (const std::string &x : extra) {
                    if (x == "aceita") g_accepts.insert(a);
                    else if (x == "sem-cena") g_no_scene.insert(a);
                    else if (!x.empty() && std::isdigit(static_cast<unsigned char>(x[0]))) g_fixed_ids[a] = static_cast<std::uint32_t>(std::stoul(x));
                }
            }
        }
    }
    read_abilities(dir);
    g_codes = codes;
    for (const auto &path : files) {
        std::ifstream in(path, std::ios::binary);
        std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::string name = path.filename().string();
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        // personagens.txt, codigo.txt and memory patches (*.patch) live here too; only game files are served
        const auto ends = [&](const char *ext) {
            const std::size_t n = std::strlen(ext);
            return name.size() > n && name.compare(name.size() - n, n, ext) == 0;
        };
        if (ends(".TXT") || ends(".PATCH")) continue;
        if (ends(".SOM")) {
            // "IECSsreV" then "IECSdaeH" at 0x10: header size at 0x1C, data size at 0x20
            if (data.size() < 0x24 || std::memcmp(data.data(), "IECSsreV", 8) != 0 || name.size() != 7) {
                std::fprintf(stderr, "[mods] ignorado %s: precisa ser um banco de som IECS (<codigo>.som)\n", name.c_str());
                continue;
            }
            Bank b;
            b.code = name.substr(0, 3);
            std::memcpy(&b.head, data.data() + 0x1C, 4);
            std::memcpy(&b.body, data.data() + 0x20, 4);
            b.data = std::move(data);
            g_banks.push_back(std::move(b));
            continue;
        }
        if (ends(".LUTADOR")) {
            load_fighter(path);
            continue;
        }
        if (data.size() < 18 || data[0] != 0x1F || data[1] != 0x8B || name.size() >= kNameLen) {
            std::fprintf(stderr, "[mods] ignorado %s: precisa ser o arquivo como esta no disco (gzip)\n", name.c_str());
            continue;
        }
        auto m = std::make_unique<Mod>();
        m->name = name;
        m->path = path;
        m->when = std::filesystem::last_write_time(path, ec);
        m->bytes = std::filesystem::file_size(path, ec);
        for (const auto &[code, model] : codes)
            if (name.size() > 4 && name.compare(1, 3, code) == 0) m->template_ = name.substr(0, 1) + model + name.substr(4);
        // Ultimate scenes are named by character number, not code ("D70_20.CCS" is the
        // Kakashi Shippuden's): their template waits for the numbers (scene_templates).
        m->scene = name.size() > 4 && name[0] == 'D' && std::isdigit(static_cast<unsigned char>(name[1])) &&
                   std::isdigit(static_cast<unsigned char>(name[2])) && name[3] == '_';
        m->data = std::move(data);
        g_mods.push_back(std::move(m));
    }
    if (!g_banks.empty()) {
        // past the end of the disc image, each bank on its own sectors
        const auto snd = disc::find("DATA/SNDDATA.BIN");
        std::uint32_t next = static_cast<std::uint32_t>((disc::sector_count() + 0x100) & ~0xFFull);
        if (snd) {
            g_snd_lba = snd->sector;
            for (Bank &b : g_banks) {
                b.lba = next;
                next += static_cast<std::uint32_t>((b.data.size() + disc::kSector - 1) / disc::kSector) + 16;
                std::fprintf(stderr, "[mods] som do %s: %zu bytes no setor %u\n", b.code.c_str(), b.data.size(), b.lba);
            }
            // the file "ends" after the last bank, so reads by file (and size checks) reach them
            disc::grow("DATA/SNDDATA.BIN", (next - g_snd_lba) * disc::kSector);
        } else {
            std::fprintf(stderr, "[mods] SNDDATA.BIN nao encontrado no disco: bancos de som ignorados\n");
            g_banks.clear();
        }
    }
    const auto cvm = disc::find("DATA/DATA.CVM");
    if (!cvm || g_mods.empty()) {
        if (!g_mods.empty()) std::fprintf(stderr, "[mods] DATA.CVM nao encontrado no disco\n");
        return;
    }
    g_cvm = cvm->sector;
    g_on = true;
    virtual_start();
    disc::grow("DATA/DATA.CVM", (g_virtual_abs + kVirtualRoom - g_cvm) * disc::kSector);
    std::fprintf(stderr, "[mods] area extra depois do disco: setores %u a %u\n", g_virtual_abs, g_virtual_abs + kVirtualRoom);
    if (const char *log = std::getenv("PS2_MODS_LOG"); log && *log && *log != '0') {
        g_log = true;
        std::fprintf(stderr, "[mods] registrando as leituras de arquivos\n");
    }
    disc::set_overlay(serve);
    std::fprintf(stderr, "[mods] %zu arquivo(s) em %s\n", g_mods.size(), dir);
}

}

// The game reads gzlist.txt at boot into a folder tree: each folder node holds
// +0 next, +4 name[32], +0x24 first file, +0x28 first subfolder; each file node holds
// +0 next, +4 name[32] (lower case), +0x24 unpacked size. Loading a file looks its size up
// there, and a file missing from the tree never finishes loading. New files get a node
// lent from adv/event (Master Mode texts, never loaded in battle), so no memory outside
// the game's own is used.
constexpr std::uint32_t kGzRoot = 0x631560;
constexpr std::uint32_t kGzName = 4, kGzNameLen = 32, kGzFiles = 0x24, kGzDirs = 0x28, kGzSize = 0x24;

std::string gz_name(std::uint32_t node) {
    const char *p = reinterpret_cast<const char *>(g_ram + node + kGzName);
    return std::string(p, strnlen(p, kGzNameLen));
}

std::string lower(std::string s) {
    for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool gz_node(std::uint32_t a) { a &= 0x1FFFFFFFu; return a && in_ram(a, 0x34); }

void gz_dirs(std::uint32_t dir, std::vector<std::uint32_t> &out, int depth) {
    out.push_back(dir);
    if (depth > 6 || out.size() > 512) return;
    for (std::uint32_t d = rd32(dir + kGzDirs) & 0x1FFFFFFFu; gz_node(d) && out.size() < 512; d = rd32(d) & 0x1FFFFFFFu)
        gz_dirs(d, out, depth + 1);
}

std::uint32_t gz_find(std::uint32_t dir, const std::string &name) {
    int guard = 0;
    for (std::uint32_t f = rd32(dir + kGzFiles) & 0x1FFFFFFFu; gz_node(f) && ++guard < 4096; f = rd32(f) & 0x1FFFFFFFu)
        if (gz_name(f) == name) return f;
    return 0;
}

std::uint32_t gz_subdir(std::uint32_t dir, const std::string &name) {
    int guard = 0;
    for (std::uint32_t d = rd32(dir + kGzDirs) & 0x1FFFFFFFu; gz_node(d) && ++guard < 512; d = rd32(d) & 0x1FFFFFFFu)
        if (gz_name(d) == name) return d;
    return 0;
}

std::uint64_t g_gz_seen = 0;  // frame the folder tree first appeared

void gz_sizes() {
    if (!gz_node(rd32(kGzRoot + kGzDirs))) return;  // the list is not read yet
    if (!g_gz_seen) g_gz_seen = g_frame;
    if (g_frame < g_gz_seen + 60) return;  // let the game finish reading all of it
    std::vector<std::uint32_t> dirs;
    gz_dirs(kGzRoot, dirs, 0);
    for (auto &mp : g_mods) {
        Mod &m = *mp;
        if (m.sized || m.retired || m.data.size() < 18 || (m.scene && m.template_.empty())) continue;
        m.sized = true;
        std::uint32_t unpacked;  // gzip keeps the unpacked size in its last 4 bytes
        std::memcpy(&unpacked, m.data.data() + m.data.size() - 4, 4);
        const std::string name = lower(m.name), like = lower(m.template_);
        for (std::uint32_t dir : dirs) {
            if (const std::uint32_t f = gz_find(dir, name)) {
                if (!m.gz_node) {
                    m.gz_node = f;
                    m.gz_orig = rd32(f + kGzSize);
                }
                if (rd32(f + kGzSize) != unpacked) {
                    std::fprintf(stderr, "[mods] tamanho de %s: %u -> %u\n", name.c_str(), rd32(f + kGzSize), unpacked);
                    wr32(f + kGzSize, unpacked);
                }
                continue;
            }
            if (like.empty() || !gz_find(dir, like)) continue;
            const std::uint32_t adv = gz_subdir(kGzRoot, "adv");
            const std::uint32_t donor_dir = adv ? gz_subdir(adv, "event") : 0;
            const std::uint32_t node = donor_dir ? rd32(donor_dir + kGzFiles) & 0x1FFFFFFFu : 0;
            if (!gz_node(node)) {
                std::fprintf(stderr, "[mods] sem como registrar o tamanho de %s\n", name.c_str());
                continue;
            }
            wr32(donor_dir + kGzFiles, rd32(node));  // unlink it from adv/event
            std::memset(g_ram + node + kGzName, 0, kGzNameLen);
            std::memcpy(g_ram + node + kGzName, name.data(), std::min<std::size_t>(name.size(), kGzNameLen - 1));
            wr32(node + kGzSize, unpacked);
            wr32(node, rd32(dir + kGzFiles));  // and put it first in this folder
            wr32(dir + kGzFiles, node);
            std::fprintf(stderr, "[mods] %s registrado com %u bytes (como %s)\n", name.c_str(), unpacked, like.c_str());
        }
    }
}

// The fight's setup, per player (1 and 2), sits in the game's global object (*(gp-0x1F0)) at
// +player*0x28: +0x24 the character (read with the specials by the loader at 0x1EDEF0),
// +0x30/+0x34 its specials files, as positions in the table at 0x5AC2E0 (8 bytes each:
// 2*character and 2*character+1). For a character missing from this game the selection
// writes Naruto's (2 and 3); a new character gets its own. The fields are logged when they
// change, to keep checking this layout.
std::uint32_t g_slot_seen[3][4] = {};

void specials() {
    const std::uint32_t obj = rd32(kSaveObject) & 0x1FFFFFFFu;
    if (!obj || !in_ram(obj, 0x100)) return;
    for (std::uint32_t player = 1; player <= 2; ++player) {
        const std::uint32_t slot = obj + player * 0x28;
        const std::uint32_t now[4] = {rd32(slot + 0x24), rd32(slot + 0x30), rd32(slot + 0x34), rd32(slot + 0x40)};
        if (std::memcmp(now, g_slot_seen[player], sizeof now) != 0) {
            std::memcpy(g_slot_seen[player], now, sizeof now);
            std::fprintf(stderr, "[mods] jogador %u: +24=%u +30=%u +34=%u +40=%u\n", player, now[0], now[1], now[2], now[3]);
        }
        for (std::size_t k = 0; k < g_new_ids.size(); ++k) {
            const std::uint32_t id = g_new_ids[k];
            // A selecao escreve os jutsus padrao do personagem: os do Naruto (2 e 3) quando as casas
            // dele na tabela 0x5AC2E0 ainda apontam para os comandos do Naruto, ou os proprios
            // (2*id, 2*id+1). So nesses casos vale o jutsus.txt; uma escolha feita na tela
            // Customize Jutsu fica como esta.
            const bool naruto = now[1] == 2 && now[2] == 3, own = now[1] == 2 * id && now[2] == 2 * id + 1;
            if (now[0] != id || !(naruto || own)) continue;
            std::uint32_t j1 = 2 * id, j2 = 2 * id + 1;
            if (const auto it = g_jutsus.find(g_new_codes[k]); it != g_jutsus.end()) std::tie(j1, j2) = it->second;
            wr32(slot + 0x30, j1);
            wr32(slot + 0x34, j2);
            std::fprintf(stderr, "[mods] jogador %u: especiais do personagem %u (%u e %u)\n", player, id, j1, j2);
        }
        // the game's own characters (painel F1, Habilidades): the same, when the selection wrote
        // the character's own jutsus (a choice made on the Customize Jutsu screen stays)
        for (const auto &[code, js] : g_jutsus) {
            if (std::find(g_new_codes.begin(), g_new_codes.end(), code) != g_new_codes.end()) continue;
            const std::uint32_t id = id_of(code);
            if (!id || now[0] != id || now[1] != 2 * id || now[2] != 2 * id + 1) continue;
            if (now[1] == js.first && now[2] == js.second) continue;
            wr32(slot + 0x30, js.first);
            wr32(slot + 0x34, js.second);
            std::fprintf(stderr, "[mods] jogador %u: jutsus do personagem %u (%u e %u)\n", player, id, js.first, js.second);
        }
    }
}

// Own throwing item (L2 in battle, infinite): the battle module keeps a list at 0x8B4750,
// 4 bytes per character (number, item, 0), characters 1 to 93 in order. A new character gets
// the item of the old character of its number: the Iruka, on 20, got the pinwheel of the
// Guy of the first series, which needs Guy's files, and the game froze when he threw it. The
// module shares its memory with others, so the entry is written only while the list is there
// (the entry and its neighbours carry their own numbers).
void sounds() {
    if (g_banks.empty() || !in_ram(kSoundTable, 12 * kCodeCount)) return;
    for (std::size_t k = 0; k < g_new_ids.size() && k < g_new_codes.size(); ++k) {
        for (const Bank &b : g_banks) {
            if (b.code != g_new_codes[k] || g_new_ids[k] >= kCodeCount) continue;
            const std::uint32_t e = kSoundTable + 12 * g_new_ids[k];
            wr32(e, (b.lba - g_snd_lba) * disc::kSector);
            wr32(e + 4, b.head);
            wr32(e + 8, b.body);
        }
    }
}

constexpr std::uint32_t kItemList = 0x8B4750;
std::vector<std::uint32_t> g_item_logged;

bool item_entry(std::uint32_t id) {
    if (id < 1 || id > 93) return false;
    std::uint16_t who = 0;
    std::memcpy(&who, g_ram + kItemList + 4 * (id - 1), 2);
    return who == id;
}

void items() {
    if (!in_ram(kItemList, 4 * 93)) return;
    if (g_item_logged.size() < g_new_ids.size()) g_item_logged.resize(g_new_ids.size(), 0);
    for (std::size_t k = 0; k < g_new_ids.size() && k < g_tpl_ids.size(); ++k) {
        const std::uint32_t id = g_new_ids[k], tpl = g_tpl_ids[k];
        if (!item_entry(id) || !item_entry(id > 1 ? id - 1 : id + 1) || !item_entry(tpl)) continue;
        std::uint32_t item = g_ram[kItemList + 4 * (tpl - 1) + 2];
        if (const auto it = g_items.find(g_new_codes[k]); it != g_items.end()) item = it->second;
        std::uint8_t &slot = g_ram[kItemList + 4 * (id - 1) + 2];
        if (slot == item) continue;
        if (g_item_logged[k] != item) {
            g_item_logged[k] = item;
            std::fprintf(stderr, "[mods] personagem %u: item %u (era %u)\n", id, item, slot);
        }
        slot = static_cast<std::uint8_t>(item);
    }
    for (const auto &[code, item] : g_items) {
        if (std::find(g_new_codes.begin(), g_new_codes.end(), code) != g_new_codes.end()) continue;
        const std::uint32_t id = id_of(code);
        if (!item_entry(id)) continue;
        std::uint8_t &slot = g_ram[kItemList + 4 * (id - 1) + 2];
        if (slot != item) slot = static_cast<std::uint8_t>(item);
    }
}

// Ultimate scene: the battle module keeps one byte per character at 0x8E3070, 1 when the
// character's ultimate uses a scene file ("cutin/1<code>cutin.ccs", loaded with the fight).
// Kakashi Shippuden's ultimate needs one, so a character built on him gets the byte too.
// The module shares its memory with others, so the byte is set only while the table there
// is exactly the battle module's (characters 57 to 93 set, except 74 and 88).
constexpr std::uint32_t kCutinFlags = 0x8E3070;
constexpr std::uint32_t kCutinCount = 94;

void cutin_flags() {
    if (!in_ram(kCutinFlags, kCutinCount)) return;
    const std::uint8_t *f = g_ram + kCutinFlags;
    for (std::uint32_t i = 0; i < kCutinCount; ++i) {
        bool ours = false;
        for (std::uint32_t id : g_new_ids) ours = ours || id == i;
        const std::uint8_t expected = (i >= 57 && i != 74 && i != 88) ? 1 : 0;
        if (f[i] != expected && !(ours && f[i] == 1)) return;  // not the battle module's table
    }
    for (std::size_t k = 0; k < g_new_ids.size(); ++k) {
        const std::uint32_t id = g_new_ids[k], tpl = g_tpl_ids[k];
        if (g_no_scene.count(g_new_codes[k])) continue;
        if (id < kCutinCount && tpl < kCutinCount && f[tpl] && !f[id]) {
            g_ram[kCutinFlags + id] = 1;
            std::fprintf(stderr, "[mods] personagem %u: ultimate com cena (como o %u)\n", id, tpl);
        }
    }
}

// The template's own code checks who owns it before acting (lw x, 0x68(fighter); compare
// with its number). The Shippuden Kakashi's kunai callback returns at once for anyone but
// 70; the Shippuden Naruto's code has 28 such checks for 57. For a character marked
// "aceita" in personagens.txt, at those branches its number counts as the template's.
// The addresses are the branches (they are also in mods\sondas.txt).
constexpr std::uint32_t kIdChecks[] = {
    0x2D1398,  // 70: kunai
    0x29F348, 0x29F3DC, 0x29F450, 0x29F8E0, 0x29FA1C, 0x29FE20, 0x2A0014, 0x2A0254, 0x2A04A0, 0x2A0838,
    0x2A0A6C, 0x2A0BC4, 0x2A0D9C, 0x2A0ED8, 0x2A100C, 0x2A151C, 0x2A1734, 0x2A1890, 0x2A199C, 0x2A1AA8,
    0x2A1BB4, 0x2A1CE4, 0x2A2300, 0x2A23C4, 0x2A28E4, 0x2A3600, 0x2A3668, 0x2A377C,  // 57
};
std::set<std::uint32_t> g_checks_logged;
std::set<std::uint32_t> g_weapon_logged;

bool id_check(Cpu &c, std::uint32_t pc) {
    bool site = false;
    for (std::uint32_t a : kIdChecks) site = site || a == pc;
    if (!site) return false;
    const std::uint32_t w = rd32(pc);  // beq/bne rs, rt
    const unsigned rs = (w >> 21) & 31, rt = (w >> 16) & 31;
    for (std::size_t k = 0; k < g_new_ids.size(); ++k) {
        if (!g_accepts.count(g_new_codes[k])) continue;
        const std::uint32_t id = g_new_ids[k], tpl = g_tpl_ids[k];
        std::uint32_t &a = c.r[rs].w[0], &b = c.r[rt].w[0];
        if (a == id && b == tpl) b = id;
        else if (b == id && a == tpl) a = id;
        else continue;
        if (g_checks_logged.insert(pc).second)
            std::fprintf(stderr, "[mods] conferencia em 0x%06X: o codigo do %u aceita o %u\n", pc, tpl, id);
    }
    return true;
}

// Diagnostic: when the game opens an ultimate scene ("VOL:dNN_..."), print the chain of
// callers found on the stack (return addresses whose call sits two words before), to learn
// where the scene's name and number are chosen.
constexpr std::uint32_t kFileOpen = 0x11C850;

bool code_addr(std::uint32_t a) {
    return (a >= 0x100000 && a < 0x5E0000) || (a >= 0x6C6D00 && a < 0x8F0000);
}

void scene_callers(const Cpu &c) {
    const std::uint32_t name = c.r[4].w[0] & 0x1FFFFFFFu;
    if (!in_ram(name, 8)) return;
    const char *s = reinterpret_cast<const char *>(g_ram + name);
    if (std::strncmp(s, "VOL:d", 5) != 0 || !std::isdigit(static_cast<unsigned char>(s[5]))) return;
    std::string chain;
    const std::uint32_t sp = c.r[29].w[0] & 0x1FFFFFFFu;
    for (std::uint32_t o = 0; o < 0x600 && in_ram(sp + o, 4); o += 4) {
        const std::uint32_t ra = rd32(sp + o);
        if ((ra & 3) || !code_addr(ra) || !in_ram(ra - 8, 4)) continue;
        if ((rd32(ra - 8) >> 26) != 3) continue;  // jal
        char buf[24];
        std::snprintf(buf, sizeof buf, " %06X(sp+%X)", ra, o);
        chain += buf;
    }
    std::fprintf(stderr, "[mods] cena %s: chamada por%s\n", s + 4, chain.c_str());
}

// Sharingan do Kakashi Shippuden: a atualizacao dele (0x2D1380, que o 8 tambem roda: ver kIdChecks)
// liga o "modo Sharingan" (0x2D0510) sempre que o lutador esta com o chakra solto (bit 0x20 do byte
// +0x63). Esse modo troca os golpes pelos do Sharingan (outro jutsu no baixo + bolinha, combos
// diferentes), que o personagem feito sobre o 70 nao tem: sobravam 2 ataques. Para ele, o desvio
// 0x2D13C4 ve o bit apagado; o buff do chakra solto continua (e de outra parte do jogo).
constexpr std::uint32_t kSharinganGate = 0x2D13C4;

bool sharingan_gate(Cpu &c, std::uint32_t pc) {
    if (pc != kSharinganGate) return false;
    const std::uint32_t fighter = c.r[16].w[0] & 0x1FFFFFFFu;
    if (!in_ram(fighter + 0x68, 4)) return true;
    const std::uint32_t who = rd32(fighter + 0x68);
    for (std::size_t k = 0; k < g_new_ids.size(); ++k)
        if (g_new_ids[k] == who && g_tpl_ids[k] == 70 && who != 70) {
            c.r[2].d[0] = 0;
            break;
        }
    return true;
}

// Kunai do Kakashi: o construtor do 70 grava na ficha (+0x54) o endereco fixo da arma DELE
// (0x52D410: "OBJ_2cmn00t0 r hand", com o modelo "MDL_2kkw00t0 kni0" logo depois). Numa ficha
// propria, o modelo tem os nomes do proprio personagem (o classico: "MDL_2kks00t0 kni0"), entao o
// jogo nao achava a kunai e ela sumia da mao. Na gravacao (0x2D03C4), a ficha propria recebe a
// mesma entrada da tabela de armas dela (+0x18 + 0x28, como 0x52D410 = 0x52D3E8 + 0x28).
constexpr std::uint32_t kWeaponStore = 0x2D03C4, kTplWeapon = 0x52D410, kTplWeaponTable = 0x52D3E8;

bool weapon_store(Cpu &c, std::uint32_t pc) {
    if (pc != kWeaponStore) return false;
    const std::uint32_t block = c.r[16].w[0] & 0x1FFFFFFFu;
    if (c.r[2].w[0] != kTplWeapon) return true;
    for (const auto &[id, blk] : g_new_blocks) {
        if ((blk & 0x1FFFFFFFu) != block || !in_ram(block + 0x18, 4)) continue;
        const std::uint32_t table = rd32(block + 0x18);
        if (!table || table == kTplWeaponTable) break;
        c.r[2].d[0] = table + (kTplWeapon - kTplWeaponTable);
        if (g_weapon_logged.insert(id).second)
            std::fprintf(stderr, "[mods] lutador %u: arma da propria ficha (0x%X)\n", id, table + (kTplWeapon - kTplWeaponTable));
        break;
    }
    return true;
}

// Estudio de golpes (etapa 4): o objeto do lutador guarda a copia viva dos comandos e dos golpes
// em espaco fixo (Kakashi: 48 comandos em +0x1154, golpes em +0x2114; o construtor so aponta a
// ficha +0x30/+0x40 para la). Uma ficha do jogo cujas listas o estudio levou para a memoria extra
// (e que podem ter crescido) ganha, na entrada da funcao que monta essas copias, um espaco proprio
// na memoria extra, do tamanho das listas. Personagens portados (ficha ja na memoria extra) so ganham
// quando as listas cresceram alem do espaco do objeto (aba Combo, 04/12).
constexpr std::uint32_t kLiveBuild = 0x21C410;
constexpr std::uint32_t kLiveStart = 0x3A00000, kLiveEnd = 0x3F00000;
struct LiveRoom { std::uint32_t at = 0, size = 0; };
std::map<std::uint32_t, LiveRoom> g_live_rooms;  // objeto do lutador -> espaco
std::uint32_t g_live_next = kLiveStart;

// lutadores da luta atual, para o painel (bola de acerto): uma luta nova comeca quando o anterior
// foi visto ha mais de 10 s
std::mutex g_lut_mx;
std::vector<std::uint32_t> g_lutadores;
std::uint64_t g_lut_quando = 0;

void lembrar_lutador(std::uint32_t obj) {
    const std::uint64_t agora = ps2::frame_count();
    const std::lock_guard<std::mutex> lock(g_lut_mx);
    if (agora > g_lut_quando + 600) g_lutadores.clear();
    g_lut_quando = agora;
    g_lutadores.erase(std::remove(g_lutadores.begin(), g_lutadores.end(), obj), g_lutadores.end());
    g_lutadores.push_back(obj);
    if (g_lutadores.size() > 8) g_lutadores.erase(g_lutadores.begin());
}

bool live_room(Cpu &c, std::uint32_t pc) {
    if (pc != kLiveBuild) return false;
    const std::uint32_t obj = c.r[4].w[0] & 0x1FFFFFFFu, desc = c.r[5].w[0] & 0x1FFFFFFFu;
    lembrar_lutador(obj);
    if (desc + 4 > kRamSize) return true;
    const std::uint32_t ficha = rd32(desc) & 0x1FFFFFFFu;
    if (!ficha || ficha + 0x50 > kRamSize) return true;
    const std::uint32_t cmds = rd32(ficha + 0x2C) & 0x1FFFFFFFu, golpes = rd32(ficha + 0x3C) & 0x1FFFFFFFu;
    if (cmds < kFreeStart && golpes < kFreeStart) return true;
    const std::uint32_t n = rd32(ficha + 0x28), ng = rd32(ficha + 0x38);
    if (n > 512 || ng > 2048) return true;
    // personagem portado (ficha ja na memoria extra): so quando as listas nao cabem no objeto
    // (48 comandos em +0x1154 e 186 golpes em +0x2114, como o Kakashi)
    if (ficha >= kFreeStart && n * 0x54 <= 0x2114 - 0x1154 && ng * 0x4C <= 0x5870 - 0x2114) return true;
    const std::uint32_t parte = (n * 0x54 + 15) & ~15u, need = (parte + ng * 0x4C + 0xFFF) & ~0xFFFu;
    LiveRoom &r = g_live_rooms[obj];
    if (r.size < need) {
        if (g_live_next + need > kLiveEnd) {
            std::fprintf(stderr, "[mods] estudio: sem memoria extra para as listas vivas do lutador\n");
            return true;
        }
        r = {g_live_next, need};
        g_live_next += need;
    }
    std::memset(g_ram + r.at, 0, r.size);
    wr32(ficha + 0x30, r.at);
    wr32(ficha + 0x40, r.at + parte);
    std::fprintf(stderr, "[mods] estudio: lutador 0x%X com %u comandos e %u golpes em 0x%X\n", obj, n, ng, r.at);
    return true;
}

bool on_probe(Cpu &c, std::uint32_t pc) {
    if (live_room(c, pc)) return true;
    if (pc == kFileOpen) {
        scene_callers(c);
        return false;
    }
    if (weapon_store(c, pc)) return true;
    if (sharingan_gate(c, pc)) return true;
    if (id_check(c, pc)) return true;
    for (const Template &t : kTemplates) {
        if (pc != t.ctor) continue;
        const std::uint32_t tpl_block = rd32(kFighterTable + 8 * t.id + 4) & 0x1FFFFFFFu;
        const std::uint32_t who = c.r[17].w[0];
        std::uint32_t want = tpl_block;
        for (std::size_t k = 0; k < g_new_ids.size(); ++k)
            if (g_tpl_ids[k] == t.id && g_new_ids[k] == who && g_new_blocks.count(who)) want = g_new_blocks[who];
        // only a record that holds the template's block or one of ours is touched
        const std::uint32_t now = rd32(t.record) & 0x1FFFFFFFu;
        bool ours = now == tpl_block;
        for (const auto &[id, blk] : g_new_blocks) ours = ours || now == blk;
        if (!ours) return true;
        wr32(t.record, want);
        if (want != tpl_block || !g_builds_logged)
            std::fprintf(stderr, "[mods] construindo o lutador %u%s\n", who, want != tpl_block ? " com a entidade propria" : "");
        g_builds_logged = true;
        return true;
    }
    return false;
}

// "D08_20.CCS" of a new character 8 made on 70 joins the folder of "D70_20.CCS".
void scene_templates() {
    for (auto &mp : g_mods) {
        Mod &m = *mp;
        if (!m.scene || !m.template_.empty()) continue;
        const std::uint32_t id = static_cast<std::uint32_t>((m.name[1] - '0') * 10 + (m.name[2] - '0'));
        for (std::size_t k = 0; k < g_new_ids.size(); ++k) {
            if (g_new_ids[k] != id || g_tpl_ids[k] > 99) continue;
            char head[8];
            std::snprintf(head, sizeof head, "D%02u", g_tpl_ids[k]);
            m.template_ = head + m.name.substr(3);
        }
    }
}

// The folder again (painel F1, after the Laboratorio rebuilt a file): a changed file gets a new
// copy past the end of the disc and the folder entry points there; a file that left gives the
// game its own file back. The game reads the new one the next time it loads the character.
void reload() {
    const char *dir = std::getenv("PS2_MODS");
    if (!dir || !*dir) return;
    std::error_code ec;
    std::map<std::string, std::filesystem::path> now;
    for (const auto &it : std::filesystem::directory_iterator(dir, ec)) {
        if (!it.is_regular_file(ec)) continue;
        std::string name = it.path().filename().string();
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (name.size() < 5 || name.size() >= kNameLen || name.compare(name.size() - 4, 4, ".CCS") != 0) continue;
        now[name] = it.path();
    }
    std::vector<std::unique_ptr<Mod>> fresh;
    const auto load = [&](const std::string &name, const std::filesystem::path &path, const Mod *old) {
        std::ifstream in(path, std::ios::binary);
        std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (data.size() < 18 || data[0] != 0x1F || data[1] != 0x8B) return false;
        auto m = std::make_unique<Mod>();
        m->name = name;
        m->path = path;
        m->when = std::filesystem::last_write_time(path, ec);
        m->bytes = std::filesystem::file_size(path, ec);
        m->data = std::move(data);
        if (old) {
            m->template_ = old->template_;
            m->scene = old->scene;
            m->orig = old->orig;
            m->orig_size = old->orig_size;
            m->orig_lba = old->orig_lba;
            m->gz_node = old->gz_node;
            m->gz_orig = old->gz_orig;
        } else {
            for (const auto &[code, model] : g_codes)
                if (name.size() > 4 && name.compare(1, 3, code) == 0) m->template_ = name.substr(0, 1) + model + name.substr(4);
        }
        place_virtual(*m);
        g_restore.erase(std::remove_if(g_restore.begin(), g_restore.end(), [&](const Restore &r) { return r.name == name; }), g_restore.end());
        std::fprintf(stderr, "[mods] %s recarregado (%zu bytes)\n", name.c_str(), m->data.size());
        fresh.push_back(std::move(m));
        return true;
    };
    std::set<std::string> seen;
    for (auto &mp : g_mods) {
        Mod &m = *mp;
        if (m.retired || m.scene) continue;
        seen.insert(m.name);
        const auto f = now.find(m.name);
        if (f == now.end()) {
            if (m.path.extension() != ".ccs" && m.path.extension() != ".CCS") continue;
            m.retired = true;
            if (m.orig) g_restore.push_back({m.name, m.orig_size, m.orig_lba, m.gz_node, m.gz_orig});
            if (m.gz_node) wr32(m.gz_node + kGzSize, m.gz_orig);
            std::fprintf(stderr, "[mods] %s saiu da pasta: o jogo volta ao arquivo dele\n", m.name.c_str());
            continue;
        }
        if (std::filesystem::last_write_time(f->second, ec) == m.when && std::filesystem::file_size(f->second, ec) == m.bytes) continue;
        if (load(m.name, f->second, &m)) m.retired = true;
    }
    for (const auto &[name, path] : now)
        if (!seen.count(name)) load(name, path, nullptr);
    const std::lock_guard<std::mutex> lock(g_mods_mx);
    for (auto &m : fresh) g_mods.push_back(std::move(m));
}

void on_frame() {
    if (!g_started) start();
    if (!g_on) return;
    const watch::Quiet quiet;  // these sweeps are the runtime's, not the game's
    ++g_frame;
    // Tables already found are checked every frame (a folder loaded again gets its
    // entries back at once); a full search runs about once a second.
    bool stale = false;
    for (std::uint32_t t : g_tables) stale = stale || !is_table(t);
    g_frame_now.store(static_cast<std::uint32_t>(g_frame), std::memory_order_relaxed);
    if (stale || g_frame % 50 == 1) {
        find_tables();
        if (g_log) index_files();
    }
    if (!g_ids_done) {
        find_ids();
        if (g_ids_done) scene_templates();
    }
    if (!g_new_ids.empty() && g_frame % 10 == 1) unlock();
    if (g_frame % 30 == 1 || (!g_fighters.empty() && !g_fighters[0].written)) write_fighters();
    entities();
    if (!g_new_ids.empty()) {
        cutin_flags();
        sounds();
    }
    if (!g_new_ids.empty() || !g_jutsus.empty()) specials();
    if (!g_new_ids.empty() || !g_items.empty()) items();
    if (!g_placed) place_mods();
    if (!g_placed) return;
    if (g_reload.exchange(false)) {
        if (const char *dir = std::getenv("PS2_MODS"); dir && *dir) read_abilities(dir);
        reload();
    }
    gz_sizes();
    for (std::uint32_t t : g_tables) apply(t);
}

void recarregar() { g_reload.store(true); }

std::vector<std::uint32_t> lutadores() {
    const std::lock_guard<std::mutex> lock(g_lut_mx);
    return g_lutadores;
}

}
