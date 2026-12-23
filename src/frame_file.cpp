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

#include "frame_file.hpp"  // NOLINT(build/include_subdir): private, beside this file

#include <algorithm>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <QAction>  // NOLINT: cpplint cannot handle the include order here
#include <QDir>  // NOLINT
#include <QEvent>  // NOLINT
#include <QFileInfo>  // NOLINT
#include <QMenu>  // NOLINT
#include <QPushButton>  // NOLINT
#include <QRect>  // NOLINT
#include <QTimer>  // NOLINT
#include <QToolButton>  // NOLINT

#include "rviz_common/load_resource.hpp"
#include "rviz_common/panel.hpp"
#include "rviz_common/panel_dock_widget.hpp"
#include "rviz_common/visualization_frame.hpp"
#include "rviz_common/visualization_manager.hpp"
#include "rviz_common/yaml_config_reader.hpp"

namespace rviz_mcp_server
{

namespace
{

/// RViz's window keeps its file, its panels and the way it loads them to its
/// subclasses. Reached through pointers to members, so that RViz itself needs
/// no change and this works with any rviz_common that has them; one that
/// renames them fails to compile here. Never constructed.
struct Frame : rviz_common::VisualizationFrame
{
  using Panels = std::vector<std::pair<rviz_common::Panel *, rviz_common::PanelDockWidget *>>;

  static Panels panels(const rviz_common::VisualizationFrame & frame)
  {
    Panels all;
    for (const auto & record : frame.*(&Frame::custom_panels_)) {
      all.emplace_back(record.panel, record.dock);
    }
    return all;
  }

  static std::string file(const rviz_common::VisualizationFrame & frame)
  {
    return frame.*(&Frame::display_config_file_);
  }

  static bool open(
    rviz_common::VisualizationFrame & frame, rviz_common::VisualizationManager & manager,
    rviz_common::Panel & keep, const QString & keep_class, const std::string & path,
    std::string * error)
  {
    rviz_common::Config config;
    rviz_common::YamlConfigReader reader;
    reader.readFile(config, QString::fromStdString(path));
    if (reader.error()) {
      *error = reader.errorMessage().toStdString();
      return false;
    }
    auto & records = frame.*(&Frame::custom_panels_);
    int at = -1;
    for (int i = 0; i < records.size(); ++i) {
      if (records[i].panel == &keep) {
        at = i;
      }
    }
    if (at < 0) {
      *error = "the MCP Server panel is not one of the window's panels";
      return false;
    }

    // While this is set, what the displays and panels report as they settle
    // does not mark the window modified; the window's own timer clears it.
    frame.*(&Frame::loading_) = true;
    try {
      manager.load(config.mapGetChild("Visualization Manager"));
    } catch (const std::exception & problem) {
      *error = problem.what();
      (frame.*(&Frame::post_load_timer_))->start(1000);
      return false;
    }

    const SplitPanels wanted = splitPanels(config.mapGetChild("Panels"), keep_class);
    PanelRecord mine = records.takeAt(at);
    // Where the class's icon is, as RViz's panel factory looks for it.
    const QString icon = "package://" + keep_class.section('/', 0, 0) + "/icons/classes/" +
      keep_class.section('/', 1) + ".svg";
    const Qt::DockWidgetArea was_in = frame.dockWidgetArea(mine.dock);

    // The layout is restored by the dock's name, so the panel takes the file's
    // before that. One the file does not mention keeps its own, unless another
    // panel of the file has it.
    QString name = wanted.found ? wanted.name : mine.name;
    for (int i = 0; !wanted.found && i < wanted.others.listLength(); ++i) {
      QString other;
      if (wanted.others.listChildAt(i).mapGetString("Name", &other) && other == name) {
        name += " (kept)";
        i = -1;
      }
    }

    // Out of its dock, which goes: File > Open docks every panel afresh, and one
    // that has been in the layout before is given different sizes by it. The
    // panel itself, and what it is serving, carries on.
    const bool floating = mine.dock->isFloating();
    const QRect afloat = mine.dock->geometry();
    mine.dock->setContentWidget(nullptr);
    mine.panel->setParent(nullptr);
    delete mine.dock;

    // File > Open's own code, for every panel but this one.
    std::string problem;
    try {
      (frame.*(&Frame::loadPanels))(wanted.others);
    } catch (const std::exception & failure) {
      problem = failure.what();
    }

    mine.name = name;
    mine.panel->setName(name);
    mine.delete_action->setText(name);
    mine.dock = frame.addPane(name, mine.panel, Qt::LeftDockWidgetArea, floating);
    mine.dock->setIcon(rviz_common::loadPixmap(icon));
    mine.panel->show();
    const int index = wanted.found ?
      std::min(wanted.index, static_cast<int>(records.size())) :
      static_cast<int>(records.size());
    records.insert(index, mine);
    listInOrder(frame, records, index);
    QString layout;
    const rviz_common::Config geometry = config.mapGetChild("Window Geometry");
    if (wanted.found && !geometry.mapGetString("QMainWindow State", &layout)) {
      // Docked afresh in the file's order, as they would be made: this is what
      // the layout is where the file does not give one.
      for (int i = index; i < records.size(); ++i) {
        frame.removeDockWidget(records[i].dock);
        frame.addDockWidget(Qt::LeftDockWidgetArea, records[i].dock);
        records[i].dock->show();
      }
    }

    try {
      (frame.*(&Frame::loadWindowGeometry))(withSidesSaid(frame, geometry));
    } catch (const std::exception & failure) {
      problem = failure.what();
    }
    if (!wanted.found) {
      // The file says nothing of this panel, and it is what says that an agent
      // is connected: it stays where it can be seen.
      keepInView(frame, mine.dock, was_in);
      if (floating && mine.dock->isFloating()) {
        mine.dock->setGeometry(afloat);  // where the person had put it
      }
    }

    // As loadDisplayConfig() ends. Cleared before the name is set: the title is
    // made with whatever the flag says at that moment.
    frame.setWindowModified(false);
    (frame.*(&Frame::markRecentConfig))(path);
    (frame.*(&Frame::setDisplayConfigFile))(path);
    frame.*(&Frame::last_config_dir_) =
      QFileInfo(QString::fromStdString(path)).absolutePath().toStdString();
    (frame.*(&Frame::post_load_timer_))->start(1000);
    if (!problem.empty()) {
      *error = "only part of it could be loaded: " + problem;
      return false;
    }
    return true;
  }

private:
  /// RViz reads "Hide Left Dock" and "Hide Right Dock" into a variable it does
  /// not set first: where a file has neither, a side folds or not by chance.
  /// Such a file is given what the window shows now.
  static rviz_common::Config withSidesSaid(
    const rviz_common::VisualizationFrame & frame, const rviz_common::Config & geometry)
  {
    rviz_common::Config said;
    said.copy(geometry);
    bool folded = false;
    if (!said.mapGetBool("Hide Left Dock", &folded)) {
      said.mapSetValue("Hide Left Dock", (frame.*(&Frame::hide_left_dock_button_))->isChecked());
    }
    if (!said.mapGetBool("Hide Right Dock", &folded)) {
      said.mapSetValue("Hide Right Dock", (frame.*(&Frame::hide_right_dock_button_))->isChecked());
    }
    return said;
  }

  /// The Panels menu and its Delete submenu list panels as they were made.
  static void listInOrder(
    rviz_common::VisualizationFrame & frame, const QList<PanelRecord> & records, int index)
  {
    QMenu * panels = frame.*(&Frame::view_menu_);
    QMenu * remove = frame.*(&Frame::delete_view_menu_);
    QAction * toggle = records[index].dock->toggleViewAction();
    QAction * deletion = records[index].delete_action;
    panels->removeAction(toggle);
    remove->removeAction(deletion);
    if (index + 1 < records.size()) {
      panels->insertAction(records[index + 1].dock->toggleViewAction(), toggle);
      remove->insertAction(records[index + 1].delete_action, deletion);
    } else {
      panels->addAction(toggle);
      remove->addAction(deletion);
    }
    remove->setEnabled(true);
  }

  /// Dock the panel where it can be seen without changing the rest of what the
  /// file gave. A side the file folds away stays folded: any dock that shows in
  /// it unfolds the whole side again.
  static void keepInView(
    rviz_common::VisualizationFrame & frame, rviz_common::PanelDockWidget * dock,
    Qt::DockWidgetArea was_in)
  {
    const bool left_folded = (frame.*(&Frame::hide_left_dock_button_))->isChecked();
    const bool right_folded = (frame.*(&Frame::hide_right_dock_button_))->isChecked();
    Qt::DockWidgetArea area = was_in == Qt::RightDockWidgetArea ?
      Qt::RightDockWidgetArea : Qt::LeftDockWidgetArea;
    const bool folded = area == Qt::LeftDockWidgetArea ? left_folded : right_folded;
    if (folded && left_folded && right_folded) {
      // Neither side can take it: afloat, over the view.
      const bool blocked = dock->blockSignals(true);
      dock->setCollapsed(false);
      dock->setFloating(true);
      dock->show();
      dock->blockSignals(blocked);
      return;
    }
    if (folded) {
      area = area == Qt::LeftDockWidgetArea ?
        Qt::RightDockWidgetArea : Qt::LeftDockWidgetArea;
    }
    if (frame.dockWidgetArea(dock) != area) {
      frame.addDockWidget(area, dock);
    }
    dock->setCollapsed(false);
    dock->show();
    dock->raise();
  }
};

}  // namespace

SplitPanels splitPanels(const rviz_common::Config & panels, const QString & class_id)
{
  SplitPanels split;
  split.others.setType(rviz_common::Config::List);
  const int count = panels.listLength();
  for (int i = 0; i < count; ++i) {
    const rviz_common::Config panel = panels.listChildAt(i);
    QString this_class;
    QString name;
    if (panel.mapGetString("Class", &this_class) && this_class == class_id &&
      panel.mapGetString("Name", &name))
    {
      if (!split.found) {
        split.found = true;
        split.name = name;
        split.index = i;
      }
      continue;
    }
    split.others.listAppendNew().copy(panel);
  }
  return split;
}

bool sameFile(const std::string & path, const std::string & other)
{
  std::string second = other;
  if (second.rfind("~/", 0) == 0) {
    second = QDir::homePath().toStdString() + second.substr(1);
  }
  std::error_code unknown;
  return std::filesystem::equivalent(path, second, unknown) && !unknown;
}

/// Watches for anything changing after a copy was written: what RViz's window
/// marks itself modified for, which it cannot say a second time.
class FrameSaves::Copy : public QObject
{
public:
  Copy(rviz_common::VisualizationFrame & frame, rviz_common::VisualizationManager & manager)
  : frame_(frame), panels_(Frame::panels(frame))
  {
    const auto changed = [this] {changed_ = true;};
    connect(&manager, &rviz_common::VisualizationManager::configChanged, this, changed);
    frame.installEventFilter(this);
    for (const auto & [panel, dock] : panels_) {
      connect(panel, &rviz_common::Panel::configChanged, this, changed);
      connect(dock->toggleViewAction(), &QAction::triggered, this, changed);
      connect(dock, &rviz_common::PanelDockWidget::closed, this, changed);
      dock->installEventFilter(this);
    }
  }

  bool stillAll() const {return !changed_ && Frame::panels(frame_) == panels_;}

  bool eventFilter(QObject * watched, QEvent * event) override
  {
    // A move or resize is a change of layout. A mark that is cleared means
    // saved or opened since, so that this copy speaks of something older.
    if (event->type() == QEvent::Move || event->type() == QEvent::Resize ||
      (watched == &frame_ && event->type() == QEvent::ModifiedChange &&
      !frame_.isWindowModified()))
    {
      changed_ = true;
    }
    return false;
  }

private:
  rviz_common::VisualizationFrame & frame_;
  const Frame::Panels panels_;
  bool changed_ = false;
};

FrameSaves::FrameSaves(
  rviz_common::VisualizationFrame & frame, rviz_common::VisualizationManager & manager)
: frame_(frame), manager_(manager) {}

FrameSaves::~FrameSaves() = default;

bool FrameSaves::save(const std::string & path, std::string * error)
{
  const bool was_modified = frame_.isWindowModified();
  if (!frame_.saveDisplayConfig(QString::fromStdString(path))) {
    *error = frame_.getErrorMessage().toStdString();
    return false;
  }
  copy_.reset();
  // Asked after writing, when both exist if they are one.
  if (was_modified && !sameFile(path, currentFile(frame_))) {
    frame_.setWindowModified(true);
    copy_ = std::make_unique<Copy>(frame_, manager_);
  }
  return true;
}

bool FrameSaves::unsaved() const
{
  return frame_.isWindowModified() && !(copy_ && copy_->stillAll());
}

std::string currentFile(const rviz_common::VisualizationFrame & frame)
{
  return Frame::file(frame);
}

bool openKeepingPanel(
  rviz_common::VisualizationFrame & frame, rviz_common::VisualizationManager & manager,
  rviz_common::Panel & keep, const QString & keep_class, const std::string & path,
  std::string * error)
{
  return Frame::open(frame, manager, keep, keep_class, path, error);
}

}  // namespace rviz_mcp_server
