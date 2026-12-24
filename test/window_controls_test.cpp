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
#include <string>
#include <vector>

#include <QApplication>  // NOLINT: cpplint cannot handle the include order here
#include <QCheckBox>  // NOLINT
#include <QComboBox>  // NOLINT
#include <QDialog>  // NOLINT
#include <QDockWidget>  // NOLINT
#include <QDoubleSpinBox>  // NOLINT
#include <QFileDialog>  // NOLINT
#include <QFormLayout>  // NOLINT
#include <QGroupBox>  // NOLINT
#include <QInputDialog>  // NOLINT
#include <QLabel>  // NOLINT
#include <QLineEdit>  // NOLINT
#include <QListWidget>  // NOLINT
#include <QMainWindow>  // NOLINT
#include <QMenu>  // NOLINT
#include <QPlainTextEdit>  // NOLINT
#include <QProgressBar>  // NOLINT
#include <QPushButton>  // NOLINT
#include <QRadioButton>  // NOLINT
#include <QTabWidget>  // NOLINT
#include <QTimer>  // NOLINT
#include <QVBoxLayout>  // NOLINT

#include "confirm_box.hpp"  // NOLINT(build/include_subdir): private to src
#include "rviz_common/panel.hpp"
#include "window_controls.hpp"  // NOLINT(build/include_subdir): private to src

namespace rviz_mcp_server
{
namespace
{

class APanel : public rviz_common::Panel
{
public:
  explicit APanel(const QString & class_id) {setClassId(class_id);}
};

/// A main window with a panel in it such as a package brings.
class WindowControlsTest : public ::testing::Test
{
protected:
  WindowControlsTest()
  : controls([this] {return &main;})
  {
    panel = dockedPanel("Robot", "robot_plugins/RobotPanel");
    layout = new QVBoxLayout(panel);
  }

  APanel * dockedPanel(const QString & name, const QString & class_id)
  {
    auto * content = new APanel(class_id);
    auto * dock = new QDockWidget(name, &main);
    dock->setWidget(content);
    main.addDockWidget(Qt::LeftDockWidgetArea, dock);
    return content;
  }

  void show()
  {
    main.resize(900, 700);
    main.show();
    QApplication::processEvents();
  }

  WindowContents read(const std::string & window = "Robot", const std::string & tab = "")
  {
    std::string why;
    const auto contents = controls.read(window, tab, &why);
    EXPECT_TRUE(contents) << why;
    return contents.value_or(WindowContents{});
  }

  Control named(const std::string & name, const std::string & window = "Robot")
  {
    for (const auto & control : read(window).controls) {
      if (control.name == name) {
        return control;
      }
    }
    ADD_FAILURE() << "no control " << name;
    return {};
  }

  void set(const std::string & name, const Json & value)
  {
    const int id = named(name).id;
    EXPECT_EQ("", controls.whyNotSet(id, value));
    controls.set(id, value);
    QApplication::processEvents();
  }

  QMainWindow main;
  APanel * panel = nullptr;
  QVBoxLayout * layout = nullptr;
  WindowControls controls;
};

TEST_F(WindowControlsTest, RVizsOwnPanelsAndThisServersAreNotAmongTheWindows)
{
  dockedPanel("Displays", "rviz_common/Displays");
  dockedPanel("MCP Server", "rviz_mcp_server/McpPanel");
  dockedPanel("Robot", "robot_plugins/RobotPanel");
  dockedPanel("Slider", "");
  show();
  std::vector<std::string> names;
  for (const auto & window : controls.windows()) {
    names.push_back(window.name + " " + window.kind);
  }
  EXPECT_EQ(
    (std::vector<std::string>{"Robot panel", "Robot #2 panel", "Slider display window"}), names);
}

TEST_F(WindowControlsTest, ControlsAreReadWithTheirNamesAndValues)
{
  auto * group = new QGroupBox("Speed");
  group->setCheckable(true);
  auto * form = new QFormLayout(group);
  auto * scale = new QDoubleSpinBox;
  scale->setRange(0.0, 1.0);
  scale->setValue(0.1);
  form->addRow("Velocity Scaling:", scale);
  auto * planner = new QComboBox;
  planner->addItems({"RRT", "PRM"});
  form->addRow("Planner", planner);
  layout->addWidget(group);
  auto * plan = new QPushButton("&Plan");
  plan->setEnabled(false);
  layout->addWidget(plan);
  auto * state = new QLabel("<b>Ready</b> to<br>go");
  layout->addWidget(state);
  auto * hidden = new QPushButton("Secret");
  layout->addWidget(hidden);
  show();
  hidden->hide();

  const auto contents = read();
  EXPECT_EQ(std::vector<std::string>{"Ready to go"}, contents.text);
  ASSERT_EQ(4u, contents.controls.size());
  EXPECT_EQ("checkbox", contents.controls[0].kind);
  EXPECT_EQ("Speed", contents.controls[0].name);
  EXPECT_EQ("number", contents.controls[1].kind);
  EXPECT_EQ("Velocity Scaling:", contents.controls[1].name);
  EXPECT_FALSE(contents.controls[1].guessed);
  EXPECT_EQ(Json(0.1), contents.controls[1].value);
  EXPECT_EQ("Planner", contents.controls[2].name);
  EXPECT_EQ(Json("RRT"), contents.controls[2].value);
  EXPECT_EQ((std::vector<std::string>{"RRT", "PRM"}), contents.controls[2].options);
  EXPECT_EQ("Plan", contents.controls[3].name);
  EXPECT_FALSE(contents.controls[3].enabled);
}

TEST_F(WindowControlsTest, ANameTakenFromWhatIsBesideSaysSo)
{
  auto * row = new QHBoxLayout;
  row->addWidget(new QLabel("Host:"));
  row->addWidget(new QLineEdit("localhost"));
  layout->addLayout(row);
  show();
  const auto control = named("Host:");
  EXPECT_TRUE(control.guessed);
  EXPECT_EQ(Json("localhost"), control.value);
  EXPECT_TRUE(read().text.empty());  // it is the control's name, not said twice
}

TEST_F(WindowControlsTest, OfALongLogTheEndIsRead)
{
  auto * log = new QPlainTextEdit;
  log->setObjectName("log");
  log->setReadOnly(true);
  log->setPlainText("Started.\n" + QString("Trying.\n").repeated(300) + "No plan was found.");
  layout->addWidget(log);
  show();
  const std::string value = named("log").value.get<std::string>();
  EXPECT_EQ(0u, value.find("..."));
  EXPECT_EQ(std::string::npos, value.find("Started."));
  EXPECT_NE(std::string::npos, value.find("No plan was found."));
  EXPECT_LT(value.size(), 1100u);
}

TEST_F(WindowControlsTest, TwoAlikeAreToldApart)
{
  layout->addWidget(new QPushButton("Go"));
  layout->addWidget(new QPushButton("Go"));
  show();
  const auto contents = read();
  EXPECT_EQ("1 of 2", contents.controls[0].which);
  EXPECT_EQ("2 of 2", contents.controls[1].which);
  EXPECT_NE(contents.controls[0].id, contents.controls[1].id);
}

TEST_F(WindowControlsTest, APasswordIsNeitherReadNorTyped)
{
  auto * secret = new QLineEdit("hunter2");
  secret->setEchoMode(QLineEdit::Password);
  secret->setAccessibleName("Password");
  layout->addWidget(secret);
  show();
  const auto control = named("Password");
  EXPECT_EQ("password", control.kind);
  EXPECT_TRUE(control.value.is_null());
  EXPECT_NE("", controls.whyNotSet(control.id, "x"));
}

TEST_F(WindowControlsTest, ATabIsOpenedToReadIt)
{
  auto * tabs = new QTabWidget;
  tabs->addTab(new QPushButton("First"), "&One");
  tabs->addTab(new QPushButton("Second"), "Two");
  layout->addWidget(tabs);
  show();
  auto contents = read();
  ASSERT_EQ(1u, contents.tabs.size());
  EXPECT_EQ((std::vector<std::string>{"One", "Two"}), contents.tabs[0].names);
  EXPECT_EQ("One", contents.tabs[0].current);
  EXPECT_EQ("First", contents.controls.at(0).name);
  contents = read("Robot", "Two");
  EXPECT_EQ("Two", contents.tabs[0].current);
  EXPECT_EQ("Second", contents.controls.at(0).name);
  std::string why;
  EXPECT_FALSE(controls.read("Robot", "Three", &why));
  EXPECT_NE(std::string::npos, why.find("One"));
}

TEST_F(WindowControlsTest, APanelBehindAnotherIsBroughtForward)
{
  auto * other = dockedPanel("Other", "robot_plugins/Other");
  (new QVBoxLayout(other))->addWidget(new QPushButton("Behind"));
  layout->addWidget(new QPushButton("Front"));
  auto docks = main.findChildren<QDockWidget *>();
  main.tabifyDockWidget(docks[0], docks[1]);
  show();
  docks[0]->raise();
  QApplication::processEvents();
  EXPECT_EQ("Behind", named("Behind", "Other").name);
  EXPECT_EQ("Front", named("Front").name);
}

TEST_F(WindowControlsTest, AClosedWindowIsNotRead)
{
  show();
  main.findChild<QDockWidget *>()->hide();
  EXPECT_FALSE(controls.windows().at(0).visible);
  std::string why;
  EXPECT_FALSE(controls.read("Robot", "", &why));
  EXPECT_NE(std::string::npos, why.find("edit_panels"));
}

TEST_F(WindowControlsTest, PressingIsHeardOnceTheCallHasReturned)
{
  int pressed = 0;
  auto * go = new QPushButton("Go");
  QObject::connect(go, &QPushButton::clicked, [&] {++pressed;});
  layout->addWidget(go);
  show();
  controls.press(named("Go").id);
  EXPECT_EQ(0, pressed);
  QApplication::processEvents();
  EXPECT_EQ(1, pressed);
}

TEST_F(WindowControlsTest, AButtonThatOpensAMenuIsNotPressed)
{
  auto * more = new QPushButton("More");
  more->setMenu(new QMenu(more));
  layout->addWidget(more);
  show();
  EXPECT_NE("", controls.whyNotPress(named("More").id));
}

TEST_F(WindowControlsTest, WhatIsOnOrOffIsSetAndNotPressed)
{
  auto * brake = new QPushButton("Brake");
  brake->setCheckable(true);
  int clicks = 0;
  QObject::connect(brake, &QPushButton::clicked, [&] {++clicks;});
  layout->addWidget(new QCheckBox("Look around"));
  layout->addWidget(new QRadioButton("Fast"));
  layout->addWidget(brake);
  show();
  for (const char * name : {"Look around", "Fast", "Brake"}) {
    EXPECT_NE(std::string::npos, controls.whyNotPress(named(name).id).find("'set'")) << name;
  }
  set("Brake", true);
  set("Brake", true);  // as it is already
  EXPECT_TRUE(brake->isChecked());
  EXPECT_EQ(1, clicks);
}

TEST_F(WindowControlsTest, SettingTellsThePanelWhatAPersonsHandWould)
{
  std::vector<std::string> heard;
  auto * planner = new QComboBox;
  planner->addItems({"RRT", "PRM"});
  planner->setAccessibleName("Planner");
  QObject::connect(
    planner, QOverload<int>::of(&QComboBox::activated),
    [&](int index) {heard.push_back("chosen " + std::to_string(index));});
  auto * host = new QLineEdit;
  host->setAccessibleName("Host");
  QObject::connect(host, &QLineEdit::textEdited, [&] {heard.push_back("typed");});
  QObject::connect(host, &QLineEdit::editingFinished, [&] {heard.push_back("left");});
  auto * scale = new QDoubleSpinBox;
  scale->setRange(0.0, 1.0);
  scale->setAccessibleName("Scale");
  QObject::connect(scale, &QDoubleSpinBox::editingFinished, [&] {heard.push_back("scaled");});
  auto * look = new QCheckBox("Look around");
  QObject::connect(look, &QCheckBox::clicked, [&] {heard.push_back("ticked");});
  auto * places = new QListWidget;
  places->addItems({"Kitchen", "Hall"});
  places->setAccessibleName("Places");
  QObject::connect(
    places, &QListWidget::itemClicked,
    [&](const QListWidgetItem * item) {heard.push_back(item->text().toStdString());});
  for (QWidget * each : std::vector<QWidget *>{planner, host, scale, look, places}) {
    layout->addWidget(each);
  }
  show();

  set("Planner", "PRM");
  set("Host", "robot.local");
  set("Scale", 0.25);
  set("Look around", true);
  set("Places", "Hall");
  EXPECT_EQ(
    (std::vector<std::string>{"chosen 1", "typed", "left", "scaled", "ticked", "Hall"}), heard);
  EXPECT_EQ(Json("PRM"), named("Planner").value);
  EXPECT_EQ(Json("robot.local"), named("Host").value);
  EXPECT_EQ(Json(0.25), named("Scale").value);
  EXPECT_EQ(Json(true), named("Look around").value);
  EXPECT_EQ(Json("Hall"), named("Places").value);
}

TEST_F(WindowControlsTest, AValueThatCannotBeIsRefusedBeforehand)
{
  auto * scale = new QDoubleSpinBox;
  scale->setRange(0.0, 1.0);
  scale->setAccessibleName("Scale");
  auto * planner = new QComboBox;
  planner->addItems({"RRT", "PRM"});
  planner->setAccessibleName("Planner");
  auto * fixed = new QLineEdit("no");
  fixed->setReadOnly(true);
  fixed->setAccessibleName("Fixed");
  auto * bar = new QProgressBar;
  bar->setAccessibleName("Progress");
  auto * go = new QPushButton("Go");
  for (QWidget * each : std::vector<QWidget *>{scale, planner, fixed, bar, go}) {
    layout->addWidget(each);
  }
  show();
  EXPECT_NE("", controls.whyNotSet(named("Scale").id, 2.0));
  EXPECT_NE("", controls.whyNotSet(named("Scale").id, "0.5"));
  EXPECT_NE("", controls.whyNotSet(named("Planner").id, "A*"));
  EXPECT_NE("", controls.whyNotSet(named("Fixed").id, "yes"));
  EXPECT_NE("", controls.whyNotSet(named("Progress").id, 5));
  EXPECT_NE("", controls.whyNotSet(named("Go").id, "x"));
  EXPECT_NE("", controls.whyNotPress(named("Planner").id));
}

TEST_F(WindowControlsTest, AnIdIsNeverAnotherControls)
{
  auto * go = new QPushButton("Go");
  layout->addWidget(go);
  show();
  const int id = named("Go").id;
  delete go;
  EXPECT_FALSE(controls.find(id));
  layout->addWidget(new QPushButton("Go"));
  QApplication::processEvents();
  EXPECT_FALSE(controls.find(id));
  EXPECT_NE(id, named("Go").id);
  controls.press(id);  // nothing to press, and nothing happens
}

TEST_F(WindowControlsTest, ADialogAPanelOpensIsReadAndAnsweredWhileItIsOpen)
{
  QString said;
  auto * ask = new QPushButton("Ask");
  QObject::connect(
    ask, &QPushButton::clicked, [&] {
      said = QInputDialog::getText(panel, "Name it", "Name:");
    });
  layout->addWidget(ask);
  show();
  bool ran = false;
  QTimer::singleShot(
    50, [&] {
      ran = true;
      EXPECT_EQ("the dialog 'Name it'", controls.openDialog());
      EXPECT_EQ(kDialogWindow, controls.windows().at(0).name);
      const int field = named("Name:", kDialogWindow).id;
      EXPECT_EQ("", controls.whyNotSet(field, "home"));
      controls.set(field, "home");
      controls.press(named("OK", kDialogWindow).id);
    });
  controls.press(named("Ask").id);
  QApplication::processEvents(QEventLoop::AllEvents, 100);
  while (!ran) {
    QApplication::processEvents(QEventLoop::WaitForMoreEvents, 100);
  }
  EXPECT_EQ("home", said);
  EXPECT_EQ("", controls.openDialog());
}

TEST_F(WindowControlsTest, OfADialogForFilesOnlyCancelIsGiven)
{
  show();
  QFileDialog files(panel);
  files.setOption(QFileDialog::DontUseNativeDialog);
  files.open();
  const auto contents = read(kDialogWindow);
  ASSERT_EQ(1u, contents.controls.size());
  EXPECT_EQ("Cancel", contents.controls[0].name);
  EXPECT_TRUE(contents.text.empty());
  EXPECT_NE("", controls.whyNotSet(contents.controls[0].id, "x"));
  controls.press(contents.controls[0].id);
  QApplication::processEvents();
  EXPECT_FALSE(files.isVisible());
}

TEST_F(WindowControlsTest, ADialogOfRVizsOwnIsOnlyReported)
{
  show();
  QDialog dialog(&main);
  dialog.setWindowTitle("Save changes?");
  auto * inside = new QVBoxLayout(&dialog);
  inside->addWidget(new QLabel("There are unsaved changes."));
  inside->addWidget(new QPushButton("Discard"));
  dialog.open();
  auto contents = read(kDialogWindow);
  EXPECT_EQ(std::vector<std::string>{"There are unsaved changes."}, contents.text);
  EXPECT_TRUE(contents.controls.empty());
  EXPECT_NE("", contents.window.note);
  // One a panel's button brought up without saying whose it is may be answered.
  controls.allowDialog();
  contents = read(kDialogWindow);
  EXPECT_EQ(1u, contents.controls.size());
}

TEST_F(WindowControlsTest, ThisServersOwnQuestionIsNoneOfTheWindows)
{
  show();
  QDialog question(panel);
  question.setProperty(kOwnDialog, true);
  question.open();
  EXPECT_EQ("", controls.openDialog());
  EXPECT_EQ("Robot", controls.windows().at(0).name);
}

TEST_F(WindowControlsTest, AnOutlineIsTakenAwayAgain)
{
  auto * go = new QPushButton("Go");
  layout->addWidget(go);
  show();
  const auto before = panel->children().size();
  auto clear = controls.outline({named("Go").id});
  EXPECT_EQ(before + 1, panel->children().size());
  EXPECT_EQ(1u, read().controls.size());  // and is no control
  clear();
  EXPECT_EQ(before, panel->children().size());
  clear = controls.outline({named("Go").id});
  delete go;
  clear();
}

}  // namespace
}  // namespace rviz_mcp_server

int main(int argc, char ** argv)
{
  qputenv("QT_QPA_PLATFORM", "offscreen");
  QApplication application(argc, argv);
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
