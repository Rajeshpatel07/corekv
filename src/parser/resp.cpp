#include "resp.h"
#include "net/socket.h"
#include "parser/parser.h"
#include <array>
#include <charconv>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace corekv::RESP {
namespace {

using namespace std::string_view_literals;

constexpr std::size_t kNumberBufferSize = 32;
// Match Valkey/Redis: reject arrays with more than 1M elements before
// reserving memory based on a length supplied by the network.
constexpr int kMaxMultibulkLength = 1024 * 1024;

void append_bytes(std::vector<std::uint8_t> &dst, std::string_view bytes) {
  dst.insert(dst.end(), bytes.begin(), bytes.end());
}

// Appends every part to `dst` in order, reserving capacity once for the whole
// sequence. Each part must be convertible to std::string_view.
//
// Example:
//   append(dst, "$"sv, length, "\r\n"sv, data, "\r\n"sv);
// reserves enough space for all parts, then appends:
//   $<length>\r\n<data>\r\n
template <typename... Parts>
void append(std::vector<std::uint8_t> &dst, Parts... parts) {
  static_assert(sizeof...(Parts) > 0, "append() requires at least one part");

  // Fold expression: sum the byte lengths of all parts.
  const std::size_t total = (std::string_view{parts}.size() + ...);

  // Reserve once so the appends below do not reallocate.
  dst.reserve(dst.size() + total);

  // Comma fold: append each part left to right.
  (append_bytes(dst, std::string_view{parts}), ...);
}

template <typename Integer>
[[nodiscard]] std::string_view
format_number(Integer value, std::array<char, kNumberBufferSize> &buffer) {
  const auto [end, error] =
      std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
  if (error != std::errc{}) {
    throw std::logic_error{"failed to format integer"};
  }
  return {buffer.data(), static_cast<std::size_t>(end - buffer.data())};
}

template <typename Integer>
[[nodiscard]] Integer parse_number(std::string_view text, const char *what) {
  Integer value{};
  const char *first = text.data();
  const char *last = first + text.size();
  const auto [end, error] = std::from_chars(first, last, value);
  if (error != std::errc{} || end != last) {
    throw ProtocolError{what};
  }
  return value;
}

} // namespace

// Handle RESP bulk string
std::string decode_bulk_string(net::ClientObject &client) {

  client.read_offset += 1;
  if (client.read_offset >= client.read_buffer.size()) {
    throw IncompleteFrame{};
  }

  size_t crlf_pos = std::string::npos;
  for (size_t i = client.read_offset; i + 1 < client.read_buffer.size(); ++i) {
    if (client.read_buffer[i] == '\r' && client.read_buffer[i + 1] == '\n') {
      crlf_pos = i;
      break;
    }
  }

  if (crlf_pos == std::string::npos) {
    throw IncompleteFrame{};
  }

  size_t len = crlf_pos - client.read_offset;
  std::string int_len(len, '\0');
  parser::read_from_buffer(client.read_buffer,
                           reinterpret_cast<uint8_t *>(int_len.data()), len,
                           client.read_offset);

  client.read_offset += 2;

  const int length = parse_number<int>(
      int_len, "RESP bulk string length is not a valid number");
  if (length < 0) {
    throw ProtocolError("RESP bulk string length cannot be negative");
  }

  const size_t data_len = static_cast<size_t>(length);
  std::string response(data_len, '\0');

  parser::read_from_buffer(client.read_buffer,
                           reinterpret_cast<uint8_t *>(response.data()),
                           data_len, client.read_offset);

  if (client.read_offset + 1 >= client.read_buffer.size() ||
      client.read_buffer[client.read_offset] != '\r' ||
      client.read_buffer[client.read_offset + 1] != '\n') {
    throw IncompleteFrame{};
  }
  client.read_offset += 2;

  return response;
}

DataBuffer decode_array(net::ClientObject &client) {
  client.read_offset += 1; // Skip '*'
  if (client.read_offset >= client.read_buffer.size()) {
    throw IncompleteFrame{};
  }

  size_t crlf_pos = std::string::npos;
  for (size_t i{client.read_offset}; i + 1 < client.read_buffer.size(); ++i) {
    if (client.read_buffer[i] == '\r' && client.read_buffer[i + 1] == '\n') {
      crlf_pos = i;
      break;
    }
  }

  if (crlf_pos == std::string::npos) {
    throw IncompleteFrame{};
  }

  size_t len_str_size = crlf_pos - client.read_offset;
  std::string int_len(len_str_size, '\0');

  parser::read_from_buffer(client.read_buffer,
                           reinterpret_cast<uint8_t *>(int_len.data()),
                           len_str_size, client.read_offset);

  client.read_offset += 2;

  const int length =
      parse_number<int>(int_len, "RESP array length is not a valid number");
  if (length < 0) {
    throw ProtocolError("RESP array length cannot be negative");
  }
  if (length > kMaxMultibulkLength) {
    throw ProtocolError{"invalid multibulk length"};
  }
  const size_t array_len = static_cast<size_t>(length);

  DataBuffer arr;
  arr.reserve(array_len);

  for (size_t i{0}; i < array_len; ++i) {
    if (client.read_offset >= client.read_buffer.size()) {
      throw IncompleteFrame{};
    }

    const uint8_t type = client.read_buffer[client.read_offset];
    if (type != '$') {
      throw ProtocolError{std::string{"expected '$', got '"} +
                          static_cast<char>(type) + "'"};
    }

    arr.emplace_back(decode_bulk_string(client));
  }

  return arr;
}

void encode_array(net::ClientObject &client,
                  const std::vector<std::optional<std::string>> &values) {
  std::array<char, kNumberBufferSize> count{};
  append(client.write_buffer, "*"sv, format_number(values.size(), count),
         "\r\n"sv);

  for (const auto &value : values) {
    if (value.has_value()) {
      encode_bulk_string(client, value.value());
    } else {
      encode_null_bulk_string(client);
    }
  }
}

void encode_simple_string(net::ClientObject &client, std::string_view data) {
  append(client.write_buffer, "+"sv, data, "\r\n"sv);
}

void encode_bulk_string(net::ClientObject &client, std::string_view data) {
  std::array<char, kNumberBufferSize> length{};
  append(client.write_buffer, "$"sv, format_number(data.size(), length),
         "\r\n"sv, data, "\r\n"sv);
}

void encode_null_bulk_string(net::ClientObject &client) {
  append(client.write_buffer, "$-1\r\n"sv);
}

void encode_integer(net::ClientObject &client, int64_t num) {
  std::array<char, kNumberBufferSize> digits{};
  append(client.write_buffer, ":"sv, format_number(num, digits), "\r\n"sv);
}

void encode_simple_error(net::ClientObject &client, std::string_view message) {
  append(client.write_buffer, "-"sv, message, "\r\n"sv);
}

void encode_bulk_error(net::ClientObject &client, std::string_view message) {
  std::array<char, kNumberBufferSize> length{};
  append(client.write_buffer, "!"sv, format_number(message.size(), length),
         "\r\n"sv, message, "\r\n"sv);
}

} // namespace corekv::RESP
