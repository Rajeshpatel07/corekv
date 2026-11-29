#include "command/helpers.h"

#include "db/db.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace corekv::executor {

[[nodiscard]] bool equals_ignore_case(std::string_view left,
                                      std::string_view right) {
  return std::ranges::equal(left, right, [](char lhs, char rhs) {
    return std::tolower(static_cast<unsigned char>(lhs)) ==
           std::tolower(static_cast<unsigned char>(rhs));
  });
}

[[nodiscard]] std::span<const std::string>
args_after_command(const RESP::DataBuffer &args) {
  return std::span<const std::string>{args}.subspan(1);
}

[[nodiscard]] std::span<std::string>
args_after_command(RESP::DataBuffer &args) {
  return std::span<std::string>{args}.subspan(1);
}

void encode_wrong_arity(net::ClientObject &client, std::string_view command) {
  RESP::encode_simple_error(client, "ERR wrong number of arguments for '" +
                                        std::string{command} + "' command");
}

void handle_increment(net::ClientObject &client, const RESP::DataBuffer &args,
                      std::string_view command, std::int64_t delta) {
  if (args.size() != 2) {
    encode_wrong_arity(client, command);
    return;
  }

  const db::IncrResult result = db::database.incr(args[1], delta);
  switch (result.status) {
  case db::IncrStatus::ok:
    RESP::encode_integer(client, result.value);
    return;
  case db::IncrStatus::invalid:
    RESP::encode_simple_error(client,
                              "ERR value is not an integer or out of range");
    return;
  case db::IncrStatus::overflow:
    RESP::encode_simple_error(client,
                              "ERR increment or decrement would overflow");
    return;
  }
}

} // namespace corekv::executor
