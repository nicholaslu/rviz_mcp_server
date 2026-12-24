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

#ifndef WINDOW_CONTROLS_HPP_
#define WINDOW_CONTROLS_HPP_

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <QPointer>  // NOLINT: cpplint cannot handle the include order here
#include <QString>  // NOLINT
#include <QWidget>  // NOLINT

#include "rviz_mcp_server/controls.hpp"

namespace rviz_mcp_server
{

/// The dialog that is open, unless it is one of this server's questions, as
/// the person sees it called; empty if none is.
std::string openDialogName();

/// The Controls of the docks in a main window.
class WindowControls : public Controls
{
public:
  explicit WindowControls(std::function<QWidget *()> main_window)
  : main_window_(std::move(main_window)) {}

  std::vector<ControlWindow> windows() override;
  std::optional<WindowContents> read(
    const std::string & window, const std::string & tab, std::string * why) override;
  std::optional<Control> find(int id) override;
  std::string whyNotPress(int id) override;
  std::string whyNotSet(int id, const Json & value) override;
  void press(int id) override;
  void set(int id, const Json & value) override;
  std::string openDialog() override;
  void allowDialog() override;
  std::function<void()> outline(const std::vector<int> & ids) override;

private:
  struct Place
  {
    ControlWindow window;
    QWidget * root = nullptr;  // nullptr where the controls are not to be worked
  };

  std::vector<Place> places();
  std::optional<Place> placeOf(QWidget * widget);
  bool mayAnswer(QWidget * dialog);
  int idOf(QWidget * widget);
  QWidget * widget(int id);
  Control describe(QWidget * widget, const Place & place);
  std::vector<QWidget *> controlsIn(const Place & place);

  std::function<QWidget *()> main_window_;
  std::map<int, QPointer<QWidget>> known_;
  int last_id_ = 0;
  QPointer<QWidget> allowed_dialog_;
};

}  // namespace rviz_mcp_server

#endif  // WINDOW_CONTROLS_HPP_
