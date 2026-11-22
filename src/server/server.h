#pragma once

#include "net/epoll.h"
#include "net/socket.h"

#include <memory>
#include <thread>
#include <vector>

namespace corekv::server {

class EventLoop {
public:
  EventLoop() = default;
  ~EventLoop() = default;

  EventLoop(const EventLoop &) = delete;
  EventLoop &operator=(const EventLoop &) = delete;

  EventLoop(EventLoop &&) = delete;
  EventLoop &operator=(EventLoop &&) = delete;

  void operator()();

  void run();

private:
  void accept_clients();
  void register_client(std::unique_ptr<net::ClientObject> client);
  void disconnect_client(net::ClientObject &client);
  void handle_client_event(epoll_event event);

  net::Epoll epoll_;
  net::TcpListener listener_;
};

class Server {
public:
  Server() = default;
  ~Server();

  Server(const Server &) = delete;
  Server &operator=(const Server &) = delete;

  Server(Server &&) = delete;
  Server &operator=(Server &&) = delete;

  void run();

private:
  std::vector<std::thread> workers;
};

} // namespace corekv::server
