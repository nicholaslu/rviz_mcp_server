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

#include "rviz_mcp_server/mcp_host.hpp"

#include <string>
#include <utility>
#include <vector>

#include "rviz_mcp_server/network_address.hpp"
#include "rviz_mcp_server/editing_tools.hpp"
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
  return
    "This server reports RViz's own state: what its displays show and why they may not, the "
    "global options, the TF tree, and the 3D view itself. It can also change what RViz shows: "
    "add, remove and configure displays, set the view, choose the current tool, and read, save "
    "and load .rviz files.\n\n"
    "Three tools reach a robot: publish_goal_pose, publish_pose_estimate and publish_point send "
    "one message as RViz's toolbar tools do. Each is put to the person at RViz, and nothing is "
    "sent unless they allow it; use them only when asked to move or localize the robot, and "
    "with someone there to answer. set_publish_without_asking removes that question, so that a "
    "robot moves with nobody checking: turn it on only when the user asks for that. Success "
    "means the message was published, not that anything received or accepted it. Nothing else "
    "here publishes anything.\n\n"
    "It does not reach topics, services or parameters otherwise. To find "
    "out why something is not showing, start with list_displays and read the status of the "
    "display in question, then list_tf_frames if it names a transform.\n\n"
    "Saving and loading ask the person at RViz only when something could be lost: save_config "
    "when it would replace a file this server did not make or something else has changed since, "
    "load_config when RViz has changes that are in no file. Nobody may be there to answer. To "
    "work without them, save to a new file before loading, and keep saving to files you made."
    "\n\n"
    "One thing it cannot tell you. A display that is enabled and subscribed, with status ok, "
    "but showing 0 messages, may have no data arriving, or may be receiving data that RViz drops "
    "because the message's frame has no transform to the fixed frame. RViz does not say which, "
    "and this server cannot see topics. To tell them apart, use a tool that can read the topic: "
    "whether anything publishes it, and the frame_id of its messages. Then compare that frame "
    "with list_tf_frames. Do not conclude that nothing is publishing from this server alone.";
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
    scene_ = makeContextScene(context_, application_.files);
    history_ = registerEditingTools(tools_, *scene_);
    publishing_ = makeContextPublishScene(context_);
    registerPublishTools(tools_, publishing_, policy_);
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
  if (policy_->without_asking) {
    policy_->without_asking = false;
    recordSwitch("RViz, as the server stopped", false);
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
  suspended_without_asking_ = policy_->without_asking;
  policy_->without_asking = false;  // not the person's or an agent's doing: no entry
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
  policy_->without_asking = suspended_without_asking_;  // the same server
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

std::string McpHost::claudeCommand() const
{
  if (!running()) {
    return "";
  }
  std::string command = "claude mcp add --transport http rviz " + url();
  if (!token_.empty()) {
    command += " --header \"Authorization: Bearer " + token_ + "\"";
  }
  return command;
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

bool McpHost::publishesWithoutAsking() const
{
  return policy_->without_asking;
}

void McpHost::setPublishWithoutAsking(bool on)
{
  if (!running() || policy_->without_asking == on) {
    return;
  }
  policy_->without_asking = on;
  recordSwitch("the person at RViz", on);
}

void McpHost::recordSwitch(const std::string & by, bool on)
{
  CallRecord change;
  change.time = std::chrono::system_clock::now();
  change.client = by;
  change.method = "tools/call";
  change.tool = "set_publish_without_asking";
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
