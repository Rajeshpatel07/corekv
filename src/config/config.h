#pragma once

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <thread>

namespace corekv {

struct Config {
  std::uint16_t port{8080};
  std::uint16_t threads{std::max<std::uint16_t>(
      1, static_cast<std::uint16_t>(std::thread::hardware_concurrency()))};
  std::uint16_t shards{std::max<std::uint16_t>(
      1, static_cast<std::uint16_t>(std::thread::hardware_concurrency()))};

  void set_port(std::uint16_t value) { port = value; }

  void set_threads(std::uint16_t value) {
    if (value == 0 || value > kMaxCount) {
      throw std::invalid_argument{"--threads must be between 1 and " +
                                  std::to_string(kMaxCount)};
    }
    threads = value;
  }

  void set_shards(std::uint16_t value) {
    if (value == 0 || value > kMaxCount) {
      throw std::invalid_argument{"--shards must be between 1 and " +
                                  std::to_string(kMaxCount)};
    }
    shards = value;
  }

private:
  static constexpr std::uint16_t kMaxCount = 1024;
};

// The single configuration object, shared by the CLI and the server.
inline Config config;

} // namespace corekv
