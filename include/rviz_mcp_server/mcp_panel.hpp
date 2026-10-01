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

#ifndef RVIZ_MCP_SERVER__MCP_PANEL_HPP_
#define RVIZ_MCP_SERVER__MCP_PANEL_HPP_

#include <memory>
#include <string>

#include <QString>  // NOLINT: cpplint cannot handle the include order here

#include "rviz_common/panel.hpp"
#include "rviz_mcp_server/endpoint.hpp"
#include "rviz_mcp_server/http_listener.hpp"
#include "rviz_mcp_server/tool.hpp"

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace rviz_mcp_server
{

/// A panel that serves RViz's state to an AI agent over MCP.
///
/// Off until the user turns it on: adding the panel does not open a port. It
/// listens on this computer only, unless the user allows the network, and then
/// only with a token, which the panel makes and shows.
class McpPanel : public rviz_common::Panel
{
  Q_OBJECT

public:
  explicit McpPanel(QWidget * parent = nullptr);
  ~McpPanel() override;

  void onInitialize() override;

  /// The port and the network choice are kept; whether the server runs is not.
  /// A configuration with `Autostart: true`, written by hand, starts it on
  /// load, for unattended use; saving never writes that.
  void load(const rviz_common::Config & config) override;
  void save(rviz_common::Config config) const override;

private Q_SLOTS:
  void toggleServer(bool on);
  void updateEnabledControls();

private:
  bool start();
  void stop();
  void showCall(const CallRecord & record);
  void showUrl();
  void setStatus(const QString & text, bool is_error = false);

  ToolRegistry tools_;
  std::unique_ptr<McpEndpoint> endpoint_;
  std::unique_ptr<HttpListener> listener_;
  std::string token_;

  QPushButton * toggle_ = nullptr;
  QSpinBox * port_ = nullptr;
  QCheckBox * network_ = nullptr;
  QLineEdit * url_ = nullptr;
  QLineEdit * token_text_ = nullptr;
  QLineEdit * command_ = nullptr;
  QLabel * status_ = nullptr;
  QTableWidget * calls_ = nullptr;
  bool autostart_ = false;
  bool tools_registered_ = false;
};

}  // namespace rviz_mcp_server

#endif  // RVIZ_MCP_SERVER__MCP_PANEL_HPP_
