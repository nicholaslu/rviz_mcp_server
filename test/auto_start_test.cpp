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

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>

#include <QApplication>  // NOLINT: cpplint cannot handle the include order here
#include <QCheckBox>  // NOLINT
#include <QDir>  // NOLINT
#include <QLabel>  // NOLINT
#include <QLineEdit>  // NOLINT
#include <QMessageBox>  // NOLINT
#include <QPushButton>  // NOLINT
#include <QSettings>  // NOLINT
#include <QString>  // NOLINT

#include "httplib.h"  // NOLINT(build/include_subdir): the vendored header is not in a subdirectory
#include "rviz_common/display_context.hpp"
#include "rviz_common/yaml_config_reader.hpp"
#include "rviz_common/yaml_config_writer.hpp"
#include "rviz_mcp_server/mcp_panel.hpp"
#include "rviz_mcp_server/network_address.hpp"

namespace rviz_mcp_server
{
namespace
{

// The panel and the server it starts need a context to be there, not to do
// anything: no tool is called.
class IdleContext : public rviz_common::DisplayContext
{
public:
  Ogre::SceneManager * getSceneManager() const override {return nullptr;}
  rviz_common::WindowManagerInterface * getWindowManager() const override {return nullptr;}
  std::shared_ptr<rviz_common::interaction::SelectionManagerIface>
  getSelectionManager() const override {return nullptr;}
  std::shared_ptr<rviz_common::interaction::HandlerManagerIface>
  getHandlerManager() const override {return nullptr;}
  std::shared_ptr<rviz_common::interaction::ViewPickerIface>
  getViewPicker() const override {return nullptr;}
  rviz_common::FrameManagerIface * getFrameManager() const override {return nullptr;}
  QString getFixedFrame() const override {return "map";}
  uint64_t getFrameCount() const override {return 0;}
  rviz_common::DisplayFactory * getDisplayFactory() const override {return nullptr;}
  rviz_common::ros_integration::RosNodeAbstractionIface::WeakPtr
  getRosNodeAbstraction() const override {return {};}
  void handleChar(QKeyEvent *, rviz_common::RenderPanel *) override {}
  void handleMouseEvent(const rviz_common::ViewportMouseEvent &) override {}
  rviz_common::ToolManager * getToolManager() const override {return nullptr;}
  rviz_common::ViewManager * getViewManager() const override {return nullptr;}
  rviz_common::transformation::TransformationManager *
  getTransformationManager() override {return nullptr;}
  rviz_common::DisplayGroup * getRootDisplayGroup() const override {return nullptr;}
  uint32_t getDefaultVisibilityBit() const override {return 0;}
  rviz_common::BitAllocator * visibilityBits() override {return nullptr;}
  void setStatus(const QString &) override {}
  QString getHelpPath() const override {return {};}
  std::shared_ptr<rclcpp::Clock> getClock() override {return nullptr;}
  void lockRender() override {}
  void unlockRender() override {}
  void queueRender() override {}
};

int freePort()
{
  const int socket_fd = ::socket(AF_INET, SOCK_STREAM, 0);
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  socklen_t size = sizeof(address);
  ::bind(socket_fd, reinterpret_cast<sockaddr *>(&address), size);
  ::getsockname(socket_fd, reinterpret_cast<sockaddr *>(&address), &size);
  ::close(socket_fd);
  return ntohs(address.sin_port);
}

/// A panel as RViz makes one: added by hand, or out of a file, which gives it
/// its settings after it is initialized.
class Panel
{
public:
  Panel() {panel_.initialize(&context_);}

  explicit Panel(const std::string & settings)
  : Panel()
  {
    rviz_common::Config config;
    rviz_common::YamlConfigReader reader;
    reader.readString(config, QString::fromStdString("{Name: MCP Server, " + settings + "}"));
    EXPECT_FALSE(reader.error());
    panel_.load(config);
  }

  /// Let what RViz was doing finish.
  Panel & settle()
  {
    QCoreApplication::processEvents();
    return *this;
  }

  QCheckBox & box(const QString & text)
  {
    for (auto * found : panel_.findChildren<QCheckBox *>()) {
      if (found->text() == text) {
        return *found;
      }
    }
    throw std::runtime_error("no check box " + text.toStdString());
  }

  QPushButton & button()
  {
    for (auto * found : panel_.findChildren<QPushButton *>()) {
      if (found->isCheckable()) {
        return *found;
      }
    }
    throw std::runtime_error("no start button");
  }

  bool running() {return button().isChecked();}

  std::string address()
  {
    for (auto * found : panel_.findChildren<QLineEdit *>()) {
      if (found->accessibleName() == "Address") {
        return found->text().toStdString();
      }
    }
    return {};
  }

  std::string error()
  {
    for (auto * found : panel_.findChildren<QLabel *>()) {
      if (found->text().startsWith("Could not start") && !found->isHidden()) {
        return found->text().toStdString();
      }
    }
    return {};
  }

  std::string saved()
  {
    rviz_common::Config config;
    panel_.save(config);
    rviz_common::YamlConfigWriter writer;
    return writer.writeString(config).toStdString();
  }

private:
  IdleContext context_;
  McpPanel panel_;
};

std::string onPort(int port)
{
  return "Port: " + std::to_string(port);
}

std::string local(int port)
{
  return "http://127.0.0.1:" + std::to_string(port) + "/mcp";
}

void askToStartAutomatically(bool on)
{
  Panel panel;
  panel.box("Start automatically").setChecked(on);
}

class AutoStartTest : public ::testing::Test
{
protected:
  void SetUp() override {askToStartAutomatically(false);}
};

TEST_F(AutoStartTest, NothingStartsUnlessAsked)
{
  Panel added;
  EXPECT_FALSE(added.settle().running());
  EXPECT_FALSE(added.box("Start automatically").isChecked());
  Panel opened(onPort(freePort()));
  EXPECT_FALSE(opened.settle().running());
}

TEST_F(AutoStartTest, TickingIsForLaterPanelsWhichStartOnTheFilesPort)
{
  const int port = freePort();
  Panel first(onPort(port));
  first.settle().box("Start automatically").setChecked(true);
  EXPECT_FALSE(first.settle().running());

  Panel next(onPort(port));
  EXPECT_TRUE(next.box("Start automatically").isChecked());
  ASSERT_TRUE(next.settle().running()) << next.error();
  EXPECT_EQ(local(port), next.address());
  // Unticking does not stop what runs.
  next.box("Start automatically").setChecked(false);
  EXPECT_TRUE(next.running());
}

TEST_F(AutoStartTest, AFileCannotOpenTheNetwork)
{
  const int port = freePort();
  const std::string settings = onPort(port) + ", Network: true";
  {
    Panel by_hand(settings);
    EXPECT_TRUE(by_hand.settle().box("Allow other computers").isChecked());  // as the file says
  }
  askToStartAutomatically(true);
  Panel panel(settings);
  ASSERT_TRUE(panel.settle().running()) << panel.error();
  EXPECT_FALSE(panel.box("Allow other computers").isChecked());
  EXPECT_EQ(local(port), panel.address());
  const std::string elsewhere = localNetworkAddress();
  if (!elsewhere.empty()) {
    httplib::Client client(elsewhere, port);
    client.set_connection_timeout(2);
    EXPECT_FALSE(client.Post("/mcp", "{}", "application/json"));
  }
}

TEST_F(AutoStartTest, AutostartInAFileDoesNothing)
{
  Panel panel(onPort(freePort()) + ", Autostart: true");
  EXPECT_FALSE(panel.settle().running());
  EXPECT_EQ(std::string::npos, panel.saved().find("Autostart"));
}

TEST_F(AutoStartTest, TheChoiceIsNotSavedInTheFile)
{
  askToStartAutomatically(true);
  Panel panel(onPort(freePort()));
  ASSERT_TRUE(panel.settle().running()) << panel.error();
  const std::string saved = panel.saved();
  EXPECT_NE(std::string::npos, saved.find("Port")) << saved;
  EXPECT_EQ(std::string::npos, saved.find("tart")) << saved;
}

TEST_F(AutoStartTest, ATakenPortIsSaidInThePanelAndNoBoxOpens)
{
  askToStartAutomatically(true);
  const int port = freePort();
  Panel first(onPort(port));
  ASSERT_TRUE(first.settle().running()) << first.error();

  Panel second(onPort(port));
  EXPECT_FALSE(second.settle().running());
  EXPECT_NE(std::string::npos, second.error().find(std::to_string(port))) << second.error();
  for (auto * widget : QApplication::topLevelWidgets()) {
    EXPECT_EQ(nullptr, qobject_cast<QMessageBox *>(widget));
  }
}

TEST_F(AutoStartTest, StoppedByHandItStaysStoppedUntilAPanelIsAddedByHand)
{
  askToStartAutomatically(true);
  const std::string settings = onPort(freePort());
  {
    Panel panel(settings);
    ASSERT_TRUE(panel.settle().running()) << panel.error();
    panel.button().click();
    EXPECT_FALSE(panel.running());
  }
  {
    Panel opened(settings);  // File > Open makes the panels anew
    EXPECT_FALSE(opened.settle().running());
  }
  Panel added;
  EXPECT_TRUE(added.settle().running()) << added.error();
}

TEST_F(AutoStartTest, StartedByHandAgainAFileStartsItAgain)
{
  askToStartAutomatically(true);
  const std::string settings = onPort(freePort());
  {
    Panel panel(settings);
    ASSERT_TRUE(panel.settle().running()) << panel.error();
    panel.button().click();
    panel.button().click();
    EXPECT_TRUE(panel.running()) << panel.error();
  }  // going away with the server running is not the person stopping it
  for (int i = 0; i < 20; ++i) {
    Panel opened(settings);  // and the port is free for it each time
    ASSERT_TRUE(opened.settle().running()) << i << ": " << opened.error();
  }
}

}  // namespace
}  // namespace rviz_mcp_server

int main(int argc, char ** argv)
{
  // Settings of a directory of the test's own: the person's are not touched.
  char pattern[] = "/tmp/rviz_mcp_settings_XXXXXX";
  const std::string directory = mkdtemp(pattern);
  setenv("HOME", directory.c_str(), 1);
  QSettings::setPath(
    QSettings::IniFormat, QSettings::UserScope, QString::fromStdString(directory));
  qputenv("QT_QPA_PLATFORM", "offscreen");
  QApplication application(argc, argv);
  ::testing::InitGoogleTest(&argc, argv);
  const int result = RUN_ALL_TESTS();
  std::filesystem::remove_all(directory);
  return result;
}
