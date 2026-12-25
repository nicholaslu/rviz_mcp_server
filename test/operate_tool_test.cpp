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

#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "rviz_mcp_server/operate.hpp"

namespace rviz_mcp_server
{
namespace
{

/// Controls of one panel, and what was done with them.
class FakeControls : public Controls
{
public:
  Control & add(int id, const std::string & kind, const std::string & name, Json value = nullptr)
  {
    Control control;
    control.id = id;
    control.window = "Robot";
    control.kind = kind;
    control.name = name;
    control.value = std::move(value);
    return all.emplace(id, control).first->second;
  }

  std::vector<ControlWindow> windows() override {return {};}

  std::optional<WindowContents> read(
    const std::string & window, const std::string &, std::string *) override
  {
    WindowContents contents;
    contents.window.name = window;
    contents.text = text;
    for (const auto & each : all) {
      if (each.second.window == window) {
        contents.controls.push_back(each.second);
      }
    }
    contents.control_count = contents.controls.size();
    return contents;
  }

  std::optional<Control> find(int id) override
  {
    const auto found = all.find(id);
    return found == all.end() ? std::nullopt : std::optional<Control>(found->second);
  }

  std::string whyNotPress(int id) override
  {
    return all.at(id).kind == "button" ? "" : "it is not a button";
  }
  std::string whyNotSet(int id, const Json & value) override
  {
    return all.at(id).kind == "number" && !value.is_number() ? "it takes a number" : "";
  }

  void press(int id) override
  {
    log.push_back("press " + all.at(id).name);
    if (on_press.count(id)) {
      on_press[id]();
    }
  }
  void set(int id, const Json & value) override
  {
    log.push_back("set " + all.at(id).name + " " + value.dump());
    if (!shown_as.empty()) {
      all.at(id).value = shown_as;
      return;
    }
    all.at(id).value = at_most && value.get<double>() > *at_most ? Json(*at_most) : value;
  }

  std::string openDialog() override {return dialog;}
  void allowDialog() override {++allowed;}
  std::function<void()> outline(const std::vector<int> & ids) override
  {
    outlined = static_cast<int>(ids.size());
    return [this] {outlined = 0;};
  }

  std::map<int, Control> all;
  std::vector<std::string> text;
  std::vector<std::string> log;
  std::map<int, std::function<void()>> on_press;
  std::optional<double> at_most;
  std::string shown_as;
  std::string dialog;
  int allowed = 0;
  int outlined = 0;
};

/// Markers that go where they are dragged, and what was done with them.
class FakeMarkers : public Markers
{
public:
  MarkerInfo & add(const std::string & name, const std::string & mode)
  {
    MarkerInfo marker;
    marker.name = name;
    marker.frame = "base";
    MarkerControl control;
    control.name = "handle";
    control.mode = mode;
    marker.controls = {control};
    all.push_back(marker);
    return all.back();
  }

  std::vector<MarkerInfo> list() override {return all;}

  bool transform(
    const std::string & from, const std::string & to, MarkerPose * pose,
    std::string * why) override
  {
    // "table" is one metre along x from "base".
    if (from == to) {
      return true;
    }
    if (from == "nowhere" || to == "nowhere") {
      *why = "no transform for nowhere";
      return false;
    }
    pose->position[0] += from == "table" ? 1.0 : -1.0;
    return true;
  }

  bool grab(const MarkerInfo & which, const std::string & control) override
  {
    for (auto & each : all) {
      if (each.name == which.name) {
        held = which.name;
        log.push_back("grab " + which.name + " by " + control);
        return true;
      }
    }
    return false;
  }

  bool drag(const MarkerPose & pose) override
  {
    if (on_drag) {
      on_drag();
    }
    for (auto & each : all) {
      if (each.name == held) {
        each.pose = pose;
        ++drags;
        return true;
      }
    }
    return false;
  }

  void release() override
  {
    if (!held.empty()) {
      log.push_back("release");
      if (on_release) {
        on_release();
      }
    }
    held.clear();
  }

  bool click() override
  {
    log.push_back("click");
    return !held.empty();
  }

  bool choose(const MarkerInfo & which, const std::vector<std::string> & item) override
  {
    log.push_back("choose " + item.back() + " of " + which.name);
    return true;
  }

  std::function<void()> showTargets(
    const std::vector<std::pair<std::string, MarkerPose>> & targets) override
  {
    drawn = static_cast<int>(targets.size());
    return [this] {drawn = 0;};
  }
  void reset() override {release();}

  std::vector<MarkerInfo> all;
  std::vector<std::string> log;
  std::function<void()> on_drag;
  std::function<void()> on_release;
  std::string held;
  int drags = 0;
  int drawn = 0;
};

class OperateTest : public ::testing::Test
{
protected:
  OperateTest() {registerOperateTool(tools, &controls, markers);}

  static Json steps(std::vector<Json> all) {return Json{{"steps", all}};}

  /// What the person would be asked, or the refusal before that.
  std::optional<ToolResult> ask(const Json & arguments)
  {
    question = Confirmation();
    return tools.find("operate")->confirmation(arguments, question);
  }

  /// Run it as the endpoint does, but without the waits. `between` runs in
  /// each of them, with its number, and may give a reason to stop.
  ToolResult run(
    const Json & arguments, const std::function<std::string(int)> & between = nullptr)
  {
    ToolResult result = tools.find("operate")->handler(arguments);
    waits = 0;
    while (result.next) {
      const std::string stop = between ? between(waits) : "";
      ++waits;
      const auto next = result.next;
      result = next(stop);
      if (waits > 200) {
        ADD_FAILURE() << "never ends";
        break;
      }
    }
    EXPECT_EQ("", markers.held);  // whatever happened, nothing is held
    return result;
  }

  static std::string said(const ToolResult & result) {return result.content[0]["text"];}

  FakeControls controls;
  FakeMarkers markers;
  ToolRegistry tools;
  Confirmation question;
  int waits = 0;
};

const Json kPressPlan{{"action", "press"}, {"control", 1}, {"name", "Plan"}};
const Json kPressGo{{"action", "press"}, {"control", 2}, {"name", "Go"}};
const Json kSetScale{{"action", "set"}, {"control", 3}, {"name", "Scale"}, {"value", 0.5}};

Json moveTo(double x, double y, double z)
{
  return Json{{"action", "move"}, {"marker", "hand"}, {"position", {x, y, z}}};
}

TEST_F(OperateTest, OneQuestionListsEveryStepWithTheOldValueAndTheNew)
{
  controls.add(1, "button", "Plan");
  controls.add(3, "number", "Scale", 0.1);
  markers.add("hand", "move_rotate_3d");
  ASSERT_FALSE(ask(steps({kSetScale, moveTo(1, 2, 3), kPressPlan})));
  EXPECT_NE(std::string::npos, question.title.find("robot may move"));
  EXPECT_NE(std::string::npos, question.message.find("1. Robot: set number \"Scale\": 0.1"));
  EXPECT_NE(std::string::npos, question.message.find("0.5"));
  EXPECT_NE(std::string::npos, question.message.find("2. Drag marker \"hand\": (0.000"));
  EXPECT_NE(std::string::npos, question.message.find("(1.000, 2.000, 3.000) in base"));
  EXPECT_NE(std::string::npos, question.message.find("3. Robot: press button \"Plan\""));
  EXPECT_NE(std::string::npos, question.message.find("run a program"));
  EXPECT_TRUE(controls.log.empty());

  auto clear = question.show();
  EXPECT_EQ(2, controls.outlined);
  EXPECT_EQ(1, markers.drawn);
  clear();
  EXPECT_EQ(0, controls.outlined);
  EXPECT_EQ(0, markers.drawn);
}

TEST_F(OperateTest, AStepStartsWhereTheOneBeforeEnds)
{
  controls.add(3, "number", "Scale", 0.1);
  markers.add("hand", "move_rotate_3d");
  Json back = kSetScale;
  back["value"] = 0.1;
  Json turn = moveTo(1, 0, 0);
  turn["orientation"] = {0, 0, 1, 0};
  const Json call = steps({kSetScale, back, turn, moveTo(0, 0, 0)});
  ASSERT_FALSE(ask(call));
  const std::vector<std::string> expected{
    "Robot: set number \"Scale\": 0.1 \u2192 0.5", "Robot: set number \"Scale\": 0.5 \u2192 0.1",
    "Drag marker \"hand\": (0.000, 0.000, 0.000) \u2192 (1.000, 0.000, 0.000) in base, "
    "turned by 180\u00b0",
    // Not turned back, as nothing was said of that.
    "Drag marker \"hand\": (1.000, 0.000, 0.000) \u2192 (0.000, 0.000, 0.000) in base"};
  for (size_t i = 0; i < expected.size(); ++i) {
    const std::string line = std::to_string(i + 1) + ". " + expected[i];
    EXPECT_NE(std::string::npos, (question.message + "\n").find(line + "\n")) << question.message;
  }
  const auto result = run(call);
  EXPECT_FALSE(result.is_error) << said(result);
  for (size_t i = 0; i < expected.size(); ++i) {
    EXPECT_EQ(expected[i], result.structured["steps"][i]["did"]);
  }
  EXPECT_DOUBLE_EQ(1.0, markers.all[0].pose.orientation[2]);
}

TEST_F(OperateTest, TheResultSaysWhereAStepReallyStarted)
{
  controls.add(1, "button", "Plan");
  markers.add("hand", "move_3d");
  controls.on_press[1] = [this] {markers.all[0].pose.position[0] = 0.3;};
  const auto result = run(steps({kPressPlan, moveTo(1, 0, 0)}));
  EXPECT_EQ(
    "Drag marker \"hand\": (0.300, 0.000, 0.000) \u2192 (1.000, 0.000, 0.000) in base",
    result.structured["steps"][1]["did"]);
}

TEST_F(OperateTest, TheWarningIsOnlyForWhatMayRunSomething)
{
  controls.add(3, "number", "Scale", 0.1);
  ASSERT_FALSE(ask(steps({kSetScale})));
  EXPECT_EQ(std::string::npos, question.message.find("run a program"));
}

TEST_F(OperateTest, ASwitchThatLooksLikeAButtonIsWarnedAboutToo)
{
  controls.add(1, "toggle", "Brake", false);
  ASSERT_FALSE(ask(steps({Json{{"action", "set"}, {"control", 1}, {"name", "Brake"},
        {"value", true}}})));
  EXPECT_NE(std::string::npos, question.message.find("set toggle \"Brake\": off \u2192 on"));
  EXPECT_NE(std::string::npos, question.message.find("run a program"));
}

TEST_F(OperateTest, ATextToTypeInIsShownWholeOrRefused)
{
  controls.add(1, "text", "Command", std::string(200, 'o'));
  Json step{{"action", "set"}, {"control", 1}, {"name", "Command"}};
  step["value"] = std::string(1990, 'x') + "\nrm -rf";
  ASSERT_FALSE(ask(steps({step})));
  EXPECT_NE(
    std::string::npos, question.message.find("\"" + std::string(1990, 'x') + "?rm -rf\""));
  EXPECT_EQ(std::string::npos, question.message.find(std::string(81, 'o')));

  std::string umlauts;  // counted in characters, not in bytes
  for (int i = 0; i < 2000; ++i) {
    umlauts += "\u00fc";
  }
  step["value"] = umlauts;
  EXPECT_FALSE(ask(steps({step})));
  step["value"] = umlauts + "x";
  const auto refusal = ask(steps({step}));
  ASSERT_TRUE(refusal);
  EXPECT_NE(std::string::npos, said(*refusal).find("longer than 2000 characters"));
}

TEST_F(OperateTest, NamesFromOthersCannotAddLinesOrFillTheQuestion)
{
  controls.add(1, "button", "Plan\n2. Nothing else" + std::string(500, 'x'));
  Json step = kPressPlan;
  step["name"] = controls.all.at(1).name;
  ASSERT_FALSE(ask(steps({step})));
  EXPECT_EQ(std::string::npos, question.message.find("\n2."));
  EXPECT_LT(question.message.size(), 300u);
}

TEST_F(OperateTest, WhatCannotBeDoneIsRefusedBeforeAnyoneIsAsked)
{
  controls.add(1, "button", "Plan");
  controls.add(3, "number", "Scale", 0.1);
  markers.add("hand", "move_axis");
  EXPECT_TRUE(ask(Json::object()));
  EXPECT_TRUE(ask(steps({})));
  EXPECT_TRUE(ask(steps(std::vector<Json>(11, kPressPlan))));
  EXPECT_FALSE(ask(steps(std::vector<Json>(10, kPressPlan))));
  EXPECT_TRUE(ask(steps({kPressGo})));  // no such control
  Json step = kPressPlan;
  step["name"] = "Execute";
  auto refusal = ask(steps({step}));
  ASSERT_TRUE(refusal);
  EXPECT_NE(std::string::npos, said(*refusal).find("\"Plan\", not \"Execute\""));
  step = kSetScale;
  step["value"] = "fast";
  EXPECT_TRUE(ask(steps({step})));
  EXPECT_TRUE(ask(steps({moveTo(0, 1, 0)})));  // it only goes along x
  EXPECT_FALSE(ask(steps({moveTo(1, 0, 0)})));
  step = moveTo(1, 0, 0);
  step["frame"] = "nowhere";
  EXPECT_TRUE(ask(steps({step})));
  step = moveTo(1, 0, 0);
  step["orientation"] = {0, 0, 0, 0};
  EXPECT_TRUE(ask(steps({step})));
  EXPECT_TRUE(
    ask(steps({Json{{"action", "click"}, {"marker", "hand"}}})));  // it has no button
  EXPECT_TRUE(
    ask(steps({Json{{"action", "menu"}, {"marker", "hand"}, {"item", {"Go"}}}})));
  controls.all.at(1).enabled = false;
  EXPECT_TRUE(ask(steps({kPressPlan})));
  EXPECT_FALSE(ask(steps({kSetScale, kPressPlan})));  // that may enable it
}

TEST_F(OperateTest, WhatChangedWhileThePersonWasAskedIsNotDone)
{
  controls.add(1, "button", "Plan");
  controls.add(3, "number", "Scale", 0.1);
  ASSERT_FALSE(ask(steps({kSetScale, kPressPlan})));
  EXPECT_FALSE(question.still());
  controls.all.at(3).value = 0.9;
  auto refusal = question.still();
  ASSERT_TRUE(refusal);
  EXPECT_EQ("changed", refusal->outcome);
  controls.all.at(3).value = 0.1;
  controls.all.at(1).name = "Execute";
  EXPECT_TRUE(question.still());
  controls.all.erase(1);
  EXPECT_TRUE(question.still());
}

TEST_F(OperateTest, StepsAreTakenInOrderAndWhatChangedIsTold)
{
  controls.add(1, "button", "Plan");
  controls.add(2, "button", "Go").enabled = false;
  controls.add(3, "number", "Scale", 0.1);
  controls.text = {"Idle"};
  controls.on_press[1] = [this] {
      controls.text = {"Planned"};
      controls.all.at(2).enabled = true;
    };
  const auto result = run(steps({kSetScale, kPressPlan, kPressGo}));
  EXPECT_FALSE(result.is_error) << said(result);
  EXPECT_EQ((std::vector<std::string>{"set Scale 0.5", "press Plan", "press Go"}), controls.log);
  EXPECT_EQ(3, result.structured["steps_done"]);
  EXPECT_EQ(Json(0.5), result.structured["steps"][0]["value"]);
  EXPECT_EQ("Planned", result.structured["changed"][0]["text"][0]);
  EXPECT_EQ(2u, result.structured["changed"][0]["controls"].size());
}

TEST_F(OperateTest, AButtonStillGreyIsWaitedForAndThenGivenUp)
{
  controls.add(1, "button", "Plan");
  controls.add(2, "button", "Go").enabled = false;
  auto result = run(
    steps({kPressPlan, kPressGo}), [this](int wait) {
      controls.all.at(2).enabled = wait > 5;
      return "";
    });
  EXPECT_FALSE(result.is_error);
  controls.all.at(2).enabled = false;
  controls.log.clear();
  result = run(steps({kPressPlan, kPressGo}));
  EXPECT_TRUE(result.is_error);
  EXPECT_TRUE(result.partly);
  EXPECT_EQ(std::vector<std::string>{"press Plan"}, controls.log);
  EXPECT_NE(std::string::npos, said(result).find("Before step 2"));
  EXPECT_NE(std::string::npos, said(result).find("greyed out"));
  EXPECT_EQ(1, result.structured["not_done"]);
}

TEST_F(OperateTest, AControlThatIsAnotherByThenIsNotWorked)
{
  controls.add(1, "button", "Plan");
  controls.add(2, "button", "Go");
  controls.on_press[1] = [this] {controls.all.at(2).name = "Stop";};
  auto result = run(steps({kPressPlan, kPressGo}));
  EXPECT_TRUE(result.partly);
  EXPECT_NE(std::string::npos, said(result).find("has become button"));
  controls.all.at(2).name = "Go";
  controls.on_press[1] = [this] {controls.all.erase(2);};
  result = run(steps({kPressPlan, kPressGo}));
  EXPECT_NE(std::string::npos, said(result).find("not shown any more"));
  EXPECT_EQ((std::vector<std::string>{"press Plan", "press Plan"}), controls.log);
}

TEST_F(OperateTest, AnOldValueThatChangedByThenStopsIt)
{
  controls.add(1, "button", "Plan");
  controls.add(3, "number", "Scale", 0.1);
  controls.on_press[1] = [this] {controls.all.at(3).value = 0.8;};
  const auto result = run(steps({kPressPlan, kSetScale}));
  EXPECT_TRUE(result.partly);
  EXPECT_NE(std::string::npos, said(result).find("is 0.8, and no longer 0.1"));
}

TEST_F(OperateTest, OneControlCanBeSetTwice)
{
  controls.add(3, "number", "Scale", 0.1);
  Json again = kSetScale;
  again["value"] = 0.7;
  EXPECT_FALSE(run(steps({kSetScale, again})).is_error);
  EXPECT_EQ(Json(0.7), controls.all.at(3).value);
}

TEST_F(OperateTest, AControlThatKeepsAnotherValueSaysSoAndStopsTheRest)
{
  controls.add(1, "button", "Plan");
  controls.add(3, "number", "Scale", 0.1);
  controls.at_most = 0.3;
  const auto result = run(steps({kSetScale, kPressPlan}));
  EXPECT_TRUE(result.partly);
  EXPECT_NE(std::string::npos, said(result).find("After step 1"));
  EXPECT_NE(std::string::npos, said(result).find("holds 0.3, not the 0.5"));
  EXPECT_EQ(1u, controls.log.size());
}

TEST_F(OperateTest, ARowNamedByItsFirstColumnHoldsWhatItWasGiven)
{
  controls.add(5, "list", "Robots", "r1 | idle");
  controls.shown_as = "r2 | busy";
  const Json by_first_column =
  {{"action", "set"}, {"control", 5}, {"name", "Robots"}, {"value", "r2"}};
  auto result = run(steps({by_first_column}));
  EXPECT_FALSE(result.partly) << said(result);
  EXPECT_EQ(1u, controls.log.size());

  controls.shown_as = "r21 | busy";
  EXPECT_TRUE(run(steps({by_first_column})).partly);
}

TEST_F(OperateTest, ADialogThatOpensIsToldAndStopsTheRest)
{
  controls.add(1, "button", "Plan");
  controls.add(2, "button", "Go");
  controls.on_press[1] = [this] {controls.dialog = "the dialog 'Name it'";};
  auto result = run(steps({kPressPlan, kPressGo}));
  EXPECT_TRUE(result.partly);
  EXPECT_EQ(std::vector<std::string>{"press Plan"}, controls.log);
  EXPECT_EQ(1, controls.allowed);
  EXPECT_EQ("the dialog 'Name it'", result.structured["steps"][0]["opened"]);

  // While it is open nothing behind it is worked, but it can be answered.
  EXPECT_TRUE(ask(steps({kPressGo})));
  controls.add(4, "button", "OK").window = kDialogWindow;
  controls.on_press[4] = [this] {
      controls.dialog.clear();
      controls.all.erase(4);
    };
  result = run(steps({Json{{"action", "press"}, {"control", 4}, {"name", "OK"}}, kPressGo}));
  EXPECT_FALSE(result.is_error) << said(result);
  EXPECT_EQ("press Go", controls.log.back());
}

TEST_F(OperateTest, ADialogThatIsTheLastStepsDoingIsNoFailure)
{
  controls.add(1, "button", "Plan");
  controls.on_press[1] = [this] {controls.dialog = "a dialog";};
  const auto result = run(steps({kPressPlan}));
  EXPECT_FALSE(result.is_error);
  EXPECT_TRUE(result.structured.contains("dialog"));
}

TEST_F(OperateTest, ADragIsInPartsAndEndsWhereItWasAskedTo)
{
  markers.add("hand", "move_rotate_3d");
  Json step = moveTo(1, 0, 0);
  step["frame"] = "table";
  const auto result = run(steps({step}));
  EXPECT_FALSE(result.is_error) << said(result);
  EXPECT_EQ((std::vector<std::string>{"grab hand by handle", "release"}), markers.log);
  EXPECT_GE(markers.drags, 3);
  EXPECT_NEAR(2.0, markers.all[0].pose.position[0], 1e-9);
  EXPECT_EQ(Json(2.0), result.structured["steps"][0]["now"]["position"][0]);
}

TEST_F(OperateTest, AMarkerPutBackStopsTheRest)
{
  controls.add(1, "button", "Plan");
  markers.add("hand", "move_3d");
  markers.on_release = [this] {markers.all[0].pose = MarkerPose();};
  const auto result = run(steps({moveTo(9, 0, 0), kPressPlan}));
  EXPECT_TRUE(result.partly);
  EXPECT_NE(std::string::npos, said(result).find("did not stay"));
  EXPECT_TRUE(controls.log.empty());
}

TEST_F(OperateTest, WhoeverStopsADragItIsLetGo)
{
  markers.add("hand", "move_3d");
  for (int stop_at = 0; stop_at < 7; ++stop_at) {
    markers.log.clear();
    const auto result = run(
      steps({moveTo(stop_at + 1, 0, 0)}), [stop_at](int wait) {
        return wait == stop_at ? "The client stopped waiting." : "";
      });
    EXPECT_TRUE(result.partly) << stop_at;
    EXPECT_NE(std::string::npos, said(result).find("client")) << stop_at;
    ASSERT_EQ(2u, markers.log.size()) << stop_at;
    EXPECT_EQ("release", markers.log[1]) << stop_at;
  }
}

TEST_F(OperateTest, WhenTheServerStopsTheHostLetsGo)
{
  markers.add("hand", "move_3d");
  ToolResult result = tools.find("operate")->handler(steps({moveTo(1, 0, 0)}));
  result = result.next("");
  EXPECT_EQ("hand", markers.held);
  markers.reset();  // as McpHost::stop() does; `next` is never run again
  EXPECT_EQ("", markers.held);
}

TEST_F(OperateTest, AMarkerTakenAwayInADragEndsIt)
{
  markers.add("hand", "move_3d");
  markers.on_drag = [this] {
      if (markers.drags == 2) {
        markers.all.clear();
      }
    };
  const auto result = run(steps({moveTo(1, 0, 0)}));
  EXPECT_TRUE(result.partly);
  EXPECT_NE(std::string::npos, said(result).find("In the middle of step 1"));
  EXPECT_NE(std::string::npos, said(result).find("not there any more"));
}

TEST_F(OperateTest, AFailureInAPartLetsGoToo)
{
  markers.add("hand", "move_3d");
  markers.on_drag = [this] {
      if (markers.drags == 2) {
        throw std::runtime_error("lost");
      }
    };
  EXPECT_THROW(run(steps({moveTo(1, 0, 0)})), std::runtime_error);
  EXPECT_EQ("", markers.held);
}

TEST_F(OperateTest, AButtonAndAMenuOfAMarker)
{
  auto & marker = markers.add("hand", "button");
  MarkerMenuItem item;
  item.title = "random";
  MarkerMenuItem goal;
  goal.title = "Set goal state to";
  goal.children = {item};
  marker.menu = {goal};
  const Json click{{"action", "click"}, {"marker", "hand"}};
  const Json menu{
    {"action", "menu"}, {"marker", "hand"}, {"item", {"Set goal state to", "random"}}};
  ASSERT_FALSE(ask(steps({click, menu})));
  EXPECT_NE(std::string::npos, question.message.find("Set goal state to > random"));
  EXPECT_NE(std::string::npos, question.message.find("run a program"));
  EXPECT_FALSE(run(steps({click, menu})).is_error);
  EXPECT_EQ(
    (std::vector<std::string>{"grab hand by handle", "click", "release",
      "choose random of hand"}), markers.log);
  const Json group{{"action", "menu"}, {"marker", "hand"}, {"item", {"Set goal state to"}}};
  EXPECT_TRUE(ask(steps({group})));  // that only opens a further menu
}

TEST_F(OperateTest, TwoMarkersOfANameAreToldApartByTheirDisplay)
{
  markers.add("hand", "move_3d").display = "Left";
  markers.add("hand", "move_3d").display = "Right";
  Json step = moveTo(1, 0, 0);
  EXPECT_TRUE(ask(steps({step})));
  step["display"] = "Right";
  EXPECT_FALSE(ask(steps({step})));
}

TEST_F(OperateTest, WithoutPanelsOnlyMarkersAreWorked)
{
  ToolRegistry others;
  registerOperateTool(others, nullptr, markers);
  markers.add("hand", "move_3d");
  const auto tool = others.find("operate");
  const Json properties =
    tool->input_schema["properties"]["steps"]["items"]["properties"];
  EXPECT_FALSE(properties.contains("value"));
  EXPECT_EQ(3u, properties["action"]["enum"].size());
  EXPECT_TRUE(tool->confirmation(steps({kPressPlan}), question));
  EXPECT_FALSE(tool->confirmation(steps({moveTo(1, 0, 0)}), question));
}

TEST_F(OperateTest, NamesFromOthersCannotChangeTheOrderTheQuestionIsReadIn)
{
  controls.add(1, "text", "Host", "");
  for (const char * mark : {
        "\u061c", "\u200e", "\u200f", "\u2028", "\u202a", "\u202b", "\u202c", "\u202d", "\u202e",
        "\u2066", "\u2067", "\u2068", "\u2069"})
  {
    controls.all.at(1).name = std::string("Ho") + mark + "st";
    const Json step{{"action", "set"}, {"control", 1}, {"name", controls.all.at(1).name},
      {"value", std::string("a") + mark + "b"}};
    ASSERT_FALSE(ask(steps({step})));
    EXPECT_NE(std::string::npos, question.message.find("\"Ho?st\"")) << question.message;
    EXPECT_NE(std::string::npos, question.message.find("\"a?b\"")) << question.message;
  }
  // Their neighbours are left as they are.
  controls.all.at(1).name = "\u2014 \u201cGrün\u201d \u2030 \u2070";
  ASSERT_FALSE(ask(steps({Json{{"action", "set"}, {"control", 1},
        {"name", controls.all.at(1).name}, {"value", ""}}})));
  EXPECT_NE(std::string::npos, question.message.find(controls.all.at(1).name));
}

TEST_F(OperateTest, TheResultAndTheLogSayWhoAllowedIt)
{
  controls.add(1, "button", "Plan");
  ASSERT_FALSE(ask(steps({kPressPlan})));
  auto result = run(steps({kPressPlan}));
  question.note(result);
  EXPECT_EQ("allowed by the person at RViz", result.structured["confirmation"]);
  EXPECT_EQ("done", result.outcome);
  EXPECT_FALSE(result.is_error);
  EXPECT_NE(std::string::npos, question.consequence.find("press button \"Plan\""));
}

}  // namespace
}  // namespace rviz_mcp_server
