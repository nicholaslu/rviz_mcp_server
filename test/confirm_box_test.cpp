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

#include <functional>
#include <optional>
#include <string>

#include <QApplication>  // NOLINT: cpplint cannot handle the include order here
#include <QDialog>  // NOLINT
#include <QMessageBox>  // NOLINT
#include <QPlainTextEdit>  // NOLINT
#include <QPushButton>  // NOLINT
#include <QRect>  // NOLINT
#include <QScreen>  // NOLINT
#include <QScrollBar>  // NOLINT
#include <QWidget>  // NOLINT

#include "confirm_box.hpp"  // NOLINT(build/include_subdir): private to src

namespace rviz_mcp_server
{
namespace
{

class ConfirmBoxTest : public ::testing::Test
{
protected:
  std::function<void()> ask(bool in_view)
  {
    Confirmation question;
    question.title = "Let the AI do it?";
    question.message = "The robot may move.";
    question.in_view = in_view;
    return askInBox(question, &window, &window, [this](bool yes) {answer = yes;});
  }

  QMessageBox * box() {return window.findChild<QMessageBox *>();}

  static QAbstractButton * button(QMessageBox * box, const QString & text)
  {
    for (auto * each : box->buttons()) {
      if (each->text() == text) {
        return each;
      }
    }
    return nullptr;
  }

  QWidget window;
  std::optional<bool> answer;
};

TEST_F(ConfirmBoxTest, OneAboutThe3DViewIsBesideTheWindowAndBlocksNothing)
{
  ask(true);
  ASSERT_TRUE(box());
  EXPECT_EQ(Qt::NonModal, box()->windowModality());
  EXPECT_FALSE(button(box(), "Allow")->isEnabled());
  button(box(), "Don't Allow")->click();
  EXPECT_EQ(false, answer);
}

TEST_F(ConfirmBoxTest, WithADialogOpenItIsModalAsNothingElseTakesAClick)
{
  QDialog other(&window);
  other.setModal(true);
  other.show();
  ASSERT_EQ(&other, QApplication::activeModalWidget());
  ask(true);
  ASSERT_TRUE(box());
  EXPECT_NE(Qt::NonModal, box()->windowModality());
  EXPECT_EQ(box(), QApplication::activeModalWidget());
}

TEST_F(ConfirmBoxTest, AllowingAndTakingItAway)
{
  ask(false);
  button(box(), "Allow")->click();
  EXPECT_EQ(true, answer);
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

  answer.reset();
  const auto take_away = ask(false);
  take_away();
  EXPECT_EQ(false, answer);
  take_away();  // it is gone, and that is fine
}

TEST_F(ConfirmBoxTest, ItIsOnTheScreenEvenIfTheWindowIsTallerThanThat)
{
  const QRect screen = window.screen()->availableGeometry();
  window.resize(600, screen.height() + 400);
  window.move(screen.topLeft());
  window.show();
  ask(true);
  ASSERT_TRUE(box());
  EXPECT_TRUE(screen.contains(box()->frameGeometry()));
  button(box(), "Don't Allow")->click();
}

TEST_F(ConfirmBoxTest, ALongMessageIsScrolledAndTheButtonsStayInSight)
{
  Confirmation question;
  question.title = "Let the AI do it?";
  question.message = "10 steps:";
  for (int i = 1; i <= 10; ++i) {
    question.message += "\n" + std::to_string(i) + ". <b>Panel</b>: press " +
      std::string(200, 'x') + " y";
  }
  askInBox(question, &window, &window, [this](bool yes) {answer = yes;});
  QApplication::processEvents();
  ASSERT_TRUE(box());
  auto * text = box()->findChild<QPlainTextEdit *>();
  ASSERT_TRUE(text);
  EXPECT_EQ(question.message, text->toPlainText().toStdString());  // and no markup
  EXPECT_GT(text->verticalScrollBar()->maximum(), 0);  // there is more to see
  EXPECT_EQ(0, text->horizontalScrollBar()->maximum());  // but none of it to the right
  EXPECT_LT(box()->height(), 500);
  EXPECT_TRUE(button(box(), "Allow")->isVisible());
  button(box(), "Allow")->click();
  EXPECT_EQ(true, answer);
}

TEST_F(ConfirmBoxTest, ALongTextWithoutSpacesDoesNotRunOutOfSight)
{
  Confirmation question;
  question.title = "Let the AI do it?";
  question.message = "Robot: set text \"Command\": \"\" \u2192 \"" + std::string(600, 'x') + "\"";
  askInBox(question, &window, &window, [this](bool yes) {answer = yes;});
  QApplication::processEvents();
  ASSERT_TRUE(box());
  auto * text = box()->findChild<QPlainTextEdit *>();
  ASSERT_TRUE(text);
  EXPECT_EQ(0, text->horizontalScrollBar()->maximum());
  EXPECT_LT(box()->width(), 700);
  button(box(), "Don't Allow")->click();
}

}  // namespace
}  // namespace rviz_mcp_server

int main(int argc, char ** argv)
{
  qputenv("QT_QPA_PLATFORM", "offscreen");
  QApplication application(argc, argv);
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
