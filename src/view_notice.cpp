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
#include <QGuiApplication>  // NOLINT
#include <QHBoxLayout>  // NOLINT
#include <QLabel>  // NOLINT
#include <QMouseEvent>  // NOLINT
#include <QPainter>  // NOLINT
#include <QPainterPath>  // NOLINT
#include <QPushButton>  // NOLINT
#include <QRegion>  // NOLINT
#include <QSurfaceFormat>  // NOLINT
#include <QWidget>  // NOLINT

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

// The frame around the sign, the words and the button.
class Frame : public QWidget
{
protected:
  void paintEvent(QPaintEvent * event) override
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
};

}  // namespace

ViewNotice::ViewNotice(QWindow * view, std::function<void()> turn_off)
: QRasterWindow(view), view_(view), content_(std::make_unique<Frame>())
{
  setFlags(Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
#ifdef Q_OS_MACOS
  QSurfaceFormat blended = requestedFormat();
  blended.setAlphaBufferSize(8);  // nothing outside the rounded corners
  setFormat(blended);
#endif

  auto * layout = new QHBoxLayout(content_.get());
  layout->setContentsMargins(8, 5, 5, 5);
  layout->setSpacing(6);
  sign_ = new Sign;
  layout->addWidget(sign_, 0, Qt::AlignVCenter);
  words_ = new QLabel(kWords);
  layout->addWidget(words_, 0, Qt::AlignVCenter);
  layout->addSpacing(6);
  button_ = new QPushButton("Turn Off");
  button_->setFocusPolicy(Qt::NoFocus);
  layout->addWidget(button_, 0, Qt::AlignVCenter);
  connect(
    button_, &QPushButton::clicked, content_.get(),
    [turn_off = std::move(turn_off)] {turn_off();});
  connect(qGuiApp, &QGuiApplication::paletteChanged, this, [this] {update();});

  view->installEventFilter(this);
  place();
  show();
  raise();
}

ViewNotice::~ViewNotice() = default;

void ViewNotice::place()
{
  if (!view_) {
    return;
  }
  // Shown explicitly: a layout leaves out the children of a widget that has
  // never been shown, unless they are.
  words_->setText(kWords);
  words_->show();
  sign_->show();
  button_->show();
  content_->layout()->invalidate();
  content_->layout()->activate();
  const int room = view_->width() - 2 * kFromTop;
  const int excess = content_->sizeHint().width() - room;
  if (excess > 0) {
    const int left = words_->sizeHint().width() - excess;
    const QString cut = words_->fontMetrics().elidedText(kWords, Qt::ElideRight, left);
    words_->setText(cut);
    words_->setVisible(left > words_->fontMetrics().horizontalAdvance(QChar(0x2026)));
    content_->layout()->activate();
    // The button is what has to stay whole.
    if (content_->sizeHint().width() > view_->width()) {
      sign_->hide();
      content_->layout()->activate();
    }
  }
  const QSize size = content_->sizeHint();
  content_->resize(size);
  content_->layout()->activate();
  setGeometry(
    qMax(0, (view_->width() - size.width()) / 2), kFromTop, size.width(), size.height());
  update();
}

void ViewNotice::showPointer(const QPoint & position, bool here)
{
  const bool over = here && button_->geometry().contains(position);
  button_->setAttribute(Qt::WA_UnderMouse, over);
  button_->setDown(pressed_ && over);
  update();
}

bool ViewNotice::event(QEvent * event)
{
  if (event->type() == QEvent::Leave) {
    showPointer(QPoint(), false);
  } else if (event->type() == QEvent::ApplicationPaletteChange) {
    update();
  }
  return QRasterWindow::event(event);
}

bool ViewNotice::eventFilter(QObject * object, QEvent * event)
{
  if (object == view_ && event->type() == QEvent::Resize) {
    place();
  }
  return QRasterWindow::eventFilter(object, event);
}

void ViewNotice::mouseMoveEvent(QMouseEvent * event)
{
  showPointer(event->pos(), true);
}

void ViewNotice::mousePressEvent(QMouseEvent * event)
{
  pressed_ = event->button() == Qt::LeftButton && button_->geometry().contains(event->pos());
  showPointer(event->pos(), true);
}

void ViewNotice::mouseReleaseEvent(QMouseEvent * event)
{
  if (event->button() != Qt::LeftButton) {
    return;
  }
  const bool clicked = pressed_ && button_->geometry().contains(event->pos());
  pressed_ = false;
  showPointer(event->pos(), true);
  if (clicked) {
    button_->click();  // last: it may be the end of this window
  }
}

void ViewNotice::paintEvent(QPaintEvent * event)
{
  Q_UNUSED(event);
  QPainter painter(this);
  painter.setCompositionMode(QPainter::CompositionMode_Source);
#ifdef Q_OS_MACOS
  painter.fillRect(QRect(QPoint(), size()), Qt::transparent);
#else
  // Cut to shape, not blended: what the corners' soft edge lies on shows, so it
  // is the frame's red rather than black.
  painter.fillRect(QRect(QPoint(), size()), warningColour(content_->palette()));
#endif
  painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
  content_->render(&painter, QPoint(), QRegion(), QWidget::DrawChildren);
}

void ViewNotice::resizeEvent(QResizeEvent * event)
{
  QRasterWindow::resizeEvent(event);
#ifndef Q_OS_MACOS
  // X11 does not blend a window inside another, so the corners are cut off.
  QPainterPath outline;
  outline.addRoundedRect(QRectF(QPointF(), QSizeF(size())), kRadius, kRadius);
  setMask(QRegion(outline.toFillPolygon().toPolygon()));
#endif
}

}  // namespace rviz_mcp_server
