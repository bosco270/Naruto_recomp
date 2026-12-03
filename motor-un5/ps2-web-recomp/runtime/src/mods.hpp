#pragma once

#include <cstdint>
#include <vector>

// Mods folder (PS2_MODS=<folder>): files there replace or join the files of the game's
// DATA.CVM without touching the disc image. Each file in the folder is a game file under
// its in-game name (e.g. 2kksbod1.ccs), stored as on the disc (gzip). The game keeps
// each CVM folder as a table in memory (48-byte entries: size, sector, name); the runtime
// points existing entries at the mod, or writes new entries into the table's free slots,
// and serves the sectors from the mod file. Sectors come from an area the battle mode
// never reads (a Master Mode scene file).
namespace ps2 {
struct Cpu;
}

namespace ps2::mods {

void on_frame();

// Called from probes (mods\sondas.txt): runs the mods' hooks at that address. True when
// the address is one of them (the probe line is then left out of the log).
bool on_probe(Cpu &c, std::uint32_t pc);

// Painel (F1): look at the mods folder again on the next frame. A file that changed is served
// from a new copy and one that left gives the game its own file back; the game sees it the
// next time it loads that file (back to character select and pick again). Any thread.
void recarregar();

// Estudio de golpes: objetos dos lutadores montados na luta atual (a sonda 0x21C410 ve cada um).
// Quem usa confere cada objeto antes (a memoria pode ter sido reaproveitada). Qualquer thread.
std::vector<std::uint32_t> lutadores();

}
