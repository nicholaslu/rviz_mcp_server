// Copyright 2026 Lu Zhiyuan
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

#ifndef _WIN32
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <utility>

#include "httplib.h"  // NOLINT(build/include_subdir): the vendored header is not in a subdirectory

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

// Whether something answers where a client of this computer would connect.
// Binding does not say: macOS lets a loopback listener be bound beside one on
// every interface, and the other way round, and a local client then reaches the
// loopback one, which may belong to another RViz than the one it means.
// A connection that is made and closed sends nothing, and a port on which only
// closed connections linger refuses it.
bool isListenedOn(const std::string & host, int port)
{
#ifdef _WIN32
  (void)host;
  (void)port;
  return false;
#else
  const char * address = host == "0.0.0.0" ? "127.0.0.1" : host == "::" ? "::1" : host.c_str();
  addrinfo hints{};
  hints.ai_socktype = SOCK_STREAM;
  addrinfo * found = nullptr;
  if (getaddrinfo(address, std::to_string(port).c_str(), &hints, &found) != 0) {
    return false;
  }
  bool answered = false;
  for (const addrinfo * at = found; at && !answered; at = at->ai_next) {
    const int probe = socket(at->ai_family, at->ai_socktype, at->ai_protocol);
    if (probe < 0) {
      continue;
    }
    // Never to hold up a start: loopback answers at once or not at all.
    fcntl(probe, F_SETFL, fcntl(probe, F_GETFL, 0) | O_NONBLOCK);
    bool connected = connect(probe, at->ai_addr, at->ai_addrlen) == 0;
    if (!connected && errno == EINPROGRESS) {
      pollfd waiting{probe, POLLOUT, 0};
      int failure = 0;
      socklen_t size = sizeof(failure);
      connected = poll(&waiting, 1, 200) == 1 &&
        getsockopt(probe, SOL_SOCKET, SO_ERROR, &failure, &size) == 0 && failure == 0;
    }
    if (connected) {
      // With nobody listening, a system may give the probe the very port it
      // asks for and connect it to itself.
      sockaddr_storage own{};
      socklen_t size = sizeof(own);
      getsockname(probe, reinterpret_cast<sockaddr *>(&own), &size);
      const auto own_port = own.ss_family == AF_INET6 ?
        reinterpret_cast<const sockaddr_in6 *>(&own)->sin6_port :
        reinterpret_cast<const sockaddr_in *>(&own)->sin_port;
      answered = ntohs(own_port) != port;
    }
    close(probe);
  }
  freeaddrinfo(found);
  return answered;
#endif
}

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
  // cpp-httplib's own default is SO_REUSEPORT, which lets a second process or listener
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
      // For a handler that waits for a person: whether anyone still waits for the
      // answer. A further request queued on the connection is not leaving.
      in.gone = request.is_connection_closed;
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

  impl_->server = std::make_unique<httplib::Server>();
  auto & server = *impl_->server;
  serveRoutes(server);

  int port = options_.port;
  if (port == 0) {
    port = server.bind_to_any_port(options_.host.c_str());
    if (port < 0) {
      impl_->server.reset();
      return fail("could not bind " + options_.host);
    }
  } else if (isListenedOn(options_.host, port) ||  // NOLINT(readability/braces)
    !server.bind_to_port(options_.host.c_str(), port))
  {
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
