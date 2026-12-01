#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ps2::disc {

inline constexpr std::uint32_t kSector = 2048;

struct Entry {
    std::uint32_t sector;
    std::uint32_t size;
    bool directory;
};

using Reader = std::function<std::size_t(std::uint64_t offset, void *out, std::size_t size)>;
using Probe = std::function<bool(std::uint64_t offset, std::size_t size)>;

bool open(const std::string &path);
bool open(const std::string &name, std::uint64_t size, Reader reader, Probe probe = {});
bool is_open();
bool read(std::uint32_t sector, std::uint32_t count, void *out);
bool ready(std::uint32_t sector, std::uint32_t count);
std::optional<Entry> find(const std::string &path);
// Grows a file's size (mods append data past the end of the image to a file, e.g. sound banks).
void grow(const std::string &path, std::uint32_t size);
std::uint32_t layer1_start();
std::uint64_t sector_count();
// Fills a sector instead of the disc image (mods folder); returns false to leave it alone.
using Overlay = bool (*)(std::uint32_t sector, void *out);
void set_overlay(Overlay overlay);

}
