// Copyright 2026 Open Source Robotics Foundation, Inc.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "rviz_mcp_server/http_listener.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <utility>

#include "httplib.h"  // NOLINT(build/include_subdir): the vendored header is not in a subdirectory

#ifndef _WIN32
#include <poll.h>
#include <sys/socket.h>
#endif

namespace rviz_mcp_server
{

namespace
{

// Requests are small JSON-RPC messages; nothing legitimate needs more.
constexpr size_t kMaxRequestBytes = 1024 * 1024;

bool isLoopback(const std::string & host)
{
  return host == "127.0.0.1" || host == "localhost" || host == "::1";
}

#ifndef _WIN32
// The connection whose request this thread is serving.
thread_local socket_t serving = INVALID_SOCKET;

/// Whether the other end of `socket` has closed it.
bool hasLeft(socket_t socket)
{
  pollfd watched{socket, POLLIN, 0};
  if (poll(&watched, 1, 0) <= 0) {
    return false;  // nothing to read, so still there
  }
  char next;
  return recv(socket, &next, 1, MSG_PEEK) <= 0;  // else another request waits
}

/// cpp-httplib does not tell a handler which connection it serves; a handler
/// that waits for a person has to know when nobody waits for it any more.
class WatchedServer : public httplib::Server
{
private:
  // As Server has it, in the vendored version, but for noting the socket.
  bool process_and_close_socket(socket_t socket) override
  {
    serving = socket;
    const bool served = httplib::detail::process_server_socket(
      svr_sock_, socket, keep_alive_max_count_, keep_alive_timeout_sec_,
      read_timeout_sec_, read_timeout_usec_, write_timeout_sec_, write_timeout_usec_,
      [this](httplib::Stream & stream, bool close_connection, bool & connection_closed) {
        return process_request(stream, close_connection, connection_closed, nullptr);
      });
    serving = INVALID_SOCKET;
    httplib::detail::shutdown_socket(socket);
    httplib::detail::close_socket(socket);
    return served;
  }
};
#else
using WatchedServer = httplib::Server;
#endif

}  // namespace

struct HttpListener::Impl
{
  // A server is made afresh for each start: cpp-httplib's does not take being
  // stopped and bound again reliably.
  std::unique_ptr<httplib::Server> server;
  std::thread thread;
  std::atomic<int> port{0};
  std::atomic<bool> finished{false};
};

HttpListener::HttpListener(McpEndpoint & endpoint, Options options)
: endpoint_(endpoint), options_(std::move(options)), impl_(new Impl)
{
}

void HttpListener::serveRoutes(httplib::Server & server)
{
  server.set_payload_max_length(kMaxRequestBytes);
  server.set_read_timeout(10, 0);
  server.set_write_timeout(10, 0);
  server.set_tcp_nodelay(true);
  // cpp-httplib also sets SO_REUSEPORT, which lets a second process or listener
  // bind a port that is already being served; this server's port is the one
  // the user gave their client, so it must belong to one listener.
  server.set_socket_options(
    [](socket_t socket) {
      int yes = 1;
      setsockopt(
        socket, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&yes), sizeof(yes));
    });

  auto serve = [this](const httplib::Request & request, httplib::Response & response) {
      HttpRequest in;
      in.method = request.method;
      in.body = request.body;
      for (const auto & header : request.headers) {
        std::string name = header.first;
        std::transform(
          name.begin(), name.end(), name.begin(),
          [](unsigned char c) {return static_cast<char>(std::tolower(c));});
        in.headers[name] = header.second;
      }
#ifndef _WIN32
      in.gone = [socket = serving] {return hasLeft(socket);};
#endif
      const HttpResponse out = endpoint_.handle(in);
      response.status = out.status;
      for (const auto & header : out.headers) {
        if (header.first != "Content-Type") {
          response.set_header(header.first.c_str(), header.second);
        }
      }
      if (!out.body.empty()) {
        const auto type = out.headers.find("Content-Type");
        response.set_content(
          out.body, type == out.headers.end() ? "application/json" : type->second);
      }
    };
  // Every method goes to the endpoint, which answers the ones it does not
  // serve with 405 after checking the origin, as the protocol asks.
  server.Get(options_.path, serve);
  server.Post(options_.path, serve);
  server.Put(options_.path, serve);
  server.Patch(options_.path, serve);
  server.Delete(options_.path, serve);
  server.Options(options_.path, serve);
}

HttpListener::~HttpListener()
{
  stop();
}

bool HttpListener::start(std::string * error)
{
  auto fail = [&](const std::string & reason) {
      if (error) {
        *error = reason;
      }
      return false;
    };
  if (running()) {
    return fail("already running");
  }
  if (!isLoopback(options_.host) && !endpoint_.hasToken()) {
    return fail("listening beyond this machine needs a token");
  }

  impl_->server = std::make_unique<WatchedServer>();
  auto & server = *impl_->server;
  serveRoutes(server);

  int port = options_.port;
  if (port == 0) {
    port = server.bind_to_any_port(options_.host.c_str());
    if (port < 0) {
      impl_->server.reset();
      return fail("could not bind " + options_.host);
    }
  } else if (!server.bind_to_port(options_.host.c_str(), port)) {
    impl_->server.reset();
    return fail("could not bind " + options_.host + ":" + std::to_string(port));
  }
  impl_->port = port;
  impl_->finished = false;
  impl_->thread = std::thread(
    [impl = impl_.get()] {
      impl->server->listen_after_bind();
      impl->finished = true;
    });

  // The socket is bound, so a client can already connect; but stop() before the
  // thread has begun to serve would leave the server believing it never ran.
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (!server.is_running() && !impl_->finished &&
    std::chrono::steady_clock::now() < deadline)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return true;
}

void HttpListener::stop()
{
  if (impl_->server) {
    impl_->server->stop();
  }
  if (impl_->thread.joinable()) {
    impl_->thread.join();
  }
  impl_->server.reset();
  impl_->port = 0;
}

bool HttpListener::running() const
{
  return impl_->thread.joinable();
}

int HttpListener::port() const
{
  return impl_->port;
}

}  // namespace rviz_mcp_server
