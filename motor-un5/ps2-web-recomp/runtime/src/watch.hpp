#pragma once

#include <atomic>
#include <cstdint>

// Memory watch for studying the game (PS2_WATCH=addr:len[,addr:len...], hex EE addresses).
// The host pages holding those addresses are made inaccessible; each access traps, is
// recorded with the guest's pc and ra, and the instruction is replayed with the page open
// (Windows; Linux x86-64 too). Nothing runs when PS2_WATCH is unset, so the game's speed is unchanged.
namespace ps2::watch {

void on_frame();
// Opens the watched pages for good (before the OS itself reads guest memory, e.g. a dump).
void release();

// Host code that sweeps guest memory (mods search, memory dumps) sets this so its own
// reads are not reported as the game's.
extern std::atomic<int> g_quiet;
struct Quiet {
    Quiet() { g_quiet.fetch_add(1, std::memory_order_relaxed); }
    ~Quiet() { g_quiet.fetch_sub(1, std::memory_order_relaxed); }
};

}
