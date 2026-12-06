#pragma once

#include "db/hashtable.h"

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace corekv::db {

constexpr std::uint64_t kFnvPrime64 = 1099511628211ULL;
constexpr std::uint64_t kFnvOffsetBasis64 = 14695981039346656037ULL;

[[nodiscard]] inline std::uint64_t hash_key(std::string_view key) noexcept {
  std::uint64_t hash = kFnvOffsetBasis64;

  for (const char byte : key) {
    hash ^= static_cast<std::uint8_t>(byte);
    hash *= kFnvPrime64;
  }

  // MurmurHash3 finalizer: improve avalanche so sequential keys spread evenly.
  hash ^= hash >> 33;
  hash *= 0xff51afd7ed558ccdULL;
  hash ^= hash >> 33;
  hash *= 0xc4ceb9fe1a85ec53ULL;
  hash ^= hash >> 33;
  return hash;
}

template <typename Integer>
[[nodiscard]] Integer parse_number(std::string_view text, const char *what) {
  Integer value{};
  const char *first = text.data();
  const char *last = first + text.size();
  const auto [end, error] = std::from_chars(first, last, value);
  if (error != std::errc{} || end != last) {
    throw std::invalid_argument(what);
  }
  return value;
}

struct Shard {
  std::mutex mutex;
  HashMap map;
};

enum class IncrStatus { ok, invalid, overflow };

struct IncrResult {
  IncrStatus status;
  std::int64_t value{};
};

class Database {
public:
  Database();
  // Called by the server at startup with the configured shard count.
  void init(std::uint16_t shard_count);
  Database(const Database &) = delete;
  Database &operator=(const Database &) = delete;
  Database(Database &&) = delete;
  Database &operator=(Database &&) = delete;
  ~Database() = default;

  [[nodiscard]] std::optional<std::string> get(std::string_view key);
  // Takes ownership of `value`, allowing callers to move decoded arguments.
  void set(std::string_view key, std::string value);
  [[nodiscard]] std::int64_t del(std::span<const std::string> keys);
  [[nodiscard]] IncrResult incr(std::string_view key, std::int64_t by);
  // Returns owned values: shard locks are released before the reply is encoded.
  [[nodiscard]] std::vector<std::optional<std::string>>
  mget(std::span<const std::string> keys);
  [[nodiscard]] std::int64_t exists(std::span<const std::string> keys);
  [[nodiscard]] bool rename(std::string_view old_key, std::string_view new_key);
  // Consumes the values in `key_values`; keys are copied into the database.
  void mset(std::span<std::string> key_values);

  // List commands consume the values in `key_values` (they are moved into
  // storage). `key_values[0]` is the key; the rest are list elements.
  // Push commands return the resulting list length.
  [[nodiscard]] std::int64_t lpush(std::span<std::string> key_values);
  [[nodiscard]] std::int64_t rpush(std::span<std::string> key_values);
  // For pop commands, `key_values[1]` is an optional count (default 1).
  [[nodiscard]] std::vector<std::optional<std::string>>
  lpop(std::span<std::string> key_values);
  [[nodiscard]] std::vector<std::optional<std::string>>
  rpop(std::span<std::string> key_values);
  [[nodiscard]] std::int64_t llen(std::string_view key);
  [[nodiscard]] std::optional<std::string> lindex(std::string_view key,
                                                  std::string_view index);
  // Throws on a missing key, an out-of-range index, or a wrong-type value.
  void lset(std::span<std::string> key_values);
  [[nodiscard]] std::vector<std::optional<std::string>>
  lrange(std::span<std::string> key_values);
  [[nodiscard]] std::int64_t lrem(std::span<std::string> key_values);
  [[nodiscard]] std::int64_t linsert(std::span<std::string> key_values);

private:
  struct KeyInfo {
    std::string_view name;
    std::uint64_t hash;
    std::size_t shard;
  };

  std::vector<Shard> shards;

  [[nodiscard]] KeyInfo make_key(std::string_view name) const noexcept;
  [[nodiscard]] Entry *find(const KeyInfo &key);
  void insert(const KeyInfo &key, std::string value);
  Entry *insert_list(const KeyInfo &key);
  [[nodiscard]] std::vector<std::unique_lock<std::mutex>>
  lock_keys(std::span<const KeyInfo> keys);
};

// Initializes the global database before any server worker starts.
void init_db(std::uint16_t shard_count);

extern Database database;
} // namespace corekv::db
