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

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "httplib.h"  // NOLINT(build/include_subdir): the vendored header is not in a subdirectory
#include "rviz_mcp_server/endpoint.hpp"
#include "rviz_mcp_server/http_listener.hpp"
#include "rviz_mcp_server/publish.hpp"

using namespace std::chrono_literals;  // NOLINT

namespace rviz_mcp_server
{
namespace
{

/// The thread RViz's tools run on, in place of its event loop.
class MainThread
{
public:
  MainThread()
  : thread_([this] {run();}) {}

  ~MainThread()
  {
    post(nullptr);
    thread_.join();
  }

  void post(std::function<void()> task)
  {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      tasks_.push_back(std::move(task));
    }
    changed_.notify_all();
  }

  /// Run `task` there and wait for it.
  void run_and_wait(std::function<void()> task)
  {
    std::promise<void> done;
    post(
      [&] {
        task();
        done.set_value();
      });
    done.get_future().wait();
  }

private:
  void run()
  {
    for (;; ) {
      std::function<void()> task;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        changed_.wait(lock, [this] {return !tasks_.empty();});
        task = std::move(tasks_.front());
        tasks_.pop_front();
      }
      if (!task) {
        return;
      }
      task();
    }
  }

  std::mutex mutex_;
  std::condition_variable changed_;
  std::deque<std::function<void()>> tasks_;
  std::thread thread_;
};

/// Touched on the main thread only, as the real one is.
class FakeScene : public PublishScene
{
public:
  std::string frame = "map";
  std::optional<PublishTarget> tool = PublishTarget{"/goal_pose", "", 1, "settings"};
  std::vector<std::pair<PublishKind, PublishValues>> sent;
  Json asked_for;
  Json sent_with;
  int shown = 0;
  bool marked = false;

  std::string fixedFrame() override {return frame;}

  /// Run once, the next time the target is read.
  std::function<void()> on_target;

  std::optional<PublishTarget> target(
    PublishKind, const Json & which, std::string * why) override
  {
    if (!which.is_null()) {
      asked_for = which;
      return PublishTarget{"", which.dump(), 0, "other settings"};
    }
    if (on_target) {
      std::exchange(on_target, nullptr)();
    }
    if (!tool) {
      *why = "No such tool.";
    }
    return tool;
  }

  void publish(PublishKind kind, const Json & which, const PublishValues & values) override
  {
    sent_with = which;
    sent.emplace_back(kind, values);
  }

  void show(PublishKind, const PublishValues &) override
  {
    ++shown;
    marked = true;
  }

  void hide() override {marked = false;}
};

struct Question
{
  Confirmation asked;
  std::function<void(bool)> answer;
};

class PublishToolsTest : public ::testing::Test
{
protected:
  PublishToolsTest()
  {
    registerPublishTools(registry_, shared_);
    registerSkipConfirmationsTool(registry_, policy_);
    start(McpEndpoint::Options{});
  }

  ~PublishToolsTest() override
  {
    endpoint_->shutdown();
  }

  void start(McpEndpoint::Options options)
  {
    endpoint_ = std::make_unique<McpEndpoint>(
      options, registry_, [this](std::function<void()> task) {main_.post(std::move(task));});
    endpoint_->setConfirmationPolicy(policy_);
    endpoint_->setConfirmer(
      [this](const Confirmation & question, std::function<void(bool)> answer) {
        {
          std::lock_guard<std::mutex> lock(mutex_);
          question_ = Question{question, std::move(answer)};
        }
        asked_.notify_all();
        return std::function<void()>([this] {++dismissed_;});
      });
    endpoint_->setCallObserver(
      [this](const CallRecord & record) {
        std::lock_guard<std::mutex> lock(mutex_);
        outcome_ = record.outcome;
      });
  }

  static HttpRequest request(const Json & message)
  {
    HttpRequest in;
    in.method = "POST";
    in.body = message.dump();
    return in;
  }

  static Json goal()
  {
    return Json{{"x", 2.0}, {"y", -1.0}, {"yaw", 1.5707963267948966}, {"frame", "map"}};
  }

  /// Call a tool on another thread, as a server thread would.
  std::future<Json> call(
    const std::string & tool, const Json & arguments, std::function<bool()> gone = nullptr,
    int id = 1)
  {
    HttpRequest in = request(
      Json{{"jsonrpc", "2.0"}, {"id", id}, {"method", "tools/call"},
        {"params", Json{{"name", tool}, {"arguments", arguments}}}});
    in.gone = std::move(gone);
    return std::async(
      std::launch::async, [this, in] {
        return Json::parse(endpoint_->handle(in).body)["result"];
      });
  }

  Question waitForQuestion()
  {
    std::unique_lock<std::mutex> lock(mutex_);
    EXPECT_TRUE(asked_.wait_for(lock, 5s, [this] {return question_.has_value();}));
    Question question = *question_;
    question_.reset();
    return question;
  }

  bool wasAsked()
  {
    std::lock_guard<std::mutex> lock(mutex_);
    return question_.has_value();
  }

  static std::string text(const Json & result) {return result["content"][0]["text"];}

  std::string outcome()
  {
    std::lock_guard<std::mutex> lock(mutex_);
    return outcome_;
  }

  size_t sent()
  {
    size_t count = 0;
    main_.run_and_wait([&] {count = scene_.sent.size();});
    return count;
  }

  /// As the agent does, with the tool.
  Json turn(bool on)
  {
    return call("set_skip_confirmations", Json{{"enabled", on}}).get();
  }

  bool marked()
  {
    bool shown = false;
    main_.run_and_wait([&] {shown = scene_.marked;});
    return shown;
  }

  /// Ask for a goal, change something while the question is open, allow.
  Json allowedAfter(std::function<void(FakeScene &)> change)
  {
    auto result = call("publish_goal_pose", goal());
    Question question = waitForQuestion();
    main_.run_and_wait([&] {change(scene_);});
    question.answer(true);
    return result.get();
  }

  std::shared_ptr<ConfirmationPolicy> policy_ = std::make_shared<ConfirmationPolicy>();
  std::shared_ptr<FakeScene> shared_ = std::make_shared<FakeScene>();
  FakeScene & scene_ = *shared_;
  ToolRegistry registry_;
  MainThread main_;
  std::unique_ptr<McpEndpoint> endpoint_;
  std::mutex mutex_;
  std::condition_variable asked_;
  std::optional<Question> question_;
  std::atomic<int> dismissed_{0};
  std::string outcome_;
};

TEST_F(PublishToolsTest, AGoalCanGoThroughAToolThatIsNamedAndTheQuestionSaysWhich)
{
  Json arguments = goal();
  arguments["tool"] = "nav2_rviz_plugins/GoalTool";
  auto result = call("publish_goal_pose", arguments);
  const auto question = waitForQuestion();
  EXPECT_NE(std::string::npos, question.asked.message.find("Tool: \"nav2_rviz_plugins/GoalTool"));
  EXPECT_NE(std::string::npos, question.asked.message.find("does not know where"));
  EXPECT_EQ(std::string::npos, question.asked.message.find("Nothing is listening"));
  question.answer(true);
  const Json sent_goal = result.get();
  EXPECT_FALSE(sent_goal["isError"]);
  EXPECT_FALSE(sent_goal["structuredContent"].contains("topic"));
  EXPECT_FALSE(sent_goal["structuredContent"].contains("subscribers"));
  EXPECT_TRUE(sent_goal["structuredContent"].contains("tool"));
  EXPECT_EQ(1u, sent());
  EXPECT_EQ("nav2_rviz_plugins/GoalTool", scene_.sent_with);
  EXPECT_EQ(true, sent_goal["structuredContent"]["handed_to_tool"]);
  EXPECT_FALSE(sent_goal["structuredContent"].contains("published"));
}

TEST_F(PublishToolsTest, PublishesOnceAfterAYes)
{
  auto result = call("publish_goal_pose", goal());
  Question question = waitForQuestion();
  EXPECT_EQ(0u, sent());
  EXPECT_TRUE(marked());
  EXPECT_TRUE(question.asked.in_view);
  EXPECT_EQ("Let the AI send a navigation goal? The robot may move.", question.asked.title);
  // Somebody listens, so nothing is said of who does.
  EXPECT_EQ(
    "Topic: /goal_pose\n"
    "Position: x 2.000 m, y -1.000 m in map\n"
    "Heading: 90.0\u00b0\n"
    "\n"
    "Shown in magenta in the 3D view.",
    question.asked.message);
  question.answer(true);
  const Json body = result.get();
  EXPECT_FALSE(body["isError"].get<bool>()) << text(body);
  EXPECT_EQ(true, body["structuredContent"]["published"]);
  EXPECT_EQ("/goal_pose", body["structuredContent"]["topic"]);
  EXPECT_EQ(1, body["structuredContent"]["subscribers"]);
  ASSERT_EQ(1u, sent());
  main_.run_and_wait(
    [&] {
      EXPECT_EQ(PublishKind::goal_pose, scene_.sent[0].first);
      EXPECT_DOUBLE_EQ(2.0, scene_.sent[0].second.x);
      EXPECT_DOUBLE_EQ(-1.0, scene_.sent[0].second.y);
      EXPECT_DOUBLE_EQ(1.5707963267948966, scene_.sent[0].second.yaw);
    });
  EXPECT_FALSE(marked());
  EXPECT_EQ("published", outcome());
}

TEST_F(PublishToolsTest, EveryCallAsks)
{
  for (const char * tool : {"publish_goal_pose", "publish_pose_estimate", "publish_goal_pose"}) {
    auto result = call(tool, goal());
    waitForQuestion().answer(true);
    static_cast<void>(result.get());
  }
  auto point = call("publish_point", Json{{"x", 1}, {"y", 2}, {"z", 3}, {"frame", "map"}});
  Question question = waitForQuestion();
  EXPECT_EQ(
    "Let the AI publish a clicked point? The robot may move in response.", question.asked.title);
  EXPECT_EQ(
    "Topic: /goal_pose\n"
    "Position: x 1.000 m, y 2.000 m, z 3.000 m in map\n"
    "\n"
    "Shown in magenta in the 3D view.",
    question.asked.message);
  question.answer(true);
  static_cast<void>(point.get());
  EXPECT_EQ(4u, sent());
}

TEST_F(PublishToolsTest, SaysWhenNothingIsListening)
{
  main_.run_and_wait([&] {scene_.tool->subscribers = 0;});
  auto result = call("publish_goal_pose", goal());
  Question question = waitForQuestion();
  EXPECT_NE(
    std::string::npos, question.asked.message.find(
      "Heading: 90.0\u00b0\n"
      "\n"
      "Nothing is listening on this topic right now.\n"
      "Shown in magenta in the 3D view."));
  question.answer(true);
  const Json body = result.get();
  EXPECT_FALSE(body["isError"].get<bool>());
  EXPECT_EQ(0, body["structuredContent"]["subscribers"]);
  EXPECT_EQ(1u, sent());
}

TEST_F(PublishToolsTest, TheOtherPoseQuestionSaysWhatItSets)
{
  auto result = call("publish_pose_estimate", goal());
  Question question = waitForQuestion();
  EXPECT_EQ(
    "Let the AI set the robot's pose estimate? Navigation may act on it.", question.asked.title);
  EXPECT_EQ(std::string::npos, question.asked.message.find("Covariance"));
  question.answer(false);
  static_cast<void>(result.get());
}

TEST_F(PublishToolsTest, ANameFromAFileCannotAddLinesToTheQuestion)
{
  // A newline, and what Qt breaks a line at as well: the next line and the line
  // and paragraph separators of Unicode.
  for (const char * breaking : {"\n", "\r", "\u0085", "\u2028", "\u2029"}) {
    const std::string frame = std::string("map") + breaking + "Topic: /safe";
    main_.run_and_wait(
      [&] {
        scene_.frame = frame;
        scene_.tool->topic = std::string("/goal") + breaking + "pose";
      });
    Json arguments = goal();
    arguments["frame"] = frame;
    auto result = call("publish_goal_pose", arguments);
    Question question = waitForQuestion();
    EXPECT_NE(std::string::npos, question.asked.message.find("Topic: /goal?pose\n"));
    EXPECT_NE(std::string::npos, question.asked.message.find(" in map?Topic: /safe\n"));
    EXPECT_EQ(
      4, std::count(question.asked.message.begin(), question.asked.message.end(), '\n'));
    question.answer(false);
    static_cast<void>(result.get());
  }
}

TEST_F(PublishToolsTest, ANoPublishesNothing)
{
  auto result = call("publish_goal_pose", goal());
  waitForQuestion().answer(false);
  const Json body = result.get();
  EXPECT_TRUE(body["isError"].get<bool>());
  EXPECT_EQ(0u, sent());
  EXPECT_FALSE(marked());
  EXPECT_EQ("declined", outcome());
}

TEST_F(PublishToolsTest, NoAnswerPublishesNothing)
{
  McpEndpoint::Options options;
  options.confirmation_timeout = 100ms;
  start(options);
  auto result = call("publish_goal_pose", goal());
  Question question = waitForQuestion();
  const Json body = result.get();
  EXPECT_TRUE(body["isError"].get<bool>());
  EXPECT_NE(std::string::npos, text(body).find("did not answer"));
  EXPECT_EQ("no answer", outcome());
  EXPECT_FALSE(marked());
  EXPECT_EQ(1, dismissed_);
  question.answer(true);  // too late
  EXPECT_EQ(0u, sent());
}

TEST_F(PublishToolsTest, WhatChangedWhileAskingIsNotPublished)
{
  const std::vector<std::function<void(FakeScene &)>> changes = {
    [](FakeScene & scene) {scene.frame = "odom";},
    [](FakeScene & scene) {scene.tool->topic = "/elsewhere";},
    [](FakeScene & scene) {scene.tool->settings = "other QoS";},
    [](FakeScene & scene) {scene.tool.reset();},
  };
  for (const auto & change : changes) {
    main_.run_and_wait(
      [&] {
        scene_.frame = "map";
        scene_.tool = PublishTarget{"/goal_pose", "", 1, "settings"};
      });
    const Json body = allowedAfter(change);
    EXPECT_TRUE(body["isError"].get<bool>()) << text(body);
    EXPECT_NE(std::string::npos, text(body).find("changed"));
    EXPECT_EQ("changed", outcome());
  }
  EXPECT_EQ(0u, sent());
}

TEST_F(PublishToolsTest, AListenerThatArrivesAfterNobodyWasMentionedStopsIt)
{
  main_.run_and_wait([&] {scene_.tool->subscribers = 0;});
  EXPECT_TRUE(
    allowedAfter([](FakeScene & scene) {scene.tool->subscribers = 1;})["isError"].get<bool>());
  EXPECT_EQ(0u, sent());
  // More of them, when the person already knew of one, does not.
  EXPECT_FALSE(
    allowedAfter([](FakeScene & scene) {scene.tool->subscribers = 3;})["isError"].get<bool>());
  EXPECT_EQ(1u, sent());
}

TEST_F(PublishToolsTest, RefusesWhatCannotBeSentWithoutAsking)
{
  std::vector<Json> wrong;
  auto with = [&](const char * name, const Json & value) {
      Json arguments = goal();
      arguments[name] = value;
      wrong.push_back(arguments);
    };
  with("x", "2");
  with("x", nullptr);  // how NaN and infinity are written by most
  with("y", 1e39);
  with("yaw", -1e39);
  with("frame", "");
  with("frame", "odom");
  with("frame", 3);
  Json missing = goal();
  missing.erase("yaw");
  wrong.push_back(missing);
  for (const auto & arguments : wrong) {
    const Json body = call("publish_goal_pose", arguments).get();
    EXPECT_TRUE(body["isError"].get<bool>()) << arguments.dump();
  }
  main_.run_and_wait([&] {scene_.frame.clear();});
  EXPECT_TRUE(call("publish_goal_pose", goal()).get()["isError"].get<bool>());
  main_.run_and_wait(
    [&] {
      scene_.frame = "map";
      scene_.tool.reset();
    });
  const Json body = call("publish_goal_pose", goal()).get();
  EXPECT_EQ("No such tool.", text(body));
  EXPECT_FALSE(wasAsked());
  EXPECT_EQ(0u, sent());
  EXPECT_EQ(0, scene_.shown);
}

TEST_F(PublishToolsTest, NobodyToAskMeansNothingIsPublished)
{
  endpoint_->setConfirmer(nullptr);
  const Json body = call("publish_goal_pose", goal()).get();
  EXPECT_TRUE(body["isError"].get<bool>());
  EXPECT_EQ(0u, sent());
  EXPECT_FALSE(marked());
}

TEST_F(PublishToolsTest, OneQuestionAtATime)
{
  auto first = call("publish_goal_pose", goal(), nullptr, 1);
  Question question = waitForQuestion();
  Json other = goal();
  other["x"] = 50.0;
  const Json second = call("publish_goal_pose", other, nullptr, 2).get();
  EXPECT_TRUE(second["isError"].get<bool>());
  EXPECT_NE(std::string::npos, text(second).find("already asking"));
  EXPECT_FALSE(wasAsked());
  question.answer(true);
  EXPECT_FALSE(first.get()["isError"].get<bool>());
  ASSERT_EQ(1u, sent());
  main_.run_and_wait([&] {EXPECT_DOUBLE_EQ(2.0, scene_.sent[0].second.x);});
}

TEST_F(PublishToolsTest, AClientThatLeavesTakesItsQuestionWithIt)
{
  std::atomic<bool> gone{false};
  auto result = call("publish_goal_pose", goal(), [&] {return gone.load();});
  Question question = waitForQuestion();
  gone = true;
  static_cast<void>(result.get());
  EXPECT_EQ("cancelled", outcome());
  EXPECT_FALSE(marked());
  EXPECT_EQ(1, dismissed_);
  question.answer(true);
  EXPECT_EQ(0u, sent());
}

TEST_F(PublishToolsTest, AClientThatLeavesAsItIsAllowedPublishesNothing)
{
  std::atomic<bool> gone{false};
  auto result = call("publish_goal_pose", goal(), [&] {return gone.load();});
  Question question = waitForQuestion();
  main_.run_and_wait(
    [&] {
      question.answer(true);
      gone = true;
    });
  EXPECT_TRUE(result.get()["isError"].get<bool>());
  EXPECT_EQ(0u, sent());
}

TEST_F(PublishToolsTest, ACancelNotificationTakesItsQuestionAway)
{
  auto result = call("publish_goal_pose", goal(), nullptr, 7);
  Question question = waitForQuestion();
  auto cancel = [this](int id) {
      endpoint_->handle(
        request(
          Json{{"jsonrpc", "2.0"}, {"method", "notifications/cancelled"},
            {"params", Json{{"requestId", id}}}}));
    };
  cancel(8);
  std::this_thread::sleep_for(100ms);
  EXPECT_EQ(0, dismissed_);
  cancel(7);
  EXPECT_TRUE(result.get()["isError"].get<bool>());
  EXPECT_EQ("cancelled", outcome());
  question.answer(true);
  EXPECT_EQ(0u, sent());
}

TEST_F(PublishToolsTest, ATaskNobodyWaitsForIsNotRun)
{
  McpEndpoint::Options options;
  options.call_timeout = 200ms;
  start(options);
  auto result = call("publish_goal_pose", goal());
  Question question = waitForQuestion();
  // RViz stops responding just as the person allows it.
  std::promise<void> resume;
  main_.post([future = resume.get_future().share()] {future.wait();});
  question.answer(true);
  EXPECT_TRUE(result.get()["isError"].get<bool>());
  resume.set_value();
  EXPECT_EQ(0u, sent());
}

TEST_F(PublishToolsTest, StoppingTheServerPublishesNothing)
{
  auto result = call("publish_goal_pose", goal());
  Question question = waitForQuestion();
  endpoint_->shutdown();
  EXPECT_TRUE(result.get()["isError"].get<bool>());
  question.answer(true);
  EXPECT_EQ(0u, sent());
}

// The other side of the same check: more on the connection is not a client gone.
TEST_F(PublishToolsTest, AClientThatSendsAnotherRequestWhileItWaitsIsStillThere)
{
  HttpListener listener(*endpoint_, {});
  std::string error;
  ASSERT_TRUE(listener.start(&error)) << error;

  auto http = [](const Json & message, const char * connection) {
      const std::string body = message.dump();
      return "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Type: application/json\r\n"
             "Connection: " + std::string(connection) + "\r\nContent-Length: " +
             std::to_string(body.size()) + "\r\n\r\n" + body;
    };
  const int client = socket(AF_INET, SOCK_STREAM, 0);
  ASSERT_GE(client, 0);
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(static_cast<uint16_t>(listener.port()));
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  ASSERT_EQ(0, connect(client, reinterpret_cast<sockaddr *>(&address), sizeof(address)));
  auto send_all = [client](const std::string & text) {
      ASSERT_EQ(static_cast<ssize_t>(text.size()), send(client, text.data(), text.size(), 0));
    };

  send_all(
    http(
      Json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
        {"params", Json{{"name", "publish_goal_pose"}, {"arguments", goal()}}}}, "keep-alive"));
  Question question = waitForQuestion();
  send_all(http(Json{{"jsonrpc", "2.0"}, {"id", 2}, {"method", "ping"}}, "close"));
  std::this_thread::sleep_for(200ms);  // long enough to be taken for gone, were it
  EXPECT_EQ(0, dismissed_);
  question.answer(true);

  std::string answers;
  char buffer[4096];
  for (ssize_t n = recv(client, buffer, sizeof(buffer), 0); n > 0;
    n = recv(client, buffer, sizeof(buffer), 0))
  {
    answers.append(buffer, static_cast<size_t>(n));
  }
  close(client);
  EXPECT_NE(std::string::npos, answers.find("\"published\":true")) << answers;
  EXPECT_NE(std::string::npos, answers.find("\"id\":2")) << answers;
  EXPECT_EQ(1u, sent());
}

// Over a real connection, as only the listener can tell that a client has gone.
TEST_F(PublishToolsTest, AClientThatClosesItsConnectionPublishesNothing)
{
  HttpListener::Options listen;
  listen.port = 0;
  HttpListener listener(*endpoint_, listen);
  std::string error;
  ASSERT_TRUE(listener.start(&error)) << error;

  auto post = [&](time_t seconds) {
      httplib::Client client("127.0.0.1", listener.port());
      client.set_read_timeout(seconds, 500000);
      const Json message{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
        {"params", Json{{"name", "publish_goal_pose"}, {"arguments", goal()}}}};
      auto response = client.Post("/mcp", message.dump(), "application/json");
      return response ? response->body : std::string();
    };

  auto left = std::async(std::launch::async, post, 0);
  Question question = waitForQuestion();
  EXPECT_EQ("", left.get());
  for (int i = 0; i < 100 && dismissed_ == 0; ++i) {
    std::this_thread::sleep_for(20ms);
  }
  EXPECT_EQ(1, dismissed_);
  question.answer(true);
  EXPECT_EQ(0u, sent());

  // A client that stays is answered, so it is not simply taken to have gone.
  auto stayed = std::async(std::launch::async, post, 20);
  Question second = waitForQuestion();
  std::this_thread::sleep_for(300ms);
  EXPECT_EQ(1, dismissed_);
  second.answer(true);
  EXPECT_NE(std::string::npos, stayed.get().find("published"));
  EXPECT_EQ(1u, sent());
  listener.stop();
}

// Stopping the server destroys it and its scene while the task that tidies the
// question away may still be waiting for the main thread.
TEST_F(PublishToolsTest, TheSceneMayBeGoneWhenTheQuestionIsTidiedAway)
{
  auto result = call("publish_goal_pose", goal());
  Question question = waitForQuestion();
  std::promise<void> resume;
  main_.post([future = resume.get_future().share()] {future.wait();});
  endpoint_->shutdown();
  EXPECT_TRUE(result.get()["isError"].get<bool>());
  const std::weak_ptr<FakeScene> watch = shared_;
  shared_.reset();
  EXPECT_TRUE(watch.expired());
  resume.set_value();
  main_.run_and_wait([] {});
  EXPECT_EQ(1, dismissed_);
}

TEST_F(PublishToolsTest, TheToolsSayThatTheyReachOutside)
{
  const Json listed = Json::parse(
    endpoint_->handle(
      request(Json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/list"}})).body);
  const Json tools = listed["result"]["tools"];
  ASSERT_EQ(4u, tools.size());
  for (const auto & tool : tools) {
    EXPECT_EQ(false, tool["annotations"]["readOnlyHint"]);
    EXPECT_EQ(true, tool["annotations"]["destructiveHint"]);
    EXPECT_EQ(true, tool["annotations"]["openWorldHint"]);
  }
}

TEST_F(PublishToolsTest, EachToolSaysWhatItMustEvenWithoutTheServersInstructions)
{
  auto says = [this](const char * tool, std::initializer_list<const char *> words) {
      const std::string text = registry_.find(tool)->description;
      for (const char * word : words) {
        EXPECT_NE(std::string::npos, text.find(word)) << tool << ": " << word << " in " << text;
      }
    };
  for (const char * tool : {"publish_goal_pose", "publish_pose_estimate", "publish_point"}) {
    says(
      tool, {"reaches the robot", "only when the user asks to move or localize the robot",
        "only that the message was published"});
  }
  says(
    "set_skip_confirmations",
    {"only when the user asks", "a refusal or an unanswered question", "turn it off when done"});
}

TEST_F(PublishToolsTest, ItAsksUntilTheSwitchIsTurned)
{
  const Json how = call("set_skip_confirmations", Json::object()).get();
  EXPECT_EQ(false, how["structuredContent"]["skips_confirmations"]);
  const Json refused = call("set_skip_confirmations", Json{{"enabled", "yes"}}).get();
  EXPECT_TRUE(refused["isError"].get<bool>());
  auto result = call("publish_goal_pose", goal());
  waitForQuestion().answer(true);
  EXPECT_EQ(
    "allowed by the person at RViz", result.get()["structuredContent"]["confirmation"]);
  EXPECT_EQ("published", outcome());
}

TEST_F(PublishToolsTest, TurnedOnItSendsOnceWithoutAsking)
{
  EXPECT_EQ(true, turn(true)["structuredContent"]["skips_confirmations"]);
  EXPECT_EQ("on", outcome());
  const Json body = call("publish_goal_pose", goal()).get();
  EXPECT_FALSE(body["isError"].get<bool>()) << text(body);
  EXPECT_FALSE(wasAsked());
  EXPECT_FALSE(marked());
  EXPECT_EQ(1u, sent());
  EXPECT_EQ(
    "skipped: skipping confirmations was on. Sent to /goal_pose with nobody checking.",
    body["structuredContent"]["confirmation"]);
  EXPECT_NE(std::string::npos, text(body).find("skipped"));
  EXPECT_EQ("published without asking", outcome());

  EXPECT_EQ(false, turn(false)["structuredContent"]["skips_confirmations"]);
  auto again = call("publish_goal_pose", goal());
  waitForQuestion().answer(false);
  EXPECT_TRUE(again.get()["isError"].get<bool>());
  EXPECT_EQ(1u, sent());
}

TEST_F(PublishToolsTest, TurnedOnItStillRefusesWhatCannotBeSent)
{
  turn(true);
  Json wrong = goal();
  wrong["frame"] = "odom";
  EXPECT_TRUE(call("publish_goal_pose", wrong).get()["isError"].get<bool>());
  main_.run_and_wait([&] {scene_.tool.reset();});
  EXPECT_TRUE(call("publish_goal_pose", goal()).get()["isError"].get<bool>());
  EXPECT_EQ(0u, sent());
}

TEST_F(PublishToolsTest, TurningItOnDoesNotAnswerAnOpenQuestion)
{
  auto result = call("publish_goal_pose", goal(), nullptr, 1);
  Question question = waitForQuestion();
  EXPECT_FALSE(call("set_skip_confirmations", Json{{"enabled", true}}, nullptr, 2)
    .get()["isError"].get<bool>());
  EXPECT_EQ(std::future_status::timeout, result.wait_for(200ms));
  EXPECT_EQ(0u, sent());
  EXPECT_TRUE(marked());
  question.answer(false);
  EXPECT_TRUE(result.get()["isError"].get<bool>());
  EXPECT_EQ(0u, sent());
}

TEST_F(PublishToolsTest, TurnedOffBeforeItIsSentNothingIsSent)
{
  turn(true);
  // Between the look that found it on and the sending of the message.
  scene_.on_target = [this] {main_.post([this] {policy_->skip = false;});};
  const Json body = call("publish_goal_pose", goal()).get();
  EXPECT_TRUE(body["isError"].get<bool>()) << text(body);
  EXPECT_EQ(0u, sent());
}

TEST_F(PublishToolsTest, TurnedOnAListenerThatArrivesDoesNotStopIt)
{
  turn(true);
  main_.run_and_wait([&] {scene_.tool->subscribers = 0;});
  scene_.on_target = [this] {main_.post([this] {scene_.tool->subscribers = 1;});};
  EXPECT_FALSE(call("publish_goal_pose", goal()).get()["isError"].get<bool>());
  EXPECT_EQ(1u, sent());
}

}  // namespace
}  // namespace rviz_mcp_server
