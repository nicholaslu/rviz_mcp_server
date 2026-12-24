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

#ifndef RVIZ_MCP_SERVER__TOOL_HPP_
#define RVIZ_MCP_SERVER__TOOL_HPP_

#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

namespace rviz_mcp_server
{

using Json = nlohmann::json;

/// What a tool hands back: content blocks for the model, and optionally the
/// same thing as a JSON object for a client that reads it programmatically.
struct ToolResult
{
  Json content = Json::array();
  Json structured;  // null when there is none
  bool is_error = false;
  /// What became of the call, for the host's log, where "ok" or "error" says
  /// too little: "published", "declined", "no answer". Not sent to the client.
  std::string outcome;
  /// What was done that the person would have been asked about, had the
  /// question not been skipped. For the host's log; empty otherwise.
  std::string unasked;
  /// An error, but not before some of what was asked for had been done.
  bool partly = false;

  /// For a tool that needs time between its steps, such as for RViz to draw or
  /// for a node to answer. When set, this is not the result yet: after `pause`,
  /// which holds up neither RViz nor its thread, `next` is run where the handler
  /// was, and what it gives takes this one's place. Until the last, tools that
  /// change anything are refused.
  ///
  /// `stop` is empty, or says why the rest is not wanted any more; then `next`
  /// has to put right what it left half done and return a result. When the
  /// server shuts down `next` is not run again, and the host has to do that.
  std::function<ToolResult(const std::string & stop)> next;
  std::chrono::milliseconds pause{0};

  static ToolResult text(const std::string & text);

  /// A failure the model can act on, as opposed to a malformed request.
  static ToolResult error(const std::string & message);

  /// base64 image data, as the protocol carries it.
  static ToolResult image(const std::string & base64_data, const std::string & mime_type);

  /// An object, both as structured content and serialized in a text block.
  static ToolResult json(const Json & object);
};

/// A tool's handler runs on the thread the host's executor chooses - for RViz,
/// the main thread - never on a network thread.
using ToolHandler = std::function<ToolResult(const Json & arguments)>;

/// What the person at RViz is asked before a tool runs.
struct Confirmation
{
  std::string title;    // one line: what an agent asks to do
  std::string message;  // what will change, with the names and paths involved
  /// False when nothing could be lost, so that nobody need be asked.
  bool needed = true;
  /// Run in the same task as the handler and just before it, whether the person
  /// agreed or nobody had to be asked, as things may have changed since the
  /// question was made. A result refuses the call.
  std::function<std::optional<ToolResult>()> still;
  /// The question is about a place in the 3D view: it is asked without keeping
  /// the person from looking around.
  bool in_view = false;
  /// Draws what is asked about, on the handler's thread as the question is
  /// put, and returns what takes it away again.
  std::function<std::function<void()>()> show;
  /// Run on what the handler gives back, in the same task, unless it failed.
  std::function<void(ToolResult &)> note;
  /// What the agent can do instead when nobody answers.
  std::string otherwise;

  // For when the question is skipped, see ConfirmationPolicy.

  /// What was then done with nobody asked, such as "Replaced /x, which was
  /// there before." Goes into the result and the call log.
  std::string consequence;
  /// The same in a few words, such as "replaced without asking".
  std::string unasked_outcome;
  /// Used in place of `still`, for a check that rests on what the person was
  /// told.
  std::function<std::optional<ToolResult>()> still_unasked;
};

/// Whether the questions the tools would put to the person at RViz are skipped:
/// off until the person or an agent turns it on, and kept nowhere. It skips the
/// asking and nothing else. Main thread only.
struct ConfirmationPolicy
{
  bool skip = false;
};

struct Tool
{
  std::string name;
  std::string title;
  std::string description;
  Json input_schema = Json{{"type", "object"}, {"additionalProperties", false}};
  /// Phase 1 tools that only read RViz, and the visual-only writes, are not
  /// destructive either way; this says whether the tool changes anything.
  bool read_only = true;
  /// Set for a tool that sends something out of RViz, which a robot may act on.
  bool publishes = false;
  /// Set for a tool that changes something and yet may run between the steps
  /// of another call.
  bool any_time = false;
  ToolHandler handler;
  /// Set for a tool that may run only after the person at RViz agrees. It runs
  /// on the same thread as the handler and fills in the question, or says that
  /// none is needed this time; returning a
  /// result instead refuses the call without asking, for arguments that could
  /// never work.
  std::function<std::optional<ToolResult>(const Json & arguments, Confirmation & question)>
  confirmation;
};

/// The tools a server offers, in the order they were added, so that tools/list
/// is deterministic.
class ToolRegistry
{
public:
  /// Throws std::invalid_argument for a name the protocol does not allow, a
  /// name already taken, or a tool without a handler.
  void add(Tool tool);

  std::vector<Tool> list() const;
  std::optional<Tool> find(const std::string & name) const;

private:
  mutable std::mutex mutex_;
  std::vector<Tool> tools_;
};

/// Register set_skip_confirmations, with which an agent changes `policy`.
void registerSkipConfirmationsTool(
  ToolRegistry & tools, const std::shared_ptr<ConfirmationPolicy> & policy);

}  // namespace rviz_mcp_server

#endif  // RVIZ_MCP_SERVER__TOOL_HPP_
