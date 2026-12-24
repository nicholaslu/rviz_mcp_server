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

#ifndef VIEW_NOTICE_HPP_
#define VIEW_NOTICE_HPP_

#include <functional>
#include <memory>

#include <QPointer>  // NOLINT: cpplint cannot handle the include order here
#include <QRasterWindow>  // NOLINT

class QLabel;
class QPushButton;
class QWidget;

namespace rviz_mcp_server
{

/// "AI acts without asking", with a button to turn that off, at the top of the
/// 3D view: a framed message in the colours and controls of Qt's own style.
///
/// The view is a native window that RViz's widgets cannot be drawn over, so this
/// is a native window of its own inside it. It moves, hides and goes full screen
/// with the view, takes the mouse only where it is, never takes the keyboard,
/// and is not in what RViz reads back from the view.
///
/// It is a QWindow that draws widgets, not a widget: Qt 5 closes the widgets
/// that are windows one by one when RViz is told to quit, a window inside
/// another refuses, and RViz's own would then stay open.
class ViewNotice : public QRasterWindow
{
public:
  /// `view` is the window RViz draws in. The notice goes when it does.
  ViewNotice(QWindow * view, std::function<void()> turn_off);
  ~ViewNotice() override;

  /// The widgets it draws, laid out as they appear. They are never shown.
  const QWidget * content() const {return content_.get();}

protected:
  bool event(QEvent * event) override;
  bool eventFilter(QObject * object, QEvent * event) override;
  void mouseMoveEvent(QMouseEvent * event) override;
  void mousePressEvent(QMouseEvent * event) override;
  void mouseReleaseEvent(QMouseEvent * event) override;
  void paintEvent(QPaintEvent * event) override;
  void resizeEvent(QResizeEvent * event) override;

private:
  /// Centre it at the top of the view, its words cut short if the view is narrow.
  void place();

  /// The button as it looks with the pointer at `position`, or gone from it.
  void showPointer(const QPoint & position, bool here);

  QPointer<QWindow> view_;
  std::unique_ptr<QWidget> content_;
  QWidget * sign_ = nullptr;
  QLabel * words_ = nullptr;
  QPushButton * button_ = nullptr;
  bool pressed_ = false;
};

}  // namespace rviz_mcp_server

#endif  // VIEW_NOTICE_HPP_
