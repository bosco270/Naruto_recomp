#pragma once
#include <string>
#include <vector>

#include "platform.hpp"

namespace nnl {
// Runs a CLI mode when one is present in `args` (UTF-8, without argv[0]).
// Sets `handled` to false when there is no CLI mode, so the GUI should open.
int runCli(const std::vector<std::string>& args, bool& handled);
fs::path resourceRoot(const std::vector<std::string>& args);
}  // namespace nnl
