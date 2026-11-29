#pragma once

#include "net/socket.h"
#include "parser/resp.h"
namespace corekv::executor {

// Routes one decoded RESP command to its handler and queues the reply in
// client.write_buffer. `args` is mutable so write commands can move their
// decoded values into the database instead of copying them.
void execute_command(net::ClientObject &client, RESP::DataBuffer &args);

} // namespace corekv::executor
