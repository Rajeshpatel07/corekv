#pragma once

#include "db/hashtable.h"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <span>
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
  return hash;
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
  [[nodiscard]] std::vector<std::unique_lock<std::mutex>>
  lock_keys(std::span<const KeyInfo> keys);
};

extern Database database;
} // namespace corekv::db
