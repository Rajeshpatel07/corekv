#pragma once

#include "net/socket.h"
#include "parser/resp.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace corekv::executor {

[[nodiscard]] std::span<const std::string>
args_after_command(const RESP::DataBuffer &args);

[[nodiscard]] std::span<std::string> args_after_command(RESP::DataBuffer &args);

void encode_wrong_arity(net::ClientObject &client, std::string_view command);

// Shared implementation for INCR and DECR.
void handle_increment(net::ClientObject &client, const RESP::DataBuffer &args,
                      std::string_view command, std::int64_t delta);

} // namespace corekv::executor
