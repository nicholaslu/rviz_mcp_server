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

#include "view_notice.hpp"  // NOLINT(build/include_subdir): private, beside this file

#include <utility>

#include <QEvent>  // NOLINT: cpplint cannot handle the include order here
#include <QHBoxLayout>  // NOLINT
#include <QPainter>  // NOLINT
#include <QPainterPath>  // NOLINT
#include <QPushButton>  // NOLINT
#include <QRegion>  // NOLINT

#include "warning_sign.hpp"  // NOLINT(build/include_subdir): private, beside this file

namespace rviz_mcp_server
{

namespace
{

constexpr int kFromTop = 8;
constexpr qreal kRadius = 4.0;
const char kWords[] = "AI acts without asking";

// The warning sign, centred on the capital letters of the words beside it.
class Sign : public QWidget
{
public:
  Sign()
  {
    setFixedSize(fontMetrics().height(), fontMetrics().height());
  }

protected:
  void paintEvent(QPaintEvent *) override
  {
    QPainter painter(this);
    // It is 3 higher than a capital letter.
    paintWarningSign(painter, fontMetrics(), width(), warningColour(palette()), 1.5);
  }
};

}  // namespace

ViewNotice::ViewNotice(QWindow * view, std::function<void()> turn_off)
: QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus), view_(view)
{
  setAttribute(Qt::WA_TranslucentBackground);
  setAttribute(Qt::WA_ShowWithoutActivating);
  setAttribute(Qt::WA_QuitOnClose, false);  // RViz's window decides that

  auto * layout = new QHBoxLayout(this);
  layout->setContentsMargins(8, 5, 5, 5);
  layout->setSpacing(6);
  sign_ = new Sign;
  layout->addWidget(sign_, 0, Qt::AlignVCenter);
  words_ = new QLabel(kWords);
  layout->addWidget(words_, 0, Qt::AlignVCenter);
  layout->addSpacing(6);
  auto * button = new QPushButton("Turn Off");
  button->setFocusPolicy(Qt::NoFocus);
  layout->addWidget(button, 0, Qt::AlignVCenter);
  connect(button, &QPushButton::clicked, this, [turn_off = std::move(turn_off)] {turn_off();});

  // Into the view. It has to go before the view's window does, which would
  // otherwise delete this widget's window from under it.
  winId();
  windowHandle()->setParent(view);
  connect(view, &QObject::destroyed, this, [this] {delete this;});
  view->installEventFilter(this);
  place();
  show();
  raise();
}

void ViewNotice::place()
{
  if (!view_) {
    return;
  }
  words_->setText(kWords);
  words_->show();
  sign_->show();
  layout()->activate();
  const int room = view_->width() - 2 * kFromTop;
  const int excess = sizeHint().width() - room;
  if (excess > 0) {
    const int left = words_->sizeHint().width() - excess;
    const QString cut = words_->fontMetrics().elidedText(kWords, Qt::ElideRight, left);
    words_->setText(cut);
    words_->setVisible(left > words_->fontMetrics().horizontalAdvance(QChar(0x2026)));
    layout()->activate();
    // The button is what has to stay whole.
    if (sizeHint().width() > view_->width()) {
      sign_->hide();
      layout()->activate();
    }
  }
  // Not move(): to Qt this is a top-level widget, and on X11 it would add the
  // frame of RViz's window to the position.
  const QSize size = sizeHint();
  setGeometry(
    qMax(0, (view_->width() - size.width()) / 2), kFromTop, size.width(), size.height());
}

bool ViewNotice::eventFilter(QObject * object, QEvent * event)
{
  if (object == view_) {
    if (event->type() == QEvent::Resize) {
      place();
    } else if (event->type() == QEvent::Hide) {
      // Closing RViz's window hides the view. Qt would go on running for as
      // long as this stayed visible, having no parent widget.
      hide();
    } else if (event->type() == QEvent::Show) {
      show();
    }
  }
  return QWidget::eventFilter(object, event);
}

void ViewNotice::paintEvent(QPaintEvent * event)
{
  Q_UNUSED(event);
  // Opaque: X11 does not blend it with the view. A little of the red in the
  // window's colour keeps the text as readable as in any of Qt's windows.
  const QColor red = warningColour(palette());
  const QColor window = palette().color(QPalette::Window);
  const auto mix = [](int under, int over) {return under + (over - under) * 15 / 100;};
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(red);
  painter.setBrush(
    QColor(
      mix(window.red(), red.red()), mix(window.green(), red.green()),
      mix(window.blue(), red.blue())));
  painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), kRadius, kRadius);
}

void ViewNotice::resizeEvent(QResizeEvent * event)
{
  QWidget::resizeEvent(event);
#ifndef Q_OS_MACOS
  // X11 does not blend a window inside another, so the corners are cut off.
  QPainterPath outline;
  outline.addRoundedRect(QRectF(rect()), kRadius, kRadius);
  setMask(QRegion(outline.toFillPolygon().toPolygon()));
#endif
}

}  // namespace rviz_mcp_server
