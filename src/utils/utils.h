#pragma once

#include <cctype>
#include <charconv>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace corekv::utils {

template <typename Integer>
[[nodiscard]] std::optional<Integer>
try_parse_number(std::string_view text) noexcept {
  Integer value{};
  const char *first = text.data();
  const char *last = first + text.size();
  const auto [end, error] = std::from_chars(first, last, value);
  if (error != std::errc{} || end != last) {
    return std::nullopt;
  }
  return value;
}

template <typename Integer>
[[nodiscard]] Integer parse_number(std::string_view text,
                                   std::string_view what) {
  if (const auto value = try_parse_number<Integer>(text)) {
    return *value;
  }
  throw std::invalid_argument{std::string{what}};
}

[[nodiscard]] inline bool equals_ignore_case(std::string_view left,
                                             std::string_view right) noexcept {
  if (left.size() != right.size()) {
    return false;
  }
  for (std::size_t i = 0; i < left.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(left[i])) !=
        std::tolower(static_cast<unsigned char>(right[i]))) {
      return false;
    }
  }
  return true;
}

} // namespace corekv::utils
