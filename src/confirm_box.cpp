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

#include "confirm_box.hpp"  // NOLINT(build/include_subdir): private, beside this file

#include <algorithm>
#include <functional>
#include <utility>

#include <QApplication>  // NOLINT: cpplint cannot handle the include order here
#include <QGridLayout>  // NOLINT
#include <QMessageBox>  // NOLINT
#include <QPlainTextEdit>  // NOLINT
#include <QPointer>  // NOLINT
#include <QPushButton>  // NOLINT
#include <QScreen>  // NOLINT
#include <QString>  // NOLINT
#include <QTextBoundaryFinder>  // NOLINT
#include <QTextOption>  // NOLINT
#include <QTimer>  // NOLINT

namespace rviz_mcp_server
{

namespace
{

// How long before a question about the robot can be allowed, and how far from
// the window's lower edge it is put.
constexpr int kArmDelayMs = 1500;
constexpr int kEdgeMargin = 40;
// A longer message than this is scrolled.
constexpr int kMostLines = 14;
constexpr int kMostLetters = 1000;
constexpr int kScrollWidth = 460;
constexpr int kScrollHeight = 260;
// So is one with a longer piece that a label would not break: the box would get
// too wide, and the end be out of sight.
constexpr int kLongestPiece = 40;

int longestPiece(const QString & text)
{
  QTextBoundaryFinder finder(QTextBoundaryFinder::Line, text);
  int longest = 0;
  int from = 0;
  for (int at = finder.toNextBoundary(); at >= 0; at = finder.toNextBoundary()) {
    longest = std::max(longest, at - from);
    from = at;
  }
  return longest;
}

}  // namespace

std::function<void()> askInBox(
  const Confirmation & question, QWidget * window, QObject * owner,
  std::function<void(bool)> answer)
{
  auto * box = new QMessageBox(
    QMessageBox::Question, QString::fromStdString(question.title),
    QString::fromStdString(question.message), QMessageBox::NoButton, window);
  box->setProperty(kOwnDialog, true);
  box->setTextFormat(Qt::PlainText);  // a path is not markup
  box->setText(QString::fromStdString(question.title));
  const QString message = QString::fromStdString(question.message);
  if (message.count('\n') < kMostLines && message.size() < kMostLetters &&
    longestPiece(message) <= kLongestPiece)
  {
    box->setInformativeText(message);
  } else if (auto * grid = qobject_cast<QGridLayout *>(box->layout())) {
    // Where the message goes, but with a height that leaves the buttons on the
    // screen, and a bar that shows there is more. It breaks a line anywhere
    // rather than let it run out of sight.
    auto * text = new QPlainTextEdit(message);
    text->setReadOnly(true);
    text->setFocusPolicy(Qt::NoFocus);
    text->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    text->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    text->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    text->setFixedSize(kScrollWidth, kScrollHeight);
    grid->addWidget(text, 1, grid->columnCount() - 1);
  }
  auto * allow = box->addButton("Allow", QMessageBox::AcceptRole);
  auto * refuse = box->addButton("Don't Allow", QMessageBox::RejectRole);
  box->setDefaultButton(refuse);
  box->setEscapeButton(refuse);
  // While a dialog is open, which a panel may have opened, only a dialog that
  // is modal too can be answered; one beside the window would not take a click.
  const bool beside = question.in_view && !QApplication::activeModalWidget();
  if (beside) {
    // The person may want to look at where it goes, so this one is beside
    // the window and stays above it, and blocks nothing.
    box->setWindowModality(Qt::NonModal);
    box->setWindowFlags(box->windowFlags() | Qt::Tool);
    box->setAttribute(Qt::WA_MacAlwaysShowToolWindow);
  }
  if (question.in_view) {
    // Not to be allowed by a click that was meant for what was there before.
    allow->setEnabled(false);
    QTimer::singleShot(kArmDelayMs, allow, [allow] {allow->setEnabled(true);});
  }
  QObject::connect(
    box, &QDialog::finished, owner, [box, allow, answer = std::move(answer)] {
      answer(box->clickedButton() == allow);
      box->deleteLater();
    });
  if (beside) {
    box->show();
    if (window) {
      // The part of the window that is on the screen: many panels make it
      // taller than that, and a question below the edge cannot be answered.
      const QRect screen = window->screen()->availableGeometry();
      const QRect around = window->frameGeometry().intersects(screen) ?
        window->frameGeometry().intersected(screen) : screen;
      box->move(
        around.center().x() - box->width() / 2, around.bottom() - box->height() - kEdgeMargin);
      QApplication::alert(window);
    }
  } else {
    box->open();
  }
  QPointer<QMessageBox> shown(box);
  return [shown] {
           if (shown) {
             shown->reject();
           }
         };
}

}  // namespace rviz_mcp_server
