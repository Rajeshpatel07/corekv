#include "parser/parser.h"
#include "command/executor.h"
#include "net/socket.h"
#include "parser/resp.h"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <iostream>
#include <span>
#include <string>
#include <sys/socket.h>
#include <system_error>

namespace corekv::parser {
namespace {

constexpr std::size_t kReadChunkSize = 4096; // 4 KiB read buffer

void append_to_buffer(std::span<const std::uint8_t> src,
                      std::vector<std::uint8_t> &dst) {
  dst.insert(dst.end(), src.begin(), src.end());
}

void compact_read_buffer(net::ClientObject &client) {
  if (client.read_offset == 0) {
    return;
  }

  if (client.read_offset >= client.read_buffer.size()) {
    client.read_buffer.clear();
  } else {
    client.read_buffer.erase(
        client.read_buffer.begin(),
        client.read_buffer.begin() +
            static_cast<std::ptrdiff_t>(client.read_offset));
  }
  client.read_offset = 0;
}

} // namespace

void read_from_buffer(const std::vector<uint8_t> &src, uint8_t *dist,
                      std::size_t size, std::size_t &read_offset) {
  if (read_offset > src.size() || size > src.size() - read_offset) {
    throw RESP::IncompleteFrame{};
  }

  if (size != 0) {
    std::memcpy(dist, src.data() + read_offset, size);
  }
  read_offset += size;
}

IoResult read_from_client(net::ClientObject &client) {
  std::array<std::uint8_t, kReadChunkSize> buffer;
  bool received_any_data = false;

  while (true) {
    const ssize_t received =
        ::recv(client.socket.fd(), buffer.data(), buffer.size(), 0);

    if (received == 0) {
      return IoResult::closed;
    }

    if (received < 0) {
      if (errno == EINTR) {
        continue;
      }
      if (errno == EAGAIN || errno == EWOULDBLOCK) {
        break;
      }

      std::clog << "Client read error.\n";
      return IoResult::closed;
    }

    append_to_buffer(std::span<const std::uint8_t>{buffer}.first(
                         static_cast<std::size_t>(received)),
                     client.read_buffer);
    received_any_data = true;
  }

  if (received_any_data && client.read_offset < client.read_buffer.size()) {
    parser_handler(client);
  }

  return client.write_buffer.empty() ? IoResult::would_block : IoResult::ok;
}

void parser_handler(net::ClientObject &client) {
  while (client.read_offset < client.read_buffer.size()) {
    const std::size_t frame_start = client.read_offset;
    const std::uint8_t type = client.read_buffer[frame_start];

    if (type != '*') {
      std::clog << "Unknown RESP type: " << static_cast<unsigned int>(type)
                << '\n';
      client.read_buffer.clear();
      client.read_offset = 0;
      RESP::encode_simple_error(client, "ERR unknown RESP type");
      return;
    }

    try {
      RESP::DataBuffer command = RESP::decode_array(client);
      executor::execute_command(client, command);
    } catch (const RESP::IncompleteFrame &) {
      client.read_offset = frame_start;
      compact_read_buffer(client);
      return;
    } catch (const std::exception &error) {
      std::clog << "RESP decode error: " << error.what() << '\n';
      client.read_buffer.clear();
      client.read_offset = 0;
      RESP::encode_simple_error(client, "ERR Protocol error: " +
                                            std::string(error.what()));
      return;
    }
  }

  compact_read_buffer(client);
}

IoResult write_to_client(net::ClientObject &client) {
  while (client.write_offset < client.write_buffer.size()) {
    const std::size_t remaining =
        client.write_buffer.size() - client.write_offset;
    const ssize_t sent = ::send(
        client.socket.fd(), client.write_buffer.data() + client.write_offset,
        remaining, MSG_NOSIGNAL);

    if (sent > 0) {
      client.write_offset += static_cast<std::size_t>(sent);
      continue;
    }
    if (sent == 0) {
      return IoResult::closed;
    }
    if (errno == EINTR) {
      continue;
    }
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      return IoResult::would_block;
    }
    if (errno == EPIPE || errno == ECONNRESET) {
      return IoResult::closed;
    }

    throw std::system_error(errno, std::generic_category(),
                            "Failed to write to socket");
  }

  client.write_buffer.clear();
  client.write_offset = 0;
  return IoResult::ok;
}

} // namespace corekv::parser
