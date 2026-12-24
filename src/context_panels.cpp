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

#include "context_panels.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#ifndef RVIZ_NO_QT_WIDGETS
#include <QAction>  // NOLINT: cpplint cannot handle the include order here
#include <QDockWidget>  // NOLINT
#include <QList>  // NOLINT
#include <QMenu>  // NOLINT
#include <QMenuBar>  // NOLINT
#include <QPushButton>  // NOLINT
#include <QString>  // NOLINT

#include "rviz_common/display_context.hpp"
#include "rviz_common/factory/pluginlib_factory.hpp"
#include "rviz_common/panel.hpp"
#include "rviz_common/visualization_frame.hpp"
#include "rviz_common/window_manager_interface.hpp"

#include "window_controls.hpp"  // NOLINT(build/include_subdir): private, beside this file
#endif

namespace rviz_mcp_server
{

#ifdef RVIZ_NO_QT_WIDGETS

std::string contextOpenDialog() {return "";}

std::optional<std::vector<PanelEntry>> contextPanels(rviz_common::DisplayContext *)
{
  return std::nullopt;
}

std::vector<std::string> contextPanelClasses(rviz_common::DisplayContext *) {return {};}

bool addContextPanel(
  rviz_common::DisplayContext *, const std::string &, const std::string &, std::string *)
{
  return false;
}

bool setContextPanelVisible(rviz_common::DisplayContext *, const std::string &, bool)
{
  return false;
}

bool removeContextPanel(rviz_common::DisplayContext *, const std::string &, std::string *)
{
  return false;
}

void pressContextPause(rviz_common::DisplayContext *, bool) {}

#else

namespace
{

rviz_common::VisualizationFrame * frameOf(rviz_common::DisplayContext * context)
{
  auto * windows = context->getWindowManager();
  return windows ?
         qobject_cast<rviz_common::VisualizationFrame *>(windows->getParentWindow()) : nullptr;
}

QDockWidget * dockOf(const rviz_common::Panel * panel)
{
  return qobject_cast<QDockWidget *>(panel->parentWidget());
}

rviz_common::Panel * panelNamed(
  rviz_common::VisualizationFrame * frame, const std::string & name)
{
  for (auto * panel : frame->findChildren<rviz_common::Panel *>()) {
    if (dockOf(panel) && panel->getName().toStdString() == name) {
      return panel;
    }
  }
  return nullptr;
}

/// What the window does when its own menus change the panels. A protected
/// slot, so it is called as a signal would call it.
void markModified(rviz_common::VisualizationFrame * frame)
{
  QMetaObject::invokeMethod(frame, "setDisplayConfigModified");
}

/// The entry for a panel in Panels > Delete Panel. rviz_common has no public
/// way to delete one, so this is chosen as a person would choose it.
QAction * deleteAction(rviz_common::VisualizationFrame * frame, const QString & name)
{
  for (auto * menu : frame->menuBar()->findChildren<QMenu *>()) {
    if (menu->title() == "&Delete Panel") {
      for (auto * action : menu->actions()) {
        if (action->text() == name) {
          return action;
        }
      }
    }
  }
  return nullptr;
}

bool fail(std::string * error, const std::string & why)
{
  if (error) {
    *error = why;
  }
  return false;
}

}  // namespace

std::string contextOpenDialog() {return openDialogName();}

std::optional<std::vector<PanelEntry>> contextPanels(rviz_common::DisplayContext * context)
{
  auto * frame = frameOf(context);
  if (!frame) {
    return std::nullopt;
  }
  // The windows of Image and Camera displays are docks too, but not panels.
  std::vector<PanelEntry> panels;
  for (auto * panel : frame->findChildren<rviz_common::Panel *>()) {
    auto * dock = dockOf(panel);
    // A display may put a panel of its own making in its window, as MoveIt's
    // does. It has neither name nor class, and goes with the display.
    if (dock && !(panel->getName().isEmpty() && panel->getClassId().isEmpty())) {
      panels.push_back(
        {panel->getName().toStdString(), panel->getClassId().toStdString(),
          dock->toggleViewAction()->isChecked()});
    }
  }
  return panels;
}

std::vector<std::string> contextPanelClasses(rviz_common::DisplayContext * context)
{
  if (!frameOf(context)) {
    return {};
  }
  // The ones built into rviz_common, which its own factory adds, then the
  // plugins'.
  std::vector<std::string> classes{
    "rviz_common/Displays", "rviz_common/Help", "rviz_common/Selection", "rviz_common/Time",
    "rviz_common/Tool Properties", "rviz_common/Transformation", "rviz_common/Views"};
  rviz_common::PluginlibFactory<rviz_common::Panel> factory("rviz_common", "rviz_common::Panel");
  for (const auto & plugin : factory.getDeclaredPlugins()) {
    const std::string id = plugin.id.toStdString();
    if (std::find(classes.begin(), classes.end(), id) == classes.end()) {
      classes.push_back(id);
    }
  }
  return classes;
}

bool addContextPanel(
  rviz_common::DisplayContext * context, const std::string & class_id, const std::string & name,
  std::string * error)
{
  auto * frame = frameOf(context);
  if (!frame) {
    return fail(error, "there is no window to put it in");
  }
  const QString called = QString::fromStdString(name);
  // A window of its own, as one from Panels > Add New Panel is.
  frame->addPanelByName(called, QString::fromStdString(class_id));
  // RViz puts a stand-in there for a panel that will not load.
  auto * panel = panelNamed(frame, name);
  if (panel && QString(panel->metaObject()->className()).endsWith("FailedPanel")) {
    if (auto * action = deleteAction(frame, called)) {
      action->trigger();
    }
    return fail(error, "RViz could not load it");
  }
  markModified(frame);
  return true;
}

bool setContextPanelVisible(
  rviz_common::DisplayContext * context, const std::string & name, bool visible)
{
  auto * frame = frameOf(context);
  auto * panel = frame ? panelNamed(frame, name) : nullptr;
  if (!panel) {
    return false;
  }
  QAction * shown = dockOf(panel)->toggleViewAction();
  if (shown->isChecked() != visible) {
    shown->trigger();
  }
  return true;
}

bool removeContextPanel(
  rviz_common::DisplayContext * context, const std::string & name, std::string * error)
{
  auto * frame = frameOf(context);
  auto * action = frame ? deleteAction(frame, QString::fromStdString(name)) : nullptr;
  if (!action) {
    return fail(error, "RViz's Panels > Delete Panel menu does not list it");
  }
  action->trigger();
  return true;
}

void pressContextPause(rviz_common::DisplayContext * context, bool paused)
{
  auto * frame = frameOf(context);
  if (!frame) {
    return;
  }
  for (auto * panel : frame->findChildren<rviz_common::Panel *>()) {
    if (panel->getClassId() != "rviz_common/Time") {
      continue;
    }
    for (auto * button : panel->findChildren<QPushButton *>()) {
      if (button->isCheckable() && button->text() == "Pause") {
        button->setChecked(paused);
      }
    }
  }
}

#endif

}  // namespace rviz_mcp_server
