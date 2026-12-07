#include "command/executor.h"

#include "command/helpers.h"
#include "db/db.h"
#include "net/socket.h"
#include "parser/resp.h"

#include "utils/utils.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace corekv::executor {
namespace {

void handle_ping(net::ClientObject &client, RESP::DataBuffer &) {
  RESP::encode_simple_string(client, "PONG");
}

void handle_get(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.size() != 2) {
    encode_wrong_arity(client, "get");
    return;
  }

  try {
    const std::optional<std::string> value = db::database.get(args[1]);
    if (!value.has_value()) {
      RESP::encode_null_bulk_string(client);
      return;
    }
    RESP::encode_bulk_string(client, value.value());
  } catch (const std::invalid_argument &e) {
    RESP::encode_simple_error(client, e.what());
  }
}

void handle_set(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.size() != 3) {
    encode_wrong_arity(client, "set");
    return;
  }

  db::database.set(args[1], std::move(args[2]));
  RESP::encode_simple_string(client, "OK");
}

void handle_del(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.size() < 2) {
    encode_wrong_arity(client, "del");
    return;
  }

  RESP::encode_integer(client, db::database.del(args_after_command(args)));
}

void handle_incr(net::ClientObject &client, RESP::DataBuffer &args) {
  try {
    handle_increment(client, args, "incr", 1);
  } catch (const std::invalid_argument &e) {
    RESP::encode_simple_error(client, e.what());
  }
}

void handle_decr(net::ClientObject &client, RESP::DataBuffer &args) {
  try {
    handle_increment(client, args, "decr", -1);
  } catch (const std::invalid_argument &e) {
    RESP::encode_simple_error(client, e.what());
  }
}

void handle_mget(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.size() < 2) {
    encode_wrong_arity(client, "mget");
    return;
  }

  RESP::encode_array(client, db::database.mget(args_after_command(args)));
}

void handle_exists(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.size() < 2) {
    encode_wrong_arity(client, "exists");
    return;
  }

  RESP::encode_integer(client, db::database.exists(args_after_command(args)));
}

void handle_rename(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.size() != 3) {
    encode_wrong_arity(client, "rename");
    return;
  }

  if (db::database.rename(args[1], args[2])) {
    RESP::encode_simple_string(client, "OK");
  } else {
    RESP::encode_simple_error(client, "ERR no such key");
  }
}

void handle_mset(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.size() < 3 || args.size() % 2 == 0) {
    encode_wrong_arity(client, "mset");
    return;
  }

  db::database.mset(args_after_command(args));
  RESP::encode_simple_string(client, "OK");
}

void handle_lpush(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.size() < 3) {
    encode_wrong_arity(client, "lpush");
    return;
  }

  try {
    RESP::encode_integer(client, db::database.lpush(args_after_command(args)));
  } catch (const std::invalid_argument &e) {
    RESP::encode_simple_error(client, e.what());
  }
}

void handle_rpush(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.size() < 3) {
    encode_wrong_arity(client, "rpush");
    return;
  }

  try {
    RESP::encode_integer(client, db::database.rpush(args_after_command(args)));
  } catch (const std::invalid_argument &e) {
    RESP::encode_simple_error(client, e.what());
  }
}

void handle_lpop(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.size() < 2 || args.size() > 3) {
    encode_wrong_arity(client, "lpop");
    return;
  }

  try {
    const auto res = db::database.lpop(args_after_command(args));
    if (args.size() == 2) {
      if (res.empty() || !res.front().has_value()) {
        RESP::encode_null_bulk_string(client);
      } else {
        RESP::encode_bulk_string(client, *res.front());
      }
      return;
    }
    RESP::encode_array(client, res);
  } catch (const std::invalid_argument &e) {
    RESP::encode_simple_error(client, e.what());
  }
}

void handle_rpop(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.size() < 2 || args.size() > 3) {
    encode_wrong_arity(client, "rpop");
    return;
  }

  try {
    const auto res = db::database.rpop(args_after_command(args));
    if (args.size() == 2) {
      if (res.empty() || !res.front().has_value()) {
        RESP::encode_null_bulk_string(client);
      } else {
        RESP::encode_bulk_string(client, *res.front());
      }
      return;
    }
    RESP::encode_array(client, res);
  } catch (const std::invalid_argument &e) {
    RESP::encode_simple_error(client, e.what());
  }
}

void handle_llen(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.size() != 2) {
    encode_wrong_arity(client, "llen");
    return;
  }

  try {
    RESP::encode_integer(client, db::database.llen(args[1]));
  } catch (const std::invalid_argument &e) {
    RESP::encode_simple_error(client, e.what());
  }
}

void handle_lindex(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.size() != 3) {
    encode_wrong_arity(client, "lindex");
    return;
  }
  try {
    const std::optional<std::string> value =
        db::database.lindex(args[1], args[2]);

    if (!value.has_value()) {
      RESP::encode_null_bulk_string(client);
      return;
    }

    RESP::encode_bulk_string(client, value.value());
  } catch (const std::invalid_argument &e) {
    RESP::encode_simple_error(client, e.what());
  }
}

void handle_lset(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.size() != 4) {
    encode_wrong_arity(client, "lset");
    return;
  }

  try {
    db::database.lset(args_after_command(args));
    RESP::encode_simple_string(client, "OK");
  } catch (const std::invalid_argument &e) {
    RESP::encode_simple_error(client, e.what());
  }
}

void handle_lrange(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.size() != 4) {
    encode_wrong_arity(client, "lrange");
    return;
  }

  try {
    auto res = db::database.lrange(args_after_command(args));
    if (res.empty()) {
      RESP::encode_array(client, {});
      return;
    }
    RESP::encode_array(client, res);
  } catch (const std::invalid_argument &e) {
    RESP::encode_simple_error(client, e.what());
  }
}

void handle_lrem(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.size() != 4) {
    encode_wrong_arity(client, "lrem");
    return;
  }

  try {
    RESP::encode_integer(client, db::database.lrem(args_after_command(args)));
  } catch (const std::invalid_argument &e) {
    RESP::encode_simple_error(client, e.what());
  }
}

void handle_linsert(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.size() != 5) {
    encode_wrong_arity(client, "linsert");
    return;
  }

  if (!utils::equals_ignore_case(args[2], "before") &&
      !utils::equals_ignore_case(args[2], "after")) {
    RESP::encode_simple_error(client, "ERR syntax error");
    return;
  }

  try {
    RESP::encode_integer(client,
                         db::database.linsert(args_after_command(args)));
  } catch (const std::invalid_argument &e) {
    RESP::encode_simple_error(client, e.what());
  }
}

using CommandHandler = void (*)(net::ClientObject &, RESP::DataBuffer &);

const std::unordered_map<std::string_view, CommandHandler> commands{
    {"ping", handle_ping},     {"get", handle_get},
    {"set", handle_set},       {"del", handle_del},
    {"incr", handle_incr},     {"decr", handle_decr},
    {"mget", handle_mget},     {"exists", handle_exists},
    {"rename", handle_rename}, {"mset", handle_mset},
    {"lpush", handle_lpush},   {"rpush", handle_rpush},
    {"lpop", handle_lpop},     {"rpop", handle_rpop},
    {"llen", handle_llen},     {"lset", handle_lset},
    {"lindex", handle_lindex}, {"lrange", handle_lrange},
    {"lrem", handle_lrem},     {"linsert", handle_linsert}};

} // namespace

void execute_command(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.empty()) {
    RESP::encode_simple_error(client, "ERR empty command");
    return;
  }

  const std::string &cmd = args[0];
  auto unknown = [&] {
    RESP::encode_simple_error(client, "ERR unknown command '" + cmd + "'");
  };

  constexpr std::size_t kMaxCommandLength = 32;
  if (cmd.size() > kMaxCommandLength) {
    unknown();
    return;
  }

  std::array<char, kMaxCommandLength> lowered{};
  std::transform(cmd.begin(), cmd.end(), lowered.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });

  const std::string_view key{lowered.data(), cmd.size()};
  if (auto it = commands.find(key); it != commands.end()) {
    it->second(client, args);
  } else {
    unknown();
  }
}

} // namespace corekv::executor
