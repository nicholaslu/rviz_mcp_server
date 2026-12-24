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

#ifndef RVIZ_MCP_SERVER__ENDPOINT_HPP_
#define RVIZ_MCP_SERVER__ENDPOINT_HPP_

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "rviz_mcp_server/tool.hpp"

namespace rviz_mcp_server
{

/// An HTTP request as the endpoint sees it. Header names are lower case.
struct HttpRequest
{
  std::string method;
  std::map<std::string, std::string> headers;
  std::string body;

  std::string header(const std::string & lower_case_name) const;
  /// True once the client has gone without waiting for the response. Unset
  /// where that cannot be known.
  std::function<bool()> gone;
};

struct HttpResponse
{
  int status = 200;
  std::map<std::string, std::string> headers;
  std::string body;
};

/// One call a client made, for the host to show. Delivered on the thread that
/// served the request, so a host that draws it has to hop to its own.
struct CallRecord
{
  std::chrono::system_clock::time_point time;
  std::string client;     // the client's name and version, else its User-Agent
  std::string method;     // "tools/call" or "initialize"
  std::string tool;       // empty unless a tool call
  std::string arguments;  // a short rendering, never the full payload
  bool is_error = false;
  std::string outcome;    // as ToolResult has it; empty if ok or error says all
  std::string unasked;    // as ToolResult has it
  double duration_ms = 0.0;
};

/// The MCP endpoint, as a function from an HTTP request to an HTTP response.
/// It owns no socket, so it runs under a test as readily as behind a listener.
///
/// It speaks protocol revision 2026-07-28, in which every request carries its
/// own version and identity, and also the handshake revisions before it
/// (2025-11-25 down to 2025-03-26), without sessions, because clients in
/// the field still use them. A request announces which: one with the
/// io.modelcontextprotocol/protocolVersion metadata is the new kind, and
/// `initialize` starts the old kind.
class McpEndpoint
{
public:
  struct Options
  {
    std::string server_name = "rviz_mcp_server";
    std::string server_version = "0.2.0";
    /// Guidance for the model, returned from initialize and server/discover.
    std::string instructions;
    /// Bearer token required of every request. Empty means none is required,
    /// which a listener allows only on the loopback interface.
    std::string token;
    /// Origins allowed besides the loopback ones, "scheme://host[:port]".
    std::vector<std::string> allowed_origins;
    /// How long a tool call may wait for the host's thread.
    std::chrono::milliseconds call_timeout = std::chrono::seconds(30);
    /// How long the person has to answer a confirmation.
    std::chrono::milliseconds confirmation_timeout = std::chrono::seconds(120);
  };

  /// Runs a task on the thread that may touch RViz and returns at once.
  using Executor = std::function<void (std::function<void ()>)>;
  using CallObserver = std::function<void (const CallRecord &)>;

  /// Puts a question to the person at RViz and returns at once, on the
  /// executor's thread. `answer` is called, once, with what they chose; the
  /// function returned takes the question away if no answer is wanted any more.
  using Confirmer = std::function<std::function<void ()>(
        const Confirmation & question, std::function<void(bool)> answer)>;

  /// A tool that needs confirming is refused while no confirmer is set, so
  /// that a host which cannot ask changes nothing.
  void setConfirmer(Confirmer confirmer);

  /// While `policy` says to skip them, a tool that would ask runs at once, and
  /// its result and the call log say so. This is the one place that decides,
  /// so that every tool that asks is covered.
  void setConfirmationPolicy(std::shared_ptr<const ConfirmationPolicy> policy);

  /// Without an executor a tool runs on the calling thread.
  McpEndpoint(Options options, ToolRegistry & tools, Executor executor = nullptr);

  void setCallObserver(CallObserver observer);

  bool hasToken() const {return !options_.token.empty();}

  /// Refuse every request from now on, with 503, and release the calls that
  /// are waiting for the host's thread. For a host that is about to stop its
  /// listener from that very thread: without it the join would wait out each
  /// call's timeout, because the thread that must run the tool is the one
  /// waiting. There is no way back; make a new endpoint to serve again.
  void shutdown();

  /// Safe to call from any number of threads at once.
  HttpResponse handle(const HttpRequest & request);

private:
  bool originAllowed(const std::string & origin) const;
  bool tokenMatches(const std::string & authorization) const;
  Json initializeResult(const Json & params) const;
  Json discoverResult() const;
  Json toolListResult(bool modern) const;
  /// `gone`, if set, says that the client no longer waits for the answer.
  Json callTool(
    const Json & params, const std::string & client, bool modern, const Json & id,
    const std::function<bool()> & gone);
  ToolResult runTool(
    const Tool & tool, const Json & arguments, const std::function<bool()> & gone);
  std::optional<ToolResult> confirm(
    Tool & tool, const Json & arguments, const Json & id, const std::function<bool()> & gone);
  /// False if it was not run in time. With `however_long`, only when shutting
  /// down.
  bool runOnHost(std::function<void()> task, bool however_long = false);

  Options options_;
  ToolRegistry & tools_;
  Executor executor_;
  CallObserver observer_;
  mutable std::mutex observer_mutex_;
  std::atomic<bool> closing_{false};
  Confirmer confirmer_;
  std::shared_ptr<const ConfirmationPolicy> policy_;
  /// The id of the call whose question is open, and whether its client has
  /// said that it no longer wants the answer.
  std::mutex pending_mutex_;
  Json pending_id_;
  bool pending_cancelled_ = false;
  std::atomic<bool> asking_{false};
  /// The tool whose steps are being run; shared with tasks that may outlive
  /// this. Host's thread only.
  std::shared_ptr<std::string> in_steps_ = std::make_shared<std::string>();
};

}  // namespace rviz_mcp_server

#endif  // RVIZ_MCP_SERVER__ENDPOINT_HPP_
