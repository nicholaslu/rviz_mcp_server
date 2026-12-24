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

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "rviz_mcp_server/base64.hpp"
#include "rviz_mcp_server/endpoint.hpp"
#include "rviz_mcp_server/network_address.hpp"
#include "rviz_mcp_server/token.hpp"

namespace rviz_mcp_server
{
namespace
{

const char kMeta[] = "io.modelcontextprotocol/protocolVersion";

/// A request in the revision where every request carries its own metadata.
HttpRequest modernRequest(
  const std::string & method, Json params = Json::object(), Json id = 1,
  const std::string & name_header = "")
{
  params["_meta"] = Json{
    {kMeta, "2026-07-28"},
    {"io.modelcontextprotocol/clientInfo", Json{{"name", "TestClient"}, {"version", "1.0"}}},
    {"io.modelcontextprotocol/clientCapabilities", Json::object()}};
  HttpRequest request;
  request.method = "POST";
  request.headers["mcp-protocol-version"] = "2026-07-28";
  request.headers["mcp-method"] = method;
  if (!name_header.empty()) {
    request.headers["mcp-name"] = name_header;
  } else if (method == "tools/call" && params.contains("name")) {
    request.headers["mcp-name"] = params["name"];
  }
  request.body = Json{{"jsonrpc", "2.0"}, {"id", id}, {"method", method},
    {"params", params}}.dump();
  return request;
}

/// A request in a handshake revision: no metadata, the version in a header.
HttpRequest legacyRequest(
  const std::string & method, const Json & params = Json::object(),
  const std::string & version = "2025-11-25")
{
  HttpRequest request;
  request.method = "POST";
  if (!version.empty()) {
    request.headers["mcp-protocol-version"] = version;
  }
  request.body = Json{{"jsonrpc", "2.0"}, {"id", 7}, {"method", method}, {"params", params}}.dump();
  return request;
}

class EndpointTest : public ::testing::Test
{
protected:
  void SetUp() override
  {
    Tool echo;
    echo.name = "echo";
    echo.title = "Echo";
    echo.description = "Say back what it was given.";
    echo.input_schema = Json{{"type", "object"},
      {"properties", Json{{"text", Json{{"type", "string"}}}}}};
    echo.handler = [](const Json & arguments) {
        return ToolResult::json(Json{{"echo", arguments.value("text", "")}});
      };
    tools.add(echo);

    Tool fails;
    fails.name = "fails";
    fails.description = "Always throws.";
    fails.handler = [](const Json &) -> ToolResult {throw std::runtime_error("boom");};
    tools.add(fails);
  }

  McpEndpoint make(McpEndpoint::Options options = {}, McpEndpoint::Executor executor = nullptr)
  {
    return McpEndpoint(std::move(options), tools, std::move(executor));
  }

  static Json body(const HttpResponse & response) {return Json::parse(response.body);}

  ToolRegistry tools;
};

TEST_F(EndpointTest, DiscoverAnswersAModernClient)
{
  auto endpoint = make();
  const auto response = endpoint.handle(modernRequest("server/discover"));
  ASSERT_EQ(200, response.status);
  const Json result = body(response)["result"];
  EXPECT_EQ("complete", result["resultType"]);
  EXPECT_GE(result["ttlMs"].get<int64_t>(), 0);
  EXPECT_EQ("public", result["cacheScope"]);
  EXPECT_EQ("2026-07-28", result["supportedVersions"][0]);
  EXPECT_TRUE(result["capabilities"].contains("tools"));
  EXPECT_EQ("rviz_mcp_server", result["_meta"]["io.modelcontextprotocol/serverInfo"]["name"]);
  EXPECT_EQ(
    PACKAGE_VERSION, result["_meta"]["io.modelcontextprotocol/serverInfo"]["version"]);
}

TEST_F(EndpointTest, ToolsListIsInRegistrationOrderWithAnnotations)
{
  auto endpoint = make();
  const Json result = body(endpoint.handle(modernRequest("tools/list")))["result"];
  EXPECT_EQ("complete", result["resultType"]);
  // A client that follows the revision refuses a list without these.
  EXPECT_GE(result["ttlMs"].get<int64_t>(), 0);
  EXPECT_EQ("public", result["cacheScope"]);
  ASSERT_EQ(2u, result["tools"].size());
  EXPECT_EQ("echo", result["tools"][0]["name"]);
  EXPECT_EQ("Echo", result["tools"][0]["title"]);
  EXPECT_EQ("fails", result["tools"][1]["name"]);
  EXPECT_TRUE(result["tools"][0]["annotations"]["readOnlyHint"]);
  EXPECT_FALSE(result["tools"][0]["annotations"]["openWorldHint"]);
}

TEST_F(EndpointTest, ToolCallReturnsContentAndStructuredContent)
{
  auto endpoint = make();
  const auto response = endpoint.handle(
    modernRequest("tools/call", Json{{"name", "echo"}, {"arguments", Json{{"text", "hi"}}}}));
  ASSERT_EQ(200, response.status);
  const Json result = body(response)["result"];
  EXPECT_EQ("complete", result["resultType"]);
  EXPECT_FALSE(result["isError"]);
  EXPECT_EQ("hi", result["structuredContent"]["echo"]);
  EXPECT_EQ("text", result["content"][0]["type"]);
}

TEST_F(EndpointTest, ToolNameHeaderMayBeBase64Encoded)
{
  auto endpoint = make();
  // "echo" in the sentinel form the protocol gives for names that are not
  // plain ASCII; a server decodes it before comparing.
  const auto response = endpoint.handle(
    modernRequest("tools/call", Json{{"name", "echo"}}, 1, "=?base64?ZWNobw==?="));
  EXPECT_EQ(200, response.status);
}

TEST_F(EndpointTest, HeadersThatDisagreeWithTheBodyAreRefused)
{
  auto endpoint = make();

  auto request = modernRequest("tools/list");
  request.headers.erase("mcp-protocol-version");
  auto response = endpoint.handle(request);
  EXPECT_EQ(400, response.status);
  EXPECT_EQ(-32020, body(response)["error"]["code"]);

  request = modernRequest("tools/list");
  request.headers["mcp-method"] = "tools/call";
  response = endpoint.handle(request);
  EXPECT_EQ(400, response.status);
  EXPECT_EQ(-32020, body(response)["error"]["code"]);

  response = endpoint.handle(
    modernRequest("tools/call", Json{{"name", "echo"}}, 1, "fails"));
  EXPECT_EQ(400, response.status);
  EXPECT_EQ(-32020, body(response)["error"]["code"]);
}

TEST_F(EndpointTest, AnUnknownVersionListsTheSupportedOnes)
{
  auto endpoint = make();
  auto request = modernRequest("tools/list");
  Json message = Json::parse(request.body);
  message["params"]["_meta"][kMeta] = "1900-01-01";
  request.body = message.dump();
  request.headers["mcp-protocol-version"] = "1900-01-01";
  const auto response = endpoint.handle(request);
  EXPECT_EQ(400, response.status);
  const Json error = body(response)["error"];
  EXPECT_EQ(-32022, error["code"]);
  EXPECT_EQ("1900-01-01", error["data"]["requested"]);
  EXPECT_EQ("2026-07-28", error["data"]["supported"][0]);
}

TEST_F(EndpointTest, AnUnknownMethodIsA404ToAModernClient)
{
  auto endpoint = make();
  const auto response = endpoint.handle(modernRequest("resources/list"));
  EXPECT_EQ(404, response.status);
  EXPECT_EQ(-32601, body(response)["error"]["code"]);
}

TEST_F(EndpointTest, NotificationsAreAcceptedWithNoBody)
{
  auto endpoint = make();
  HttpRequest request;
  request.method = "POST";
  request.body = R"({"jsonrpc":"2.0","method":"notifications/initialized"})";
  const auto response = endpoint.handle(request);
  EXPECT_EQ(202, response.status);
  EXPECT_TRUE(response.body.empty());
}

TEST_F(EndpointTest, InitializeStartsAHandshakeSessionWithoutAnId)
{
  McpEndpoint::Options options;
  options.instructions = "Ask about displays.";
  auto endpoint = make(options);
  const auto response = endpoint.handle(
    legacyRequest(
      "initialize", Json{{"protocolVersion", "2025-06-18"}, {"capabilities", Json::object()},
        {"clientInfo", Json{{"name", "Old"}, {"version", "0.1"}}}}, ""));
  ASSERT_EQ(200, response.status);
  EXPECT_EQ(0u, response.headers.count("Mcp-Session-Id"));
  const Json result = body(response)["result"];
  EXPECT_EQ("2025-06-18", result["protocolVersion"]);
  EXPECT_EQ("rviz_mcp_server", result["serverInfo"]["name"]);
  EXPECT_EQ("Ask about displays.", result["instructions"]);
}

TEST_F(EndpointTest, InitializeOffersTheNewestHandshakeRevisionForAnUnknownOne)
{
  auto endpoint = make();
  const auto response = endpoint.handle(
    legacyRequest("initialize", Json{{"protocolVersion", "2026-07-28"}}, ""));
  EXPECT_EQ("2025-11-25", body(response)["result"]["protocolVersion"]);
}

TEST_F(EndpointTest, ARequestInAHandshakeSessionNeedsNoMetadata)
{
  auto endpoint = make();
  for (const char * version : {"2025-11-25", "2025-03-26", ""}) {
    const auto response = endpoint.handle(legacyRequest("tools/list", Json::object(), version));
    ASSERT_EQ(200, response.status) << version;
    const Json result = body(response)["result"];
    EXPECT_EQ(2u, result["tools"].size());
    EXPECT_FALSE(result.contains("resultType"));
    EXPECT_FALSE(result.contains("ttlMs"));  // the handshake revisions have no caching hints
  }
}

TEST_F(EndpointTest, AHandshakeClientWithAnUnknownVersionHeaderIsRefused)
{
  auto endpoint = make();
  const auto response = endpoint.handle(legacyRequest("tools/list", Json::object(), "2099-01-01"));
  EXPECT_EQ(400, response.status);
}

TEST_F(EndpointTest, PingAnswersInBothKinds)
{
  auto endpoint = make();
  EXPECT_EQ(200, endpoint.handle(legacyRequest("ping")).status);
  EXPECT_EQ(200, endpoint.handle(modernRequest("ping")).status);
}

TEST_F(EndpointTest, UnknownToolAndBadArgumentsAreProtocolErrors)
{
  auto endpoint = make();
  auto response = endpoint.handle(legacyRequest("tools/call", Json{{"name", "nope"}}));
  EXPECT_EQ(200, response.status);
  EXPECT_EQ(-32602, body(response)["error"]["code"]);

  response = endpoint.handle(
    legacyRequest("tools/call", Json{{"name", "echo"}, {"arguments", "not an object"}}));
  EXPECT_EQ(-32602, body(response)["error"]["code"]);

  response = endpoint.handle(legacyRequest("tools/call", Json{{"name", 5}}));
  EXPECT_EQ(-32602, body(response)["error"]["code"]);
}

TEST_F(EndpointTest, AThrowingToolIsAToolErrorNotAProtocolError)
{
  auto endpoint = make();
  const auto response = endpoint.handle(legacyRequest("tools/call", Json{{"name", "fails"}}));
  ASSERT_EQ(200, response.status);
  const Json result = body(response)["result"];
  EXPECT_TRUE(result["isError"]);
  EXPECT_NE(std::string::npos, result["content"][0]["text"].get<std::string>().find("boom"));
}

TEST_F(EndpointTest, OnlyPostIsServed)
{
  auto endpoint = make();
  for (const char * method : {"GET", "DELETE", "PUT"}) {
    HttpRequest request;
    request.method = method;
    const auto response = endpoint.handle(request);
    EXPECT_EQ(405, response.status) << method;
    EXPECT_EQ("POST", response.headers.at("Allow"));
  }
}

TEST_F(EndpointTest, MalformedBodiesAreRefused)
{
  auto endpoint = make();
  HttpRequest request;
  request.method = "POST";

  request.body = "{not json";
  auto response = endpoint.handle(request);
  EXPECT_EQ(400, response.status);
  EXPECT_EQ(-32700, body(response)["error"]["code"]);

  request.body = R"([{"jsonrpc":"2.0","id":1,"method":"ping"}])";
  EXPECT_EQ(400, endpoint.handle(request).status);

  request.body = R"({"jsonrpc":"1.0","id":1,"method":"ping"})";
  EXPECT_EQ(400, endpoint.handle(request).status);

  request.body = R"({"jsonrpc":2,"id":1,"method":"ping"})";
  EXPECT_EQ(400, endpoint.handle(request).status);
}

TEST_F(EndpointTest, ForeignOriginsAreRefusedAndLocalOnesServed)
{
  McpEndpoint::Options options;
  options.allowed_origins = {"https://inspector.example"};
  auto endpoint = make(options);

  auto request = legacyRequest("ping");
  for (const char * origin :
    {"https://evil.example", "http://localhost.evil.example", "null", "garbage"})
  {
    request.headers["origin"] = origin;
    EXPECT_EQ(403, endpoint.handle(request).status) << origin;
  }
  for (const char * origin :
    {"http://localhost:6274", "http://127.0.0.1", "http://[::1]:8080", "HTTPS://Inspector.Example"})
  {
    request.headers["origin"] = origin;
    EXPECT_EQ(200, endpoint.handle(request).status) << origin;
  }
  // The check covers every method, not only the one that does the work.
  request.method = "GET";
  request.headers["origin"] = "https://evil.example";
  EXPECT_EQ(403, endpoint.handle(request).status);
}

TEST_F(EndpointTest, ATokenIsRequiredWhenOneIsSet)
{
  McpEndpoint::Options options;
  options.token = "s3cret";
  auto endpoint = make(options);
  EXPECT_TRUE(endpoint.hasToken());

  auto request = legacyRequest("ping");
  auto response = endpoint.handle(request);
  EXPECT_EQ(401, response.status);
  EXPECT_EQ("Bearer", response.headers.at("WWW-Authenticate"));

  for (const char * wrong : {"Bearer wrong", "Bearer s3cre", "Bearer s3cret!", "s3cret",
      "Basic s3cret"})
  {
    request.headers["authorization"] = wrong;
    EXPECT_EQ(401, endpoint.handle(request).status) << wrong;
  }
  request.headers["authorization"] = "Bearer s3cret";
  EXPECT_EQ(200, endpoint.handle(request).status);
  request.headers["authorization"] = "bearer s3cret";
  EXPECT_EQ(200, endpoint.handle(request).status);
}

TEST_F(EndpointTest, ToolsRunWhereTheExecutorSendsThem)
{
  const auto caller = std::this_thread::get_id();
  std::thread::id ran_on;
  Tool where;
  where.name = "where";
  where.handler = [&](const Json &) {
      ran_on = std::this_thread::get_id();
      return ToolResult::text("ok");
    };
  tools.add(where);

  // A stand-in for RViz's main thread: it runs each task on one worker.
  std::thread worker;
  auto endpoint = make(
    {}, [&](std::function<void()> task) {worker = std::thread(std::move(task));});
  const auto response = endpoint.handle(legacyRequest("tools/call", Json{{"name", "where"}}));
  worker.join();
  EXPECT_EQ(200, response.status);
  EXPECT_NE(caller, ran_on);
}

TEST_F(EndpointTest, ACallThatTheHostNeverRunsTimesOutAsAToolError)
{
  McpEndpoint::Options options;
  options.call_timeout = std::chrono::milliseconds(50);
  auto endpoint = make(options, [](std::function<void()>) {});  // drops every task
  const auto response = endpoint.handle(
    legacyRequest("tools/call", Json{{"name", "echo"}}));
  ASSERT_EQ(200, response.status);
  EXPECT_TRUE(body(response)["result"]["isError"]);
}

TEST_F(EndpointTest, ShutdownReleasesACallThatIsWaitingForTheHost)
{
  McpEndpoint::Options options;
  options.call_timeout = std::chrono::seconds(30);
  auto endpoint = make(options, [](std::function<void()>) {});  // the host never runs it

  HttpResponse response;
  std::thread caller([&] {
      response = endpoint.handle(legacyRequest("tools/call", Json{{"name", "echo"}}));
    });
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  const auto started = std::chrono::steady_clock::now();
  endpoint.shutdown();
  caller.join();
  EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(2));
  EXPECT_TRUE(body(response)["result"]["isError"]);

  EXPECT_EQ(503, endpoint.handle(legacyRequest("ping")).status);
}

class ConfirmationTest : public EndpointTest
{
protected:
  void SetUp() override
  {
    EndpointTest::SetUp();
    Tool risky;
    risky.name = "risky";
    risky.read_only = false;
    risky.confirmation = [](const Json & arguments, Confirmation & question)
      -> std::optional<ToolResult> {
        if (arguments.value("bad", false)) {
          return ToolResult::error("bad arguments");
        }
        question.title = "Do the risky thing?";
        return std::nullopt;
      };
    risky.handler = [this](const Json &) {
        ++ran;
        return ToolResult::text("done");
      };
    tools.add(risky);
  }

  Json call(McpEndpoint & endpoint, const Json & arguments = Json::object())
  {
    return body(
      endpoint.handle(
        legacyRequest("tools/call", Json{{"name", "risky"}, {"arguments", arguments}})))["result"];
  }

  /// A person who answers `yes` as soon as they are asked.
  McpEndpoint::Confirmer answering(bool yes)
  {
    return [this, yes](const Confirmation & question, std::function<void(bool)> answer) {
             asked.push_back(question.title);
             answer(yes);
             return std::function<void()>([] {});
           };
  }

  int ran = 0;
  std::vector<std::string> asked;
};

TEST_F(ConfirmationTest, RunsOnlyAfterTheyAgree)
{
  auto endpoint = make();
  endpoint.setConfirmer(answering(true));
  EXPECT_FALSE(call(endpoint)["isError"]);
  EXPECT_EQ(1, ran);
  ASSERT_EQ(1u, asked.size());
  EXPECT_EQ("Do the risky thing?", asked[0]);
}

TEST_F(ConfirmationTest, DoesNothingWhenTheyDecline)
{
  auto endpoint = make();
  endpoint.setConfirmer(answering(false));
  EXPECT_TRUE(call(endpoint)["isError"]);
  EXPECT_EQ(0, ran);
}

TEST_F(ConfirmationTest, DoesNothingWhenTheHostCannotAsk)
{
  auto endpoint = make();
  EXPECT_TRUE(call(endpoint)["isError"]);
  EXPECT_EQ(0, ran);
}

TEST_F(ConfirmationTest, WhenNoQuestionIsNeededItRunsUnlessThingsHaveChanged)
{
  bool changed = false;
  Tool safe;
  safe.name = "safe";
  safe.confirmation = [&changed](const Json &, Confirmation & question)
    -> std::optional<ToolResult> {
      question.needed = false;
      question.still = [&changed]() -> std::optional<ToolResult> {
          if (changed) {
            return ToolResult::error("changed");
          }
          return std::nullopt;
        };
      return std::nullopt;
    };
  safe.handler = [this](const Json &) {
      ++ran;
      return ToolResult::text("done");
    };
  tools.add(safe);
  auto endpoint = make();  // nobody to ask, and none is needed
  auto run = [&] {
      return body(
        endpoint.handle(
          legacyRequest(
            "tools/call",
            Json{{"name", "safe"}, {"arguments", Json::object()}})))["result"];
    };
  EXPECT_FALSE(run()["isError"]);
  EXPECT_EQ(1, ran);
  changed = true;
  EXPECT_TRUE(run()["isError"]);
  EXPECT_EQ(1, ran);
}

TEST_F(ConfirmationTest, SkippedItRunsAtOnceAndTheLogSaysSo)
{
  auto policy = std::make_shared<ConfirmationPolicy>();
  policy->skip = true;
  auto endpoint = make();
  endpoint.setConfirmationPolicy(policy);
  endpoint.setConfirmer(answering(false));
  CallRecord logged;
  endpoint.setCallObserver([&logged](const CallRecord & record) {logged = record;});

  const Json result = call(endpoint);
  EXPECT_FALSE(result["isError"]);
  EXPECT_EQ(1, ran);
  EXPECT_TRUE(asked.empty());
  // A tool that says nothing about what skipping it does is covered too.
  EXPECT_EQ("Confirmation skipped: skipping confirmations was on.", result["content"][1]["text"]);
  EXPECT_EQ("not asked", logged.outcome);
  EXPECT_EQ("Nobody was asked.", logged.unasked);

  EXPECT_TRUE(call(endpoint, Json{{"bad", true}})["isError"]);
  EXPECT_EQ(1, ran);

  policy->skip = false;
  EXPECT_TRUE(call(endpoint)["isError"]);
  EXPECT_EQ(1u, asked.size());
  EXPECT_EQ(1, ran);
}

TEST_F(ConfirmationTest, SkippingTurnedOffBeforeItRunsDoesNothing)
{
  auto policy = std::make_shared<ConfirmationPolicy>();
  policy->skip = true;
  int tasks = 0;
  // Between the task that decides and the task that runs.
  McpEndpoint endpoint(
    McpEndpoint::Options{}, tools, [&](std::function<void()> task) {
      task();
      if (++tasks == 1) {
        policy->skip = false;
      }
    });
  endpoint.setConfirmationPolicy(policy);
  EXPECT_TRUE(call(endpoint)["isError"]);
  EXPECT_EQ(0, ran);
}

TEST_F(ConfirmationTest, ArgumentsThatCannotWorkAreRefusedWithoutAsking)
{
  auto endpoint = make();
  endpoint.setConfirmer(answering(true));
  EXPECT_TRUE(call(endpoint, Json{{"bad", true}})["isError"]);
  EXPECT_TRUE(asked.empty());
  EXPECT_EQ(0, ran);
}

TEST_F(ConfirmationTest, NoAnswerInTimeTakesTheQuestionAway)
{
  McpEndpoint::Options options;
  options.confirmation_timeout = std::chrono::milliseconds(50);
  auto endpoint = make(options);
  bool dismissed = false;
  std::function<void(bool)> late;
  endpoint.setConfirmer(
    [&](const Confirmation &, std::function<void(bool)> answer) {
      late = std::move(answer);
      return std::function<void()>([&] {dismissed = true;});
    });
  EXPECT_TRUE(call(endpoint)["isError"]);
  EXPECT_TRUE(dismissed);
  late(true);  // a click that arrives afterwards changes nothing
  EXPECT_EQ(0, ran);
}

TEST_F(ConfirmationTest, ShutdownReleasesACallWaitingForAnAnswer)
{
  auto endpoint = make();
  endpoint.setConfirmer(
    [](const Confirmation &, std::function<void(bool)>) {
      return std::function<void()>([] {});
    });
  Json result;
  std::thread caller([&] {result = call(endpoint);});
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  const auto started = std::chrono::steady_clock::now();
  endpoint.shutdown();
  caller.join();
  EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(2));
  EXPECT_TRUE(result["isError"]);
  EXPECT_EQ(0, ran);
}

TEST_F(ConfirmationTest, OnlyOneQuestionIsOpenAtATime)
{
  McpEndpoint::Options options;
  options.confirmation_timeout = std::chrono::seconds(5);
  auto endpoint = make(options);
  std::function<void(bool)> first;
  std::atomic<bool> open{false};
  endpoint.setConfirmer(
    [&](const Confirmation &, std::function<void(bool)> answer) {
      first = std::move(answer);
      open = true;
      return std::function<void()>([] {});
    });
  Json result;
  std::thread caller([&] {result = call(endpoint);});
  while (!open) {
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  EXPECT_TRUE(call(endpoint)["isError"]);
  first(true);
  caller.join();
  EXPECT_FALSE(result["isError"]);
  EXPECT_EQ(1, ran);
}

/// A tool that takes three steps, and a thread that runs them as RViz would.
class SteppedTest : public ConfirmationTest
{
protected:
  void SetUp() override
  {
    ConfirmationTest::SetUp();
    policy = std::make_shared<ConfirmationPolicy>();
    Tool stepped;
    stepped.name = "stepped";
    stepped.read_only = false;
    stepped.confirmation = [](const Json &, Confirmation & question) -> std::optional<ToolResult> {
        question.title = "Take the steps?";
        question.consequence = "Taken unwatched.";
        question.note = [](ToolResult & done) {done.outcome = "noted";};
        return std::nullopt;
      };
    stepped.handler = [this](const Json &) {return step(1);};
    tools.add(stepped);
    registerSkipConfirmationsTool(tools, policy);
    worker = std::thread(
      [this] {
        while (!finished) {
          std::function<void()> task;
          {
            std::lock_guard<std::mutex> lock(mutex);
            if (!tasks.empty()) {
              task = std::move(tasks.front());
              tasks.pop_front();
            }
          }
          if (task) {
            task();
          } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
          }
        }
      });
  }

  void TearDown() override
  {
    finished = true;
    worker.join();
  }

  ToolResult step(int number)
  {
    steps = number;
    if (number == 3) {
      return ToolResult::json(Json{{"steps", number}});
    }
    ToolResult more;
    more.pause = std::chrono::milliseconds(pause_ms);
    more.next = [this, number](const std::string & stop) {
        if (stop.empty()) {
          return step(number + 1);
        }
        stopped = stop;
        ToolResult left = ToolResult::error("Stopped: " + stop);
        left.partly = true;
        return left;
      };
    return more;
  }

  McpEndpoint::Executor executor()
  {
    return [this](std::function<void()> task) {
             std::lock_guard<std::mutex> lock(mutex);
             tasks.push_back(std::move(task));
           };
  }

  Json callNamed(
    McpEndpoint & endpoint, const std::string & name, const Json & arguments = Json::object(),
    std::function<bool()> gone = nullptr)
  {
    auto request = legacyRequest("tools/call", Json{{"name", name}, {"arguments", arguments}});
    request.gone = std::move(gone);
    return body(endpoint.handle(request))["result"];
  }

  std::shared_ptr<ConfirmationPolicy> policy;
  std::atomic<int> steps{0};
  std::atomic<int> pause_ms{5};
  std::string stopped;
  std::atomic<bool> finished{false};
  std::mutex mutex;
  std::deque<std::function<void()>> tasks;
  std::thread worker;
};

TEST_F(SteppedTest, TheResultIsThatOfTheLastStep)
{
  auto endpoint = make({}, executor());
  endpoint.setConfirmer(answering(true));
  std::string outcome;
  endpoint.setCallObserver([&](const CallRecord & call) {outcome = call.outcome;});
  const Json result = callNamed(endpoint, "stepped");
  EXPECT_FALSE(result["isError"]);
  EXPECT_EQ(3, result["structuredContent"]["steps"]);
  EXPECT_EQ("noted", outcome);
  EXPECT_EQ(1u, asked.size());
}

TEST_F(SteppedTest, BetweenStepsOnlyWhatReadsMayRun)
{
  auto endpoint = make({}, executor());
  endpoint.setConfirmer(answering(true));
  pause_ms = 300;
  Json result;
  std::thread caller([&] {result = callNamed(endpoint, "stepped");});
  while (steps == 0) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  const Json refused = callNamed(endpoint, "stepped");
  EXPECT_TRUE(refused["isError"]);
  EXPECT_NE(
    std::string::npos, refused["content"][0]["text"].get<std::string>().find("another call"));
  EXPECT_TRUE(callNamed(endpoint, "risky")["isError"]);
  EXPECT_EQ(1u, asked.size());  // not even asked about
  EXPECT_FALSE(callNamed(endpoint, "echo")["isError"]);
  EXPECT_FALSE(callNamed(endpoint, "set_skip_confirmations")["isError"]);
  caller.join();
  EXPECT_FALSE(result["isError"]);
  EXPECT_EQ(0, ran);
  EXPECT_FALSE(callNamed(endpoint, "risky")["isError"]);
}

TEST_F(SteppedTest, AClientThatLeavesStopsItAndItIsToldToTidyUp)
{
  auto endpoint = make({}, executor());
  endpoint.setConfirmer(answering(true));
  pause_ms = 20000;
  const auto started = std::chrono::steady_clock::now();
  callNamed(endpoint, "stepped", Json::object(), [this] {return steps > 0;});
  EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(5));
  EXPECT_EQ(1, steps);
  EXPECT_NE(std::string::npos, stopped.find("client"));
  EXPECT_FALSE(callNamed(endpoint, "risky")["isError"]);  // nothing is under way any more
}

TEST_F(SteppedTest, TurningTheQuestionsBackOnStopsWhatNobodyWasAskedAbout)
{
  auto endpoint = make({}, executor());
  endpoint.setConfirmer(answering(true));
  endpoint.setConfirmationPolicy(policy);
  policy->skip = true;
  pause_ms = 100;
  std::string unasked;
  endpoint.setCallObserver(
    [&](const CallRecord & call) {
      if (call.tool == "stepped") {
        unasked = call.unasked;
      }
    });
  Json result;
  std::thread caller([&] {result = callNamed(endpoint, "stepped");});
  while (steps == 0) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  callNamed(endpoint, "set_skip_confirmations", Json{{"enabled", false}});
  caller.join();
  EXPECT_TRUE(result["isError"]);
  EXPECT_NE(std::string::npos, stopped.find("turned off"));
  // Some of it was done with nobody asked, and the log has to say that.
  EXPECT_EQ("Taken unwatched.", unasked);
}

TEST_F(SteppedTest, ShutdownDoesNotWaitForTheSteps)
{
  auto endpoint = make({}, executor());
  endpoint.setConfirmer(answering(true));
  pause_ms = 20000;
  Json result;
  std::thread caller([&] {result = callNamed(endpoint, "stepped");});
  while (steps == 0) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  const auto started = std::chrono::steady_clock::now();
  endpoint.shutdown();
  caller.join();
  EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds(2));
  EXPECT_TRUE(result["isError"]);
  EXPECT_EQ(1, steps);
}

TEST_F(EndpointTest, TheObserverSeesWhoCalledWhatWithAShortSummary)
{
  auto endpoint = make();
  std::vector<CallRecord> records;
  endpoint.setCallObserver([&](const CallRecord & record) {records.push_back(record);});

  endpoint.handle(
    modernRequest("tools/call", Json{{"name", "echo"}, {"arguments", Json{{"text", "hi"}}}}));
  endpoint.handle(modernRequest("tools/list"));  // not a call worth showing
  endpoint.handle(
    modernRequest(
      "tools/call", Json{{"name", "echo"}, {"arguments", Json{{"text", std::string(1000, 'x')}}}}));
  endpoint.handle(modernRequest("tools/call", Json{{"name", "fails"}}));

  ASSERT_EQ(3u, records.size());
  EXPECT_EQ("TestClient 1.0", records[0].client);
  EXPECT_EQ("tools/call", records[0].method);
  EXPECT_EQ("echo", records[0].tool);
  EXPECT_EQ(R"({"text":"hi"})", records[0].arguments);
  EXPECT_FALSE(records[0].is_error);
  EXPECT_LT(records[1].arguments.size(), 300u);
  EXPECT_TRUE(records[2].is_error);
}

TEST_F(EndpointTest, TheObserverSeesAHandshakeClientConnect)
{
  auto endpoint = make();
  std::vector<CallRecord> records;
  endpoint.setCallObserver([&](const CallRecord & record) {records.push_back(record);});
  endpoint.handle(
    legacyRequest(
      "initialize", Json{{"clientInfo", Json{{"name", "Old"}, {"version", "0.1"}}}}, ""));
  ASSERT_EQ(1u, records.size());
  EXPECT_EQ("initialize", records[0].method);
  EXPECT_EQ("Old 0.1", records[0].client);
}

TEST(ToolRegistryTest, RefusesWhatTheProtocolDoesNotAllow)
{
  ToolRegistry registry;
  Tool tool;
  tool.handler = [](const Json &) {return ToolResult::text("");};

  for (const char * name : {"", "has space", "comma,name", "tab\t"}) {
    tool.name = name;
    EXPECT_THROW(registry.add(tool), std::invalid_argument) << name;
  }
  tool.name = std::string(129, 'a');
  EXPECT_THROW(registry.add(tool), std::invalid_argument);

  tool.name = "admin.tools-list_v2";
  EXPECT_NO_THROW(registry.add(tool));
  EXPECT_THROW(registry.add(tool), std::invalid_argument);  // a second of the same name

  Tool without_handler;
  without_handler.name = "no_handler";
  EXPECT_THROW(registry.add(without_handler), std::invalid_argument);

  EXPECT_TRUE(registry.find("admin.tools-list_v2").has_value());
  EXPECT_FALSE(registry.find("missing").has_value());
}

TEST(ToolResultTest, JsonSurvivesTextThatIsNotUtf8)
{
  // A display's status message comes from a plugin, and may carry anything.
  const auto result = ToolResult::json(Json{{"message", std::string("bad \xC3\x28 bytes")}});
  EXPECT_FALSE(result.is_error);
  EXPECT_TRUE(result.structured.contains("message"));
  EXPECT_EQ("text", result.content[0]["type"]);
}

TEST(Base64Test, RoundTripsEveryLengthIncludingBinary)
{
  // RFC 4648's examples, then bytes that are not text.
  EXPECT_EQ("", base64Encode(""));
  EXPECT_EQ("Zg==", base64Encode("f"));
  EXPECT_EQ("Zm8=", base64Encode("fo"));
  EXPECT_EQ("Zm9v", base64Encode("foo"));
  EXPECT_EQ("Zm9vYg==", base64Encode("foob"));
  EXPECT_EQ("Zm9vYmE=", base64Encode("fooba"));
  EXPECT_EQ("Zm9vYmFy", base64Encode("foobar"));

  std::string all;
  for (int i = 0; i < 256; ++i) {
    all.push_back(static_cast<char>(i));
    const auto decoded = base64Decode(base64Encode(all));
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(all, *decoded) << "length " << all.size();
  }
}

TEST(Base64Test, RefusesWhatIsNotBase64AndAcceptsMissingPadding)
{
  EXPECT_FALSE(base64Decode("Zm9v!").has_value());
  EXPECT_FALSE(base64Decode("Zm 9v").has_value());
  EXPECT_EQ("foob", *base64Decode("Zm9vYg"));
}

TEST(NetworkAddressTest, IsEmptyOrADottedQuadThatIsNotLoopbackOrLinkLocal)
{
  const std::string address = localNetworkAddress();
  if (address.empty()) {
    GTEST_SKIP() << "this computer has no address on a network";
  }
  unsigned a = 0, b = 0, c = 0, d = 0;
  char rest = 0;
  ASSERT_EQ(4, std::sscanf(address.c_str(), "%u.%u.%u.%u%c", &a, &b, &c, &d, &rest)) << address;
  EXPECT_LT(a, 256u);
  EXPECT_LT(b, 256u);
  EXPECT_LT(c, 256u);
  EXPECT_LT(d, 256u);
  EXPECT_NE(127u, a);
  EXPECT_FALSE(a == 169 && b == 254);
}

TEST(TokenTest, IsThirtyTwoHexDigitsAndDiffersEachTime)
{
  const std::string a = randomToken();
  const std::string b = randomToken();
  EXPECT_EQ(32u, a.size());
  EXPECT_EQ(std::string::npos, a.find_first_not_of("0123456789abcdef"));
  EXPECT_NE(a, b);
}

}  // namespace
}  // namespace rviz_mcp_server
