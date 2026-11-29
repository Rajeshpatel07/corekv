#pragma once

#include "net/socket.h"
#include <cstdint>
#include <exception>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace corekv::RESP {

using DataBuffer = std::vector<std::string>;

class IncompleteFrame : public std::exception {
public:
  [[nodiscard]] const char *what() const noexcept override {
    return "incomplete RESP frame";
  }
};

class ProtocolError : public std::runtime_error {
public:
  using std::runtime_error::runtime_error;
};

std::string decode_bulk_string(net::ClientObject &client);
DataBuffer decode_array(net::ClientObject &client);

void encode_array(net::ClientObject &client,
                  const std::vector<std::optional<std::string>> &value);
void encode_simple_string(net::ClientObject &client, std::string_view data);
void encode_bulk_string(net::ClientObject &client, std::string_view data);
void encode_null_bulk_string(net::ClientObject &client);
void encode_integer(net::ClientObject &client, int64_t num);
void encode_simple_error(net::ClientObject &client, std::string_view message);
void encode_bulk_error(net::ClientObject &client, std::string_view message);

} // namespace corekv::RESP
