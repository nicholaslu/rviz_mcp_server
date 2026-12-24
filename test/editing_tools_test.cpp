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

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <QColor>  // NOLINT: cpplint cannot handle the include order here
#include <QCoreApplication>  // NOLINT: cpplint cannot handle the include order here
#ifdef RVIZ_NO_QT_WIDGETS
#include <QGuiApplication>  // NOLINT: cpplint cannot handle the include order here
using TestApplication = QGuiApplication;
#else
#include <QApplication>  // NOLINT: cpplint cannot handle the include order here
using TestApplication = QApplication;
#endif
#include <QPointer>  // NOLINT: cpplint cannot handle the include order here

#include "rviz_common/display.hpp"
#include "rviz_common/display_group.hpp"
#include "rviz_common/properties/color_property.hpp"
#include "rviz_common/properties/enum_property.hpp"
#include "rviz_common/properties/float_property.hpp"
#include "rviz_common/properties/int_property.hpp"
#include "rviz_common/properties/property.hpp"
#include "rviz_common/properties/string_property.hpp"
#include "rviz_common/properties/vector_property.hpp"
#ifdef RVIZ_STATIC_PLUGINS_ONLY
#include "rviz_default_plugins/default_static_plugins.hpp"
#endif
#include "rviz_default_plugins/displays/pointcloud/get_transport_from_topic.hpp"

#include "rviz_mcp_server/editing_tools.hpp"
#include "rviz_mcp_server/endpoint.hpp"
#include "rviz_mcp_server/rviz_tools.hpp"

namespace rviz_mcp_server
{
namespace
{

namespace properties = rviz_common::properties;

class QtEnvironment : public ::testing::Environment
{
public:
  void SetUp() override
  {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    static int argc = 1;
    static char name[] = "editing_tools_test";
    static char * argv[] = {name, nullptr};
    application_ = std::make_unique<TestApplication>(argc, argv);
  }

  void TearDown() override {application_.reset();}

private:
  std::unique_ptr<TestApplication> application_;
};

const auto * const kEnvironment = ::testing::AddGlobalTestEnvironment(new QtEnvironment);

/// A display with one property of each kind the tools set.
class FakeDisplay : public rviz_common::Display
{
public:
  FakeDisplay()
  {
    // Enabling a display moves its scene node, and there is no renderer here.
    QObject::disconnect(this, SIGNAL(changed()), this, SLOT(onEnableChanged()));
    topic = new properties::StringProperty("Topic", "", "Where it listens.", this);
    depth = new properties::IntProperty("Depth", 5, "", topic);
    color = new properties::ColorProperty("Color", QColor(1, 2, 3), "What it draws in.", this);
    alpha = new properties::FloatProperty("Alpha", 1.0f, "", this);
    alpha->setMin(0.0f);
    alpha->setMax(1.0f);
    style = new properties::EnumProperty("Style", "Points", "", this);
    style->addOption("Points");
    style->addOption("Boxes");
    offset = new properties::VectorProperty("Offset", Ogre::Vector3::ZERO, "", this);
    locked = new properties::StringProperty("Locked", "no", "", this);
    locked->setReadOnly(true);
    heading = new properties::Property("Heading", QVariant(), "", this);
  }

  properties::StringProperty * topic;
  properties::IntProperty * depth;
  properties::ColorProperty * color;
  properties::FloatProperty * alpha;
  properties::EnumProperty * style;
  properties::VectorProperty * offset;
  properties::StringProperty * locked;
  properties::Property * heading;

  void initialize(rviz_common::DisplayContext *) override {}
  void setTopic(const QString & name, const QString &) override {topic->setString(name);}
  void onEnableChanged() override {running = isEnabled(); ++switched;}

  int switched = 0;
  bool running = false;
};

/// A display with no setting for a topic.
class PlainDisplay : public rviz_common::Display
{
public:
  PlainDisplay()
  {
    QObject::disconnect(this, SIGNAL(changed()), this, SLOT(onEnableChanged()));
  }
  void initialize(rviz_common::DisplayContext *) override {}
};

/// As DepthCloud, whose setTopic() does nothing with what RViz gives it.
class DepthDisplay : public PlainDisplay
{
public:
  DepthDisplay()
  {
    depth = new properties::StringProperty("Depth Map Topic", "", "", this);
  }
  properties::StringProperty * depth;
};

/// The root group of a running RViz is enabled; a display under a disabled
/// group does not count as enabled.
class FakeRoot : public rviz_common::DisplayGroup
{
public:
  FakeRoot()
  {
    QObject::disconnect(this, SIGNAL(changed()), this, SLOT(onEnableChanged()));
    setValue(true);
  }
  void initialize(rviz_common::DisplayContext *) override {}
};

class FakeGroup : public FakeRoot
{
public:
  rviz_common::Display * createDisplay(const QString & class_id) override
  {
    rviz_common::Display * child = class_id == "rviz_common/Group" ?
      static_cast<rviz_common::Display *>(new FakeGroup()) : new FakeDisplay();
    child->setClassId(class_id);
    return child;
  }
};

class FakeScene : public Scene
{
public:
  FakeScene()
  {
    orbit = makeView("test/Orbit");
    view_class = "test/Orbit";
    putTool("Move Camera", "test/MoveCamera");
    putTool("2D Goal Pose", "test/SetGoal");
  }

  std::unique_ptr<properties::Property> makeView(const std::string & class_id)
  {
    auto view = std::make_unique<properties::Property>(QString::fromStdString(class_id));
    new properties::FloatProperty("Distance", 10.0f, "", view.get());
    return view;
  }

  rviz_common::DisplayGroup * root() override {return &group;}
  std::string dialog;
  std::string openDialog() override {return dialog;}
  std::vector<DisplayClass> displayClasses() override
  {
    std::vector<DisplayClass> classes{
      {"test/Fake", "A fake.", {"test/msg/Cloud"}}, {"test/Broken", "Fails.", {}},
      {"test/Camera", "", {"test/msg/Image"}}, {"test/Image", "", {"test/msg/Image"}},
      {"test/Listens", "", {"test/msg/Tree"}}, {"test/Plain", "", {}},
      {"test/Depth", "", {"test/msg/Depth"}}, {"rviz_common/Group", "", {}}};
    classes.insert(classes.end(), more_classes.begin(), more_classes.end());
    return classes;
  }
  std::map<std::string, std::vector<std::string>> topics() override
  {
    std::map<std::string, std::vector<std::string>> found{
      {"/cloud", {"test/msg/Cloud"}}, {"/image", {"test/msg/Image"}},
      {"/tree", {"test/msg/Tree"}}, {"/depth", {"test/msg/Depth"}},
      {"/odd", {"test/msg/Odd"}}};
    found.insert(more_topics.begin(), more_topics.end());
    return found;
  }
  std::vector<DisplayClass> more_classes;
  std::map<std::string, std::vector<std::string>> more_topics;
  rviz_common::Display * makeDisplay(const std::string & class_id, std::string * error) override
  {
    if (class_id == "test/Broken") {
      *error = "the library is missing";
      return nullptr;
    }
    rviz_common::Display * display;
    if (class_id == "rviz_common/Group") {
      display = new FakeGroup();
    } else if (class_id == "test/Listens" || class_id == "test/Plain") {
      display = new PlainDisplay();
    } else if (class_id == "test/Depth") {
      display = new DepthDisplay();
    } else {
      display = new FakeDisplay();
    }
    display->setClassId(QString::fromStdString(class_id));
    return display;
  }
  void initializeDisplay(rviz_common::Display *) override {++initialized;}
  void configChanged() override {++changes;}
  bool reset(rviz_common::Display * display) override
  {
    resets.push_back(display ? display->getNameStd() : "everything");
    return true;
  }
  properties::Property * currentView() override {return orbit.get();}
  std::string currentViewClass() override {return view_class;}
  std::vector<std::string> viewClasses() override {return {"test/Orbit", "test/TopDown"};}
  void setViewClass(const std::string & class_id) override
  {
    view_class = class_id;
    orbit = makeView(class_id);
  }
  std::vector<std::string> savedViews() override {return saved;}
  void saveView(const std::string & name) override {saved.push_back(name);}
  void useSavedView(size_t index) override
  {
    used.push_back(saved.at(index));
  }
  void renameSavedView(size_t index, const std::string & name) override {saved.at(index) = name;}
  void removeSavedView(size_t index) override
  {
    saved.erase(saved.begin() + static_cast<std::ptrdiff_t>(index));
  }
  std::vector<std::string> saved{"Home"};
  std::vector<std::string> used;
  std::string fixedFrame() override {return "map";}
  std::optional<std::pair<int, int>> viewSize() override {return view_size;}
  ScenePick pick(int x1, int y1, int x2, int y2, bool point) override
  {
    picked_at = {x1, y1, x2, y2};
    asked_point = point;
    return picks;
  }
  std::optional<std::pair<int, int>> view_size = std::make_pair(2000, 1000);
  ScenePick picks;
  std::array<int, 4> picked_at{};
  bool asked_point = false;
  struct FakeTool
  {
    std::string name;
    std::string class_id;
    std::unique_ptr<properties::Property> settings = std::make_unique<properties::Property>();
  };
  void putTool(const std::string & name, const std::string & class_id)
  {
    toolbar.push_back({name, class_id});
    if (class_id == "test/SetGoal") {
      new properties::StringProperty(
        "Topic", "/goal_pose", "Where goals go.", toolbar.back().settings.get());
    }
  }
  std::vector<ToolEntry> tools() override
  {
    std::vector<ToolEntry> entries;
    for (size_t i = 0; i < toolbar.size(); ++i) {
      entries.push_back({toolbar[i].name, toolbar[i].class_id, current_tool == i});
    }
    return entries;
  }
  void setCurrentTool(size_t index) override {current_tool = index;}
  std::vector<std::string> toolClasses() override
  {
    return {"test/MoveCamera", "test/SetGoal", "test/Measure", "test/Broken"};
  }
  properties::Property * toolProperties(size_t index) override
  {
    return toolbar.at(index).settings.get();
  }
  bool addTool(const std::string & class_id, std::string * error) override
  {
    if (class_id == "test/Broken") {
      *error = "the library is missing";
      return false;
    }
    putTool(class_id.substr(class_id.find('/') + 1), class_id);
    return true;
  }
  void removeTool(size_t index) override
  {
    toolbar.erase(toolbar.begin() + static_cast<std::ptrdiff_t>(index));
  }
  std::vector<FakeTool> toolbar;
  bool paused() override {return is_paused;}
  void setPaused(bool paused) override {is_paused = paused;}
  bool is_paused = false;
  std::optional<std::vector<PanelEntry>> panels() override
  {
    if (!has_panels) {
      return std::nullopt;
    }
    return panel_list;
  }
  std::vector<std::string> panelClasses() override {return panel_classes;}
  bool addPanel(
    const std::string & class_id, const std::string & name, std::string * error) override
  {
    if (class_id == "other/Broken") {
      *error = "the library is missing";
      return false;
    }
    panel_list.push_back({name, class_id, true});
    return true;
  }
  bool setPanelVisible(const std::string & name, bool visible) override
  {
    for (auto & panel : panel_list) {
      if (panel.name == name) {
        panel.visible = visible;
        return true;
      }
    }
    return false;
  }
  bool removePanel(const std::string & name, std::string *) override
  {
    panel_list.erase(
      std::remove_if(
        panel_list.begin(), panel_list.end(),
        [&name](const PanelEntry & panel) {return panel.name == name;}), panel_list.end());
    return true;
  }
  bool has_panels = true;
  std::vector<std::string> panel_classes{
    "rviz_common/Views", "rviz_common/Time", "other/Broken", "rviz_mcp_server/MCP Server"};
  std::vector<PanelEntry> panel_list{
    {"Views", "rviz_common/Views", true}, {"MCP Server", "rviz_mcp_server/MCP Server", true}};
  std::string configText() override {return "Visualization Manager:\n  now: true\n";}
  std::string currentFile() override {return "/tmp/open.rviz";}
  std::optional<bool> unsaved() override {return unsaved_changes;}
  std::string loadNote() override {return "NOTE";}
  bool loadConfig(const std::string & path, std::string *) override
  {
    loaded = path;
    return true;
  }
  bool saveConfig(const std::string & path, std::string * error) override
  {
    unsaved_changes = false;
    std::ofstream stream(path);
    stream << configText();
    if (!stream) {
      *error = "cannot write";
      return false;
    }
    return true;
  }

  FakeRoot group;
  std::unique_ptr<properties::Property> orbit;
  std::string view_class;
  std::string loaded;
  /// The window's own mark. Tools' changes leave it alone here, as RViz's
  /// window does for a moment after a load.
  std::optional<bool> unsaved_changes = false;
  size_t current_tool = 0;
  std::vector<std::string> resets;
  int changes = 0;
  int initialized = 0;
};

class EditingToolsTest : public ::testing::Test
{
protected:
  void SetUp() override
  {
    registerEditingTools(registry, scene);
    display = new FakeDisplay();
    display->setName("Cloud");
    scene.group.addDisplay(display);
    char pattern[] = "/tmp/rviz_mcp_test_XXXXXX";
    directory = mkdtemp(pattern);
  }

  void TearDown() override {std::filesystem::remove_all(directory);}

  ToolResult call(const std::string & name, const Json & arguments = Json::object())
  {
    const auto tool = registry.find(name);
    EXPECT_TRUE(tool.has_value()) << name;
    return tool->handler(arguments);
  }

  rviz_common::Display * findOneByPath(const std::string & path)
  {
    for (const auto & entry : collectDisplays(&scene.group)) {
      if (entry.path == path) {
        return entry.display;
      }
    }
    return nullptr;
  }

  static std::string text(const ToolResult & result)
  {
    return result.content[0]["text"].get<std::string>();
  }

  ToolResult set(const std::string & property, const Json & value)
  {
    return call(
      "set_property", Json{{"display", "Cloud"}, {"property", property}, {"value", value}});
  }

  std::string file(const std::string & name, const std::string & contents) const
  {
    const std::string path = directory + "/" + name;
    std::ofstream(path) << contents;
    return path;
  }

  /// A call as a client makes it, with a person who is asked `asked` times.
  Json ask(const std::string & name, const std::string & path)
  {
    McpEndpoint::Options options;
    options.confirmation_timeout = std::chrono::milliseconds(30);
    McpEndpoint endpoint(options, registry, executor);
    endpoint.setConfirmationPolicy(policy);
    endpoint.setConfirmer(
      [this](const Confirmation &, std::function<void(bool)> reply) {
        ++asked;
        if (answer) {
          reply(*answer);
        }
        return std::function<void()>([] {});
      });
    HttpRequest request;
    request.method = "POST";
    request.body = Json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
      {"params", Json{{"name", name}, {"arguments", Json{{"path", path}}}}}}.dump();
    return Json::parse(endpoint.handle(request).body)["result"];
  }

  static std::string contents(const std::string & path)
  {
    std::ifstream stream(path);
    return std::string(
      std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
  }

  std::shared_ptr<ConfirmationPolicy> policy = std::make_shared<ConfirmationPolicy>();
  int asked = 0;
  std::optional<bool> answer = false;  // none: nobody is there
  McpEndpoint::Executor executor;

  FakeScene scene;
  ToolRegistry registry;
  FakeDisplay * display = nullptr;
  std::string directory;
};

TEST_F(EditingToolsTest, ListsTheClassesThatCanBeAdded)
{
  const auto result = call("list_display_classes");
  EXPECT_EQ("test/Fake", result.structured["classes"][0]["class_id"]);
  EXPECT_EQ("A fake.", result.structured["classes"][0]["description"]);
  EXPECT_EQ(Json::array({"test/msg/Cloud"}), result.structured["classes"][0]["message_types"]);
  EXPECT_FALSE(result.structured["classes"][1].contains("message_types"));
}

/// The real classes, as found on this system; listing them needs no running RViz.
TEST_F(EditingToolsTest, KnowsWhatTheClassesOfRVizShow)
{
#ifdef RVIZ_STATIC_PLUGINS_ONLY
  // Linked into the program, as into RViz without widgets, they say it themselves.
  rviz_default_plugins::registerDefaultStaticPlugins();
#endif
  std::map<std::string, std::vector<std::string>> types;
  for (const auto & item : makeContextScene(nullptr)->displayClasses()) {
    types[item.class_id] = item.message_types;
  }
  ASSERT_EQ(1u, types.count("rviz_common/Group"));
  EXPECT_EQ(
    std::vector<std::string>{"sensor_msgs/msg/LaserScan"},
    types["rviz_default_plugins/LaserScan"]);
  EXPECT_EQ(
    std::vector<std::string>{"nav_msgs/msg/OccupancyGrid"}, types["rviz_default_plugins/Map"]);
  EXPECT_EQ(
    std::vector<std::string>{"tf2_msgs/msg/TFMessage"}, types["rviz_default_plugins/TF"]);

  // The ones that name no message type, either way they are built.
  std::vector<std::string> without;
  for (const auto & [class_id, list] : types) {
    if (class_id.rfind("rviz_default_plugins/", 0) == 0 && list.empty()) {
      without.push_back(class_id);
    }
  }
  EXPECT_EQ(
    (std::vector<std::string>{"rviz_default_plugins/Axes", "rviz_default_plugins/Grid",
      "rviz_default_plugins/RobotModel"}), without);
}

TEST_F(EditingToolsTest, AddsADisplayUnderANameOfItsOwn)
{
  EXPECT_EQ("Fake", call("add_display", Json{{"class_id", "Fake"}}).structured["added"]);
  EXPECT_EQ(
    "Fake2", call("add_display", Json{{"class_id", "test/Fake"}}).structured["added"]);
  EXPECT_EQ(3, scene.group.numDisplays());
  EXPECT_EQ(2, scene.initialized);
  EXPECT_TRUE(scene.group.getDisplayAt(1)->isEnabled());
  call("add_display", Json{{"class_id", "Fake"}, {"name", "Off"}, {"enabled", false}});
  EXPECT_FALSE(scene.group.getDisplayAt(3)->isEnabled());
}

TEST_F(EditingToolsTest, RefusesAClassThatIsUnknownOrWillNotLoad)
{
  EXPECT_TRUE(call("add_display", Json{{"class_id", "test/Nope"}}).is_error);
  const auto broken = call("add_display", Json{{"class_id", "test/Broken"}});
  EXPECT_TRUE(broken.is_error);
  EXPECT_NE(std::string::npos, text(broken).find("the library is missing"));
  EXPECT_TRUE(call("add_display").is_error);
  EXPECT_EQ(1, scene.group.numDisplays());
  EXPECT_EQ(0, scene.changes);
}

TEST_F(EditingToolsTest, SetsSeveralPropertiesAndSaysWhichWereNot)
{
  const auto all = call(
    "set_property", Json{{"display", "Cloud"},
      {"properties", Json{{"Alpha", 0.5}, {"Topic", "/cloud"}, {"Topic/Depth", 7}}}});
  ASSERT_FALSE(all.is_error) << text(all);
  EXPECT_EQ(3u, all.structured["set"].size());
  EXPECT_EQ(7, display->depth->getInt());
  EXPECT_EQ(1, scene.changes);

  const auto some = call(
    "set_property", Json{{"display", "Cloud"},
      {"properties", Json{{"Alpha", 0.25}, {"Locked", "yes"}, {"Nope", 1}}}});
  EXPECT_TRUE(some.is_error);
  ASSERT_EQ(1u, some.structured["set"].size());
  EXPECT_EQ("Alpha", some.structured["set"][0]["name"]);
  const std::string why = some.content[1]["text"].get<std::string>();
  EXPECT_NE(std::string::npos, why.find("'Locked'"));
  EXPECT_NE(std::string::npos, why.find("'Nope'"));
  EXPECT_FLOAT_EQ(0.25f, display->alpha->getFloat());
  EXPECT_EQ(2, scene.changes);

  const auto none = call(
    "set_property", Json{{"display", "Cloud"}, {"properties", Json{{"Nope", 1}}}});
  EXPECT_TRUE(none.is_error);
  EXPECT_EQ(2, scene.changes);
  for (const Json & arguments : {
        Json{{"display", "Cloud"}, {"properties", Json::object()}},
        Json{{"display", "Cloud"}, {"properties", Json{{"Alpha", 1}}}, {"property", "Alpha"}},
        Json{{"display", "Cloud"}}})
  {
    EXPECT_TRUE(call("set_property", arguments).is_error) << arguments;
  }
}

TEST_F(EditingToolsTest, ResetsOneDisplayOrEverything)
{
  EXPECT_EQ("Cloud", call("reset", Json{{"display", "Cloud"}}).structured["reset"]);
  EXPECT_EQ("everything", call("reset").structured["reset"]);
  EXPECT_TRUE(call("reset", Json{{"display", "Nope"}}).is_error);
  // A name that is not one is a mistake, not a request for everything.
  EXPECT_TRUE(call("reset", Json{{"display", ""}}).is_error);
  EXPECT_EQ((std::vector<std::string>{"Cloud", "everything"}), scene.resets);
  EXPECT_EQ(0, scene.changes);  // the configuration is as it was
}

TEST_F(EditingToolsTest, PicksTheClassThatShowsATopic)
{
  const auto added = call("add_display", Json{{"topic", "/cloud"}});
  ASSERT_FALSE(added.is_error) << text(added);
  EXPECT_EQ("test/Fake", added.structured["class_id"]);
  auto * cloud = dynamic_cast<FakeDisplay *>(scene.group.getDisplayAt(1));
  ASSERT_NE(nullptr, cloud);
  EXPECT_EQ("/cloud", cloud->topic->getStdString());
  EXPECT_TRUE(cloud->isEnabled());

  // Without the leading slash, and with the class said.
  EXPECT_FALSE(call("add_display", Json{{"topic", "image"}, {"class_id", "Camera"}}).is_error);
  EXPECT_EQ(
    "/image", dynamic_cast<FakeDisplay *>(scene.group.getDisplayAt(2))->topic->getStdString());
}

TEST_F(EditingToolsTest, DoesNotGuessBetweenClassesOrTypes)
{
  const auto two = call("add_display", Json{{"topic", "/image"}});
  EXPECT_TRUE(two.is_error);
  EXPECT_NE(std::string::npos, text(two).find("test/Camera"));
  EXPECT_NE(std::string::npos, text(two).find("test/Image"));

  const auto missing = call("add_display", Json{{"topic", "/gone"}});
  EXPECT_TRUE(missing.is_error);
  EXPECT_NE(std::string::npos, text(missing).find("There is no topic '/gone'"));
  EXPECT_NE(std::string::npos, text(missing).find("/cloud (test/msg/Cloud)"));

  EXPECT_TRUE(call("add_display", Json{{"topic", "/odd"}}).is_error);
  EXPECT_EQ(1, scene.group.numDisplays());
  EXPECT_EQ(0, scene.changes);
}

/// Any topic can be typed into any display in the panel; the status says what
/// comes of it.
TEST_F(EditingToolsTest, NamesTheClassesOfThatNameWhenOneIsAskedForWrongly)
{
  const auto misplaced = call("add_display", Json{{"class_id", "rviz_default_plugins/Group"}});
  EXPECT_TRUE(misplaced.is_error);
  EXPECT_NE(std::string::npos, text(misplaced).find("Did you mean rviz_common/Group?"));

  scene.more_classes = {{"rviz_default_plugins/Image", "", {}}};
  const auto two = call("add_display", Json{{"class_id", "Image"}});
  EXPECT_TRUE(two.is_error);
  EXPECT_NE(
    std::string::npos,
    text(two).find("Did you mean test/Image, rviz_default_plugins/Image?"));

  // Nothing that only looks like it.
  const auto near = call("add_display", Json{{"class_id", "rviz_common/Grou"}});
  EXPECT_TRUE(near.is_error);
  EXPECT_EQ(std::string::npos, text(near).find("Did you mean"));
  EXPECT_EQ(1, scene.group.numDisplays());
  EXPECT_EQ(0, scene.changes);
}

TEST_F(EditingToolsTest, NotesATypeTheClassDoesNotNameRatherThanRefuse)
{
  const auto other = call("add_display", Json{{"topic", "/cloud"}, {"class_id", "Camera"}});
  ASSERT_FALSE(other.is_error) << text(other);
  EXPECT_NE(std::string::npos, other.structured["note"].get<std::string>().find("test/Fake"));
  EXPECT_EQ(
    "/cloud", dynamic_cast<FakeDisplay *>(scene.group.getDisplayAt(1))->topic->getStdString());
}

TEST_F(EditingToolsTest, OffersWhatShowsATopicThroughATransport)
{
  const std::string image = "sensor_msgs/msg/Image";
  const std::string compressed = "sensor_msgs/msg/CompressedImage";
  const std::string cloud = "sensor_msgs/msg/PointCloud2";
  scene.more_classes = {
    {"rviz_default_plugins/Image", "", {image}},
    {"rviz_default_plugins/Camera", "", {image, compressed}},
    {"rviz_default_plugins/DepthCloud", "", {image}},
    {"rviz_default_plugins/PointCloud2", "", {cloud}}};
  scene.more_topics = {
    {"/cam/image", {image}}, {"/cam/image/compressed", {compressed}},
    {"/points", {cloud}}, {"/points/zstd", {"point_cloud_interfaces/msg/CompressedPointCloud2"}},
    {"/bag/image/compressed", {compressed}},
    {"/bag/points/zstd", {"point_cloud_interfaces/msg/CompressedPointCloud2"}},
    {"/notes/compressed", {"std_msgs/msg/String"}}};

  // By topic alone: Image as well as Camera, which names the type; not
  // DepthCloud, which takes no transport's topic.
  const auto two = call("add_display", Json{{"topic", "/cam/image/compressed"}});
  EXPECT_TRUE(two.is_error);
  EXPECT_NE(std::string::npos, text(two).find("rviz_default_plugins/Image"));
  EXPECT_NE(std::string::npos, text(two).find("rviz_default_plugins/Camera"));
  EXPECT_EQ(std::string::npos, text(two).find("DepthCloud"));
  // Since 14.1.24 RViz knows only the point cloud transports that are installed;
  // PointCloud2 cannot show another's topic, and is not offered for it.
  const bool knows_zstd = "/points" ==
    rviz_default_plugins::displays::getPointCloud2BaseTopicFromTopic("/points/zstd");
  const auto expect_points = [&](const char * topic) {
      const auto points = call("add_display", Json{{"topic", topic}});
      EXPECT_EQ(!knows_zstd, points.is_error) << text(points);
      if (knows_zstd) {
        EXPECT_EQ("rviz_default_plugins/PointCloud2", points.structured["class_id"]);
      } else {
        EXPECT_NE(std::string::npos, text(points).find("give class_id"));
      }
    };
  expect_points("/points/zstd");
  // With nothing published raw, as out of a bag, the message type says that it
  // is a transport's; a name alone does not.
  const auto bag = call("add_display", Json{{"topic", "/bag/image/compressed"}});
  EXPECT_TRUE(bag.is_error);
  EXPECT_NE(std::string::npos, text(bag).find("rviz_default_plugins/Image"));
  EXPECT_NE(std::string::npos, text(bag).find("rviz_default_plugins/Camera"));
  expect_points("/bag/points/zstd");
  const auto notes = call("add_display", Json{{"topic", "/notes/compressed"}});
  EXPECT_TRUE(notes.is_error);
  EXPECT_EQ(std::string::npos, text(notes).find("rviz_default_plugins/Image"));

  // Said, a class that takes the transport needs no note, published raw or not.
  for (const char * topic : {"/cam/image/compressed", "/bag/image/compressed"}) {
    const auto said = call(
      "add_display", Json{{"topic", topic}, {"class_id", "rviz_default_plugins/Image"}});
    ASSERT_FALSE(said.is_error) << text(said);
    EXPECT_FALSE(said.structured.contains("note")) << said.structured["note"];
  }
  const auto unlike = call(
    "add_display", Json{{"topic", "/points/zstd"}, {"class_id", "rviz_default_plugins/Image"}});
  ASSERT_FALSE(unlike.is_error) << text(unlike);
  // The note names what does show it, so there is none where nothing does.
  EXPECT_EQ(knows_zstd, unlike.structured.contains("note"));
}

TEST_F(EditingToolsTest, TakesATopicThatIsNotThereYetOrOfATypeNoClassNames)
{
  const auto waiting = call("add_display", Json{{"topic", "/later"}, {"class_id", "Fake"}});
  EXPECT_FALSE(waiting.is_error);
  EXPECT_TRUE(waiting.structured.contains("note"));
  EXPECT_FALSE(
    call("add_display", Json{{"topic", "/odd"}, {"class_id", "Fake"}}).is_error);
}

TEST_F(EditingToolsTest, KnowsWhereAClassKeepsItsTopic)
{
  EXPECT_FALSE(call("add_display", Json{{"topic", "/depth"}}).is_error);
  EXPECT_EQ(
    "/depth", dynamic_cast<DepthDisplay *>(scene.group.getDisplayAt(1))->depth->getStdString());
  // One that says it shows the type and has no setting for it listens by itself.
  EXPECT_FALSE(call("add_display", Json{{"topic", "/tree"}}).is_error);
  const auto plain = call("add_display", Json{{"topic", "/later"}, {"class_id", "Plain"}});
  EXPECT_TRUE(plain.is_error);
  EXPECT_NE(std::string::npos, text(plain).find("takes no topic"));
  EXPECT_EQ(3, scene.group.numDisplays());
}

/// Every byte of a result is paid for, and the descriptions were most of them.
TEST_F(EditingToolsTest, AnswersWithoutTheDescriptions)
{
  const auto added = call("add_display", Json{{"class_id", "Fake"}, {"name", "Scan"}});
  ASSERT_FALSE(added.is_error) << text(added);
  EXPECT_EQ(std::string::npos, added.structured.dump().find("\"description\""));
  Json style;
  for (const auto & property : added.structured["display"]["children"]) {
    if (property["name"] == "Style") {
      style = property;
    }
  }
  EXPECT_EQ("Points", style["value"]);
  EXPECT_EQ(Json::array({"Points", "Boxes"}), style["options"]);
  // Compact, too.
  EXPECT_EQ(std::string::npos, text(added).find('\n'));

  const auto copied = call("add_display", Json{{"copy_of", "Scan"}});
  EXPECT_EQ(
    (Json{{"added", "Scan2"}, {"path", "Scan2"}, {"class_id", "test/Fake"}}), copied.structured);

  for (const Json & arguments : {
        Json{{"display", "Scan"}, {"property", "Color"}, {"value", "4; 5; 6"}},
        Json{{"display", "Scan"}, {"properties", Json{{"Color", "4; 5; 6"}}}}})
  {
    const auto set = call("set_property", arguments);
    ASSERT_FALSE(set.is_error) << text(set);
    EXPECT_EQ(std::string::npos, set.structured.dump().find("\"description\""));
  }
  // Where they are wanted, they are still there.
  EXPECT_NE(
    std::string::npos, propertyJson(findOneByPath("Scan")).dump().find("\"description\""));
}

TEST_F(EditingToolsTest, SetsPropertiesAsItAddsOrAddsNothing)
{
  const auto added = call(
    "add_display", Json{{"class_id", "Fake"}, {"name", "Red"},
      {"properties", Json{{"Color", "255; 0; 0"}, {"Topic/Depth", 9}}}});
  ASSERT_FALSE(added.is_error) << text(added);
  auto * red = dynamic_cast<FakeDisplay *>(scene.group.getDisplayAt(1));
  EXPECT_EQ(QColor(255, 0, 0), red->color->getColor());
  EXPECT_EQ(9, red->depth->getInt());

  const auto bad = call(
    "add_display", Json{{"class_id", "Fake"},
      {"properties", Json{{"Color", "0; 0; 0"}, {"Colour", 1}, {"Style", "Stars"}}}});
  EXPECT_TRUE(bad.is_error);
  EXPECT_NE(std::string::npos, text(bad).find("Nothing was added"));
  EXPECT_NE(std::string::npos, text(bad).find("'Colour'"));
  EXPECT_NE(std::string::npos, text(bad).find("'Style'"));
  EXPECT_EQ(2, scene.group.numDisplays());
  EXPECT_EQ(1, scene.changes);
  for (const Json & arguments : {
        Json{{"class_id", "Fake"}, {"properties", "Color"}},
        Json{{"class_id", "Fake"}, {"name", ""}}, Json{{"topic", 3}},
        Json{{"class_id", "test/Broken"}, {"topic", "/later"}}})
  {
    EXPECT_TRUE(call("add_display", arguments).is_error) << arguments;
  }
  EXPECT_EQ(2, scene.group.numDisplays());
}

TEST_F(EditingToolsTest, AddsIntoAGroup)
{
  EXPECT_FALSE(call("add_display", Json{{"class_id", "Group"}, {"name", "Sensors"}}).is_error);
  const auto added = call("add_display", Json{{"topic", "/cloud"}, {"group", "Sensors"}});
  ASSERT_FALSE(added.is_error) << text(added);
  EXPECT_EQ("Sensors/Fake", added.structured["path"]);
  auto * group = qobject_cast<rviz_common::DisplayGroup *>(scene.group.getDisplayAt(1));
  ASSERT_NE(nullptr, group);
  EXPECT_EQ(1, group->numDisplays());

  const auto missing = call("add_display", Json{{"class_id", "Fake"}, {"group", "Nope"}});
  EXPECT_TRUE(missing.is_error);
  const auto not_one = call("add_display", Json{{"class_id", "Fake"}, {"group", "Cloud"}});
  EXPECT_TRUE(not_one.is_error);
  EXPECT_NE(std::string::npos, text(not_one).find("not a group"));
  EXPECT_EQ(2, scene.group.numDisplays());
  EXPECT_EQ(1, group->numDisplays());
}

TEST_F(EditingToolsTest, RemovesADisplayAndNamesTheOthersWhenItIsNotThere)
{
  const auto missing = call("remove_display", Json{{"display", "Nope"}});
  EXPECT_TRUE(missing.is_error);
  EXPECT_NE(std::string::npos, text(missing).find("Cloud"));
  QPointer<rviz_common::Display> watched(display);
  EXPECT_FALSE(call("remove_display", Json{{"display", "Cloud"}}).is_error);
  EXPECT_EQ(0, scene.group.numDisplays());
  EXPECT_TRUE(watched.isNull());  // destroyed now, without an event loop to do it
}

TEST_F(EditingToolsTest, CopiesADisplayWithItsSettingsBesideIt)
{
  call("add_display", Json{{"class_id", "Group"}, {"name", "G"}});
  call(
    "add_display", Json{{"class_id", "Fake"}, {"name", "Scan"}, {"group", "G"},
      {"properties", Json{{"Color", "9; 8; 7"}, {"Topic", "/cloud"}, {"Topic/Depth", 11}}}});

  const auto copied = call("add_display", Json{{"copy_of", "Scan"}});
  ASSERT_FALSE(copied.is_error) << text(copied);
  EXPECT_EQ("G/Scan2", copied.structured["path"]);
  auto * copy = dynamic_cast<FakeDisplay *>(findOneByPath("G/Scan2"));
  ASSERT_NE(nullptr, copy);
  EXPECT_EQ(QColor(9, 8, 7), copy->color->getColor());
  EXPECT_EQ(11, copy->depth->getInt());
  EXPECT_EQ("/cloud", copy->topic->getStdString());
  EXPECT_TRUE(copy->isEnabled());

  // Changed as it is copied, and put elsewhere.
  const auto other = call(
    "add_display", Json{{"copy_of", "G/Scan"}, {"topic", "/later"}, {"name", "Other"},
      {"group", ""}, {"enabled", false}, {"properties", Json{{"Color", "1; 1; 1"}}}});
  ASSERT_FALSE(other.is_error) << text(other);
  EXPECT_EQ("Other", other.structured["path"]);
  EXPECT_EQ("/later", dynamic_cast<FakeDisplay *>(findOneByPath("Other"))->topic->getStdString());
  EXPECT_FALSE(findOneByPath("Other")->isEnabled());

  // A group is copied with what is in it, even into itself.
  const auto group = call("add_display", Json{{"copy_of", "G"}, {"group", "G"}});
  ASSERT_FALSE(group.is_error) << text(group);
  auto * inner = qobject_cast<rviz_common::DisplayGroup *>(findOneByPath("G/G2"));
  ASSERT_NE(nullptr, inner);
  EXPECT_EQ(2, inner->numDisplays());
  EXPECT_EQ(
    11, dynamic_cast<FakeDisplay *>(findOneByPath("G/G2/Scan"))->depth->getInt());

  const auto which = call("set_display_enabled", Json{{"display", "Scan"}, {"enabled", false}});
  EXPECT_TRUE(which.is_error);
  EXPECT_NE(std::string::npos, text(which).find("give its path"));
  EXPECT_NE(std::string::npos, text(which).find("G/G2/Scan"));
  EXPECT_TRUE(findOneByPath("G/Scan")->getBool());

  const int count = scene.group.numDisplays();
  EXPECT_TRUE(call("add_display", Json{{"copy_of", "Nope"}}).is_error);
  EXPECT_TRUE(call("add_display", Json{{"copy_of", "G/Scan"}, {"class_id", "Fake"}}).is_error);
  EXPECT_TRUE(
    call("add_display", Json{{"copy_of", "G/Scan"}, {"properties", Json{{"Nope", 1}}}}).is_error);
  EXPECT_EQ(count, scene.group.numDisplays());
  EXPECT_EQ(3, qobject_cast<rviz_common::DisplayGroup *>(findOneByPath("G"))->numDisplays());
}

TEST_F(EditingToolsTest, RenamesWithoutSharingAName)
{
  call("add_display", Json{{"class_id", "Group"}, {"name", "Sensors"}});
  call("add_display", Json{{"class_id", "Fake"}, {"name", "Scan"}, {"group", "Sensors"}});

  const auto renamed =
    call("rename_display", Json{{"display", "Sensors/Scan"}, {"name", "Laser"}});
  ASSERT_FALSE(renamed.is_error) << text(renamed);
  EXPECT_EQ("Sensors/Laser", renamed.structured["path"]);
  EXPECT_EQ("Sensors/Scan", renamed.structured["was"]);
  EXPECT_EQ(3, scene.changes);

  // A name in use anywhere gets a number; its own does not count.
  EXPECT_EQ(
    "Cloud2",
    call("rename_display", Json{{"display", "Laser"}, {"name", "Cloud"}}).structured["name"]);
  EXPECT_EQ(
    "Cloud", call("rename_display", Json{{"display", "Cloud"}, {"name", "Cloud"}})
    .structured["name"]);
  EXPECT_EQ(4, scene.changes);
  EXPECT_EQ(
    "Global Options2",
    call("rename_display", Json{{"display", "Cloud"}, {"name", "Global Options"}})
    .structured["name"]);
  EXPECT_TRUE(call("rename_display", Json{{"display", "Nope"}, {"name", "x"}}).is_error);
  EXPECT_TRUE(call("rename_display", Json{{"display", "Cloud2"}, {"name", ""}}).is_error);
}

TEST_F(EditingToolsTest, MovesADisplayInOrderAndBetweenGroups)
{
  call("add_display", Json{{"class_id", "Fake"}, {"name", "A"}});
  call("add_display", Json{{"class_id", "Group"}, {"name", "G"}});
  call("add_display", Json{{"class_id", "Fake"}, {"name", "B"}, {"group", "G"}});
  const auto paths = [this] {
      std::vector<std::string> list;
      for (const auto & entry : collectDisplays(&scene.group)) {
        list.push_back(entry.path);
      }
      return list;
    };
  using Paths = std::vector<std::string>;
  ASSERT_EQ((Paths{"Cloud", "A", "G", "G/B"}), paths());

  auto moved = call("move_display", Json{{"display", "A"}, {"index", 0}});
  ASSERT_FALSE(moved.is_error) << text(moved);
  EXPECT_EQ((Paths{"A", "Cloud", "G", "G/B"}), paths());
  EXPECT_EQ(Json(paths()), moved.structured["displays"]);

  moved = call("move_display", Json{{"display", "Cloud"}, {"group", "G"}, {"index", 0}});
  EXPECT_EQ("G/Cloud", moved.structured["moved"]);
  EXPECT_EQ(0, moved.structured["index"]);
  EXPECT_EQ((Paths{"A", "G", "G/Cloud", "G/B"}), paths());

  // To the end of where it is, however far the index points.
  EXPECT_EQ(1,
        call("move_display", Json{{"display", "G/Cloud"}, {"index", 99}}).structured["index"]);
  EXPECT_EQ((Paths{"A", "G", "G/B", "G/Cloud"}), paths());

  moved = call("move_display", Json{{"display", "G/B"}, {"group", ""}});
  EXPECT_EQ("B", moved.structured["moved"]);
  EXPECT_EQ((Paths{"A", "G", "G/Cloud", "B"}), paths());
  EXPECT_EQ(7, scene.changes);
}

TEST_F(EditingToolsTest, FollowsTheGroupADisplayIsMovedInto)
{
  call("add_display", Json{{"class_id", "Group"}, {"name", "Off"}, {"enabled", false}});
  call("set_display_enabled", Json{{"display", "Cloud"}, {"enabled", true}});
  const int before = display->switched;

  auto moved = call("move_display", Json{{"display", "Cloud"}, {"group", "Off"}});
  EXPECT_EQ(false, moved.structured["enabled"]);
  EXPECT_EQ(before + 1, display->switched);
  EXPECT_FALSE(display->running);

  moved = call("move_display", Json{{"display", "Off/Cloud"}, {"group", ""}});
  EXPECT_EQ(true, moved.structured["enabled"]);
  EXPECT_EQ(before + 2, display->switched);
  EXPECT_TRUE(display->running);

  // Its own checkbox is left as it was, so a saved file does not change with the
  // group; and it can be set while the group is off.
  call("move_display", Json{{"display", "Cloud"}, {"group", "Off"}});
  EXPECT_TRUE(display->getBool());
  auto set = call("set_display_enabled", Json{{"display", "Off/Cloud"}, {"enabled", false}});
  EXPECT_FALSE(display->getBool());
  EXPECT_FALSE(set.structured.contains("note"));
  set = call("set_display_enabled", Json{{"display", "Off/Cloud"}, {"enabled", true}});
  EXPECT_TRUE(display->getBool());
  EXPECT_EQ(false, set.structured["enabled"]);
  EXPECT_TRUE(set.structured.contains("note"));
  call("set_display_enabled", Json{{"display", "Off/Cloud"}, {"enabled", false}});
  EXPECT_EQ(
    false,
        call("move_display", Json{{"display", "Off/Cloud"}, {"group", ""}}).structured["enabled"]);
  EXPECT_FALSE(display->getBool());
}

TEST_F(EditingToolsTest, RefusesAMoveThatCannotBe)
{
  call("add_display", Json{{"class_id", "Group"}, {"name", "Outer"}});
  call("add_display", Json{{"class_id", "Group"}, {"name", "Inner"}, {"group", "Outer"}});
  for (const Json & arguments : {
        Json{{"display", "Outer"}, {"group", "Outer"}},
        Json{{"display", "Outer"}, {"group", "Outer/Inner"}},
        Json{{"display", "Cloud"}, {"group", "Nope"}},
        Json{{"display", "Outer"}, {"group", "Cloud"}},
        Json{{"display", "Cloud"}, {"index", -1}},
        Json{{"display", "Cloud"}, {"index", "first"}},
        Json{{"display", "Cloud"}}})
  {
    EXPECT_TRUE(call("move_display", arguments).is_error) << arguments;
  }
  EXPECT_EQ(2, scene.changes);
  EXPECT_EQ(2, scene.group.numDisplays());
}

TEST_F(EditingToolsTest, TurnsADisplayOnAndOff)
{
  EXPECT_FALSE(
    call("set_display_enabled", Json{{"display", "Cloud"}, {"enabled", true}}).is_error);
  EXPECT_TRUE(display->isEnabled());
  call("set_display_enabled", Json{{"display", "Cloud"}, {"enabled", false}});
  EXPECT_FALSE(display->isEnabled());
  EXPECT_TRUE(
    call("set_display_enabled", Json{{"display", "Cloud"}, {"enabled", "yes"}}).is_error);
  EXPECT_TRUE(
    call("set_display_enabled", Json{{"display", "Nope"}, {"enabled", true}}).is_error);
}

TEST_F(EditingToolsTest, SetsEachKindOfProperty)
{
  EXPECT_FALSE(set("Topic", "/points").is_error);
  EXPECT_EQ("/points", display->topic->getStdString());
  EXPECT_FALSE(set("Topic/Depth", 20).is_error);
  EXPECT_EQ(20, display->depth->getInt());
  EXPECT_FALSE(set("Color", "10; 20; 30").is_error);
  EXPECT_EQ(QColor(10, 20, 30), display->color->getColor());
  EXPECT_FALSE(set("Style", "Boxes").is_error);
  EXPECT_FALSE(set("Offset", Json{{"x", 1}, {"y", 2}, {"z", 3}}).is_error);
  EXPECT_EQ(Ogre::Vector3(1, 2, 3), display->offset->getVector());
  // Out of bounds is held at the bound, and the result says what it now is.
  const auto clamped = set("Alpha", 4.0);
  EXPECT_DOUBLE_EQ(1.0, clamped.structured["property"]["value"].get<double>());
}

TEST_F(EditingToolsTest, RefusesValuesOfTheWrongKind)
{
  EXPECT_TRUE(set("Topic", 5).is_error);
  EXPECT_TRUE(set("Topic/Depth", 1.5).is_error);
  EXPECT_TRUE(set("Topic/Depth", "20").is_error);
  EXPECT_TRUE(set("Color", "reddish").is_error);
  EXPECT_TRUE(set("Color", 3).is_error);
  EXPECT_TRUE(set("Alpha", "half").is_error);
  EXPECT_TRUE(set("Style", "Spheres").is_error);
  EXPECT_TRUE(set("Offset", Json{{"x", 1}}).is_error);
  EXPECT_TRUE(set("Heading", 1).is_error);
  EXPECT_EQ(5, display->depth->getInt());
  EXPECT_EQ(QColor(1, 2, 3), display->color->getColor());
  EXPECT_EQ(0, scene.changes);
}

TEST_F(EditingToolsTest, RefusesReadOnlyAndMissingProperties)
{
  const auto locked = set("Locked", "yes");
  EXPECT_TRUE(locked.is_error);
  EXPECT_NE(std::string::npos, text(locked).find("read-only"));
  EXPECT_EQ("no", display->locked->getStdString());
  EXPECT_TRUE(set("Colour", "1; 1; 1").is_error);
  EXPECT_TRUE(
    call(
      "set_property", Json{{"display", "Nope"}, {"property", "Color"}, {"value", ""}}).is_error);
}

TEST_F(EditingToolsTest, ReadsAndSetsTheView)
{
  EXPECT_EQ("test/Orbit", call("get_view").structured["class_id"]);
  EXPECT_FALSE(
    call(
      "set_view",
      Json{{"class_id", "TopDown"}, {"properties", Json{{"Distance", 4}}}}).is_error);
  EXPECT_EQ("test/TopDown", scene.view_class);
  EXPECT_DOUBLE_EQ(4.0, scene.orbit->childAt(0)->getValue().toDouble());
  EXPECT_TRUE(call("set_view", Json{{"class_id", "Sideways"}}).is_error);
  EXPECT_TRUE(call("set_view", Json{{"properties", Json{{"Nope", 1}}}}).is_error);
  EXPECT_TRUE(call("set_view", Json{{"properties", Json{{"Distance", "far"}}}}).is_error);
  EXPECT_TRUE(call("set_view").is_error);
}

TEST_F(EditingToolsTest, ListsAndChoosesTools)
{
  EXPECT_EQ("Move Camera", call("list_tools").structured["tools"][0]["name"]);
  EXPECT_FALSE(call("set_current_tool", Json{{"tool", "2D Goal Pose"}}).is_error);
  EXPECT_EQ(1u, scene.current_tool);
  EXPECT_FALSE(call("set_current_tool", Json{{"tool", "MoveCamera"}}).is_error);
  EXPECT_EQ(0u, scene.current_tool);
  EXPECT_TRUE(call("set_current_tool", Json{{"tool", "Teleport"}}).is_error);
}

TEST_F(EditingToolsTest, ChoosingAToolWarnsThatTheNextClickMayReachTheRobot)
{
  const std::string text = registry.find("set_current_tool")->description;
  EXPECT_NE(std::string::npos, text.find("next click in the view is sent to the robot")) << text;
}

TEST_F(EditingToolsTest, ConfigPathsMustBeAbsoluteRvizFiles)
{
  std::string path;
  EXPECT_FALSE(checkConfigPath("/a/b.rviz", &path).has_value());
  EXPECT_FALSE(checkConfigPath("~/b.rviz", &path).has_value());
  EXPECT_EQ(std::string(std::getenv("HOME")) + "/b.rviz", path);
  EXPECT_TRUE(checkConfigPath("b.rviz", &path).has_value());
  EXPECT_TRUE(checkConfigPath("/etc/passwd", &path).has_value());
  EXPECT_TRUE(checkConfigPath("/a/b.rviz/../../etc/hosts", &path).has_value());
}

TEST_F(EditingToolsTest, ReadsTheCurrentConfigurationOrAFile)
{
  EXPECT_NE(std::string::npos, text(call("read_config")).find("now: true"));
  const std::string path = file("a.rviz", "Visualization Manager:\n  stored: 1\n");
  EXPECT_NE(std::string::npos, text(call("read_config", Json{{"path", path}})).find("stored"));
  EXPECT_TRUE(call("read_config", Json{{"path", directory + "/none.rviz"}}).is_error);
  EXPECT_TRUE(
    call("read_config", Json{{"path", file("b.rviz", "secret: 1\n")}}).is_error);
}

TEST_F(EditingToolsTest, SavingAndLoadingAskFirst)
{
  const std::string path = file("a.rviz", "Visualization Manager:\n  stored: 1\n");
  scene.unsaved_changes = true;
  for (const char * name : {"save_config", "load_config"}) {
    const auto tool = registry.find(name);
    ASSERT_TRUE(tool->confirmation);
    Confirmation question;
    EXPECT_FALSE(tool->confirmation(Json{{"path", path}}, question).has_value()) << name;
    EXPECT_NE(std::string::npos, question.message.find(path));
    EXPECT_TRUE(tool->confirmation(Json{{"path", "rel.rviz"}}, question).has_value());
  }
  Confirmation question;
  registry.find("save_config")->confirmation(Json{{"path", path}}, question);
  EXPECT_EQ("Let the AI replace this file?", question.title);
  EXPECT_EQ(path, question.message);
  registry.find("load_config")->confirmation(Json{{"path", path}}, question);
  EXPECT_EQ("Let the AI open this file? Your unsaved changes will be lost.", question.title);
  EXPECT_EQ(path, question.message);
  EXPECT_TRUE(
    registry.find("load_config")->confirmation(
      Json{{"path", directory + "/none.rviz"}}, question).has_value());
}

TEST_F(EditingToolsTest, APathCannotAddLinesToTheQuestion)
{
  scene.unsaved_changes = true;
  const std::string path =
    file("a\nb\u2028c.rviz", "Visualization Manager:\n  stored: 1\n");
  for (const char * name : {"save_config", "load_config"}) {
    Confirmation question;
    EXPECT_FALSE(
      registry.find(name)->confirmation(Json{{"path", path}}, question).has_value()) << name;
    EXPECT_EQ(directory + "/a?b?c.rviz", question.message) << name;
  }
}

TEST_F(EditingToolsTest, WhatLoadingMeansIsToldWithTheResult)
{
  const ToolResult result =
    call("load_config", Json{{"path", file("a.rviz", "Visualization Manager:\n")}});
  ASSERT_FALSE(result.is_error);
  EXPECT_EQ("NOTE", result.structured["note"]);
}

TEST_F(EditingToolsTest, TheFileIsUntouchedUnlessTheyAgree)
{
  const std::string path = file("a.rviz", "Visualization Manager:\n  stored: 1\n");
  auto contents = [&] {
      std::ifstream stream(path);
      return std::string(
        std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    };
  const std::string before = contents();

  McpEndpoint endpoint(McpEndpoint::Options{}, registry);
  bool agree = false;
  endpoint.setConfirmer(
    [&](const Confirmation &, std::function<void(bool)> answer) {
      answer(agree);
      return std::function<void()>([] {});
    });
  HttpRequest request;
  request.method = "POST";
  request.body = Json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
    {"params", Json{{"name", "save_config"}, {"arguments", Json{{"path", path}}}}}}.dump();

  EXPECT_TRUE(Json::parse(endpoint.handle(request).body)["result"]["isError"]);
  EXPECT_EQ(before, contents());
  agree = true;
  EXPECT_FALSE(Json::parse(endpoint.handle(request).body)["result"]["isError"]);
  EXPECT_NE(before, contents());
}

TEST_F(EditingToolsTest, LoadsAndSavesThroughTheScene)
{
  const std::string path = file("a.rviz", "Visualization Manager:\n");
  EXPECT_FALSE(call("load_config", Json{{"path", path}}).is_error);
  EXPECT_EQ(path, scene.loaded);
  EXPECT_TRUE(call("save_config", Json{{"path", directory + "/no/such/x.rviz"}}).is_error);
}

TEST_F(EditingToolsTest, PicksAtTheViewsPixelThatThePicturesStandsFor)
{
  scene.picks.point = std::array<double, 3>{2.75, 0.5, 0.25};
  scene.picks.objects = {
    {"Marker cube/1", Json{{"Position", Json{{"x", 3.0}}}, {"Shape", "cube"}}, "Marker"},
    {"", nullptr, ""}};

  // A picture half the view's size: its pixel 100 covers the view's 200 and 201.
  const Json at{{"x", 100}, {"y", 50}, {"image_width", 1000}, {"image_height", 500}};
  const auto result = call("pick", at);
  ASSERT_FALSE(result.is_error) << text(result);
  EXPECT_EQ((std::array<int, 4>{201, 101, 201, 101}), scene.picked_at);
  EXPECT_TRUE(scene.asked_point);
  EXPECT_EQ("map", result.structured["frame"]);
  EXPECT_EQ(Json::array({2.75, 0.5, 0.25}), result.structured["point"]);
  EXPECT_EQ(2u, result.structured["total"]);
  const Json & first = result.structured["objects"][0];
  EXPECT_EQ("Marker cube/1", first["name"]);
  EXPECT_EQ("Marker", first["display"]);
  EXPECT_EQ("cube", first["properties"]["Shape"]);
  EXPECT_DOUBLE_EQ(3.0, first["properties"]["Position"]["x"].get<double>());
  EXPECT_FALSE(result.structured["objects"][1].contains("display"));
  EXPECT_EQ(0, scene.changes);  // a selection is in no configuration
}

TEST_F(EditingToolsTest, SaysWhetherNothingIsThereOrOnlyItsDepthCannotBeRead)
{
  const Json at{{"x", 1}, {"y", 1}, {"image_width", 2000}, {"image_height", 1000}};
  auto result = call("pick", at);
  EXPECT_TRUE(result.structured["point"].is_null());
  EXPECT_EQ("Nothing is at that pixel.", result.structured["note"]);

  scene.picks.objects = {{"", nullptr, "Grid"}};
  result = call("pick", at);
  EXPECT_TRUE(result.structured["point"].is_null());
  EXPECT_NE(std::string::npos, result.structured["note"].get<std::string>().find("depth"));
}

TEST_F(EditingToolsTest, PicksARectangleAndListsOnlySoManyOfWhatIsInIt)
{
  for (int i = 0; i < 25; ++i) {
    scene.picks.objects.push_back({"Point " + std::to_string(i), Json::object(), "Cloud"});
  }
  Json rectangle{{"x", 900}, {"y", 400}, {"x2", 100}, {"y2", 40},
    {"image_width", 1000}, {"image_height", 500}};
  auto result = call("pick", rectangle);
  ASSERT_FALSE(result.is_error) << text(result);
  EXPECT_EQ((std::array<int, 4>{201, 81, 1801, 801}), scene.picked_at);  // corners in order
  EXPECT_FALSE(scene.asked_point);
  EXPECT_FALSE(result.structured.contains("point"));
  EXPECT_EQ(25u, result.structured["total"]);
  EXPECT_EQ(10u, result.structured["objects"].size());

  rectangle["max_objects"] = 500;
  EXPECT_EQ(25u, call("pick", rectangle).structured["objects"].size());
}

TEST_F(EditingToolsTest, RefusesToPickWhereThePictureIsNotTheViewsAsItIsNow)
{
  const Json at{{"x", 10}, {"y", 10}, {"image_width", 800}, {"image_height", 800}};
  const auto reshaped = call("pick", at);
  EXPECT_TRUE(reshaped.is_error);
  EXPECT_NE(std::string::npos, text(reshaped).find("capture it again"));

  for (const Json & wrong : {Json{{"x", 1000}, {"y", 0}, {"image_width", 1000},
        {"image_height", 500}},
      Json{{"x", -1}, {"y", 0}, {"image_width", 1000}, {"image_height", 500}},
      Json{{"x", 1}, {"y", 1}},
      Json{{"x", 1}, {"y", 1}, {"x2", 5}, {"image_width", 1000}, {"image_height", 500}}})
  {
    EXPECT_TRUE(call("pick", wrong).is_error) << wrong.dump();
  }
  scene.view_size.reset();
  EXPECT_TRUE(
    call(
      "pick",
      Json{{"x", 1}, {"y", 1}, {"image_width", 1000}, {"image_height", 500}}).is_error);
  EXPECT_EQ((std::array<int, 4>{}), scene.picked_at);
}

TEST_F(EditingToolsTest, SavesRenamesUsesAndRemovesViews)
{
  auto edit = [this](const Json & arguments) {return call("edit_saved_view", arguments);};

  auto result = edit({{"action", "save"}, {"view", "Door"}});
  ASSERT_FALSE(result.is_error) << text(result);
  EXPECT_EQ(Json::array({"Home", "Door"}), result.structured["saved_views"]);

  EXPECT_FALSE(edit({{"action", "rename"}, {"view", "Door"}, {"new_name", "Gate"}}).is_error);
  EXPECT_FALSE(call("set_view", Json{{"saved", "Gate"}}).is_error);
  EXPECT_FALSE(call("set_view", Json{{"saved", 1}}).is_error);
  EXPECT_EQ((std::vector<std::string>{"Gate", "Home"}), scene.used);

  EXPECT_FALSE(edit({{"action", "remove"}, {"view", "Home"}}).is_error);
  EXPECT_EQ((std::vector<std::string>{"Gate"}), scene.saved);
  EXPECT_EQ(5, scene.changes);
}

TEST_F(EditingToolsTest, RefusesAViewItCannotTellOrANameThatIsTaken)
{
  scene.saved = {"Home", "Twin", "Twin"};
  auto edit = [this](const Json & arguments) {return call("edit_saved_view", arguments);};

  const auto two = edit({{"action", "remove"}, {"view", "Twin"}});
  EXPECT_TRUE(two.is_error);
  EXPECT_NE(std::string::npos, text(two).find("2, 3"));
  EXPECT_TRUE(edit({{"action", "save"}, {"view", "Home"}}).is_error);
  EXPECT_TRUE(edit({{"action", "rename"}, {"view", "Home"}, {"new_name", "Twin"}}).is_error);
  EXPECT_TRUE(edit({{"action", "rename"}, {"view", "Home"}}).is_error);
  EXPECT_TRUE(edit({{"action", "remove"}, {"view", "Nowhere"}}).is_error);
  EXPECT_TRUE(edit({{"action", "remove"}, {"view", 4}}).is_error);
  EXPECT_TRUE(edit({{"action", "drop"}, {"view", "Home"}}).is_error);
  EXPECT_TRUE(call("set_view", Json{{"saved", "Twin"}}).is_error);
  EXPECT_EQ(3u, scene.saved.size());
  EXPECT_TRUE(scene.used.empty());
  EXPECT_EQ(0, scene.changes);

  EXPECT_FALSE(edit({{"action", "remove"}, {"view", 3}}).is_error);
  EXPECT_EQ((std::vector<std::string>{"Home", "Twin"}), scene.saved);
}

TEST_F(EditingToolsTest, ShowsAndSetsAToolsSettings)
{
  const auto listed = call("list_tools").structured;
  EXPECT_EQ("/goal_pose", listed["tools"][1]["settings"]["Topic"]);
  EXPECT_FALSE(listed["tools"][0].contains("settings"));
  EXPECT_EQ(Json::array({"test/Measure", "test/Broken"}), listed["addable"]);

  const auto set = call(
    "set_property", Json{{"tool", "SetGoal"}, {"property", "Topic"}, {"value", "/goal_test"}});
  ASSERT_FALSE(set.is_error) << text(set);
  EXPECT_EQ("2D Goal Pose", set.structured["target"]);
  EXPECT_EQ("/goal_test", call("list_tools").structured["tools"][1]["settings"]["Topic"]);
  EXPECT_FALSE(
    call(
      "set_property",
      Json{{"tool", 2}, {"properties", Json{{"Topic", "/goal_two"}}}}).is_error);
  EXPECT_EQ(2, scene.changes);

  EXPECT_TRUE(
    call("set_property", Json{{"tool", "Ruler"}, {"property", "Topic"}, {"value", "/x"}})
    .is_error);
  EXPECT_TRUE(
    call(
      "set_property",
      Json{{"tool", "SetGoal"}, {"display", "Cloud"}, {"property", "Topic"}, {"value", "/x"}})
    .is_error);
  EXPECT_TRUE(call("set_property", Json{{"property", "Topic"}, {"value", "/x"}}).is_error);
  EXPECT_EQ(2, scene.changes);
}

TEST_F(EditingToolsTest, AddsAndRemovesToolbarTools)
{
  auto edit = [this](const char * action, const Json & tool) {
      return call("edit_toolbar", Json{{"action", action}, {"tool", tool}});
    };
  auto result = edit("add", "Measure");
  ASSERT_FALSE(result.is_error) << text(result);
  EXPECT_EQ("test/Measure", result.structured["class_id"]);

  const auto twice = edit("add", "test/SetGoal");
  EXPECT_TRUE(twice.is_error);
  EXPECT_NE(std::string::npos, text(twice).find("2D Goal Pose"));
  EXPECT_TRUE(edit("add", "test/Broken").is_error);
  EXPECT_TRUE(edit("add", "test/Nothing").is_error);
  EXPECT_TRUE(edit("drop", "Measure").is_error);
  EXPECT_EQ(3u, scene.toolbar.size());
  EXPECT_EQ(1, scene.changes);

  result = edit("remove", 3);
  EXPECT_EQ("Measure", result.structured["removed"]);
  EXPECT_EQ(2u, scene.toolbar.size());
  EXPECT_EQ(2, scene.changes);
}

TEST_F(EditingToolsTest, TellsTwoToolsOfAKindApartByNumber)
{
  scene.putTool("2D Goal Pose", "test/SetGoal");  // as a hand-written file may have it
  const auto either = call("edit_toolbar", Json{{"action", "remove"}, {"tool", "SetGoal"}});
  EXPECT_TRUE(either.is_error);
  EXPECT_NE(std::string::npos, text(either).find("2, 3"));
  EXPECT_FALSE(call("edit_toolbar", Json{{"action", "remove"}, {"tool", 3}}).is_error);
  EXPECT_EQ(2u, scene.toolbar.size());
}

TEST_F(EditingToolsTest, ListsAddsHidesAndRemovesPanels)
{
  auto edit = [this](const char * action, const char * panel) {
      return call("edit_panels", Json{{"action", action}, {"panel", panel}});
    };
  auto listed = call("list_panels").structured;
  EXPECT_EQ("Views", listed["panels"][0]["name"]);
  EXPECT_EQ(true, listed["panels"][0]["visible"]);
  EXPECT_EQ(4u, listed["addable"].size());

  auto result = edit("add", "Time");
  ASSERT_FALSE(result.is_error) << text(result);
  EXPECT_EQ("Time", result.structured["added"]);
  EXPECT_FALSE(edit("hide", "Time").is_error);
  EXPECT_FALSE(scene.panel_list[2].visible);
  EXPECT_FALSE(edit("show", "rviz_common/Time").is_error);
  EXPECT_TRUE(scene.panel_list[2].visible);
  EXPECT_FALSE(edit("remove", "Time").is_error);
  EXPECT_EQ(2u, scene.panel_list.size());
  EXPECT_EQ(4, scene.changes);

  const auto twice = edit("add", "Views");
  EXPECT_TRUE(twice.is_error);
  EXPECT_NE(std::string::npos, text(twice).find("already"));
  EXPECT_FALSE(
    call(
      "edit_panels",
      Json{{"action", "add"}, {"panel", "Views"}, {"name", "More views"}}).is_error);
  EXPECT_TRUE(edit("add", "other/Broken").is_error);
  EXPECT_TRUE(edit("add", "Nothing").is_error);
  EXPECT_TRUE(edit("hide", "Nothing").is_error);
  EXPECT_TRUE(edit("move", "Views").is_error);
}

TEST_F(EditingToolsTest, DoesNotCloseThePanelItRunsIn)
{
  for (const char * action : {"hide", "remove"}) {
    const auto result = call("edit_panels", Json{{"action", action}, {"panel", "MCP Server"}});
    EXPECT_TRUE(result.is_error) << action;
  }
  EXPECT_TRUE(
    call("edit_panels", Json{{"action", "add"}, {"panel", "MCP Server"}}).is_error);
  EXPECT_EQ(2u, scene.panel_list.size());
  EXPECT_TRUE(scene.panel_list[1].visible);
  EXPECT_EQ(0, scene.changes);
}

TEST_F(EditingToolsTest, OnlyShowsAndClosesPanelsThatAreAFixedSet)
{
  scene.panel_classes.clear();
  scene.panel_list = {{"Views", "", false}, {"MCP Server", "", true}};
  auto edit = [this](const char * action, const char * panel) {
      return call("edit_panels", Json{{"action", action}, {"panel", panel}});
    };
  EXPECT_FALSE(call("list_panels").structured.contains("addable"));
  EXPECT_FALSE(edit("add", "rviz_common/Views").is_error);
  EXPECT_TRUE(scene.panel_list[0].visible);
  EXPECT_FALSE(edit("remove", "Views").is_error);
  EXPECT_FALSE(scene.panel_list[0].visible);
  EXPECT_EQ(2u, scene.panel_list.size());
  EXPECT_TRUE(edit("hide", "MCP Server").is_error);
  // Which of them are open is no part of the configuration.
  EXPECT_EQ(0, scene.changes);

  scene.has_panels = false;
  EXPECT_TRUE(call("list_panels").is_error);
  EXPECT_TRUE(edit("show", "Views").is_error);
}

TEST_F(EditingToolsTest, PausesAndResumes)
{
  EXPECT_EQ(true, call("set_paused", Json{{"paused", true}}).structured["paused"]);
  EXPECT_TRUE(scene.is_paused);
  EXPECT_EQ(false, call("set_paused", Json{{"paused", false}}).structured["paused"]);
  EXPECT_TRUE(call("set_paused", Json{{"paused", "yes"}}).is_error);
  EXPECT_EQ(0, scene.changes);
}

TEST_F(EditingToolsTest, KeepsAPanelWhoseRemovalEndsRViz)
{
  scene.panel_classes.push_back("nav2_rviz_plugins/Selector");
  const auto added = call(
    "edit_panels", Json{{"action", "add"}, {"panel", "nav2_rviz_plugins/Selector"}});
  EXPECT_TRUE(added.structured.contains("note"));
  EXPECT_TRUE(
    call("edit_panels", Json{{"action", "remove"}, {"panel", "Selector"}}).is_error);
  EXPECT_EQ(3u, scene.panel_list.size());
  EXPECT_FALSE(call("edit_panels", Json{{"action", "hide"}, {"panel", "Selector"}}).is_error);
}

TEST_F(EditingToolsTest, DoesNotTakeAnotherPackagesClassForAPanel)
{
  auto edit = [this](const char * action, const char * panel) {
      return call("edit_panels", Json{{"action", action}, {"panel", panel}});
    };
  for (const char * action : {"remove", "hide", "show"}) {
    EXPECT_TRUE(edit(action, "foo/Views").is_error) << action;
  }
  EXPECT_EQ(2u, scene.panel_list.size());
  EXPECT_TRUE(scene.panel_list[0].visible);
  EXPECT_EQ(0, scene.changes);
  EXPECT_FALSE(edit("remove", "rviz_common/Views").is_error);
  EXPECT_EQ(1u, scene.panel_list.size());

  scene.panel_classes.clear();
  scene.panel_list = {{"Views", "", true}, {"MCP Server", "", true}};
  EXPECT_TRUE(edit("hide", "foo/Views").is_error);
  EXPECT_TRUE(scene.panel_list[0].visible);
  EXPECT_FALSE(edit("hide", "rviz_common/Views").is_error);
  EXPECT_FALSE(scene.panel_list[0].visible);
  EXPECT_TRUE(edit("hide", "rviz_mcp_server/MCP Server").is_error);
}

}  // namespace
TEST_F(EditingToolsTest, LoadingWithNothingUnsavedAsksNobody)
{
  const std::string path = file("a.rviz", "Visualization Manager:\n");
  EXPECT_FALSE(ask("load_config", path)["isError"]);
  EXPECT_EQ(path, scene.loaded);
  EXPECT_EQ(0, asked);
}

TEST_F(EditingToolsTest, LoadingOverUnsavedChangesAsks)
{
  const std::string path = file("a.rviz", "Visualization Manager:\n");
  scene.unsaved_changes = true;
  EXPECT_TRUE(ask("load_config", path)["isError"]);
  EXPECT_TRUE(scene.loaded.empty());
  answer = true;
  EXPECT_FALSE(ask("load_config", path)["isError"]);
  EXPECT_EQ(path, scene.loaded);
  EXPECT_EQ(2, asked);
}

TEST_F(EditingToolsTest, LoadingAsksWhenNothingCanBeToldOfUnsavedChanges)
{
  scene.unsaved_changes = std::nullopt;
  EXPECT_TRUE(ask("load_config", file("a.rviz", "Visualization Manager:\n"))["isError"]);
  EXPECT_EQ(1, asked);
}

TEST_F(EditingToolsTest, AChangeByAToolJustAfterALoadIsStillAChange)
{
  const std::string path = file("a.rviz", "Visualization Manager:\n");
  const std::vector<std::pair<const char *, Json>> changes = {
    {"set_property", Json{{"display", "Cloud"}, {"property", "Alpha"}, {"value", 0.5}}},
    {"set_display_enabled", Json{{"display", "Cloud"}, {"enabled", false}}},
    {"set_view", Json{{"class_id", "test/TopDown"}}},
    {"set_view", Json{{"properties", Json{{"Distance", 3}}}}},
    {"add_display", Json{{"class_id", "test/Fake"}}},
    {"remove_display", Json{{"display", "Cloud"}}},
  };
  answer = true;
  for (const auto & change : changes) {
    ASSERT_FALSE(ask("load_config", path)["isError"]) << change.first;
    ASSERT_FALSE(call(change.first, change.second).is_error) << change.first;
    asked = 0;
    ASSERT_FALSE(ask("load_config", path)["isError"]) << change.first;
    EXPECT_EQ(1, asked) << change.first << " " << change.second.dump();
  }
}

TEST_F(EditingToolsTest, ChoosingAToolOrBeingRefusedAChangeLeavesNothingToSave)
{
  call("set_current_tool", Json{{"tool", "2D Goal Pose"}});
  EXPECT_TRUE(set("Alpha", "opaque").is_error);
  EXPECT_FALSE(ask("load_config", file("a.rviz", "Visualization Manager:\n"))["isError"]);
  EXPECT_EQ(0, asked);
}

TEST_F(EditingToolsTest, AfterSavingTheNextLoadAsksNobody)
{
  const std::string path = file("a.rviz", "Visualization Manager:\n");
  EXPECT_FALSE(set("Alpha", 0.5).is_error);
  EXPECT_FALSE(ask("save_config", directory + "/new.rviz")["isError"]);
  EXPECT_FALSE(ask("load_config", path)["isError"]);
  EXPECT_EQ(0, asked);
}

TEST_F(EditingToolsTest, ANewFileAndOneItMadeAreWrittenWithoutAsking)
{
  const std::string path = directory + "/new.rviz";
  EXPECT_FALSE(ask("save_config", path)["isError"]);
  EXPECT_FALSE(ask("save_config", path)["isError"]);
  EXPECT_FALSE(ask("save_config", directory + "/./new.rviz")["isError"]);
  EXPECT_EQ(0, asked);
}

TEST_F(EditingToolsTest, AFileThatWasThereIsAskedAboutEveryTime)
{
  const std::string path = file("a.rviz", "Visualization Manager:\n  theirs: 1\n");
  const std::string before = contents(path);
  EXPECT_TRUE(ask("save_config", path)["isError"]);
  EXPECT_EQ(before, contents(path));
  answer = true;
  EXPECT_FALSE(ask("save_config", path)["isError"]);
  EXPECT_NE(before, contents(path));
  // Agreeing to one overwrite does not make the file the server's own.
  EXPECT_FALSE(ask("save_config", path)["isError"]);
  EXPECT_EQ(3, asked);
}

TEST_F(EditingToolsTest, AFileSomethingElseChangedIsAskedAbout)
{
  const std::string path = directory + "/new.rviz";
  ASSERT_FALSE(ask("save_config", path)["isError"]);
  std::ofstream(path, std::ios::app) << "edited by hand\n";
  const std::string edited = contents(path);
  EXPECT_TRUE(ask("save_config", path)["isError"]);
  EXPECT_EQ(edited, contents(path));
  EXPECT_EQ(1, asked);
  answer = true;
  EXPECT_FALSE(ask("save_config", path)["isError"]);
  EXPECT_FALSE(ask("save_config", path)["isError"]);
  EXPECT_EQ(3, asked);
}

TEST_F(EditingToolsTest, ALinkWhereAFileItMadeWasIsAskedAbout)
{
  const std::string path = directory + "/new.rviz";
  ASSERT_FALSE(ask("save_config", path)["isError"]);
  const std::string other = file("other.rviz", contents(path));
  std::filesystem::remove(path);
  std::filesystem::create_symlink(other, path);
  EXPECT_TRUE(ask("save_config", path)["isError"]);
  EXPECT_EQ(1, asked);
}

TEST_F(EditingToolsTest, AFileThatAppearsAfterTheCheckIsNotWrittenOver)
{
  const std::string path = directory + "/new.rviz";
  int tasks = 0;
  // Between the task that decides and the task that writes.
  executor = [&](std::function<void()> task) {
      task();
      if (++tasks == 1) {
        std::ofstream(path) << "theirs\n";
      }
    };
  const Json result = ask("save_config", path);
  EXPECT_TRUE(result["isError"]);
  EXPECT_EQ("theirs\n", contents(path));
  EXPECT_EQ(0, asked);
}

TEST_F(EditingToolsTest, ChangesMadeAfterTheCheckAreNotLoadedOver)
{
  const std::string path = file("a.rviz", "Visualization Manager:\n");
  int tasks = 0;
  executor = [&](std::function<void()> task) {
      task();
      if (++tasks == 1) {
        scene.unsaved_changes = true;
      }
    };
  EXPECT_TRUE(ask("load_config", path)["isError"]);
  EXPECT_TRUE(scene.loaded.empty());
}

TEST_F(EditingToolsTest, NobodyAnsweringChangesNothingAndSaysWhatToDo)
{
  const std::string path = file("a.rviz", "Visualization Manager:\n  theirs: 1\n");
  const std::string before = contents(path);
  answer = std::nullopt;
  const Json saving = ask("save_config", path);
  EXPECT_TRUE(saving["isError"]);
  EXPECT_NE(
    std::string::npos,
    saving["content"][0]["text"].get<std::string>().find("does not exist yet"));
  EXPECT_EQ(before, contents(path));
  scene.unsaved_changes = true;
  const Json loading = ask("load_config", path);
  EXPECT_TRUE(loading["isError"]);
  EXPECT_NE(
    std::string::npos, loading["content"][0]["text"].get<std::string>().find("save_config"));
  EXPECT_TRUE(scene.loaded.empty());
  EXPECT_EQ(2, asked);
}

TEST_F(EditingToolsTest, SkippingReplacesAFileThatWasThereAndSaysSo)
{
  const std::string path = file("a.rviz", "Visualization Manager:\n  theirs: 1\n");
  const std::string before = contents(path);
  policy->skip = true;
  const Json saved = ask("save_config", path);
  EXPECT_FALSE(saved["isError"]);
  EXPECT_EQ(0, asked);
  EXPECT_NE(before, contents(path));
  EXPECT_EQ(
    "skipped: skipping confirmations was on. Replaced " + path + ", which was there before.",
    saved["structuredContent"]["confirmation"].get<std::string>());

  policy->skip = false;
  std::ofstream(path) << "theirs again\n";
  EXPECT_TRUE(ask("save_config", path)["isError"]);
  EXPECT_EQ(1, asked);
  EXPECT_EQ("theirs again\n", contents(path));
}

TEST_F(EditingToolsTest, SkippingDiscardsUnsavedChangesAndSaysSo)
{
  const std::string path = file("a.rviz", "Visualization Manager:\n");
  scene.unsaved_changes = true;
  policy->skip = true;
  const Json loaded = ask("load_config", path);
  EXPECT_FALSE(loaded["isError"]);
  EXPECT_EQ(0, asked);
  EXPECT_EQ(path, scene.loaded);
  EXPECT_NE(
    std::string::npos,
    loaded["structuredContent"]["confirmation"].get<std::string>().find("were discarded"));
}

TEST_F(EditingToolsTest, WhatNeededNoQuestionIsNotCalledSkipped)
{
  policy->skip = true;
  const Json saved = ask("save_config", directory + "/new.rviz");
  EXPECT_FALSE(saved["isError"]);
  EXPECT_FALSE(saved["structuredContent"].contains("confirmation"));
  const Json loaded = ask("load_config", file("a.rviz", "Visualization Manager:\n"));
  EXPECT_FALSE(loaded["isError"]);
  EXPECT_FALSE(loaded["structuredContent"].contains("confirmation"));
}

TEST_F(EditingToolsTest, NothingIsTakenAwayWhileADialogIsOpen)
{
  scene.dialog = "the dialog 'Name it'";
  const std::vector<std::pair<std::string, Json>> calls{
    {"remove_display", Json{{"display", "Cloud"}}},
    {"edit_toolbar", Json{{"action", "remove"}, {"tool", "SetGoal"}}},
    {"load_config", Json{{"path", file("a.rviz", "Visualization Manager:\n")}}}};
  for (const auto & each : calls) {
    const auto refused = call(each.first, each.second);
    EXPECT_TRUE(refused.is_error) << each.first;
    EXPECT_NE(std::string::npos, refused.content[0]["text"].get<std::string>().find("Name it"));
  }
  EXPECT_TRUE(ask("load_config", file("a.rviz", "Visualization Manager:\n"))["isError"]);
  EXPECT_EQ(0, asked);
  EXPECT_TRUE(scene.loaded.empty());
  scene.dialog.clear();
  for (const auto & each : calls) {
    EXPECT_FALSE(call(each.first, each.second).is_error) << each.first;
  }
}

TEST_F(EditingToolsTest, SkippingStillRefusesAFileThatCannotBeRead)
{
  scene.unsaved_changes = true;
  policy->skip = true;
  EXPECT_TRUE(ask("load_config", directory + "/none.rviz")["isError"]);
  EXPECT_TRUE(ask("save_config", "relative.rviz")["isError"]);
  EXPECT_TRUE(scene.loaded.empty());
  EXPECT_EQ(0, asked);
}

}  // namespace rviz_mcp_server
