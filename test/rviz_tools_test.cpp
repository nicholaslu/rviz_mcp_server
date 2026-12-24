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
#include <memory>
#include <string>

#include <QGuiApplication>  // NOLINT: cpplint cannot handle the include order here
#include <QCoreApplication>  // NOLINT: cpplint cannot handle the include order here
#include <QColor>  // NOLINT
#include <QIcon>  // NOLINT: cpplint cannot handle the include order here
#include <QImage>  // NOLINT: cpplint cannot handle the include order here
#include <QPixmap>  // NOLINT: cpplint cannot handle the include order here

#include "rviz_common/display.hpp"
#include "rviz_common/display_group.hpp"
#include "rviz_common/properties/bool_property.hpp"
#include "rviz_common/properties/color_property.hpp"
#include "rviz_common/properties/float_property.hpp"
#include "rviz_common/properties/int_property.hpp"
#include "rviz_common/properties/property.hpp"
#include "rviz_common/properties/status_property.hpp"
#include "rviz_common/properties/string_property.hpp"
#include "rviz_mcp_server/rviz_tools.hpp"
#include "rviz_mcp_server/view_capture.hpp"

namespace rviz_mcp_server
{
namespace
{

namespace properties = rviz_common::properties;

/// Properties paint icons, so there has to be an application; the offscreen
/// platform gives one without a window system. QGuiApplication, not
/// QApplication: where RViz is built without widgets there is no QtWidgets.
class QtEnvironment : public ::testing::Environment
{
public:
  void SetUp() override
  {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    static int argc = 1;
    static char name[] = "rviz_tools_test";
    static char * argv[] = {name, nullptr};
    application_ = std::make_unique<QGuiApplication>(argc, argv);
  }

  void TearDown() override {application_.reset();}

private:
  std::unique_ptr<QGuiApplication> application_;
};

const auto * const kEnvironment = ::testing::AddGlobalTestEnvironment(new QtEnvironment);

TEST(PropertyJsonTest, ReadsEachKindOfValue)
{
  properties::Property root("Root", QVariant(), "A heading.");
  new properties::BoolProperty("Visible", true, "Whether to draw it.", &root);
  new properties::FloatProperty("Alpha", 0.5f, "Opacity.", &root);
  new properties::IntProperty("Size", 7, "Size.", &root);
  new properties::StringProperty("Topic", "/scan", "Where.", &root);
  new properties::ColorProperty("Color", QColor(10, 20, 30), "Colour.", &root);
  auto * locked = new properties::StringProperty("Locked", "x", "", &root);
  locked->setReadOnly(true);

  const Json json = propertyJson(&root);
  EXPECT_EQ("Root", json["name"]);
  EXPECT_EQ("group", json["type"]);
  EXPECT_FALSE(json.contains("value"));
  EXPECT_EQ("A heading.", json["description"]);

  const Json & children = json["children"];
  ASSERT_EQ(6u, children.size());
  EXPECT_EQ("bool", children[0]["type"]);
  EXPECT_EQ(true, children[0]["value"]);
  EXPECT_EQ("float", children[1]["type"]);
  EXPECT_DOUBLE_EQ(0.5, children[1]["value"].get<double>());
  EXPECT_EQ("int", children[2]["type"]);
  EXPECT_EQ(7, children[2]["value"]);
  EXPECT_EQ("string", children[3]["type"]);
  EXPECT_EQ("/scan", children[3]["value"]);
  EXPECT_EQ("color", children[4]["type"]);
  EXPECT_EQ("10; 20; 30", children[4]["value"]);  // the way RViz writes a colour
  EXPECT_TRUE(children[5]["read_only"]);
  EXPECT_FALSE(children[0].contains("read_only"));
}

TEST(PropertyJsonTest, StopsAtTheDepthItWasGiven)
{
  properties::Property root("A");
  auto * b = new properties::Property("B", QVariant(), "", &root);
  new properties::Property("C", QVariant(), "", b);

  const Json json = propertyJson(&root, 1);
  EXPECT_TRUE(json["children"][0].contains("name"));
  EXPECT_FALSE(json["children"][0].contains("children"));
}

TEST(StatusJsonTest, ReportsTheWorstLevelAndEachMessage)
{
  rviz_common::Display display;
  display.setName("Scan");
  EXPECT_EQ("ok", statusJson(&display)["level"]);

  display.setStatus(properties::StatusProperty::Ok, "Topic", "OK");
  display.setStatus(
    properties::StatusProperty::Error, "Transform", "No transform from [laser] to [map]");
  // A status is applied from the event loop, so that any thread may set one.
  QCoreApplication::processEvents();

  const Json status = statusJson(&display);
  EXPECT_EQ("error", status["level"]);
  ASSERT_EQ(2u, status["messages"].size());
  EXPECT_EQ("Topic", status["messages"][0]["name"]);
  EXPECT_EQ("ok", status["messages"][0]["level"]);
  EXPECT_EQ("Transform", status["messages"][1]["name"]);
  EXPECT_EQ("error", status["messages"][1]["level"]);
  EXPECT_EQ("No transform from [laser] to [map]", status["messages"][1]["text"]);
}

TEST(StatusJsonTest, ADisplaysTreeLeavesTheStatusToStatusJson)
{
  rviz_common::Display display;
  display.setName("Scan");
  display.setStatus(properties::StatusProperty::Warn, "Topic", "No messages received");
  QCoreApplication::processEvents();

  const Json json = propertyJson(&display);
  EXPECT_EQ("warning", statusJson(&display)["level"]);
  EXPECT_FALSE(json.contains("children"));  // nothing but the status, which is not repeated
}

TEST(CollectDisplaysTest, GivesEachDisplayItsPathThroughItsGroups)
{
  rviz_common::DisplayGroup root;
  auto * grid = new rviz_common::Display();
  grid->setName("Grid");
  root.addDisplay(grid);

  auto * group = new rviz_common::DisplayGroup();
  group->setName("Sensors");
  root.addDisplay(group);
  auto * scan = new rviz_common::Display();
  scan->setName("Scan");
  group->addDisplay(scan);

  const auto entries = collectDisplays(&root);
  ASSERT_EQ(3u, entries.size());
  EXPECT_EQ("Grid", entries[0].path);
  EXPECT_EQ(grid, entries[0].display);
  EXPECT_EQ("Sensors", entries[1].path);
  EXPECT_EQ("Sensors/Scan", entries[2].path);
  EXPECT_EQ(scan, entries[2].display);
}

TEST(ViewCaptureTest, ReadsTheSizeFromAPngHeader)
{
  // The 8-byte signature, then IHDR: length 13, "IHDR", width 1640, height 1474.
  std::string png("\x89PNG\r\n\x1a\n", 8);
  png += std::string("\x00\x00\x00\x0d", 4) + "IHDR";
  png += std::string("\x00\x00\x06\x68", 4) + std::string("\x00\x00\x05\xc2", 4);
  int width = 0;
  int height = 0;
  ASSERT_TRUE(pngSize(png, &width, &height));
  EXPECT_EQ(1640, width);
  EXPECT_EQ(1474, height);
}

TEST(ViewCaptureTest, RefusesWhatIsNotAPng)
{
  int width = 0;
  int height = 0;
  EXPECT_FALSE(pngSize("", &width, &height));
  const std::string gif = "GIF89a, and long enough to pass a check on the length";
  EXPECT_FALSE(pngSize(gif, &width, &height));
  std::string truncated("\x89PNG\r\n\x1a\n", 8);
  EXPECT_FALSE(pngSize(truncated, &width, &height));
  // A header that says the image is empty is not an image.
  std::string empty = truncated + std::string("\x00\x00\x00\x0d", 4) + "IHDR" +
    std::string(8, '\0');
  EXPECT_FALSE(pngSize(empty, &width, &height));
}

TEST(PropertyValuesTest, GivesValuesByNameWithoutTheirTypes)
{
  properties::Property object("Point 3");
  new properties::FloatProperty("Intensity", 0.5f, "", &object);
  auto * held = new properties::Property("Position", QVariant(), "", &object);
  new properties::IntProperty("x", 4, "", held);

  EXPECT_EQ(
    (Json{{"Intensity", 0.5}, {"Position", Json{{"x", 4}}}}), propertyValues(&object));
}

Json statusOf(std::initializer_list<std::array<const char *, 3>> entries)
{
  Json messages = Json::array();
  for (const auto & entry : entries) {
    messages.push_back(Json{{"name", entry[0]}, {"level", entry[1]}, {"text", entry[2]}});
  }
  return Json{{"level", "ok"}, {"messages", messages}};
}

TEST(NoPictureTest, SaysWhyAnImageWindowHasNothingToShow)
{
  const std::string image = "rviz_default_plugins/Image";
  const std::string camera = "rviz_default_plugins/Camera";
  const Json got = statusOf({{"Topic", "ok", "12 messages received at 10.0 hz."}});

  EXPECT_FALSE(noPictureReason("I", image, true, got));
  EXPECT_NE(std::string::npos, noPictureReason("I", image, false, got)->find("not enabled"));

  for (const Json & nothing : {statusOf({}), statusOf({{"Topic", "ok", "OK"}}),
      statusOf({{"Topic", "ok", "0 messages received"}})})
  {
    const auto reason = noPictureReason("I", image, true, nothing);
    ASSERT_TRUE(reason) << nothing.dump();
    EXPECT_NE(std::string::npos, reason->find("no image yet"));
  }

  const Json uncalibrated = statusOf(
    {{"Topic", "ok", "3 messages received"},
      {"Camera Info", "warning", "No CameraInfo received."}});
  EXPECT_NE(
    std::string::npos,
    noPictureReason("C", camera, true, uncalibrated)->find("No CameraInfo received."));
  EXPECT_FALSE(noPictureReason("I", image, true, uncalibrated));

  // Of a window of another kind nothing is known, so it is taken as it is.
  EXPECT_FALSE(noPictureReason("O", "other/Window", true, statusOf({})));
}

TEST(ToolTextTest, ListingDisplaysSaysWhatNoMessagesDoNotProve)
{
  ToolRegistry registry;
  registerRvizTools(registry, nullptr);  // nothing is read until a tool is called
  const std::string text = registry.find("list_displays")->description;
  for (const char * said : {"0 messages", "nor that nothing is publishing", "frame_id",
      "list_tf_frames"})
  {
    EXPECT_NE(std::string::npos, text.find(said)) << said << " in " << text;
  }
}

TEST(PanelIconTest, TheIconDrawsSomething)
{
  // RViz shows this beside the panel's name; an icon Qt cannot draw would fall
  // back to the default one without a word.
  const QIcon icon(RVIZ_MCP_ICON_PATH);
  ASSERT_FALSE(icon.isNull());
  const QImage image = icon.pixmap(48, 48).toImage();
  ASSERT_FALSE(image.isNull());
  int drawn = 0;
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      drawn += qAlpha(image.pixel(x, y)) > 0;
    }
  }
  EXPECT_GT(drawn, 100);
  EXPECT_LT(drawn, 48 * 48);  // strokes on a clear ground, not a filled square
}

}  // namespace
}  // namespace rviz_mcp_server
