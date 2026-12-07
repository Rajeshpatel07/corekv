#include "cli/cli.h"
#include "utils/utils.h"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace corekv::cli {
namespace {

template <typename Integer>
[[nodiscard]] Integer parse_option(std::string_view text,
                                   std::string_view option) {
  if (const auto value = utils::try_parse_number<Integer>(text)) {
    return *value;
  }
  throw std::invalid_argument{std::string{option} + " expects a number, got '" +
                              std::string{text} + "'"};
}

void print_help() {
  std::cout << "Usage: corekv [options]\n\n"
            << "Options:\n"
            << "  --port,   -p <port>  Port to listen on (default 8080)\n"
            << "  --threads, -t <n>    Number of worker threads\n"
            << "  --shards,  -s <n>    Number of database shards\n"
            << "  --help,    -h        Print this help and exit\n";
}

} // namespace

bool parse_args(int argc, char *argv[], Config &cfg) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg{argv[i]};
    if (arg == "--help" || arg == "-h") {
      print_help();
      return false;
    }
  }

  if (argc % 2 == 0) {
    throw std::invalid_argument{
        "options must be given as <flag> <value> pairs"};
  }

  for (int i = 1; i < argc; i += 2) {
    const std::string_view flag{argv[i]};
    const std::string_view value{argv[i + 1]};

    if (flag == "--threads" || flag == "-t") {
      cfg.set_threads(parse_option<std::uint16_t>(value, flag));
    } else if (flag == "--port" || flag == "-p") {
      cfg.set_port(parse_option<std::uint16_t>(value, flag));
    } else if (flag == "--shards" || flag == "-s") {
      cfg.set_shards(parse_option<std::uint16_t>(value, flag));
    } else {
      throw std::invalid_argument{"unknown option: " + std::string{flag}};
    }
  }
  return true;
}

} // namespace corekv::cli
