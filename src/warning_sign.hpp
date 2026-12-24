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

#ifndef WARNING_SIGN_HPP_
#define WARNING_SIGN_HPP_

#include <QColor>  // NOLINT: cpplint cannot handle the include order here
#include <QFontMetrics>  // NOLINT
#include <QPainter>  // NOLINT
#include <QPainterPath>  // NOLINT
#include <QPalette>  // NOLINT

namespace rviz_mcp_server
{

/// The warning's red: darker on a light window, lighter on a dark one, to be
/// read on either. Looked up when painting, so that it follows a change of
/// appearance.
inline QColor warningColour(const QPalette & palette)
{
  return palette.color(QPalette::Window).lightness() < 128 ?
         QColor(0xff, 0x6b, 0x60) : QColor(0xc0, 0x39, 0x2b);
}

/// A warning triangle for the line of text beside it, in the middle of `width`.
/// Its foot is `below` the line's baseline. The exclamation mark is a hole in it.
inline void paintWarningSign(
  QPainter & painter, const QFontMetrics & line, qreal width, const QColor & colour,
  qreal below = 0.0)
{
  const qreal foot = line.ascent() + below;
  const qreal high = line.capHeight() + 3.0;
  const qreal middle = width / 2.0;
  const qreal half = qMin(high * 0.6, middle - 1.0);
  QPainterPath sign;
  sign.moveTo(middle, foot - high);
  sign.lineTo(middle + half, foot);
  sign.lineTo(middle - half, foot);
  sign.closeSubpath();
  sign.addRect(QRectF(middle - 0.8, foot - high * 0.68, 1.6, high * 0.36));
  sign.addEllipse(QPointF(middle, foot - high * 0.16), 0.9, 0.9);

  painter.save();
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(colour, 1.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  painter.setBrush(colour);
  painter.drawPath(sign);
  painter.restore();
}

}  // namespace rviz_mcp_server

#endif  // WARNING_SIGN_HPP_
