#include "db/db.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace corekv::db {
namespace {

constexpr const char *kWrongType =
    "WRONGTYPE Operation against a key holding the wrong kind of value";

[[nodiscard]] bool equals_ignore_case(std::string_view left,
                                      std::string_view right) {
  return std::equal(left.begin(), left.end(), right.begin(), right.end(),
                    [](char a, char b) {
                      return std::tolower(static_cast<unsigned char>(a)) ==
                             std::tolower(static_cast<unsigned char>(b));
                    });
}

[[nodiscard]] bool has_canonical_integer_syntax(std::string_view value) {
  if (value.empty()) {
    return false;
  }

  const bool negative = value.front() == '-';
  if (negative) {
    value.remove_prefix(1);
    if (value.empty()) {
      return false;
    }
  }

  if (value.front() == '0') {
    return !negative && value.size() == 1;
  }
  return true;
}

[[nodiscard]] IncrStatus increment_int64(std::string_view num,
                                         std::int64_t addend,
                                         std::int64_t &result) noexcept {
  if (!has_canonical_integer_syntax(num)) {
    return IncrStatus::invalid;
  }

  std::int64_t parsed = 0;
  const auto [ptr, ec] =
      std::from_chars(num.data(), num.data() + num.size(), parsed);
  if (ec != std::errc() || ptr != num.data() + num.size()) {
    return IncrStatus::invalid;
  }

  if (addend > 0 &&
      parsed > std::numeric_limits<std::int64_t>::max() - addend) {
    return IncrStatus::overflow;
  }
  if (addend < 0 &&
      parsed < std::numeric_limits<std::int64_t>::min() - addend) {
    return IncrStatus::overflow;
  }

  result = parsed + addend;
  return IncrStatus::ok;
}

const std::string *get_string(const Value &val) {
  return std::get_if<std::string>(&val);
}

HashList &require_list(Value &val) {
  auto *slot = std::get_if<std::unique_ptr<HashList>>(&val);
  if (slot == nullptr || !*slot) {
    throw std::invalid_argument(kWrongType);
  }
  return *slot->get();
}

} // namespace

Database::Database() : shards(1) {}

void Database::init(std::uint16_t shard_count) {
  if (shard_count == 0) {
    throw std::invalid_argument{"shard count must be positive"};
  }
  shards = std::vector<Shard>(shard_count);
}

void init_db(std::uint16_t shard_count) { database.init(shard_count); }

[[nodiscard]] Database::KeyInfo
Database::make_key(std::string_view name) const noexcept {
  const std::uint64_t hash = hash_key(name);
  return {name, hash, hash % shards.size()};
}

[[nodiscard]] Entry *Database::find(const KeyInfo &key) {
  HashNode *node = shards[key.shard].map.lookup(key.name, key.hash);
  return node == nullptr ? nullptr : CONTAINER_OF(node, Entry, node);
}

void Database::insert(const KeyInfo &key, std::string value) {
  auto entry = std::make_unique<Entry>();
  entry->key = key.name;
  entry->val = std::move(value);
  entry->node.h_code = key.hash;
  shards[key.shard].map.insert(&entry->node);
  static_cast<void>(entry.release());
}

Entry *Database::insert_list(const KeyInfo &key) {
  auto entry = std::make_unique<Entry>();
  entry->key = key.name;
  entry->val = std::make_unique<HashList>();
  entry->node.h_code = key.hash;
  shards[key.shard].map.insert(&entry->node);
  return entry.release();
}

[[nodiscard]] std::vector<std::unique_lock<std::mutex>>
Database::lock_keys(std::span<const KeyInfo> keys) {
  std::vector<std::size_t> shards_to_lock;
  shards_to_lock.reserve(keys.size());

  for (const KeyInfo &key : keys) {
    shards_to_lock.push_back(key.shard);
  }

  std::sort(shards_to_lock.begin(), shards_to_lock.end());
  shards_to_lock.erase(
      std::unique(shards_to_lock.begin(), shards_to_lock.end()),
      shards_to_lock.end());

  std::vector<std::unique_lock<std::mutex>> locks;
  locks.reserve(shards_to_lock.size());
  for (const std::size_t shard : shards_to_lock) {
    locks.emplace_back(shards[shard].mutex);
  }
  return locks;
}

[[nodiscard]] std::optional<std::string> Database::get(std::string_view key) {
  const KeyInfo info = make_key(key);
  const std::lock_guard<std::mutex> lock{shards[info.shard].mutex};

  const Entry *entry = find(info);
  if (entry == nullptr) {
    return std::nullopt;
  }
  const std::string *valueptr{get_string(entry->val)};

  if (valueptr == nullptr) {
    throw std::invalid_argument(kWrongType);
  }

  return *valueptr;
}

void Database::set(std::string_view key, std::string value) {
  const KeyInfo info = make_key(key);
  const std::lock_guard<std::mutex> lock{shards[info.shard].mutex};

  Entry *entry = find(info);
  if (entry != nullptr) {
    entry->val = std::move(value);
    return;
  }
  insert(info, std::move(value));
}

[[nodiscard]] std::int64_t Database::del(std::span<const std::string> keys) {
  std::vector<KeyInfo> infos;
  infos.reserve(keys.size());
  for (const std::string &key : keys) {
    infos.push_back(make_key(key));
  }

  const auto locks = lock_keys(infos);

  std::int64_t removed = 0;
  for (const KeyInfo &info : infos) {
    Entry *entry = find(info);
    if (entry == nullptr) {
      continue;
    }

    if (shards[info.shard].map.remove(&entry->node) != nullptr) {
      delete entry;
      ++removed;
    }
  }
  return removed;
}

[[nodiscard]] IncrResult Database::incr(std::string_view key, std::int64_t by) {
  const KeyInfo info = make_key(key);
  const std::lock_guard<std::mutex> lock{shards[info.shard].mutex};

  Entry *entry = find(info);
  if (entry == nullptr) {
    insert(info, std::to_string(by));
    return {IncrStatus::ok, by};
  }

  const std::string *valueptr{get_string(entry->val)};
  if (valueptr == nullptr) {
    throw std::invalid_argument(kWrongType);
  }

  std::int64_t value = 0;
  const IncrStatus status = increment_int64(*valueptr, by, value);
  if (status != IncrStatus::ok) {
    return {status, 0};
  }

  entry->val = std::to_string(value);
  return {IncrStatus::ok, value};
}

[[nodiscard]] std::vector<std::optional<std::string>>
Database::mget(std::span<const std::string> keys) {
  std::vector<KeyInfo> infos;
  infos.reserve(keys.size());
  for (const std::string &key : keys) {
    infos.push_back(make_key(key));
  }

  const auto locks = lock_keys(infos);

  std::vector<std::optional<std::string>> values;
  values.reserve(keys.size());
  for (const KeyInfo &info : infos) {
    const Entry *entry = find(info);
    if (entry == nullptr) {
      values.emplace_back(std::nullopt);
    } else if (const std::string *value = get_string(entry->val)) {
      values.emplace_back(*value);
    } else {
      values.emplace_back(std::nullopt);
    }
  }
  return values;
}

[[nodiscard]] std::int64_t Database::exists(std::span<const std::string> keys) {
  std::vector<KeyInfo> infos;
  infos.reserve(keys.size());
  for (const std::string &key : keys) {
    infos.push_back(make_key(key));
  }

  const auto locks = lock_keys(infos);

  std::int64_t count = 0;
  for (const KeyInfo &info : infos) {
    if (find(info) != nullptr) {
      ++count;
    }
  }
  return count;
}

[[nodiscard]] bool Database::rename(std::string_view old_key,
                                    std::string_view new_key) {
  const std::array<KeyInfo, 2> keys{make_key(old_key), make_key(new_key)};
  const auto locks = lock_keys(keys);

  Entry *entry = find(keys[0]);
  if (entry == nullptr) {
    return false;
  }

  if (old_key == new_key) {
    return true;
  }

  if (Entry *existing = find(keys[1]); existing != nullptr) {
    static_cast<void>(shards[keys[1].shard].map.remove(&existing->node));
    delete existing;
  }

  static_cast<void>(shards[keys[0].shard].map.remove(&entry->node));
  entry->key = new_key;
  entry->node.h_code = keys[1].hash;
  shards[keys[1].shard].map.insert(&entry->node);
  return true;
}

void Database::mset(std::span<std::string> key_values) {
  std::vector<KeyInfo> keys;
  keys.reserve(key_values.size() / 2);
  for (std::size_t i = 0; i + 1 < key_values.size(); i += 2) {
    keys.push_back(make_key(key_values[i]));
  }

  const auto locks = lock_keys(keys);

  for (std::size_t i = 0; i + 1 < key_values.size(); i += 2) {
    const KeyInfo &key = keys[i / 2];
    std::string &value = key_values[i + 1];

    Entry *entry = find(key);
    if (entry != nullptr) {
      entry->val = std::move(value);
    } else {
      insert(key, std::move(value));
    }
  }
}

std::int64_t Database::lpush(std::span<std::string> key_values) {
  const KeyInfo info{make_key(key_values[0])};
  const std::lock_guard<std::mutex> lock{shards[info.shard].mutex};

  Entry *entry = find(info);
  if (entry == nullptr) {
    entry = insert_list(info);
  }

  auto &list = require_list(entry->val).list;
  list.insert(list.begin(), std::make_move_iterator(key_values.rbegin()),
              std::make_move_iterator(key_values.rend() - 1));
  return static_cast<std::int64_t>(list.size());
}

std::int64_t Database::rpush(std::span<std::string> key_values) {
  const KeyInfo info{make_key(key_values[0])};
  const std::lock_guard<std::mutex> lock{shards[info.shard].mutex};

  Entry *entry = find(info);
  if (entry == nullptr) {
    entry = insert_list(info);
  }

  auto &list = require_list(entry->val).list;
  list.insert(list.end(), std::make_move_iterator(key_values.begin() + 1),
              std::make_move_iterator(key_values.end()));
  return static_cast<std::int64_t>(list.size());
}

[[nodiscard]] std::vector<std::optional<std::string>>
Database::lpop(std::span<std::string> key_values) {
  const KeyInfo info{make_key(key_values[0])};
  const std::lock_guard<std::mutex> lock{shards[info.shard].mutex};

  std::vector<std::optional<std::string>> values;
  Entry *entry = find(info);
  if (entry == nullptr) {
    return values;
  }

  std::size_t len = 1;
  if (key_values.size() > 1) {
    len = parse_number<std::size_t>(
        key_values[1], "ERR value is out of range, must be positive");
  }
  values.reserve(len);

  auto &list = require_list(entry->val).list;
  std::size_t popped = 0;
  while (popped < len && !list.empty()) {
    values.emplace_back(std::move(list.front()));
    list.pop_front();
    ++popped;
  }

  if (list.empty()) {
    if (shards[info.shard].map.remove(&entry->node) != nullptr) {
      delete entry;
    }
  }
  return values;
}

[[nodiscard]] std::vector<std::optional<std::string>>
Database::rpop(std::span<std::string> key_values) {
  const KeyInfo info{make_key(key_values[0])};
  const std::lock_guard<std::mutex> lock{shards[info.shard].mutex};

  std::vector<std::optional<std::string>> values;
  Entry *entry = find(info);
  if (entry == nullptr) {
    return values;
  }

  std::size_t len = 1;
  if (key_values.size() > 1) {
    len = parse_number<std::size_t>(
        key_values[1], "ERR value is out of range, must be positive");
  }
  values.reserve(len);

  auto &list = require_list(entry->val).list;
  std::size_t popped = 0;
  while (popped < len && !list.empty()) {
    values.emplace_back(std::move(list.back()));
    list.pop_back();
    ++popped;
  }

  if (list.empty()) {
    if (shards[info.shard].map.remove(&entry->node) != nullptr) {
      delete entry;
    }
  }
  return values;
}

[[nodiscard]] std::int64_t Database::llen(std::string_view key) {
  const KeyInfo info{make_key(key)};
  std::lock_guard<std::mutex> lock{shards[info.shard].mutex};

  Entry *entry = find(info);
  if (entry == nullptr) {
    return 0;
  }

  auto &list = require_list(entry->val).list;
  return static_cast<std::int64_t>(list.size());
}

[[nodiscard]] std::optional<std::string>
Database::lindex(std::string_view key, std::string_view index) {
  const KeyInfo info{make_key(key)};
  std::lock_guard<std::mutex> lock{shards[info.shard].mutex};

  Entry *entry = find(info);
  if (entry == nullptr) {
    return std::nullopt;
  }

  const std::int64_t idx = parse_number<std::int64_t>(
      index, "ERR value is not an integer or out of range");
  const auto &list = require_list(entry->val).list;
  const std::int64_t size = static_cast<std::int64_t>(list.size());
  if (idx >= size || idx < -size) {
    return std::nullopt;
  }

  const std::size_t resolved =
      static_cast<std::size_t>(idx < 0 ? size + idx : idx);
  return list[resolved];
}

void Database::lset(std::span<std::string> key_values) {
  const KeyInfo info{make_key(key_values[0])};
  const std::lock_guard<std::mutex> lock{shards[info.shard].mutex};

  Entry *entry = find(info);
  if (entry == nullptr) {
    throw std::invalid_argument("ERR no such key");
  }

  auto &list = require_list(entry->val).list;
  const std::int64_t idx = parse_number<std::int64_t>(
      key_values[1], "ERR value is not an integer or out of range");
  if (idx < 0 || idx >= static_cast<std::int64_t>(list.size())) {
    throw std::invalid_argument("ERR index out of range");
  }

  list[static_cast<std::size_t>(idx)] = std::move(key_values[2]);
}

[[nodiscard]] std::vector<std::optional<std::string>>
Database::lrange(std::span<std::string> key_values) {
  const KeyInfo info{make_key(key_values[0])};
  const std::lock_guard<std::mutex> lock{shards[info.shard].mutex};

  std::vector<std::optional<std::string>> values;
  Entry *entry = find(info);
  if (entry == nullptr) {
    return values;
  }

  auto &list = require_list(entry->val).list;
  const std::int64_t size = static_cast<std::int64_t>(list.size());

  std::int64_t start = parse_number<std::int64_t>(
      key_values[1], "ERR value is not an integer or out of range");
  std::int64_t end = parse_number<std::int64_t>(
      key_values[2], "ERR value is not an integer or out of range");

  // Resolve negative offsets from the tail, clamping like Redis/Valkey.
  if (end < 0) {
    if (end < -size) {
      return values;
    }
    end += size;
  }
  if (start < 0) {
    start = (start < -size) ? 0 : size + start;
  }
  if (start > end || start >= size) {
    return values;
  }
  if (end >= size) {
    end = size - 1;
  }

  values.reserve(static_cast<std::size_t>(end - start + 1));
  for (std::int64_t i = start; i <= end; ++i) {
    values.emplace_back(list[static_cast<std::size_t>(i)]);
  }
  return values;
}

[[nodiscard]] std::int64_t Database::lrem(std::span<std::string> key_values) {
  const KeyInfo info{make_key(key_values[0])};
  const std::lock_guard<std::mutex> lock{shards[info.shard].mutex};

  Entry *entry = find(info);
  if (entry == nullptr) {
    return 0;
  }

  const std::int64_t count = parse_number<std::int64_t>(
      key_values[1], "ERR value is not an integer or out of range");
  const std::string &target = key_values[2];
  auto &list = require_list(entry->val).list;

  // A negative count removes from the tail; zero removes every match.
  const std::int64_t limit = count == std::numeric_limits<std::int64_t>::min()
                                 ? std::numeric_limits<std::int64_t>::max()
                                 : (count < 0 ? -count : count);
  std::int64_t removed = 0;

  if (count < 0) {
    for (std::int64_t i = static_cast<std::int64_t>(list.size()) - 1;
         i >= 0 && removed < limit; --i) {
      if (list[static_cast<std::size_t>(i)] == target) {
        list.erase(list.begin() + i);
        ++removed;
      }
    }
  } else {
    for (auto it = list.begin();
         it != list.end() && (limit == 0 || removed < limit);) {
      if (*it == target) {
        it = list.erase(it);
        ++removed;
      } else {
        ++it;
      }
    }
  }

  if (list.empty()) {
    if (shards[info.shard].map.remove(&entry->node) != nullptr) {
      delete entry;
    }
  }
  return removed;
}

[[nodiscard]] std::int64_t
Database::linsert(std::span<std::string> key_values) {
  const KeyInfo info{make_key(key_values[0])};
  const std::lock_guard<std::mutex> lock{shards[info.shard].mutex};

  Entry *entry = find(info);
  if (entry == nullptr) {
    return 0;
  }

  const std::string &direction = key_values[1];
  const std::string &pivot = key_values[2];
  auto &list = require_list(entry->val).list;

  for (std::size_t i = 0; i < list.size(); ++i) {
    if (list[i] != pivot) {
      continue;
    }
    const std::size_t pos = equals_ignore_case(direction, "before") ? i : i + 1;
    list.insert(list.begin() + static_cast<std::ptrdiff_t>(pos),
                std::move(key_values[3]));
    return static_cast<std::int64_t>(list.size());
  }

  return -1;
}

Database database;
} // namespace corekv::db
