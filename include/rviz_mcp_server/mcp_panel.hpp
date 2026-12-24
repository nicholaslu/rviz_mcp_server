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

#ifndef RVIZ_MCP_SERVER__MCP_PANEL_HPP_
#define RVIZ_MCP_SERVER__MCP_PANEL_HPP_

#include <memory>
#include <string>

#include <QPointer>  // NOLINT: cpplint cannot handle the include order here
#include <QString>  // NOLINT
#include <QWindow>  // NOLINT

#include "rviz_common/panel.hpp"
#include "rviz_mcp_server/mcp_host.hpp"

class QCheckBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTreeWidget;
class QWidget;

namespace rviz_mcp_server
{

/// A panel that serves RViz's state to an AI agent over MCP.
///
/// Off until the user turns it on: adding the panel does not open a port, unless
/// the person at this computer has ticked "Start automatically". It listens on
/// this computer only, unless the user allows the network, and then only with a
/// token, which the panel makes and shows.
class McpPanel : public rviz_common::Panel
{
  Q_OBJECT

public:
  explicit McpPanel(QWidget * parent = nullptr);
  ~McpPanel() override;

  void onInitialize() override;

  /// The port and the network choice are kept; whether the server runs, or
  /// starts by itself, is not: a configuration file cannot start it.
  void load(const rviz_common::Config & config) override;
  void save(rviz_common::Config config) const override;

private Q_SLOTS:
  void toggleServer(bool on);
  /// Start the server if the person has asked for that, for this computer only.
  void startAutomatically();
  void updateEnabledControls();
  /// Who can connect, as the network choice says.
  void showStatus();

private:
  bool start();
  void stop();
  /// The confirmation dialogue and the way RViz's window reads and writes files.
  McpHost::Application application();
  void showCall(const CallRecord & record);
  void showUrl();
  /// Why the server could not start; an empty text takes it away.
  void setError(const QString & text);
  void showNoCalls();
  /// Make the switch, the warning and the notice over the view say what the host does.
  void showSwitch();

  std::unique_ptr<McpHost> host_;

  QPushButton * toggle_ = nullptr;
  QSpinBox * port_ = nullptr;
  QCheckBox * auto_start_ = nullptr;
  QCheckBox * network_ = nullptr;
  QGroupBox * connection_ = nullptr;
  QLineEdit * url_ = nullptr;
  QLabel * token_label_ = nullptr;
  QWidget * token_row_ = nullptr;
  QLineEdit * token_text_ = nullptr;
  QLabel * error_ = nullptr;
  QLabel * status_ = nullptr;
  QCheckBox * skip_ = nullptr;
  QWidget * warning_ = nullptr;
  /// Over the 3D view while the switch is on.
  QPointer<QWindow> notice_;
  QLabel * no_calls_ = nullptr;
  QTreeWidget * calls_ = nullptr;
  /// Whether the panel came out of a configuration file.
  bool loaded_ = false;
};

}  // namespace rviz_mcp_server

#endif  // RVIZ_MCP_SERVER__MCP_PANEL_HPP_
