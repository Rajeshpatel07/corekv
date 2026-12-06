#include "cli/cli.h"
#include "config/config.h"
#include "server/server.h"

#include <cstdlib>
#include <exception>
#include <iostream>

int main(int argc, char *argv[]) {
  try {
    if (!corekv::cli::parse_args(argc, argv, corekv::config)) {
      return EXIT_SUCCESS;
    }

    corekv::server::Server server;
    server.run();
  } catch (const std::exception &error) {
    std::cerr << "fatal: " << error.what() << '\n';
    return EXIT_FAILURE;
  }

  return EXIT_SUCCESS;
}
