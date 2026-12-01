// SHA-256. On Windows the CNG provider (bcrypt) is used, which takes advantage
// of SHA-NI when present; elsewhere a small portable implementation is used.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace nnl {

class Sha256 {
public:
    Sha256();
    ~Sha256();
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;
    void update(const void* data, size_t size);
    std::string hexDigest();  // lower-case hex, finalizes the hash
private:
    struct State;
    std::unique_ptr<State> state;
};

std::string sha256Hex(const void* data, size_t size);
std::string sha256Hex(const std::string& data);

}  // namespace nnl
