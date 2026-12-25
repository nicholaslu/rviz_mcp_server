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

#ifndef RVIZ_MCP_SERVER__MCP_HOST_HPP_
#define RVIZ_MCP_SERVER__MCP_HOST_HPP_

#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "rviz_mcp_server/controls.hpp"
#include "rviz_mcp_server/markers.hpp"
#include "rviz_mcp_server/editing_tools.hpp"
#include "rviz_mcp_server/endpoint.hpp"
#include "rviz_mcp_server/http_listener.hpp"
#include "rviz_mcp_server/publish.hpp"
#include "rviz_mcp_server/scene.hpp"
#include "rviz_mcp_server/tool.hpp"

namespace rviz_common
{
class DisplayContext;
}  // namespace rviz_common

namespace rviz_mcp_server
{

/// The server, its tools and its call log: what an application that hosts
/// MCP needs, with no user interface and no Qt in the way it is used. The
/// desktop panel and RViz Mercury both put an interface on this.
///
/// Off until start() is called, and for this computer only unless the options
/// allow the network, which also makes a token.
class McpHost
{
public:
  struct Options
  {
    /// 0 lets the system choose; port() says which.
    int port = 8931;
    bool allow_network = false;
    /// A token to use instead of making one, for a restart that has to keep the
    /// one clients already hold. Ignored unless the network is allowed.
    std::string token;
  };

  /// Runs a task on the thread that may touch RViz - the main thread - and
  /// returns at once. It is what makes a tool call safe; the host takes it
  /// from its application because only the application knows how.
  using Executor = McpEndpoint::Executor;

  /// Called on a server thread for each call, so an interface has to hop to its
  /// own thread before it draws.
  using CallListener = std::function<void (const CallRecord &)>;

  /// What the application adds so that the server can change and save things.
  struct Application
  {
    /// How the person is asked before a file is written or loaded. Without it
    /// those two tools refuse.
    McpEndpoint::Confirmer confirmer;
    ConfigFiles files;
    /// For an application whose panels are not the docks of RViz's own window,
    /// as RViz Mercury's are not: the panels it has, and showing or closing the
    /// one of a name, false if it could not. Both are called on the main
    /// thread. Left empty, the panel tools work on the docks, or say they are
    /// not supported where there is no such window.
    std::function<std::vector<PanelInfo>()> panels;
    std::function<bool(const std::string & name, bool visible)> set_panel_visible;
    /// For an application that shows other packages' panels in a way of its own:
    /// their controls, for read_controls and operate. Called once, as the server
    /// first starts. Left empty, they are the widgets in RViz's own window, or
    /// there is no read_controls where there is no such window.
    std::function<std::unique_ptr<Controls>(rviz_common::DisplayContext *)> make_controls;
  };

  /// `context` must outlive the host.
  McpHost(
    rviz_common::DisplayContext * context, Executor executor, Application application = {});
  ~McpHost();

  McpHost(const McpHost &) = delete;
  McpHost & operator=(const McpHost &) = delete;

  /// Returns false, with the reason in `error` if given, when the port cannot
  /// be bound or the network is allowed without a token.
  bool start(const Options & options, std::string * error = nullptr);

  /// Release the calls that wait for the main thread, then stop the server.
  /// Call it from the main thread, as the executor's tasks are waiting for it.
  void stop();

  /// Stop listening but remember how: the port in use, whether the network is
  /// allowed, and the token. For an application the system is about to freeze,
  /// as iPadOS does to one in the background, whose sockets are not to be
  /// relied on afterwards. Does nothing if the server is not running.
  void suspend();

  /// Listen again as suspend() left it, on the same port and with the same
  /// token. False if the server was not suspended - a stop in between forgets
  /// it - or if the port can no longer be bound, the reason in `error`.
  bool resume(std::string * error = nullptr);

  bool suspended() const {return suspended_;}

  bool running() const;
  int port() const;

  /// Empty unless the network is allowed.
  std::string token() const;

  /// Where a client connects.
  std::string url() const;

  /// The calls so far, newest first; at most the last few hundred.
  std::vector<CallRecord> calls() const;

  void setCallListener(CallListener listener);

  /// Whether the questions to the person are skipped. Main thread.
  bool skipsConfirmations() const;

  /// The person's side of the switch; an agent has set_skip_confirmations.
  /// Does nothing unless the server is running. It is off when the server
  /// starts and after it stops, and is kept nowhere. Main thread.
  void setSkipConfirmations(bool on);

  /// What the server tells a model about itself.
  static const char * instructions();

private:
  void record(const CallRecord & call);

  rviz_common::DisplayContext * context_;
  Executor executor_;
  Application application_;
  std::unique_ptr<Scene> scene_;
  std::unique_ptr<Markers> markers_;
  std::unique_ptr<Controls> controls_;  // none where there are none to work
  std::shared_ptr<PublishScene> publishing_;
  /// Off whenever the server is not running.
  std::shared_ptr<ConfirmationPolicy> policy_ = std::make_shared<ConfirmationPolicy>();
  bool suspended_skip_ = false;
  void recordSwitch(const std::string & by, bool on);
  /// What the editing tools remember between calls.
  std::shared_ptr<EditHistory> history_;
  ToolRegistry tools_;
  bool tools_registered_ = false;
  std::unique_ptr<McpEndpoint> endpoint_;
  std::unique_ptr<HttpListener> listener_;
  std::string token_;
  bool network_ = false;
  /// How the running server was started, with the port and token it really has.
  Options running_;
  Options suspended_options_;
  bool suspended_ = false;
  /// What another computer types to reach this one, or empty if it is not known.
  std::string network_address_;

  mutable std::mutex mutex_;
  std::deque<CallRecord> calls_;
  CallListener listener_callback_;
};

}  // namespace rviz_mcp_server

#endif  // RVIZ_MCP_SERVER__MCP_HOST_HPP_
