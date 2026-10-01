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

#ifndef RVIZ_MCP_SERVER__HTTP_LISTENER_HPP_
#define RVIZ_MCP_SERVER__HTTP_LISTENER_HPP_

#include <memory>
#include <string>

#include "rviz_mcp_server/endpoint.hpp"

namespace httplib
{
class Server;
}  // namespace httplib

namespace rviz_mcp_server
{

/// Serves an McpEndpoint over HTTP on its own threads.
class HttpListener
{
public:
  struct Options
  {
    /// The loopback interface unless the user chose otherwise.
    std::string host = "127.0.0.1";
    /// 0 lets the system pick; port() says which it picked.
    int port = 0;
    std::string path = "/mcp";
  };

  HttpListener(McpEndpoint & endpoint, Options options);
  ~HttpListener();

  HttpListener(const HttpListener &) = delete;
  HttpListener & operator=(const HttpListener &) = delete;

  /// Binds and starts serving. Returns false, with the reason in `error` if
  /// given, when the address cannot be bound, or when it is not a loopback one
  /// and the endpoint has no token: nothing else stands between the network
  /// and RViz.
  bool start(std::string * error = nullptr);

  /// Stops serving and waits for the threads. Safe to call twice.
  void stop();

  bool running() const;

  /// The port in use; 0 when not running.
  int port() const;

private:
  struct Impl;
  void serveRoutes(httplib::Server & server);

  McpEndpoint & endpoint_;
  Options options_;
  std::unique_ptr<Impl> impl_;
};

}  // namespace rviz_mcp_server

#endif  // RVIZ_MCP_SERVER__HTTP_LISTENER_HPP_
