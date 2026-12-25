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
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "httplib.h"  // NOLINT(build/include_subdir): the vendored header is not in a subdirectory
#include "rviz_common/display_context.hpp"
#include "rviz_mcp_server/mcp_host.hpp"
#include "rviz_mcp_server/network_address.hpp"

namespace rviz_mcp_server
{
namespace
{

// The calls these tests make, initialize and tools/list, never reach RViz, so the
// host is given an address that is never followed. Building a real
// VisualizationManager would need a renderer.
rviz_common::DisplayContext * unusedContext()
{
  return reinterpret_cast<rviz_common::DisplayContext *>(static_cast<uintptr_t>(0x10));
}

const char kInitialize[] =
  R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18",)"
  R"("clientInfo":{"name":"TestClient","version":"2"}}})";

const char kList[] =
  R"({"jsonrpc":"2.0","id":2,"method":"tools/list","params":{"_meta":{)"
  R"("io.modelcontextprotocol/protocolVersion":"2026-07-28"}}})";

McpHost::Executor inlineExecutor()
{
  return [](std::function<void()> task) {task();};
}

TEST(McpHostTest, ServesOnLoopbackAndReportsItself)
{
  McpHost host(unusedContext(), inlineExecutor());
  EXPECT_FALSE(host.running());
  EXPECT_EQ("", host.url());

  McpHost::Options options;
  options.port = 0;
  std::string error;
  ASSERT_TRUE(host.start(options, &error)) << error;
  EXPECT_TRUE(host.running());
  EXPECT_GT(host.port(), 0);
  EXPECT_EQ("http://127.0.0.1:" + std::to_string(host.port()) + "/mcp", host.url());
  EXPECT_EQ("", host.token());

  httplib::Client client("127.0.0.1", host.port());
  const httplib::Headers headers = {
    {"MCP-Protocol-Version", "2026-07-28"}, {"Mcp-Method", "tools/list"}};
  const auto response = client.Post("/mcp", headers, kList, "application/json");
  ASSERT_TRUE(response);
  EXPECT_EQ(200, response->status);
  const Json tools = Json::parse(response->body)["result"]["tools"];
#ifdef RVIZ_NO_QT_WIDGETS
  ASSERT_EQ(33u, tools.size());  // no panels with controls to read
#else
  ASSERT_EQ(34u, tools.size());
#endif
  EXPECT_EQ("list_displays", tools[0]["name"]);
  EXPECT_EQ("capture_view", tools[5]["name"]);
  EXPECT_EQ("list_display_classes", tools[6]["name"]);
  const size_t count = tools.size();
  EXPECT_EQ("operate", tools[count - 5]["name"]);
  EXPECT_EQ("publish_goal_pose", tools[count - 4]["name"]);
  EXPECT_EQ("publish_point", tools[count - 2]["name"]);
  EXPECT_EQ("set_skip_confirmations", tools[count - 1]["name"]);
}

/// An application's own panels, of which there is one.
class OnePanel : public Controls
{
public:
  std::vector<ControlWindow> windows() override {return {{"Pilot", "panel", true, "", ""}};}
  std::optional<WindowContents> read(
    const std::string &, const std::string &, std::string *) override {return std::nullopt;}
  std::optional<Control> find(int) override {return std::nullopt;}
  std::string whyNotPress(int) override {return "";}
  std::string whyNotSet(int, const Json &) override {return "";}
  void press(int) override {}
  void set(int, const Json &) override {}
  std::string openDialog() override {return "";}
  void allowDialog() override {}
  std::function<void()> outline(const std::vector<int> &) override {return [] {};}
};

TEST(McpHostTest, ReadsTheControlsAnApplicationGives)
{
  int made = 0;
  McpHost::Application application;
  application.make_controls = [&made](rviz_common::DisplayContext * context) {
      EXPECT_EQ(unusedContext(), context);
      ++made;
      return std::make_unique<OnePanel>();
    };
  McpHost host(unusedContext(), inlineExecutor(), application);
  McpHost::Options options;
  options.port = 0;
  ASSERT_TRUE(host.start(options));
  host.stop();
  ASSERT_TRUE(host.start(options));
  EXPECT_EQ(1, made);

  httplib::Client client("127.0.0.1", host.port());
  const char call[] =
    R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{)"
    R"("name":"read_controls","arguments":{},"_meta":{)"
    R"("io.modelcontextprotocol/protocolVersion":"2026-07-28"}}})";
  const httplib::Headers headers = {
    {"MCP-Protocol-Version", "2026-07-28"}, {"Mcp-Method", "tools/call"},
    {"Mcp-Name", "read_controls"}};
  const auto response = client.Post("/mcp", headers, call, "application/json");
  ASSERT_TRUE(response);
  ASSERT_EQ(200, response->status) << response->body;
  EXPECT_NE(std::string::npos, response->body.find("Pilot")) << response->body;
}

TEST(McpHostTest, TheSwitchIsOnlyOnWhileTheServerRunsAndIsLogged)
{
  McpHost host(unusedContext(), inlineExecutor());
  McpHost::Options options;
  options.port = 0;
  host.setSkipConfirmations(true);  // not running
  EXPECT_FALSE(host.skipsConfirmations());
  EXPECT_TRUE(host.calls().empty());

  ASSERT_TRUE(host.start(options));
  EXPECT_FALSE(host.skipsConfirmations());
  host.setSkipConfirmations(true);
  EXPECT_TRUE(host.skipsConfirmations());
  ASSERT_EQ(1u, host.calls().size());
  EXPECT_EQ("the person at RViz", host.calls()[0].client);
  EXPECT_EQ("on", host.calls()[0].outcome);

  host.stop();
  EXPECT_FALSE(host.skipsConfirmations());
  ASSERT_EQ(2u, host.calls().size());
  EXPECT_EQ("off", host.calls()[0].outcome);
  ASSERT_TRUE(host.start(options));
  EXPECT_FALSE(host.skipsConfirmations());
}

TEST(McpHostTest, AnAgentsChangeOfTheSwitchIsLoggedWithItsName)
{
  McpHost host(unusedContext(), inlineExecutor());
  McpHost::Options options;
  options.port = 0;
  ASSERT_TRUE(host.start(options));
  httplib::Client client("127.0.0.1", host.port());
  const char call[] =
    R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{)"
    R"("name":"set_skip_confirmations","arguments":{"enabled":true},"_meta":{)"
    R"("io.modelcontextprotocol/protocolVersion":"2026-07-28",)"
    R"("io.modelcontextprotocol/clientInfo":{"name":"Agent","version":"1"}}}})";
  const httplib::Headers headers = {
    {"MCP-Protocol-Version", "2026-07-28"}, {"Mcp-Method", "tools/call"},
    {"Mcp-Name", "set_skip_confirmations"}};
  const auto response = client.Post("/mcp", headers, call, "application/json");
  ASSERT_TRUE(response);
  ASSERT_EQ(200, response->status) << response->body;
  EXPECT_TRUE(host.skipsConfirmations());
  ASSERT_EQ(1u, host.calls().size());
  EXPECT_EQ("Agent 1", host.calls()[0].client);
  EXPECT_EQ("on", host.calls()[0].outcome);
}

TEST(McpHostTest, LogsWhoConnectedAndTellsTheListener)
{
  McpHost host(unusedContext(), inlineExecutor());
  std::atomic<int> heard{0};
  std::string heard_client;
  host.setCallListener(
    [&](const CallRecord & call) {
      heard_client = call.client;
      ++heard;
    });
  McpHost::Options options;
  options.port = 0;
  ASSERT_TRUE(host.start(options));

  httplib::Client client("127.0.0.1", host.port());
  ASSERT_TRUE(client.Post("/mcp", kInitialize, "application/json"));

  const auto calls = host.calls();
  ASSERT_EQ(1u, calls.size());
  EXPECT_EQ("initialize", calls[0].method);
  EXPECT_EQ("TestClient 2", calls[0].client);
  EXPECT_EQ(1, heard.load());
  EXPECT_EQ("TestClient 2", heard_client);
}

TEST(McpHostTest, AllowingTheNetworkMakesATokenAndRequiresIt)
{
  McpHost host(unusedContext(), inlineExecutor());
  McpHost::Options options;
  options.port = 0;
  options.allow_network = true;
  std::string error;
  ASSERT_TRUE(host.start(options, &error)) << error;

  const std::string token = host.token();
  EXPECT_EQ(32u, token.size());
  EXPECT_EQ(std::string::npos, token.find_first_not_of("0123456789abcdef"));
  // The address another computer would type, so that it can be pasted as it
  // stands; the placeholder only where this one has none.
  const std::string where = localNetworkAddress();
  EXPECT_NE(
    std::string::npos,
    host.url().find(where.empty() ? std::string("<this-computer>") : where));
  EXPECT_EQ(std::string::npos, host.url().find("127.0.0.1"));

  httplib::Client client("127.0.0.1", host.port());
  auto refused = client.Post("/mcp", kInitialize, "application/json");
  ASSERT_TRUE(refused);
  EXPECT_EQ(401, refused->status);

  const httplib::Headers bearer = {{"Authorization", "Bearer " + token}};
  auto accepted = client.Post("/mcp", bearer, kInitialize, "application/json");
  ASSERT_TRUE(accepted);
  EXPECT_EQ(200, accepted->status);
}

TEST(McpHostTest, ATokenCanBeGivenInsteadOfMade)
{
  McpHost host(unusedContext(), inlineExecutor());
  McpHost::Options options;
  options.port = 0;
  options.allow_network = true;
  options.token = "0123456789abcdef0123456789abcdef";
  ASSERT_TRUE(host.start(options));
  EXPECT_EQ(options.token, host.token());

  McpHost local(unusedContext(), inlineExecutor());
  options.allow_network = false;  // a token means nothing for this computer only
  ASSERT_TRUE(local.start(options));
  EXPECT_EQ("", local.token());
}

TEST(McpHostTest, StopsAndStartsAgainWithoutTheOldToken)
{
  McpHost host(unusedContext(), inlineExecutor());
  McpHost::Options options;
  options.port = 0;
  options.allow_network = true;
  ASSERT_TRUE(host.start(options));
  const std::string first = host.token();

  std::string error;
  EXPECT_FALSE(host.start(options, &error));  // already running
  EXPECT_FALSE(error.empty());

  host.stop();
  host.stop();  // harmless
  EXPECT_FALSE(host.running());
  EXPECT_EQ("", host.token());
  EXPECT_EQ(0, host.port());

  ASSERT_TRUE(host.start(options));
  EXPECT_NE(first, host.token());
}

TEST(McpHostTest, SuspendingAndResumingKeepsThePortAndTheToken)
{
  McpHost host(unusedContext(), inlineExecutor());
  McpHost::Options options;
  options.port = 0;  // any: resume has to come back to the one it got
  options.allow_network = true;
  ASSERT_TRUE(host.start(options));
  const int port = host.port();
  const std::string token = host.token();

  host.suspend();
  EXPECT_FALSE(host.running());
  EXPECT_TRUE(host.suspended());
  httplib::Client gone("127.0.0.1", port);
  EXPECT_FALSE(gone.Post("/mcp", kInitialize, "application/json"));  // nothing listens

  std::string error;
  ASSERT_TRUE(host.resume(&error)) << error;
  EXPECT_TRUE(host.running());
  EXPECT_FALSE(host.suspended());
  EXPECT_EQ(port, host.port());
  EXPECT_EQ(token, host.token());

  // The token a client already holds still works, and a wrong one still does not.
  httplib::Client client("127.0.0.1", host.port());
  const httplib::Headers bearer = {{"Authorization", "Bearer " + token}};
  const auto accepted = client.Post("/mcp", bearer, kInitialize, "application/json");
  ASSERT_TRUE(accepted);
  EXPECT_EQ(200, accepted->status);
  const auto refused = client.Post("/mcp", kInitialize, "application/json");
  ASSERT_TRUE(refused);
  EXPECT_EQ(401, refused->status);
}

TEST(McpHostTest, TheSwitchSurvivesASuspensionButNotAStop)
{
  McpHost host(unusedContext(), inlineExecutor());
  McpHost::Options options;
  options.port = 0;
  ASSERT_TRUE(host.start(options));
  host.setSkipConfirmations(true);
  host.suspend();
  EXPECT_FALSE(host.skipsConfirmations());
  ASSERT_TRUE(host.resume());
  EXPECT_TRUE(host.skipsConfirmations());
  EXPECT_EQ(1u, host.calls().size());  // nobody changed it

  host.suspend();
  host.stop();
  ASSERT_TRUE(host.start(options));
  EXPECT_FALSE(host.skipsConfirmations());
}

TEST(McpHostTest, ACallLogSurvivesASuspension)
{
  McpHost host(unusedContext(), inlineExecutor());
  McpHost::Options options;
  options.port = 0;
  ASSERT_TRUE(host.start(options));
  httplib::Client client("127.0.0.1", host.port());
  ASSERT_TRUE(client.Post("/mcp", kInitialize, "application/json"));
  host.suspend();
  ASSERT_TRUE(host.resume());
  EXPECT_EQ(1u, host.calls().size());
}

TEST(McpHostTest, AStopIsNotUndoneByResume)
{
  McpHost host(unusedContext(), inlineExecutor());
  McpHost::Options options;
  options.port = 0;
  std::string error;

  EXPECT_FALSE(host.resume(&error));  // never started
  EXPECT_FALSE(error.empty());

  ASSERT_TRUE(host.start(options));
  host.suspend();
  host.stop();  // the person turned it off while it was away
  EXPECT_FALSE(host.suspended());
  EXPECT_FALSE(host.resume());
  EXPECT_FALSE(host.running());

  host.suspend();  // not running: nothing to remember
  EXPECT_FALSE(host.suspended());
}

TEST(McpHostTest, ReportsAPortThatIsTaken)
{
  McpHost first(unusedContext(), inlineExecutor());
  McpHost::Options options;
  options.port = 0;
  ASSERT_TRUE(first.start(options));

  McpHost second(unusedContext(), inlineExecutor());
  options.port = first.port();
  std::string error;
  EXPECT_FALSE(second.start(options, &error));
  EXPECT_FALSE(error.empty());
  EXPECT_FALSE(second.running());
}

TEST(McpHostTest, RefusesToStartWithoutRViz)
{
  McpHost host(nullptr, inlineExecutor());
  std::string error;
  McpHost::Options options;
  options.port = 0;
  EXPECT_FALSE(host.start(options, &error));
  EXPECT_FALSE(error.empty());
}

TEST(McpHostTest, TheInstructionsSayWhatIsTrueOfSeveralTools)
{
  const std::string text = McpHost::instructions();
  for (const char * said : {"out of reach", "reach a robot", "two minutes",
      "set_skip_confirmations"})
  {
    EXPECT_NE(std::string::npos, text.find(said)) << said;
  }
}

}  // namespace
}  // namespace rviz_mcp_server
