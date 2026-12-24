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
const char kWords[] = "AI acts without asking";
// The red of RViz Mercury's capsule, the system's.
const QColor kRed(0xff, 0x3b, 0x30);

class WhiteSign : public QWidget
{
public:
  explicit WhiteSign(const QFont & font)
  {
    setFont(font);
    setFixedSize(fontMetrics().height(), fontMetrics().height());
  }

protected:
  void paintEvent(QPaintEvent *) override
  {
    QPainter painter(this);
    paintWarningSign(painter, fontMetrics(), width(), Qt::white);
  }
};

}  // namespace

ViewNotice::ViewNotice(QWindow * view, std::function<void()> turn_off)
: QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus), view_(view)
{
  setAttribute(Qt::WA_TranslucentBackground);
  setAttribute(Qt::WA_ShowWithoutActivating);
  setAttribute(Qt::WA_QuitOnClose, false);  // RViz's window decides that

  QFont weighted = font();
  weighted.setWeight(QFont::DemiBold);
  auto * layout = new QHBoxLayout(this);
  layout->setContentsMargins(12, 6, 8, 6);
  layout->setSpacing(6);
  layout->addWidget(new WhiteSign(weighted));
  words_ = new QLabel(kWords);
  words_->setFont(weighted);
  words_->setStyleSheet("color: white;");
  layout->addWidget(words_);
  layout->addSpacing(4);
  auto * button = new QPushButton("Turn Off");
  button->setFont(weighted);
  button->setFocusPolicy(Qt::NoFocus);
  button->setStyleSheet(
    "QPushButton { color: white; background: rgba(255, 255, 255, 56); border: none;"
    " border-radius: 9px; padding: 1px 10px; }"
    "QPushButton:pressed { background: rgba(255, 255, 255, 110); }");
  layout->addWidget(button);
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
  layout()->activate();
  const int room = view_->width() - 2 * kFromTop;
  const int excess = sizeHint().width() - room;
  if (excess > 0) {
    const int left = words_->sizeHint().width() - excess;
    const QString cut = words_->fontMetrics().elidedText(kWords, Qt::ElideRight, left);
    words_->setText(cut);
    words_->setVisible(left > words_->fontMetrics().horizontalAdvance(QChar(0x2026)));
    layout()->activate();
  }
  resize(sizeHint());
  move(qMax(0, (view_->width() - width()) / 2), kFromTop);
}

bool ViewNotice::eventFilter(QObject * object, QEvent * event)
{
  if (object == view_ && event->type() == QEvent::Resize) {
    place();
  }
  return QWidget::eventFilter(object, event);
}

void ViewNotice::paintEvent(QPaintEvent * event)
{
  Q_UNUSED(event);
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);
  painter.setBrush(kRed);
  painter.drawRoundedRect(QRectF(rect()), height() / 2.0, height() / 2.0);
}

void ViewNotice::resizeEvent(QResizeEvent * event)
{
  QWidget::resizeEvent(event);
#ifndef Q_OS_MACOS
  // X11 does not blend a window inside another, so the corners are cut off.
  QPainterPath capsule;
  capsule.addRoundedRect(QRectF(rect()), height() / 2.0, height() / 2.0);
  setMask(QRegion(capsule.toFillPolygon().toPolygon()));
#endif
}

}  // namespace rviz_mcp_server
