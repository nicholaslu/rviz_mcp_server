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

#include "rviz_mcp_server/endpoint.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "rviz_mcp_server/base64.hpp"

namespace rviz_mcp_server
{

namespace
{

// The revision where each request carries its own version and identity.
const char kModernVersion[] = "2026-07-28";
// Revisions that open with an initialize handshake, newest first.
const char * const kLegacyVersions[] = {"2025-11-25", "2025-06-18", "2025-03-26"};

const char kMetaVersion[] = "io.modelcontextprotocol/protocolVersion";
const char kMetaClientInfo[] = "io.modelcontextprotocol/clientInfo";
const char kMetaServerInfo[] = "io.modelcontextprotocol/serverInfo";

constexpr int kParseError = -32700;
constexpr int kInvalidRequest = -32600;
constexpr int kMethodNotFound = -32601;
constexpr int kInvalidParams = -32602;
constexpr int kHeaderMismatch = -32020;
constexpr int kUnsupportedVersion = -32022;

// The revision that has these asks every cacheable result to say how long it
// holds and who may keep it. The tools do not change while the server runs, and
// the list is the same for every caller, so five minutes and public.
constexpr int64_t kListTtlMs = 5 * 60 * 1000;
const char kCacheScope[] = "public";

// How much of a call's arguments goes into the log the user reads.
constexpr size_t kArgumentSummaryBytes = 200;

std::string lower(std::string text)
{
  std::transform(
    text.begin(), text.end(), text.begin(),
    [](unsigned char c) {return static_cast<char>(std::tolower(c));});
  return text;
}

std::vector<std::string> supportedVersions()
{
  std::vector<std::string> versions{kModernVersion};
  versions.insert(versions.end(), std::begin(kLegacyVersions), std::end(kLegacyVersions));
  return versions;
}

bool isLegacyVersion(const std::string & version)
{
  return std::find(std::begin(kLegacyVersions), std::end(kLegacyVersions), version) !=
         std::end(kLegacyVersions);
}

HttpResponse jsonResponse(int status, const Json & body)
{
  HttpResponse response;
  response.status = status;
  response.headers["Content-Type"] = "application/json";
  response.body = body.dump(-1, ' ', false, Json::error_handler_t::replace);
  return response;
}

Json errorBody(const Json & id, int code, const std::string & message, const Json & data = nullptr)
{
  Json error{{"code", code}, {"message", message}};
  if (!data.is_null()) {
    error["data"] = data;
  }
  return Json{{"jsonrpc", "2.0"}, {"id", id}, {"error", error}};
}

HttpResponse errorResponse(
  int status, const Json & id, int code, const std::string & message, const Json & data = nullptr)
{
  return jsonResponse(status, errorBody(id, code, message, data));
}

HttpResponse acceptedResponse()
{
  HttpResponse response;
  response.status = 202;
  return response;
}

/// The host of "scheme://host[:port]", or an empty string for anything else.
std::string originHost(const std::string & origin)
{
  const size_t scheme_end = origin.find("://");
  if (scheme_end == std::string::npos) {
    return "";
  }
  const std::string authority = origin.substr(scheme_end + 3);
  if (!authority.empty() && authority.front() == '[') {
    const size_t close = authority.find(']');
    return close == std::string::npos ? "" : authority.substr(0, close + 1);
  }
  return authority.substr(0, authority.find(':'));
}

bool isLoopbackHost(const std::string & host)
{
  return host == "localhost" || host == "127.0.0.1" || host == "[::1]";
}

/// An Mcp-Name header carries a name that is not plain ASCII as
/// "=?base64?<data>?=".
std::optional<std::string> decodeHeaderValue(const std::string & value)
{
  const std::string prefix = "=?base64?";
  const std::string suffix = "?=";
  if (value.size() >= prefix.size() + suffix.size() &&
    value.compare(0, prefix.size(), prefix) == 0 &&
    value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0)
  {
    return base64Decode(
      value.substr(prefix.size(), value.size() - prefix.size() - suffix.size()));
  }
  return value;
}

/// The start of `text`, cut so that no UTF-8 character is split.
std::string truncated(const std::string & text, size_t limit)
{
  if (text.size() <= limit) {
    return text;
  }
  size_t end = limit;
  while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) {
    --end;
  }
  return text.substr(0, end) + "...";
}

/// object[key] if that is a string, else "": a client's field of the wrong type
/// is a request to refuse, not an exception to propagate.
std::string stringField(const Json & object, const char * key)
{
  if (!object.is_object()) {
    return "";
  }
  const auto found = object.find(key);
  return found != object.end() && found->is_string() ? found->get<std::string>() : "";
}

std::string clientLabel(const Json & client_info)
{
  std::string label = stringField(client_info, "name");
  const std::string version = stringField(client_info, "version");
  if (!label.empty() && !version.empty()) {
    label += " " + version;
  }
  return label;
}

bool constantTimeEqual(const std::string & a, const std::string & b)
{
  unsigned char difference = a.size() == b.size() ? 0 : 1;
  const size_t length = std::min(a.size(), b.size());
  for (size_t i = 0; i < length; ++i) {
    difference |= static_cast<unsigned char>(a[i] ^ b[i]);
  }
  return difference == 0;
}

}  // namespace

std::string HttpRequest::header(const std::string & lower_case_name) const
{
  const auto found = headers.find(lower_case_name);
  return found == headers.end() ? std::string() : found->second;
}

McpEndpoint::McpEndpoint(Options options, ToolRegistry & tools, Executor executor)
: options_(std::move(options)), tools_(tools), executor_(std::move(executor))
{
}

void McpEndpoint::shutdown()
{
  closing_ = true;
}

void McpEndpoint::setConfirmer(Confirmer confirmer)
{
  std::lock_guard<std::mutex> lock(observer_mutex_);
  confirmer_ = std::move(confirmer);
}

void McpEndpoint::setConfirmationPolicy(std::shared_ptr<const ConfirmationPolicy> policy)
{
  std::lock_guard<std::mutex> lock(observer_mutex_);
  policy_ = std::move(policy);
}

void McpEndpoint::setCallObserver(CallObserver observer)
{
  std::lock_guard<std::mutex> lock(observer_mutex_);
  observer_ = std::move(observer);
}

bool McpEndpoint::originAllowed(const std::string & origin) const
{
  const std::string host = lower(originHost(origin));
  if (host.empty()) {
    return false;  // including the literal "null" a sandboxed page sends
  }
  if (isLoopbackHost(host)) {
    return true;
  }
  const std::string normalized = lower(origin);
  return std::any_of(
    options_.allowed_origins.begin(), options_.allowed_origins.end(),
    [&](const std::string & allowed) {return lower(allowed) == normalized;});
}

bool McpEndpoint::tokenMatches(const std::string & authorization) const
{
  const std::string scheme = "bearer ";
  if (authorization.size() < scheme.size() ||
    lower(authorization.substr(0, scheme.size())) != scheme)
  {
    return false;
  }
  return constantTimeEqual(authorization.substr(scheme.size()), options_.token);
}

Json McpEndpoint::initializeResult(const Json & params) const
{
  // Echo a revision the client asked for if it is one of ours, else offer the
  // newest handshake revision and let the client decide.
  std::string version = kLegacyVersions[0];
  const std::string requested = stringField(params, "protocolVersion");
  if (isLegacyVersion(requested)) {
    version = requested;
  }
  Json result{
    {"protocolVersion", version},
    {"capabilities", Json{{"tools", Json{{"listChanged", false}}}}},
    {"serverInfo", Json{{"name", options_.server_name}, {"version", options_.server_version}}},
  };
  if (!options_.instructions.empty()) {
    result["instructions"] = options_.instructions;
  }
  return result;
}

Json McpEndpoint::discoverResult() const
{
  Json result{
    {"resultType", "complete"},
    {"supportedVersions", supportedVersions()},
    {"capabilities", Json{{"tools", Json{{"listChanged", false}}}}},
    {"_meta", Json{{kMetaServerInfo,
        Json{{"name", options_.server_name}, {"version", options_.server_version}}}}},
    {"ttlMs", kListTtlMs},
    {"cacheScope", kCacheScope},
  };
  if (!options_.instructions.empty()) {
    result["instructions"] = options_.instructions;
  }
  return result;
}

Json McpEndpoint::toolListResult(bool modern) const
{
  Json tools = Json::array();
  for (const auto & tool : tools_.list()) {
    Json entry{
      {"name", tool.name},
      {"description", tool.description},
      {"inputSchema", tool.input_schema},
      {"annotations", Json{
          {"readOnlyHint", tool.read_only},
          // What RViz shows is the whole of this server's world, but for the
          // tools that publish.
          {"openWorldHint", tool.publishes}}},
    };
    if (tool.publishes) {
      entry["annotations"]["destructiveHint"] = true;
    }
    if (!tool.title.empty()) {
      entry["title"] = tool.title;
    }
    tools.push_back(std::move(entry));
  }
  Json result{{"tools", std::move(tools)}};
  if (modern) {
    result["resultType"] = "complete";
    result["ttlMs"] = kListTtlMs;
    result["cacheScope"] = kCacheScope;
  }
  return result;
}

bool McpEndpoint::runOnHost(std::function<void()> task, bool however_long)
{
  if (!executor_) {
    task();
    return true;
  }
  enum class Phase {queued, running, done, abandoned};
  struct State
  {
    std::mutex mutex;
    std::condition_variable changed;
    Phase phase = Phase::queued;
  };
  auto state = std::make_shared<State>();
  // The task may outlive this call, if the host's thread is slow, so it holds
  // its own copies of everything it touches. One nobody waits for any more is
  // not run: the caller has been told that nothing was done.
  executor_(
    [state, task = std::move(task)]() {
      {
        std::lock_guard<std::mutex> lock(state->mutex);
        if (state->phase == Phase::abandoned) {
          return;
        }
        state->phase = Phase::running;
      }
      task();
      {
        std::lock_guard<std::mutex> lock(state->mutex);
        state->phase = Phase::done;
      }
      state->changed.notify_all();
    });
  // Waited for in short turns, so that shutdown() is noticed.
  const auto deadline = std::chrono::steady_clock::now() + options_.call_timeout;
  std::unique_lock<std::mutex> lock(state->mutex);
  while (state->phase != Phase::done) {
    // A task that has begun is waited for, so that what is said of it is true;
    // except when shutting down, as its thread may be the one that waits.
    if (closing_) {
      state->phase = Phase::abandoned;
      return false;
    }
    if (state->phase == Phase::queued && !however_long &&
      std::chrono::steady_clock::now() >= deadline)
    {
      state->phase = Phase::abandoned;
      return false;
    }
    state->changed.wait_for(lock, std::chrono::milliseconds(20));
  }
  return true;
}

namespace
{

ToolResult notRun(bool closing)
{
  return ToolResult::error(
    closing ? "The server is shutting down." :
    "RViz did not run the tool in time. It may be busy, or its window may be closed.");
}

/// Why a tool may not run now, while the steps of the one named are being run.
std::optional<ToolResult> busyFor(const Tool & tool, const std::string & in_steps)
{
  if (in_steps.empty() || tool.read_only || tool.any_time) {
    return std::nullopt;
  }
  return ToolResult::error(
    "RViz is still working through the steps of another call to " + in_steps +
    ", so nothing was done. Try again when that has finished; until then only tools that read "
    "can be used.");
}

/// Run `body`, turning anything it throws into a result the model can read.
ToolResult guarded(const std::function<ToolResult()> & body)
{
  try {
    return body();
  } catch (const std::exception & error) {
    return ToolResult::error(std::string("The tool failed: ") + error.what());
  } catch (...) {
    return ToolResult::error("The tool failed.");
  }
}

}  // namespace

ToolResult McpEndpoint::runTool(
  const Tool & tool, const Json & arguments, const std::function<bool()> & gone)
{
  auto result = std::make_shared<ToolResult>();
  if (!runOnHost(
      [result, tool, arguments, in_steps = in_steps_]() {
        if (auto busy = busyFor(tool, *in_steps)) {
          *result = std::move(*busy);
          return;
        }
        *result = guarded([&] {return tool.handler(arguments);});
        if (result->next) {
          *in_steps = tool.name;
        }
      }))
  {
    return notRun(closing_);
  }
  while (result->next) {
    // The client is watched while waiting, not only at the end of it.
    const auto until = std::chrono::steady_clock::now() + result->pause;
    bool left = gone && gone();
    while (!closing_ && !left && std::chrono::steady_clock::now() < until) {
      const auto rest = std::chrono::duration_cast<std::chrono::milliseconds>(
        until - std::chrono::steady_clock::now());
      std::this_thread::sleep_for(std::min(rest, std::chrono::milliseconds(20)));
      left = gone && gone();
    }
    const std::string stop = left ? "The client stopped waiting." : "";
    // What has begun must not be left half done because RViz is slow, so this
    // waits for as long as it takes.
    if (!runOnHost(
        [result, stop, in_steps = in_steps_]() {
          *result = guarded([&, next = std::move(result->next)] {return next(stop);});
          if (!result->next) {
            in_steps->clear();
          }
        }, true))
    {
      return notRun(closing_);
    }
  }
  return std::move(*result);
}

namespace
{

/// Say in the result, and for the log, that nobody was asked, and what that did.
void markSkipped(ToolResult & done, const Confirmation & question)
{
  std::string said = "skipped: skipping confirmations was on.";
  if (!question.consequence.empty()) {
    said += " " + question.consequence;
  }
  done.outcome = question.unasked_outcome.empty() ? "not asked" : question.unasked_outcome;
  done.unasked = question.consequence.empty() ? "Nobody was asked." : question.consequence;
  if (done.structured.is_object()) {
    Json structured = done.structured;
    structured["confirmation"] = said;
    ToolResult marked = ToolResult::json(structured);
    marked.outcome = done.outcome;
    marked.unasked = done.unasked;
    marked.is_error = done.is_error;
    marked.partly = done.partly;
    done = std::move(marked);
  } else {
    done.content.push_back(Json{{"type", "text"}, {"text", "Confirmation " + said}});
  }
}

/// Have `then` look at a call's result, whether that is here or still to come.
/// `stop` is asked before every step for a reason not to go on.
ToolResult whenDone(
  ToolResult result, std::function<void(ToolResult &)> then, std::function<std::string()> stop)
{
  if (!result.next) {
    then(result);
    return result;
  }
  result.next = [next = std::move(result.next), then, stop](const std::string & why) {
      return whenDone(next(why.empty() ? stop() : why), then, stop);
    };
  return result;
}

}  // namespace

std::optional<ToolResult> McpEndpoint::confirm(
  Tool & tool, const Json & arguments, const Json & id, const std::function<bool()> & gone)
{
  Confirmer confirmer;
  std::shared_ptr<const ConfirmationPolicy> policy;
  {
    std::lock_guard<std::mutex> lock(observer_mutex_);
    confirmer = confirmer_;
    policy = policy_;
  }
  struct Prepared
  {
    Confirmation question;
    std::optional<ToolResult> refusal;
    bool skipped = false;  // there was a question, and it is not being put
  };
  auto prepared = std::make_shared<Prepared>();
  if (!runOnHost(
      [prepared, policy, tool, arguments, in_steps = in_steps_]() {
        prepared->refusal = busyFor(tool, *in_steps);
        if (prepared->refusal) {
          return;
        }
        const ToolResult failed = guarded(
          [&] {
            prepared->refusal = tool.confirmation(arguments, prepared->question);
            return ToolResult();
          });
        if (failed.is_error) {
          prepared->refusal = failed;
        }
        if (!prepared->refusal && prepared->question.needed && policy && policy->skip) {
          prepared->question.needed = false;
          prepared->skipped = true;
        }
      }))
  {
    return notRun(closing_);
  }
  if (prepared->refusal) {
    return prepared->refusal;
  }
  const std::string otherwise = prepared->question.otherwise.empty() ?
    std::string() : " " + prepared->question.otherwise;
  // One task with the handler, so that nothing comes between the two.
  tool.handler =
    [prepared, policy, gone, handler = tool.handler](const Json & given) {
      const Confirmation & question = prepared->question;
      if (gone && gone()) {
        ToolResult left = ToolResult::error(
          "The client stopped waiting, so nothing was done.");
        left.outcome = "cancelled";
        return left;
      }
      if (prepared->skipped && !policy->skip) {
        return ToolResult::error(
          "Skipping confirmations was turned off before this was done, so nothing was done. "
          "Call again and the person will be asked.");
      }
      const auto & still = prepared->skipped && question.still_unasked ?
        question.still_unasked : question.still;
      if (still) {
        if (auto refusal = still()) {
          return *refusal;
        }
      }
      return whenDone(
        handler(given),
        [prepared](ToolResult & done) {
          if (done.is_error && !done.partly) {
            return;
          }
          if (prepared->skipped) {
            markSkipped(done, prepared->question);
          } else if (prepared->question.note) {
            prepared->question.note(done);
          }
        },
        [prepared, policy]() {
          return prepared->skipped && !policy->skip ?
                 std::string("Skipping confirmations was turned off.") : std::string();
        });
    };
  if (!prepared->question.needed) {
    return std::nullopt;
  }
  if (!confirmer) {
    return ToolResult::error(
      "This RViz has no way to ask the person to confirm, so nothing was done." + otherwise);
  }

  // One question at a time: a second dialogue over the first is how someone
  // ends up agreeing to the wrong thing.
  if (asking_.exchange(true)) {
    return ToolResult::error(
      "RViz is already asking the person about another call. Try again after they answer.");
  }
  struct Answer
  {
    std::mutex mutex;
    std::condition_variable changed;
    std::optional<bool> yes;
    std::function<void()> dismiss;
    std::function<void()> hide;  // takes away what show drew
  };
  auto answer = std::make_shared<Answer>();
  {
    std::lock_guard<std::mutex> lock(pending_mutex_);
    pending_id_ = id;
    pending_cancelled_ = false;
  }
  auto ask = [answer, confirmer, question = prepared->question]() {
      if (question.show) {
        auto hide = question.show();
        std::lock_guard<std::mutex> lock(answer->mutex);
        answer->hide = std::move(hide);
      }
      auto dismiss = confirmer(
        question, [answer](bool yes) {
          {
            std::lock_guard<std::mutex> lock(answer->mutex);
            if (!answer->yes) {
              answer->yes = yes;
            }
          }
          answer->changed.notify_all();
        });
      std::lock_guard<std::mutex> lock(answer->mutex);
      answer->dismiss = std::move(dismiss);
    };
  // Run on the host's thread without waiting: at shutdown that thread is the
  // one stopping the server.
  auto finish = [this, answer](bool take_away_question) {
      auto tidy = [answer, take_away_question]() {
          std::function<void()> dismiss;
          std::function<void()> hide;
          {
            std::lock_guard<std::mutex> lock(answer->mutex);
            dismiss = take_away_question ? answer->dismiss : nullptr;
            hide = std::move(answer->hide);
            answer->hide = nullptr;
          }
          if (dismiss) {
            dismiss();
          }
          if (hide) {
            hide();
          }
        };
      if (executor_) {
        executor_(tidy);
      } else {
        tidy();
      }
    };
  if (!runOnHost(ask)) {
    asking_ = false;
    return notRun(closing_);
  }

  const auto deadline = std::chrono::steady_clock::now() + options_.confirmation_timeout;
  std::optional<bool> yes;
  bool cancelled = false;
  {
    std::unique_lock<std::mutex> lock(answer->mutex);
    while (!answer->yes && !closing_ && std::chrono::steady_clock::now() < deadline) {
      {
        std::lock_guard<std::mutex> pending(pending_mutex_);
        cancelled = pending_cancelled_;
      }
      if (cancelled || (gone && gone())) {
        cancelled = true;
        break;
      }
      answer->changed.wait_for(lock, std::chrono::milliseconds(20));
    }
    yes = answer->yes;
  }
  {
    std::lock_guard<std::mutex> lock(pending_mutex_);
    cancelled = cancelled || pending_cancelled_;
    pending_id_ = nullptr;
  }
  cancelled = cancelled || (gone && gone());
  finish(!yes || cancelled);
  asking_ = false;

  auto refused = [](const std::string & outcome, const std::string & message) {
      ToolResult result = ToolResult::error(message);
      result.outcome = outcome;
      return result;
    };
  if (closing_) {
    return refused("server stopped", "The server is shutting down, so nothing was done.");
  }
  if (cancelled) {
    return refused("cancelled", "The client stopped waiting, so nothing was done.");
  }
  if (!yes) {
    return refused(
      "no answer", "The person did not answer in time, so nothing was done." + otherwise);
  }
  if (!*yes) {
    return refused("declined", "The person at RViz declined, so nothing was done.");
  }
  return std::nullopt;
}

Json McpEndpoint::callTool(
  const Json & params, const std::string & client, bool modern, const Json & id,
  const std::function<bool()> & gone)
{
  const auto started = std::chrono::steady_clock::now();
  const std::string name = stringField(params, "name");
  Json arguments = params.contains("arguments") ? params["arguments"] : Json::object();

  ToolResult result;
  auto tool = tools_.find(name);
  if (!tool) {
    throw std::invalid_argument("Unknown tool: " + name);
  }
  if (!arguments.is_object()) {
    throw std::invalid_argument("The arguments of a tool call must be an object");
  }
  std::optional<ToolResult> refused;
  if (tool->confirmation) {
    refused = confirm(*tool, arguments, id, gone);
  }
  result = refused ? std::move(*refused) : runTool(*tool, arguments, gone);

  CallRecord record;
  record.time = std::chrono::system_clock::now();
  record.client = client;
  record.method = "tools/call";
  record.tool = name;
  record.arguments = truncated(
    arguments.dump(-1, ' ', false, Json::error_handler_t::replace), kArgumentSummaryBytes);
  record.is_error = result.is_error;
  record.outcome = result.outcome;
  record.unasked = result.unasked;
  record.duration_ms = std::chrono::duration<double, std::milli>(
    std::chrono::steady_clock::now() - started).count();
  CallObserver observer;
  {
    std::lock_guard<std::mutex> lock(observer_mutex_);
    observer = observer_;
  }
  if (observer) {
    observer(record);
  }

  Json body{{"content", result.content}, {"isError", result.is_error}};
  if (!result.structured.is_null()) {
    body["structuredContent"] = result.structured;
  }
  if (modern) {
    body["resultType"] = "complete";
  }
  return body;
}

HttpResponse McpEndpoint::handle(const HttpRequest & request)
{
  if (closing_) {
    HttpResponse response;
    response.status = 503;
    return response;
  }
  // DNS rebinding is the attack on a server that listens on localhost, so the
  // origin is checked before anything else, on every method.
  if (request.headers.count("origin") && !originAllowed(request.header("origin"))) {
    return errorResponse(403, nullptr, kInvalidRequest, "Origin not allowed");
  }
  if (hasToken() && !tokenMatches(request.header("authorization"))) {
    HttpResponse response = errorResponse(401, nullptr, kInvalidRequest, "Missing or wrong token");
    response.headers["WWW-Authenticate"] = "Bearer";
    return response;
  }
  if (request.method != "POST") {
    // Neither era's server-to-client stream, nor session deletion, is offered.
    HttpResponse response;
    response.status = 405;
    response.headers["Allow"] = "POST";
    return response;
  }

  const Json message = Json::parse(request.body, nullptr, false);
  if (message.is_discarded()) {
    return errorResponse(400, nullptr, kParseError, "Parse error");
  }
  if (!message.is_object()) {
    return errorResponse(400, nullptr, kInvalidRequest, "Batches are not supported");
  }
  if (!message.contains("method")) {
    // A response from the client: accepted and ignored, as this server never
    // asks a client for anything.
    if (message.contains("result") || message.contains("error")) {
      return acceptedResponse();
    }
    return errorResponse(400, nullptr, kInvalidRequest, "Not a JSON-RPC request");
  }
  const Json id = message.contains("id") ? message["id"] : Json(nullptr);
  if (!message["method"].is_string() || stringField(message, "jsonrpc") != "2.0") {
    return errorResponse(400, id, kInvalidRequest, "Not a JSON-RPC 2.0 request");
  }
  if (!message.contains("id")) {
    // A client of the older revisions says this way that it no longer wants an
    // answer. Ids of different clients may coincide; the mistake that makes is
    // to do nothing.
    if (message["method"] == "notifications/cancelled" && message.contains("params") &&
      message["params"].is_object() && message["params"].contains("requestId"))
    {
      std::lock_guard<std::mutex> lock(pending_mutex_);
      if (!pending_id_.is_null() && message["params"]["requestId"] == pending_id_) {
        pending_cancelled_ = true;
      }
    }
    return acceptedResponse();  // any other notification
  }

  const std::string method = message["method"];
  const Json params = message.contains("params") ? message["params"] : Json::object();
  if (!params.is_object()) {
    return errorResponse(400, id, kInvalidRequest, "params must be an object");
  }

  // A request that carries its protocol version is the new kind; anything else
  // is a request in a session that began with initialize.
  const Json meta = params.contains("_meta") ? params["_meta"] : Json::object();
  const bool modern = method != "initialize" && meta.is_object() && meta.contains(kMetaVersion);
  const std::string header_version = request.header("mcp-protocol-version");
  const bool unknown_legacy_version =
    method != "initialize" && !header_version.empty() && !isLegacyVersion(header_version);

  std::string client = request.header("user-agent");
  if (modern) {
    const std::string requested = stringField(meta, kMetaVersion);
    if (requested != kModernVersion) {
      return errorResponse(
        400, id, kUnsupportedVersion, "Unsupported protocol version",
        Json{{"supported", supportedVersions()}, {"requested", meta[kMetaVersion]}});
    }
    if (header_version != requested) {
      return errorResponse(
        400, id, kHeaderMismatch,
        "Header mismatch: MCP-Protocol-Version is '" + header_version +
        "' but the request says '" + requested + "'");
    }
    if (request.header("mcp-method") != method) {
      return errorResponse(
        400, id, kHeaderMismatch,
        "Header mismatch: Mcp-Method is '" + request.header("mcp-method") +
        "' but the request says '" + method + "'");
    }
    if (method == "tools/call") {
      const auto name = decodeHeaderValue(request.header("mcp-name"));
      if (!name || *name != stringField(params, "name")) {
        return errorResponse(
          400, id, kHeaderMismatch, "Header mismatch: Mcp-Name does not match the tool name");
      }
    }
    const std::string label = meta.contains(kMetaClientInfo) ?
      clientLabel(meta[kMetaClientInfo]) : "";
    if (!label.empty()) {
      client = label;
    }
  } else if (unknown_legacy_version) {
    if (header_version == kModernVersion) {
      return errorResponse(
        400, id, kHeaderMismatch, "Header mismatch: the request has no _meta protocol version");
    }
    return errorResponse(
      400, id, kUnsupportedVersion, "Unsupported protocol version",
      Json{{"supported", supportedVersions()}, {"requested", header_version}});
  }

  auto result_response = [&](Json result) {
      return jsonResponse(200, Json{{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}});
    };

  try {
    if (method == "initialize") {
      const std::string label = clientLabel(params.contains("clientInfo") ?
        params["clientInfo"] : Json());
      CallRecord record;
      record.time = std::chrono::system_clock::now();
      record.client = label.empty() ? client : label;
      record.method = method;
      CallObserver observer;
      {
        std::lock_guard<std::mutex> lock(observer_mutex_);
        observer = observer_;
      }
      if (observer) {
        observer(record);
      }
      return result_response(initializeResult(params));
    }
    if (method == "server/discover") {
      return result_response(discoverResult());
    }
    if (method == "ping") {
      return result_response(modern ? Json{{"resultType", "complete"}} : Json::object());
    }
    if (method == "tools/list") {
      return result_response(toolListResult(modern));
    }
    if (method == "tools/call") {
      return result_response(callTool(params, client, modern, id, request.gone));
    }
  } catch (const std::invalid_argument & error) {
    return errorResponse(200, id, kInvalidParams, error.what());
  } catch (const Json::exception & error) {
    return errorResponse(200, id, kInvalidParams, error.what());
  }

  // Only the new kind of server answers an unknown method with a status; an
  // old one reports it inside a 200, as its clients expect.
  return errorResponse(
    modern ? 404 : 200, id, kMethodNotFound, "Method not found: " + method);
}

}  // namespace rviz_mcp_server
