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

#include "rviz_mcp_server/mcp_host.hpp"

#include <string>
#include <utility>
#include <vector>

#include "rviz_mcp_server/network_address.hpp"
#include "rviz_mcp_server/editing_tools.hpp"
#include "rviz_mcp_server/operate.hpp"
#include "rviz_mcp_server/rviz_tools.hpp"
#include "rviz_mcp_server/token.hpp"

namespace rviz_mcp_server
{

namespace
{

// The newest calls are kept; a long session does not grow the log without bound.
constexpr size_t kMaxCalls = 500;

}  // namespace

const char * McpHost::instructions()
{
  // What holds for several tools is said here once; a tool's description keeps
  // what is needed to decide on that call, as not every client passes this on.
  return
    "RViz's own state: its displays and why they may not show, the global options, the TF "
    "tree and the 3D view. You can also change the displays, the view and the current tool, "
    "and read, save and load .rviz files. Topics, services and parameters are out of reach. To "
    "find out why something is not showing, start with list_displays, then list_tf_frames if "
    "a status names a transform.\n\n"
    "Panels that other packages add, such as Nav2's and MoveIt's, are read with read_controls, "
    "and what can be dragged in the 3D view with list_interactive_markers; operate works both.\n\n"
    "Only publish_goal_pose, publish_pose_estimate, publish_point and operate have an effect "
    "outside RViz, and they reach a robot.\n\n"
    "The person at RViz is asked before each of those, before save_config replaces a file "
    "this server did not make or that changed since, and before load_config discards unsaved "
    "changes. No answer in two minutes counts as no, and nobody may be there: to work "
    "unattended, save to a new file before loading and keep saving to files you made. "
    "set_skip_confirmations removes all these questions.";
}

McpHost::McpHost(
  rviz_common::DisplayContext * context, Executor executor, Application application)
: context_(context), executor_(std::move(executor)), application_(std::move(application))
{
}

McpHost::~McpHost()
{
  stop();
}

bool McpHost::start(const Options & options, std::string * error)
{
  if (running()) {
    if (error) {
      *error = "already running";
    }
    return false;
  }
  if (!context_) {
    if (error) {
      *error = "not attached to RViz";
    }
    return false;
  }
  if (!tools_registered_) {
    registerRvizTools(tools_, context_);
    scene_ = makeContextScene(
      context_, application_.files, {application_.panels, application_.set_panel_visible});
    history_ = registerEditingTools(tools_, *scene_);
    controls_ = application_.make_controls ?
      application_.make_controls(context_) : makeContextControls(context_);
    if (controls_) {
      registerControlTools(tools_, *controls_);
    }
    markers_ = makeContextMarkers(context_);
    registerMarkerTools(tools_, *markers_);
    registerOperateTool(tools_, controls_.get(), *markers_);
    publishing_ = makeContextPublishScene(context_);
    registerPublishTools(tools_, publishing_);
    registerSkipConfirmationsTool(tools_, policy_);
    tools_registered_ = true;
  }

  McpEndpoint::Options endpoint_options;
  endpoint_options.instructions = instructions();
  token_.clear();
  if (options.allow_network) {
    token_ = options.token.empty() ? randomToken() : options.token;
    endpoint_options.token = token_;
  }
  network_ = options.allow_network;
  network_address_ = network_ ? localNetworkAddress() : std::string();

  endpoint_ = std::make_unique<McpEndpoint>(std::move(endpoint_options), tools_, executor_);
  endpoint_->setConfirmer(application_.confirmer);
  endpoint_->setConfirmationPolicy(policy_);
  endpoint_->setCallObserver([this](const CallRecord & call) {record(call);});

  HttpListener::Options listen;
  listen.host = options.allow_network ? "0.0.0.0" : "127.0.0.1";
  listen.port = options.port;
  listener_ = std::make_unique<HttpListener>(*endpoint_, listen);
  if (!listener_->start(error)) {
    listener_.reset();
    endpoint_.reset();
    token_.clear();
    return false;
  }
  suspended_ = false;
  running_ = options;
  running_.port = listener_->port();  // the one in use, if 0 asked for any
  running_.token = token_;
  return true;
}

void McpHost::stop()
{
  if (endpoint_) {
    // The tools wait on the main thread, which is where this runs; release
    // them before the listener is joined, or the join waits out their timeout.
    endpoint_->shutdown();
  }
  if (listener_) {
    listener_->stop();
  }
  listener_.reset();
  endpoint_.reset();
  token_.clear();
  network_address_.clear();
  suspended_ = false;  // a stop is a choice; resume() must not undo it
  if (policy_->skip) {
    policy_->skip = false;
    recordSwitch("RViz, as the server stopped", false);
  }
  if (markers_) {
    markers_->reset();  // one may be held, in the middle of a drag
  }
  if (publishing_) {
    publishing_->hide();  // the mark of a question that was still open
  }
  if (history_) {
    history_->made.clear();  // a file is this server's own only while it runs
  }
}

void McpHost::suspend()
{
  if (!running()) {
    return;
  }
  const Options how = running_;
  const auto made = history_ ? history_->made : std::map<std::string, std::string>();
  suspended_skip_ = policy_->skip;
  policy_->skip = false;  // not the person's or an agent's doing: no entry
  stop();
  if (history_) {
    history_->made = made;  // the same server, only paused
  }
  suspended_options_ = how;
  suspended_ = true;
}

bool McpHost::resume(std::string * error)
{
  if (!suspended_) {
    if (error) {
      *error = "not suspended";
    }
    return false;
  }
  if (!start(suspended_options_, error)) {
    return false;
  }
  policy_->skip = suspended_skip_;  // the same server
  return true;
}

bool McpHost::running() const
{
  return listener_ && listener_->running();
}

int McpHost::port() const
{
  return listener_ ? listener_->port() : 0;
}

std::string McpHost::token() const
{
  return token_;
}

std::string McpHost::url() const
{
  if (!running()) {
    return "";
  }
  // For the network, the address another computer would type; if this one has
  // none that can be found, a name to replace, which says so.
  std::string host = "127.0.0.1";
  if (network_) {
    host = network_address_.empty() ? "<this-computer>" : network_address_;
  }
  return "http://" + host + ":" + std::to_string(port()) + "/mcp";
}

std::vector<CallRecord> McpHost::calls() const
{
  std::lock_guard<std::mutex> lock(mutex_);
  return std::vector<CallRecord>(calls_.begin(), calls_.end());
}

void McpHost::setCallListener(CallListener listener)
{
  std::lock_guard<std::mutex> lock(mutex_);
  listener_callback_ = std::move(listener);
}

bool McpHost::skipsConfirmations() const
{
  return policy_->skip;
}

void McpHost::setSkipConfirmations(bool on)
{
  if (!running() || policy_->skip == on) {
    return;
  }
  policy_->skip = on;
  recordSwitch("the person at RViz", on);
}

void McpHost::recordSwitch(const std::string & by, bool on)
{
  CallRecord change;
  change.time = std::chrono::system_clock::now();
  change.client = by;
  change.method = "tools/call";
  change.tool = "set_skip_confirmations";
  change.arguments = on ? "{\"enabled\":true}" : "{\"enabled\":false}";
  change.outcome = on ? "on" : "off";
  record(change);
}

void McpHost::record(const CallRecord & call)
{
  CallListener listener;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    calls_.push_front(call);
    while (calls_.size() > kMaxCalls) {
      calls_.pop_back();
    }
    listener = listener_callback_;
  }
  if (listener) {
    listener(call);
  }
}

}  // namespace rviz_mcp_server
