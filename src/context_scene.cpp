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

#include <exception>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <utility>
#include <vector>

#include <QString>  // NOLINT: cpplint cannot handle the include order here
#include <QStringList>  // NOLINT

#include "rviz_common/config.hpp"
#include "rviz_common/display.hpp"
#include "rviz_common/display_context.hpp"
#include "rviz_common/frame_manager_iface.hpp"
#include "rviz_common/display_group.hpp"
#include "rviz_common/factory/pluginlib_factory.hpp"
#include "rviz_common/ros_integration/ros_node_abstraction_iface.hpp"
#include "rviz_common/tool.hpp"
#include "rviz_common/tool_manager.hpp"
#include "rviz_common/view_controller.hpp"
#include "rviz_common/view_manager.hpp"
#include "rviz_common/visualization_manager.hpp"
#include "rviz_common/yaml_config_reader.hpp"
#include "rviz_common/yaml_config_writer.hpp"
#include "rviz_mcp_server/scene.hpp"
#include "context_panels.hpp"
#include "context_pick.hpp"
#include "manifest_types.hpp"

namespace rviz_mcp_server
{

namespace
{

/// Only some versions of rviz_common know what a class linked into the program
/// shows; a class from a plugin library has it in its description file.
template<typename Factory, typename = void>
struct TellsBuiltInTypes : std::false_type {};

template<typename Factory>
struct TellsBuiltInTypes<Factory, std::void_t<
    decltype(std::declval<const Factory &>().getBuiltInClassMessageTypes(QString()))>>
  : std::true_type {};

template<typename Factory>
std::vector<std::string> builtInTypes(const Factory & factory, const QString & class_id)
{
  std::vector<std::string> types;
  if constexpr (TellsBuiltInTypes<Factory>::value) {
    for (const auto & type : factory.getBuiltInClassMessageTypes(class_id)) {
      types.push_back(fullTypeName(type.toStdString()));
    }
  }
  return types;
}

class ContextScene : public Scene
{
public:
  ContextScene(
    rviz_common::DisplayContext * context, ConfigFiles files, PanelControl panels)
  : context_(context), files_(std::move(files)), panels_(std::move(panels)) {}


  rviz_common::DisplayGroup * root() override {return context_->getRootDisplayGroup();}

  std::vector<DisplayClass> displayClasses() override
  {
    std::vector<DisplayClass> classes;
    for (const auto & plugin : factory().getDeclaredPlugins()) {
      classes.push_back(
        {plugin.id.toStdString(), plugin.description.simplified().toStdString(),
          messageTypes(plugin.id)});
    }
    return classes;
  }

  std::map<std::string, std::vector<std::string>> topics() override
  {
    if (auto node = context_->getRosNodeAbstraction().lock()) {
      return node->get_topic_names_and_types();
    }
    return {};
  }

  rviz_common::Display * makeDisplay(const std::string & class_id, std::string * error) override
  {
    // A factory, not DisplayGroup::createDisplay(), which stands a failed
    // display in for one that will not load.
    const QString id = QString::fromStdString(class_id);
    QString problem;
    auto * display = factory().make(id, &problem);
    if (!display) {
      // MoveIt has a copy of the InteractiveMarkers display in a library of its
      // own, which then only the loader that loaded that can make: RViz's.
      display = root()->createDisplay(id);
      if (std::string(typeid(*display).name()).find("FailedDisplay") != std::string::npos) {
        delete display;
        display = nullptr;
      }
    }
    if (!display) {
      if (error) {
        *error = problem.toStdString();
      }
      return nullptr;
    }
    // What rviz_common's own factory for displays adds to this one.
    display->setIcon(factory().getPluginInfo(id).icon);
    return display;
  }

  void initializeDisplay(rviz_common::Display * display) override
  {
    display->initialize(context_);
  }

  void configChanged() override
  {
    if (auto * manager = this->manager()) {
      manager->notifyConfigChanged();
    }
  }

  bool reset(rviz_common::Display * display) override
  {
    if (display) {
      display->reset();
      context_->queueRender();
      return true;
    }
    auto * manager = this->manager();
    if (!manager) {
      return false;
    }
    manager->resetTime();
    return true;
  }

  rviz_common::properties::Property * currentView() override
  {
    return context_->getViewManager()->getCurrent();
  }

  std::string currentViewClass() override
  {
    auto * view = context_->getViewManager()->getCurrent();
    return view ? view->getClassId().toStdString() : std::string();
  }

  std::vector<std::string> viewClasses() override
  {
    std::vector<std::string> classes;
    for (const auto & id : context_->getViewManager()->getDeclaredClassIdsFromFactory()) {
      classes.push_back(id.toStdString());
    }
    return classes;
  }

  void setViewClass(const std::string & class_id) override
  {
    context_->getViewManager()->setCurrentViewControllerType(QString::fromStdString(class_id));
  }

  std::vector<std::string> savedViews() override
  {
    std::vector<std::string> names;
    auto * views = context_->getViewManager();
    for (int i = 0; i < views->getNumViews(); ++i) {
      names.push_back(views->getViewAt(i)->getName().toStdString());
    }
    return names;
  }

  void saveView(const std::string & name) override
  {
    auto * views = context_->getViewManager();
    auto * view = views->copy(views->getCurrent());
    view->setName(QString::fromStdString(name));
    views->add(view);
  }

  void useSavedView(size_t index) override
  {
    auto * views = context_->getViewManager();
    views->setCurrentFrom(views->getViewAt(static_cast<int>(index)));
  }

  void renameSavedView(size_t index, const std::string & name) override
  {
    context_->getViewManager()->getViewAt(static_cast<int>(index))->setName(
      QString::fromStdString(name));
  }

  void removeSavedView(size_t index) override
  {
    delete context_->getViewManager()->takeAt(static_cast<int>(index));
  }

  std::string fixedFrame() override {return context_->getFixedFrame().toStdString();}

  std::optional<std::pair<int, int>> viewSize() override {return contextViewSize(context_);}

  ScenePick pick(int x1, int y1, int x2, int y2, bool point) override
  {
    return pickInContext(context_, x1, y1, x2, y2, point);
  }

  std::vector<ToolEntry> tools() override
  {
    std::vector<ToolEntry> entries;
    auto * manager = context_->getToolManager();
    for (int i = 0; i < manager->numTools(); ++i) {
      auto * tool = manager->getTool(i);
      entries.push_back(
        {tool->getName().toStdString(), tool->getClassId().toStdString(),
          tool == manager->getCurrentTool()});
    }
    return entries;
  }

  void setCurrentTool(size_t index) override
  {
    auto * manager = context_->getToolManager();
    manager->setCurrentTool(manager->getTool(static_cast<int>(index)));
  }

  std::vector<std::string> toolClasses() override
  {
    std::vector<std::string> classes;
    for (const auto & plugin : context_->getToolManager()->getFactory()->getDeclaredPlugins()) {
      classes.push_back(plugin.id.toStdString());
    }
    return classes;
  }

  rviz_common::properties::Property * toolProperties(size_t index) override
  {
    return context_->getToolManager()->getTool(static_cast<int>(index))->getPropertyContainer();
  }

  bool addTool(const std::string & class_id, std::string * error) override
  {
    auto * manager = context_->getToolManager();
    rviz_common::Tool * tool = manager->addTool(QString::fromStdString(class_id));
    // For a tool that will not load, ToolManager puts a stand-in on the toolbar.
    // Its class is private to rviz_common, so it is known by name; it says why
    // in its description, which is written for a dialog.
    if (std::string(typeid(*tool).name()).find("FailedTool") == std::string::npos) {
      return true;
    }
    QString why = tool->getDescription();
    why.replace("<br>", " ").remove("<b>").remove("</b>");
    for (int i = 0; i < manager->numTools(); ++i) {
      if (manager->getTool(i) == tool) {
        manager->removeTool(i);
        break;
      }
    }
    return fail(error, why.toStdString());
  }

  void removeTool(size_t index) override
  {
    context_->getToolManager()->removeTool(static_cast<int>(index));
  }

  std::string openDialog() override {return contextOpenDialog();}

  bool paused() override
  {
    return context_->getFrameManager()->getPause();
  }

  void setPaused(bool paused) override
  {
    pressContextPause(context_, paused);
    context_->getFrameManager()->setPause(paused);
  }

  std::optional<std::vector<PanelEntry>> panels() override
  {
    if (!panels_.panels) {
      return contextPanels(context_);
    }
    std::vector<PanelEntry> entries;
    for (const auto & panel : panels_.panels()) {
      entries.push_back({panel.name, "", panel.visible});
    }
    return entries;
  }

  std::vector<std::string> panelClasses() override
  {
    return panels_.panels ? std::vector<std::string>() : contextPanelClasses(context_);
  }

  bool addPanel(
    const std::string & class_id, const std::string & name, std::string * error) override
  {
    return addContextPanel(context_, class_id, name, error);
  }

  bool setPanelVisible(const std::string & name, bool visible) override
  {
    if (panels_.panels) {
      return panels_.set_panel_visible && panels_.set_panel_visible(name, visible);
    }
    return setContextPanelVisible(context_, name, visible);
  }

  bool removePanel(const std::string & name, std::string * error) override
  {
    return removeContextPanel(context_, name, error);
  }

  std::string configText() override
  {
    rviz_common::Config config;
    if (auto * manager = this->manager()) {
      manager->save(config.mapMakeChild("Visualization Manager"));
    }
    rviz_common::YamlConfigWriter writer;
    return writer.writeString(config).toStdString();
  }

  std::string currentFile() override {return files_.current ? files_.current() : std::string();}

  std::optional<bool> unsaved() override
  {
    if (files_.unsaved) {
      return files_.unsaved();
    }
    return std::nullopt;
  }

  std::string loadNote() override {return files_.load_note;}

  bool loadConfig(const std::string & path, std::string * error) override
  {
    if (files_.load) {
      return files_.load(path, error);
    }
    auto * manager = this->manager();
    if (!manager) {
      return fail(error, "there is no visualization manager");
    }
    rviz_common::Config config;
    if (!read(path, config, error)) {
      return false;
    }
    try {
      // This section alone: the panels and the window stay as they are, and
      // with them the panel this server runs in.
      manager->load(config.mapGetChild("Visualization Manager"));
    } catch (const std::exception & problem) {
      return fail(error, problem.what());
    }
    return true;
  }

  bool saveConfig(const std::string & path, std::string * error) override
  {
    if (files_.save) {
      return files_.save(path, error);
    }
    auto * manager = this->manager();
    if (!manager) {
      return fail(error, "there is no visualization manager");
    }
    // Keep what else the file holds: only this section is rewritten.
    rviz_common::Config config;
    std::error_code ignored;
    if (std::filesystem::exists(path, ignored) && !read(path, config, error)) {
      return false;
    }
    manager->save(config.mapMakeChild("Visualization Manager"));
    rviz_common::YamlConfigWriter writer;
    writer.writeFile(config, QString::fromStdString(path));
    if (writer.error()) {
      return fail(error, writer.errorMessage().toStdString());
    }
    return true;
  }

private:
  std::vector<std::string> messageTypes(const QString & class_id)
  {
    std::vector<std::string> types = builtInTypes(factory(), class_id);
    if (!types.empty()) {
      return types;
    }
    const std::string path = factory().getPluginManifestPath(class_id).toStdString();
    if (path.empty()) {
      return types;
    }
    auto known = manifests_.find(path);
    if (known == manifests_.end()) {
      known = manifests_.emplace(path, manifestMessageTypes(path)).first;
    }
    const auto found = known->second.find(class_id.toStdString());
    return found == known->second.end() ? types : found->second;
  }

  /// Its own, rather than the visualization manager's, whose DisplayFactory
  /// header rviz_common keeps to itself; rviz_bridge does the same. Made when
  /// first needed, on RViz's thread.
  rviz_common::PluginlibFactory<rviz_common::Display> & factory()
  {
    if (!factory_) {
      factory_ = std::make_unique<rviz_common::PluginlibFactory<rviz_common::Display>>(
        "rviz_common", "rviz_common::Display");
      // The one class rviz_common's factory for displays adds itself.
      factory_->addBuiltInClass(
        "rviz_common", "Group", "A container for Displays",
        []() -> rviz_common::Display * {return new rviz_common::DisplayGroup();});
    }
    return *factory_;
  }

  rviz_common::VisualizationManager * manager()
  {
    return dynamic_cast<rviz_common::VisualizationManager *>(context_);
  }

  static bool fail(std::string * error, const std::string & why)
  {
    if (error) {
      *error = why;
    }
    return false;
  }

  static bool read(const std::string & path, rviz_common::Config & config, std::string * error)
  {
    rviz_common::YamlConfigReader reader;
    reader.readFile(config, QString::fromStdString(path));
    if (reader.error()) {
      return fail(error, reader.errorMessage().toStdString());
    }
    return true;
  }

  rviz_common::DisplayContext * context_;
  ConfigFiles files_;
  PanelControl panels_;
  std::unique_ptr<rviz_common::PluginlibFactory<rviz_common::Display>> factory_;
  std::map<std::string, std::map<std::string, std::vector<std::string>>> manifests_;
};

}  // namespace

std::unique_ptr<Scene> makeContextScene(
  rviz_common::DisplayContext * context, ConfigFiles files,
  PanelControl panels)
{
  return std::make_unique<ContextScene>(context, std::move(files), std::move(panels));
}

}  // namespace rviz_mcp_server
