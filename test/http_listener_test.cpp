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

#include <gtest/gtest.h>

#include <string>

#include "httplib.h"  // NOLINT(build/include_subdir)
#include "rviz_mcp_server/http_listener.hpp"

namespace rviz_mcp_server
{
namespace
{

const char kListRequest[] =
  R"({"jsonrpc":"2.0","id":1,"method":"tools/list","params":{"_meta":{)"
  R"("io.modelcontextprotocol/protocolVersion":"2026-07-28"}}})";

class HttpListenerTest : public ::testing::Test
{
protected:
  HttpListenerTest()
  : endpoint(McpEndpoint::Options{}, tools) {}

  void SetUp() override
  {
    Tool echo;
    echo.name = "echo";
    echo.handler = [](const Json &) {return ToolResult::text("ok");};
    tools.add(echo);
  }

  ToolRegistry tools;
  McpEndpoint endpoint;
};

TEST_F(HttpListenerTest, ServesTheEndpointOverARealSocket)
{
  HttpListener listener(endpoint, {});
  std::string error;
  ASSERT_TRUE(listener.start(&error)) << error;
  ASSERT_GT(listener.port(), 0);
  EXPECT_TRUE(listener.running());

  httplib::Client client("127.0.0.1", listener.port());
  const httplib::Headers headers = {
    {"MCP-Protocol-Version", "2026-07-28"}, {"Mcp-Method", "tools/list"}};

  auto response = client.Post("/mcp", headers, kListRequest, "application/json");
  ASSERT_TRUE(response);
  EXPECT_EQ(200, response->status);
  EXPECT_EQ("application/json", response->get_header_value("Content-Type"));
  const Json result = Json::parse(response->body)["result"];
  EXPECT_EQ("echo", result["tools"][0]["name"]);

  response = client.Get("/mcp");
  ASSERT_TRUE(response);
  EXPECT_EQ(405, response->status);
  EXPECT_EQ("POST", response->get_header_value("Allow"));

  response = client.Post("/elsewhere", headers, kListRequest, "application/json");
  ASSERT_TRUE(response);
  EXPECT_EQ(404, response->status);

  const httplib::Headers foreign = {{"Origin", "https://evil.example"}};
  response = client.Post("/mcp", foreign, kListRequest, "application/json");
  ASSERT_TRUE(response);
  EXPECT_EQ(403, response->status);

  listener.stop();
  EXPECT_FALSE(listener.running());
  EXPECT_EQ(0, listener.port());
}

TEST_F(HttpListenerTest, ANotificationGetsA202WithNoBody)
{
  HttpListener listener(endpoint, {});
  ASSERT_TRUE(listener.start());
  httplib::Client client("127.0.0.1", listener.port());
  const auto response = client.Post(
    "/mcp", R"({"jsonrpc":"2.0","method":"notifications/initialized"})", "application/json");
  ASSERT_TRUE(response);
  EXPECT_EQ(202, response->status);
  EXPECT_TRUE(response->body.empty());
}

TEST_F(HttpListenerTest, WillNotListenBeyondThisMachineWithoutAToken)
{
  HttpListener::Options options;
  options.host = "0.0.0.0";
  HttpListener listener(endpoint, options);
  std::string error;
  EXPECT_FALSE(listener.start(&error));
  EXPECT_FALSE(error.empty());
  EXPECT_FALSE(listener.running());
}

TEST_F(HttpListenerTest, CanBeStoppedAndStartedAgain)
{
  HttpListener listener(endpoint, {});
  ASSERT_TRUE(listener.start());
  listener.stop();
  listener.stop();  // harmless
  ASSERT_TRUE(listener.start());

  httplib::Client client("127.0.0.1", listener.port());
  const httplib::Headers headers = {
    {"MCP-Protocol-Version", "2026-07-28"}, {"Mcp-Method", "tools/list"}};
  const auto response = client.Post("/mcp", headers, kListRequest, "application/json");
  ASSERT_TRUE(response);
  EXPECT_EQ(200, response->status);
}

TEST_F(HttpListenerTest, ReportsAPortThatIsAlreadyTaken)
{
  HttpListener first(endpoint, {});
  ASSERT_TRUE(first.start());

  HttpListener::Options options;
  options.port = first.port();
  HttpListener second(endpoint, options);
  std::string error;
  EXPECT_FALSE(second.start(&error));
  EXPECT_FALSE(error.empty());
}

}  // namespace
}  // namespace rviz_mcp_server
