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
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <zlib.h>

#include <atomic>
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

// The limit the listener puts on a request's body.
constexpr size_t kLimit = 1024 * 1024;

/// A call of the echo tool that is `bytes` long, the rest being filler.
std::string echoCallOf(size_t bytes)
{
  const std::string start =
    R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"echo",)"
    R"("arguments":{"filler":")";
  const std::string end = R"("}}})";
  return start + std::string(bytes - start.size() - end.size(), 'x') + end;
}

std::string gzipped(const std::string & text)
{
  z_stream stream{};
  // 15 bits of window and 16 more for a gzip header and trailer.
  EXPECT_EQ(Z_OK, deflateInit2(&stream, 9, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY));
  std::string out(deflateBound(&stream, text.size()), '\0');
  stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(text.data()));
  stream.avail_in = static_cast<uInt>(text.size());
  stream.next_out = reinterpret_cast<Bytef *>(&out[0]);
  stream.avail_out = static_cast<uInt>(out.size());
  EXPECT_EQ(Z_STREAM_END, deflate(&stream, Z_FINISH));
  out.resize(stream.total_out);
  deflateEnd(&stream);
  return out;
}

class HttpListenerTest : public ::testing::Test
{
protected:
  HttpListenerTest()
  : endpoint(McpEndpoint::Options{}, tools) {}

  void SetUp() override
  {
    Tool echo;
    echo.name = "echo";
    echo.handler = [this](const Json &) {
        ++calls;
        return ToolResult::text("ok");
      };
    tools.add(echo);
  }

  ToolRegistry tools;
  McpEndpoint endpoint;
  std::atomic<int> calls{0};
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

// macOS would bind both of these; whoever is second has to find the port taken.
TEST_F(HttpListenerTest, NotBesideAListenerOnEveryInterfaceOrTheOtherWayRound)
{
  McpEndpoint::Options guarded_options;
  guarded_options.token = "secret";
  McpEndpoint guarded(guarded_options, tools);
  for (const bool everywhere_first : {true, false}) {
    HttpListener::Options options;
    options.host = everywhere_first ? "0.0.0.0" : "127.0.0.1";
    HttpListener first(guarded, options);
    ASSERT_TRUE(first.start());

    options.host = everywhere_first ? "127.0.0.1" : "0.0.0.0";
    options.port = first.port();
    HttpListener second(guarded, options);
    std::string error;
    EXPECT_FALSE(second.start(&error)) << "everywhere first: " << everywhere_first;
    EXPECT_EQ("could not bind " + options.host + ":" + std::to_string(options.port), error);

    first.stop();
    EXPECT_TRUE(second.start(&error)) << error;
  }
}

TEST_F(HttpListenerTest, NotBesideAnotherProgramWhichHearsNothing)
{
  for (const uint32_t where : {INADDR_LOOPBACK, INADDR_ANY}) {
    const int other = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(where);
    socklen_t size = sizeof(address);
    ASSERT_EQ(0, ::bind(other, reinterpret_cast<sockaddr *>(&address), size));
    ASSERT_EQ(0, ::listen(other, 4));
    ::getsockname(other, reinterpret_cast<sockaddr *>(&address), &size);

    HttpListener::Options options;
    options.port = ntohs(address.sin_port);
    HttpListener listener(endpoint, options);
    ASSERT_FALSE(listener.start());  // accept() below would wait for nobody

    // What it was asked was only whether it is there: a connection, then its end.
    const int asked = ::accept(other, nullptr, nullptr);
    char byte = 0;
    EXPECT_EQ(0, ::recv(asked, &byte, 1, 0));
    ::close(asked);
    ::close(other);
  }
}

TEST_F(HttpListenerTest, ABodyOverTheLimitIsRefused)
{
  HttpListener listener(endpoint, {});
  ASSERT_TRUE(listener.start());
  httplib::Client client("127.0.0.1", listener.port());

  auto response = client.Post("/mcp", echoCallOf(kLimit), "application/json");
  ASSERT_TRUE(response);
  EXPECT_EQ(200, response->status);
  EXPECT_EQ(1, calls);

  response = client.Post("/mcp", echoCallOf(kLimit + 1), "application/json");
  ASSERT_TRUE(response);
  EXPECT_EQ(413, response->status);
  EXPECT_EQ(1, calls);
}

TEST_F(HttpListenerTest, ABodyOverTheLimitSentInChunksIsRefused)
{
  HttpListener listener(endpoint, {});
  ASSERT_TRUE(listener.start());
  // No length is said in advance, so it has to be counted as it arrives.
  auto post = [&](const std::string & body) {
      httplib::Client client("127.0.0.1", listener.port());
      return client.Post(
        "/mcp", httplib::Headers{},
        [&body](size_t offset, httplib::DataSink & sink) {
          if (offset >= body.size()) {
            sink.done();
            return true;
          }
          const size_t size = std::min<size_t>(65536, body.size() - offset);
          return sink.write(body.data() + offset, size);
        },
        "application/json");
    };

  auto response = post(echoCallOf(kLimit));
  ASSERT_TRUE(response);
  EXPECT_EQ(200, response->status);
  EXPECT_EQ(1, calls);

  // The server may stop reading before all of it has gone, so the answer need
  // not reach the client; what matters is that the tool does not run.
  response = post(echoCallOf(4 * kLimit));
  if (response) {
    EXPECT_EQ(413, response->status);
  }
  EXPECT_EQ(1, calls);
}

TEST_F(HttpListenerTest, ACompressedBodyIsNotUnpacked)
{
  HttpListener listener(endpoint, {});
  ASSERT_TRUE(listener.start());
  httplib::Client client("127.0.0.1", listener.port());
  // A few thousand bytes that would be 16 times the limit unpacked.
  const std::string bomb = gzipped(echoCallOf(16 * kLimit));
  ASSERT_LT(bomb.size(), kLimit);

  const auto response = client.Post(
    "/mcp", httplib::Headers{{"Content-Encoding", "gzip"}}, bomb, "application/json");
  ASSERT_TRUE(response);
  EXPECT_EQ(415, response->status);
  EXPECT_EQ(0, calls);
}

TEST_F(HttpListenerTest, TooManyHeadersAreRefused)
{
  HttpListener listener(endpoint, {});
  ASSERT_TRUE(listener.start());
  httplib::Client client("127.0.0.1", listener.port());
  httplib::Headers headers;
  for (int i = 0; i < 200; ++i) {
    headers.emplace("X-Filler-" + std::to_string(i), "x");
  }

  const auto response = client.Post("/mcp", headers, echoCallOf(200), "application/json");
  ASSERT_TRUE(response);
  EXPECT_EQ(400, response->status);
  EXPECT_EQ(0, calls);
}

TEST_F(HttpListenerTest, TheTokenAndTheOriginAreCheckedOnTheWire)
{
  McpEndpoint::Options options;
  options.token = "secret";
  McpEndpoint guarded(options, tools);
  HttpListener listener(guarded, {});
  ASSERT_TRUE(listener.start());
  auto status = [&](const httplib::Headers & headers) {
      httplib::Client client("127.0.0.1", listener.port());
      const auto response = client.Post("/mcp", headers, echoCallOf(200), "application/json");
      return response ? response->status : 0;
    };

  EXPECT_EQ(401, status({}));
  EXPECT_EQ(401, status({{"Authorization", "Bearer wrong"}}));
  EXPECT_EQ(
    403, status({{"Authorization", "Bearer secret"}, {"Origin", "https://evil.example"}}));
  EXPECT_EQ(0, calls);
  EXPECT_EQ(
    200, status({{"Authorization", "Bearer secret"}, {"Origin", "http://localhost:3000"}}));
  EXPECT_EQ(1, calls);
}

TEST_F(HttpListenerTest, StartsAgainOnThePortItHad)
{
  HttpListener first(endpoint, {});
  ASSERT_TRUE(first.start());
  HttpListener::Options options;
  options.port = first.port();
  {
    // A connection the server closed, which lingers on the port for a while.
    httplib::Client client("127.0.0.1", options.port);
    ASSERT_TRUE(client.Post("/mcp", echoCallOf(200), "application/json"));
    first.stop();
  }

  HttpListener second(endpoint, options);
  std::string error;
  ASSERT_TRUE(second.start(&error)) << error;
  httplib::Client client("127.0.0.1", options.port);
  const auto response = client.Post("/mcp", echoCallOf(200), "application/json");
  ASSERT_TRUE(response);
  EXPECT_EQ(200, response->status);
}

TEST_F(HttpListenerTest, StartsAgainAtOnceHoweverOftenAndWhoeverCanConnect)
{
  McpEndpoint::Options guarded_options;
  guarded_options.token = "secret";
  McpEndpoint guarded(guarded_options, tools);
  HttpListener::Options options;
  {
    HttpListener any(guarded, options);
    ASSERT_TRUE(any.start());
    options.port = any.port();
  }
  for (int i = 0; i < 20; ++i) {
    options.host = i % 2 ? "0.0.0.0" : "127.0.0.1";
    HttpListener listener(guarded, options);
    std::string error;
    ASSERT_TRUE(listener.start(&error)) << i << ": " << error;
    httplib::Client client("127.0.0.1", options.port);
    ASSERT_TRUE(client.Post("/mcp", echoCallOf(200), "application/json"));
  }  // the server closes first, so its end lingers on the port
}

}  // namespace
}  // namespace rviz_mcp_server
