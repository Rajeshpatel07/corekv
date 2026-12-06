#pragma once

#include "config/config.h"

namespace corekv::cli {

// Applies command-line options to `cfg`. Returns false when help was printed
// and the caller should exit without starting the server.
[[nodiscard]] bool parse_args(int argc, char *argv[], Config &cfg);

} // namespace corekv::cli
