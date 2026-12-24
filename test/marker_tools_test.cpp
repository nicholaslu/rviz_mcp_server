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

#include <array>
#include <cmath>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "rviz_mcp_server/markers.hpp"

namespace rviz_mcp_server
{
namespace
{

MarkerControl control(
  const std::string & mode, std::array<double, 3> axis = {{1.0, 0.0, 0.0}}, bool turns = true)
{
  MarkerControl made;
  made.name = mode;
  made.mode = mode;
  made.axis = axis;
  made.turns = turns;
  return made;
}

MarkerInfo with(std::vector<MarkerControl> controls)
{
  MarkerInfo marker;
  marker.name = "it";
  marker.controls = std::move(controls);
  return marker;
}

MarkerPose at(double x, double y, double z, double yaw = 0.0, double roll = 0.0)
{
  MarkerPose pose;
  pose.position = {{x, y, z}};
  pose.orientation = {{
    std::sin(roll / 2) * std::cos(yaw / 2), std::sin(roll / 2) * std::sin(yaw / 2),
    std::cos(roll / 2) * std::sin(yaw / 2), std::cos(roll / 2) * std::cos(yaw / 2)}};
  return pose;
}

const std::array<double, 3> kUp{{0.0, 0.0, 1.0}};
const std::array<double, 3> kSide{{0.0, 1.0, 0.0}};

TEST(WhyNotMoveTest, AnAxisGoesOneWay)
{
  const auto marker = with({control("move_axis")});
  EXPECT_EQ("", whyNotMove(marker, at(2, 0, 0)));
  EXPECT_NE("", whyNotMove(marker, at(2, 1, 0)));
  EXPECT_NE("", whyNotMove(marker, at(2, 0, 0, 1.0)));
}

TEST(WhyNotMoveTest, APlaneIsSquareToItsAxis)
{
  const auto marker = with({control("move_plane", kUp)});
  EXPECT_EQ("", whyNotMove(marker, at(2, -1, 0)));
  EXPECT_NE("", whyNotMove(marker, at(2, -1, 0.1)));
}

TEST(WhyNotMoveTest, WhatAWheeledRobotsMarkerDoes)
{
  const auto marker = with({control("move_rotate", kUp)});
  EXPECT_EQ("", whyNotMove(marker, at(2, -1, 0, 3.0)));
  EXPECT_NE("", whyNotMove(marker, at(0, 0, 0, 0.0, 0.5)));
  EXPECT_NE("", whyNotMove(marker, at(0, 0, 1)));
}

TEST(WhyNotMoveTest, TurningAndGoingAheadReachesThePlaneIfTheAxisTurnsToo)
{
  EXPECT_EQ(
    "", whyNotMove(with({control("move_axis"), control("rotate_axis", kUp)}), at(1, 2, 0, 1.0)));
  const auto fixed = with({control("move_axis", {{1, 0, 0}}, false), control("rotate_axis", kUp)});
  EXPECT_NE("", whyNotMove(fixed, at(1, 2, 0, 1.0)));
  EXPECT_EQ("", whyNotMove(fixed, at(1, 0, 0, 1.0)));
}

TEST(WhyNotMoveTest, TwoAxesOfTurningComeToAnyOrientation)
{
  const auto marker = with({control("rotate_axis", kUp), control("rotate_axis", kSide)});
  EXPECT_EQ("", whyNotMove(marker, at(0, 0, 0, 1.0, 2.0)));
  EXPECT_NE("", whyNotMove(marker, at(1, 0, 0)));
}

TEST(WhyNotMoveTest, SixAxesOrOneFreeControlReachEverywhere)
{
  EXPECT_EQ("", whyNotMove(with({control("move_rotate_3d")}), at(1, 2, 3, 1.0, 2.0)));
  auto facing = control("move_plane");
  facing.faces_view = true;
  EXPECT_EQ("", whyNotMove(with({facing}), at(1, 2, 3)));
  EXPECT_NE("", whyNotMove(with({control("button"), control("menu")}), at(1, 2, 3)));
}

TEST(MarkerPoseTest, PosesBetweenGoEvenlyFromOneToTheOther)
{
  const auto from = at(0, 0, 0, 0.5);
  const auto to = at(2, 0, 0, 1.5);
  const auto half = poseBetween(from, to, 0.5);
  EXPECT_NEAR(1.0, distanceBetween(from, half), 1e-9);
  EXPECT_NEAR(0.5, angleBetween(from, half), 1e-9);
  EXPECT_NEAR(0.0, angleBetween(at(0, 0, 0, 1.0), half), 1e-9);
  EXPECT_NEAR(0.0, angleBetween(to, poseBetween(from, to, 1.0)), 1e-9);
  // The same orientation written the other way is no turn.
  auto other = to;
  for (auto & each : other.orientation) {
    each = -each;
  }
  EXPECT_NEAR(0.0, angleBetween(to, other), 1e-9);
}

/// Markers there are, and nothing that works them.
class SomeMarkers : public Markers
{
public:
  std::vector<MarkerInfo> list() override {return all;}
  bool transform(
    const std::string &, const std::string &, MarkerPose *, std::string *) override
  {
    return true;
  }
  bool grab(const MarkerInfo &, const std::string &) override {return false;}
  bool drag(const MarkerPose &) override {return false;}
  void release() override {}
  bool click() override {return false;}
  bool choose(const MarkerInfo &, const std::vector<std::string> &) override {return false;}
  std::function<void()> showTargets(
    const std::vector<std::pair<std::string, MarkerPose>> &) override
  {
    return [] {};
  }
  void reset() override {}

  std::vector<MarkerInfo> all;
};

class ListMarkersTest : public ::testing::Test
{
protected:
  ListMarkersTest() {registerMarkerTools(tools, markers);}

  Json list(const Json & arguments = Json::object())
  {
    return tools.find("list_interactive_markers")->handler(arguments).structured;
  }

  SomeMarkers markers;
  ToolRegistry tools;
};

TEST_F(ListMarkersTest, GivesWhatAMarkerIsAndDoes)
{
  auto marker = with({control("move_axis", {{0.123456, 0.0, 0.992349}})});
  marker.frame = "base";
  marker.display = "Arms/Left";
  marker.description = "Left hand";
  marker.pose.position = {{0.1234567891, 0.0, -0.0}};
  MarkerMenuItem more;
  more.title = "More";
  more.children = {MarkerMenuItem{"Home", false, false, {}},
    MarkerMenuItem{"Show", true, true, {}}};
  marker.menu = {MarkerMenuItem{"Go", false, false, {}}, more};
  markers.all = {marker};
  const Json entry = list()["markers"][0];
  EXPECT_EQ("it", entry["marker"]);
  EXPECT_EQ("base", entry["frame"]);
  EXPECT_EQ("Arms/Left", entry["display"]);
  EXPECT_EQ("Left hand", entry["description"]);
  EXPECT_EQ("[0.123457,0.0,0.0]", entry["position"].dump());
  EXPECT_EQ("[0.123,0.0,0.992]", entry["controls"][0]["axis"].dump());
  EXPECT_EQ("Go", entry["menu"][0]);
  EXPECT_EQ("Home", entry["menu"][1]["items"][0]);
  EXPECT_EQ(true, entry["menu"][1]["items"][1]["checked"]);
}

TEST_F(ListMarkersTest, WithManyOnlyTheOneNamedIsGivenInFull)
{
  for (int i = 0; i < 8; ++i) {
    markers.all.push_back(with({control("button")}));
    markers.all.back().name = "marker " + std::to_string(i);
  }
  const Json all = list();
  EXPECT_EQ(8, all["total"]);
  EXPECT_FALSE(all["markers"][0].contains("controls"));
  EXPECT_TRUE(all.contains("note"));
  const Json one = list(Json{{"marker", "marker 3"}});
  EXPECT_EQ(1, one["total"]);
  EXPECT_TRUE(one["markers"][0].contains("controls"));
}

}  // namespace
}  // namespace rviz_mcp_server
