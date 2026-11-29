#pragma once

#include "net/socket.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace corekv::net {
struct ClientObject;
}

namespace corekv::parser {

enum class IoResult : std::uint8_t {
  ok,
  would_block,
  closed,
};

void read_from_buffer(const std::vector<uint8_t> &src, uint8_t *dist,
                      std::size_t size, std::size_t &read_offset);

void parser_handler(net::ClientObject &client);

[[nodiscard]] IoResult read_from_client(net::ClientObject &client);
[[nodiscard]] IoResult write_to_client(net::ClientObject &client);

} // namespace corekv::parser
