#include "watch.hpp"

#include "ps2/memory.hpp"
#include "ps2/system.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <tuple>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#define PS2_WATCH_ON 1
#elif defined(__linux__) && defined(__x86_64__)
#include <signal.h>
#include <sys/mman.h>
#include <ucontext.h>
#define PS2_WATCH_ON 1
#endif

namespace ps2::watch {

std::atomic<int> g_quiet{0};

namespace {

struct Range {
    std::uint32_t lo, hi;
};
struct Hit {
    std::uint32_t addr, pc, ra, frame;
    std::uint8_t write;
};

constexpr std::uint32_t kHits = 1u << 16;
std::vector<Range> g_ranges;
Hit g_hits[kHits];
std::atomic<std::uint32_t> g_count{0};
std::uint32_t g_printed = 0;
std::atomic<std::uint32_t> g_frame{0};
bool g_started = false, g_on = false;
// distinct (pc, ra, read/write) seen, with how many times
std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint8_t>, std::uint64_t> g_seen;

#ifdef PS2_WATCH_ON
constexpr std::uintptr_t kPage = 4096;
std::vector<std::uintptr_t> g_pages;
thread_local std::uintptr_t t_page = 0;

bool watched(std::uintptr_t page) { return std::find(g_pages.begin(), g_pages.end(), page) != g_pages.end(); }

bool in_range(std::uint32_t a) {
    for (const Range &r : g_ranges)
        if (a >= r.lo && a < r.hi) return true;
    return false;
}

void record(std::uintptr_t at, bool write) {
    const std::uintptr_t ram = reinterpret_cast<std::uintptr_t>(g_ram);
    if (at < ram || g_quiet.load(std::memory_order_relaxed)) return;
    const std::uint32_t guest = static_cast<std::uint32_t>(at - ram);
    if (!in_range(guest)) return;
    const std::uint32_t i = g_count.fetch_add(1, std::memory_order_relaxed);
    if (i < kHits) g_hits[i] = Hit{guest, g_cpu.pc, g_cpu.r[31].w[0], g_frame.load(std::memory_order_relaxed), static_cast<std::uint8_t>(write)};
}

void protect(std::uintptr_t page, bool open);

#ifdef _WIN32
void protect(std::uintptr_t page, bool open) {
    DWORD old;
    VirtualProtect(reinterpret_cast<void *>(page), kPage, open ? PAGE_READWRITE : PAGE_NOACCESS, &old);
}

LONG CALLBACK on_exception(EXCEPTION_POINTERS *e) {
    EXCEPTION_RECORD *r = e->ExceptionRecord;
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2) {
        const std::uintptr_t at = static_cast<std::uintptr_t>(r->ExceptionInformation[1]);
        const std::uintptr_t page = at & ~(kPage - 1);
        if (!watched(page)) return EXCEPTION_CONTINUE_SEARCH;
        record(at, r->ExceptionInformation[0] == 1);
        protect(page, true);
        t_page = page;
        e->ContextRecord->EFlags |= 0x100;  // run the instruction once, then close the page again
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (r->ExceptionCode == EXCEPTION_SINGLE_STEP && t_page) {
        protect(t_page, false);
        t_page = 0;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void install() { AddVectoredExceptionHandler(1, on_exception); }
#else
struct sigaction g_old_segv;

void protect(std::uintptr_t page, bool open) { mprotect(reinterpret_cast<void *>(page), kPage, open ? PROT_READ | PROT_WRITE : PROT_NONE); }

void on_segv(int sig, siginfo_t *info, void *context) {
    const std::uintptr_t at = reinterpret_cast<std::uintptr_t>(info->si_addr);
    const std::uintptr_t page = at & ~(kPage - 1);
    if (!watched(page)) {
        sigaction(SIGSEGV, &g_old_segv, nullptr);
        raise(sig);
        return;
    }
    auto *uc = static_cast<ucontext_t *>(context);
    record(at, (uc->uc_mcontext.gregs[REG_ERR] & 2) != 0);
    protect(page, true);
    t_page = page;
    uc->uc_mcontext.gregs[REG_EFL] |= 0x100;
}

void on_trap(int, siginfo_t *, void *context) {
    auto *uc = static_cast<ucontext_t *>(context);
    uc->uc_mcontext.gregs[REG_EFL] &= ~0x100LL;
    if (t_page) {
        protect(t_page, false);
        t_page = 0;
    }
}

void install() {
    struct sigaction sa {};
    sa.sa_flags = SA_SIGINFO;
    sa.sa_sigaction = on_segv;
    sigaction(SIGSEGV, &sa, &g_old_segv);
    sa.sa_sigaction = on_trap;
    sigaction(SIGTRAP, &sa, nullptr);
}
#endif
#endif

void start() {
    g_started = true;
    const char *spec = std::getenv("PS2_WATCH");
    if (!spec || !*spec) return;
    for (const char *p = spec; *p;) {
        unsigned addr = 0, len = 0;
        int used = 0;
        if (std::sscanf(p, "%x:%x%n", &addr, &len, &used) != 2 || !len) break;
        g_ranges.push_back(Range{addr, addr + len});
        p += used;
        if (*p == ',') ++p;
    }
#ifdef PS2_WATCH_ON
    const std::uintptr_t ram = reinterpret_cast<std::uintptr_t>(g_ram);
    for (const Range &r : g_ranges)
        for (std::uintptr_t page = (ram + r.lo) & ~(kPage - 1); page < ram + r.hi; page += kPage)
            if (!watched(page)) g_pages.push_back(page);
    install();
    for (std::uintptr_t page : g_pages) protect(page, false);
    g_on = true;
    std::fprintf(stderr, "[watch] vigiando %zu trecho(s) da memoria (%zu paginas)\n", g_ranges.size(), g_pages.size());
#else
    std::fprintf(stderr, "[watch] PS2_WATCH nao funciona neste sistema\n");
#endif
}

}

void release() {
#ifdef PS2_WATCH_ON
    if (!g_on) return;
    g_on = false;
    for (std::uintptr_t page : g_pages) protect(page, true);
    g_pages.clear();
#endif
}

void on_frame() {
    if (!g_started) start();
    if (!g_on) return;
    const std::uint32_t frame = g_frame.fetch_add(1, std::memory_order_relaxed) + 1;
    const std::uint32_t count = std::min(g_count.load(std::memory_order_relaxed), kHits);
    // PS2_WATCH_MUDANCAS=1: also one line each time a watched word changes value, with the
    // last code that wrote it this frame (the list above shows each code only the first time).
    static const bool changes = [] {
        const char *e = std::getenv("PS2_WATCH_MUDANCAS");
        return e && *e && *e != '0';
    }();
    static std::map<std::uint32_t, std::uint32_t> last_value;
    std::map<std::uint32_t, Hit> writers;
    for (std::uint32_t k = g_printed; changes && k < count; ++k)
        if (g_hits[k].write) writers[g_hits[k].addr & ~3u] = g_hits[k];
    for (; g_printed < count; ++g_printed) {
        const Hit &h = g_hits[g_printed];
        auto [it, fresh] = g_seen.try_emplace(std::make_tuple(h.pc, h.ra, h.write), 0);
        if (++it->second == 1 && g_seen.size() <= 3000) {
            std::uint32_t value;
            {
                const Quiet quiet;
                std::memcpy(&value, g_ram + (h.addr & ~3u), 4);
            }
            std::fprintf(stderr, "[watch] q%u %s 0x%08X (palavra 0x%08X) pc 0x%08X ra 0x%08X\n", h.frame, h.write ? "escrita" : "leitura", h.addr, value, h.pc,
                         h.ra);
        }
    }
    if (changes) {
        const Quiet quiet;
        for (const Range &r : g_ranges)
            for (std::uint32_t at = r.lo & ~3u; at < r.hi; at += 4) {
                std::uint32_t now;
                std::memcpy(&now, g_ram + at, 4);
                auto [it, fresh] = last_value.try_emplace(at, now);
                if (fresh || it->second == now) continue;
                const auto w = writers.find(at);
                if (w != writers.end())
                    std::fprintf(stderr, "[watch] q%u mudou 0x%08X: 0x%08X -> 0x%08X (pc 0x%08X ra 0x%08X)\n", frame, at, it->second, now, w->second.pc, w->second.ra);
                else
                    std::fprintf(stderr, "[watch] q%u mudou 0x%08X: 0x%08X -> 0x%08X\n", frame, at, it->second, now);
                it->second = now;
            }
    }
    if (g_printed == kHits) {  // buffer full and printed: start over
        g_count.store(0);
        g_printed = 0;
    }
    if (frame % 500 == 0) std::fprintf(stderr, "[watch] q%u: %zu origens diferentes ate agora\n", frame, g_seen.size());
}

}
