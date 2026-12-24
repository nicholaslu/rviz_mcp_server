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


#include <gtest/gtest.h>

#include <QApplication>  // NOLINT: cpplint cannot handle the include order here
#include <QLabel>  // NOLINT
#include <QMainWindow>  // NOLINT
#include <QPointer>  // NOLINT
#include <QPushButton>  // NOLINT
#include <QTimer>  // NOLINT
#include <QWindow>  // NOLINT

#include "view_notice.hpp"  // NOLINT(build/include_subdir): private, in src

using rviz_mcp_server::ViewNotice;

namespace
{

class View
{
public:
  View(int width, int height)
  {
    window->resize(width, height);
    window->show();
    notice = new ViewNotice(window, [this] {++turned_off;});
    QApplication::processEvents();
  }
  ~View() {delete window;}

  QPushButton * button() const {return notice->findChild<QPushButton *>();}
  QLabel * words() const {return notice->findChild<QLabel *>();}

  QWindow * window = new QWindow;
  QPointer<ViewNotice> notice;
  int turned_off = 0;
};

TEST(ViewNotice, IsCentredAtTheTopOfTheView)
{
  View view(800, 600);
  EXPECT_EQ(view.notice->y(), 8);
  EXPECT_EQ(view.notice->x(), (800 - view.notice->width()) / 2);
  EXPECT_EQ(view.words()->text(), "AI acts without asking");
}

TEST(ViewNotice, StaysInsideANarrowViewAndKeepsItsButton)
{
  View view(800, 600);
  const int wide = view.notice->width();
  for (const int width : {wide, 200, 130, 105}) {
    view.window->resize(width, 600);
    QApplication::processEvents();
    EXPECT_GE(view.notice->x(), 0) << width;
    EXPECT_LE(view.notice->x() + view.notice->width(), width) << width;
    EXPECT_FALSE(view.button()->isHidden()) << width;
  }
  view.window->resize(800, 600);
  QApplication::processEvents();
  EXPECT_EQ(view.notice->width(), wide);
  EXPECT_EQ(view.words()->text(), "AI acts without asking");
}

TEST(ViewNotice, ItsButtonTurnsTheSwitchOff)
{
  View view(800, 600);
  view.button()->click();
  EXPECT_EQ(view.turned_off, 1);
  EXPECT_EQ(view.button()->focusPolicy(), Qt::NoFocus);
}

TEST(ViewNotice, IsHiddenWhileTheViewIs)
{
  View view(800, 600);
  view.window->hide();
  EXPECT_FALSE(view.notice->isVisible());
  view.window->show();
  EXPECT_TRUE(view.notice->isVisible());
  EXPECT_EQ(view.notice->windowHandle()->parent(), view.window);
}

// Qt does not quit while a widget with no parent is visible, as the notice is.
TEST(ViewNotice, DoesNotKeepRVizRunningAfterItsWindowIsClosed)
{
  QMainWindow window;
  auto * view = new QWindow;
  window.setCentralWidget(QWidget::createWindowContainer(view));
  window.show();
  QPointer<ViewNotice> notice = new ViewNotice(view, [] {});

  QTimer::singleShot(100, &window, [&window] {window.close();});
  QTimer deadline;
  deadline.setSingleShot(true);
  QObject::connect(&deadline, &QTimer::timeout, [] {QCoreApplication::exit(1);});
  deadline.start(3000);
  EXPECT_EQ(QApplication::exec(), 0) << "still running with its window closed";
}

TEST(ViewNotice, GoesWithTheView)
{
  View view(800, 600);
  delete view.window;
  view.window = nullptr;
  EXPECT_TRUE(view.notice.isNull());
}

}  // namespace

int main(int argc, char ** argv)
{
  qputenv("QT_QPA_PLATFORM", "offscreen");
  QApplication app(argc, argv);
  testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
