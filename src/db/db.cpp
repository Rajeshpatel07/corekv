#include "db/db.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace corekv::db {
namespace {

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

} // namespace

Database::Database()
    : shards(std::max<std::size_t>(1, std::thread::hardware_concurrency())) {}

[[nodiscard]] Database::KeyInfo
Database::make_key(std::string_view name) const noexcept {
  const std::uint64_t hash = hash_key(name);
  return {name, hash, hash % shards.size()};
}

[[nodiscard]] Entry *Database::find(const KeyInfo &key) {
  Entry probe;
  probe.key = key.name;
  probe.node.h_code = key.hash;

  HashNode *node = shards[key.shard].map.lookup(&probe.node);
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
    throw std::invalid_argument(
        "WRONGTYPE Operation against a key holding the wrong kind of value");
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
    throw std::invalid_argument(
        "WRONGTYPE Operation against a key holding the wrong kind of value");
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

Database database;
} // namespace corekv::db
