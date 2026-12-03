#include "command/executor.h"

#include "command/helpers.h"
#include "db/db.h"
#include "net/socket.h"
#include "parser/resp.h"

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace corekv::executor {
namespace {

void handle_ping(net::ClientObject &client) {
  RESP::encode_simple_string(client, "PONG");
}

void handle_get(net::ClientObject &client, const RESP::DataBuffer &args) {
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

void handle_del(net::ClientObject &client, const RESP::DataBuffer &args) {
  if (args.size() < 2) {
    encode_wrong_arity(client, "del");
    return;
  }

  RESP::encode_integer(client, db::database.del(args_after_command(args)));
}

void handle_incr(net::ClientObject &client, const RESP::DataBuffer &args) {
  try {
    handle_increment(client, args, "incr", 1);
  } catch (const std::invalid_argument &e) {
    RESP::encode_simple_error(client, e.what());
  }
}

void handle_decr(net::ClientObject &client, const RESP::DataBuffer &args) {
  try {
    handle_increment(client, args, "decr", -1);
  } catch (const std::invalid_argument &e) {
    RESP::encode_simple_error(client, e.what());
  }
}

void handle_mget(net::ClientObject &client, const RESP::DataBuffer &args) {
  if (args.size() < 2) {
    encode_wrong_arity(client, "mget");
    return;
  }

  RESP::encode_array(client, db::database.mget(args_after_command(args)));
}

void handle_exists(net::ClientObject &client, const RESP::DataBuffer &args) {
  if (args.size() < 2) {
    encode_wrong_arity(client, "exists");
    return;
  }

  RESP::encode_integer(client, db::database.exists(args_after_command(args)));
}

void handle_rename(net::ClientObject &client, const RESP::DataBuffer &args) {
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

  if (!equals_ignore_case(args[2], "before") &&
      !equals_ignore_case(args[2], "after")) {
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

} // namespace

void execute_command(net::ClientObject &client, RESP::DataBuffer &args) {
  if (args.empty()) {
    RESP::encode_simple_error(client, "ERR empty command");
    return;
  }

  const std::string &cmd = args[0];
  if (equals_ignore_case(cmd, "ping")) {
    handle_ping(client);
  } else if (equals_ignore_case(cmd, "get")) {
    handle_get(client, args);
  } else if (equals_ignore_case(cmd, "set")) {
    handle_set(client, args);
  } else if (equals_ignore_case(cmd, "del")) {
    handle_del(client, args);
  } else if (equals_ignore_case(cmd, "incr")) {
    handle_incr(client, args);
  } else if (equals_ignore_case(cmd, "decr")) {
    handle_decr(client, args);
  } else if (equals_ignore_case(cmd, "mget")) {
    handle_mget(client, args);
  } else if (equals_ignore_case(cmd, "exists")) {
    handle_exists(client, args);
  } else if (equals_ignore_case(cmd, "rename")) {
    handle_rename(client, args);
  } else if (equals_ignore_case(cmd, "mset")) {
    handle_mset(client, args);
  } else if (equals_ignore_case(cmd, "lpush")) {
    handle_lpush(client, args);
  } else if (equals_ignore_case(cmd, "rpush")) {
    handle_rpush(client, args);
  } else if (equals_ignore_case(cmd, "lpop")) {
    handle_lpop(client, args);
  } else if (equals_ignore_case(cmd, "rpop")) {
    handle_rpop(client, args);
  } else if (equals_ignore_case(cmd, "llen")) {
    handle_llen(client, args);
  } else if (equals_ignore_case(cmd, "lset")) {
    handle_lset(client, args);
  } else if (equals_ignore_case(cmd, "lindex")) {
    handle_lindex(client, args);
  } else if (equals_ignore_case(cmd, "lrange")) {
    handle_lrange(client, args);
  } else if (equals_ignore_case(cmd, "lrem")) {
    handle_lrem(client, args);
  } else if (equals_ignore_case(cmd, "linsert")) {
    handle_linsert(client, args);
  } else {
    RESP::encode_simple_error(client, "ERR unknown command '" + cmd + "'");
  }
}

} // namespace corekv::executor
