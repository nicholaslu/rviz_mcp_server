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

// Where rviz_common has no widgets there are no such windows, and none of this.
#ifndef RVIZ_NO_QT_WIDGETS

#include "window_controls.hpp"  // NOLINT(build/include_subdir): private, beside this file

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <QAbstractButton>  // NOLINT: cpplint cannot handle the include order here
#include <QAbstractItemView>  // NOLINT
#include <QAbstractSlider>  // NOLINT
#include <QAbstractSpinBox>  // NOLINT
#include <QAction>  // NOLINT
#include <QApplication>  // NOLINT
#include <QCheckBox>  // NOLINT
#include <QComboBox>  // NOLINT
#include <QCoreApplication>  // NOLINT
#include <QDialog>  // NOLINT
#include <QDockWidget>  // NOLINT
#include <QDoubleSpinBox>  // NOLINT
#include <QFileDialog>  // NOLINT
#include <QFocusEvent>  // NOLINT
#include <QFormLayout>  // NOLINT
#include <QFrame>  // NOLINT
#include <QGroupBox>  // NOLINT
#include <QHeaderView>  // NOLINT
#include <QItemSelectionModel>  // NOLINT
#include <QLabel>  // NOLINT
#include <QLineEdit>  // NOLINT
#include <QList>  // NOLINT
#include <QMetaObject>  // NOLINT
#include <QPlainTextEdit>  // NOLINT
#include <QProgressBar>  // NOLINT
#include <QPushButton>  // NOLINT
#include <QRadioButton>  // NOLINT
#include <QScrollBar>  // NOLINT
#include <QSpinBox>  // NOLINT
#include <QTabBar>  // NOLINT
#include <QTextDocument>  // NOLINT
#include <QTextEdit>  // NOLINT
#include <QToolButton>  // NOLINT

#include "confirm_box.hpp"  // NOLINT(build/include_subdir): private, beside this file
#include "rviz_common/panel.hpp"
#include "rviz_common/render_panel.hpp"

namespace rviz_mcp_server
{

namespace
{

constexpr size_t kMostControls = 120;
constexpr size_t kMostTexts = 40;
constexpr int kMostOptions = 30;
constexpr int kLongestText = 300;
constexpr int kLongestLog = 1000;
// How far from a control a label may be and still be taken for its name.
constexpr int kLabelReach = 250;

/// What a widget says, as a person reads it: no markup, on one line.
QString plain(const QString & text)
{
  if (Qt::mightBeRichText(text)) {
    QTextDocument document;
    document.setHtml(text);
    return document.toPlainText().simplified();
  }
  return text.simplified();
}

/// A button's or a tab's text without the '&' that marks its shortcut key.
QString withoutMnemonic(const QString & text)
{
  QString result;
  for (int i = 0; i < text.size(); ++i) {
    if (text[i] == '&' && i + 1 < text.size()) {
      ++i;
    }
    result += text[i];
  }
  return result.simplified();
}

std::string shortened(const QString & text)
{
  return (text.size() > kLongestText ? text.left(kLongestText) + "..." : text).toStdString();
}

/// What a box of several lines holds. One that only shows is mostly a log, of
/// which the end is what just happened.
std::string boxText(const QString & text, bool read_only)
{
  if (!read_only || text.size() <= kLongestLog) {
    return read_only ? text.toStdString() : shortened(text);
  }
  return ("..." + text.right(kLongestLog)).toStdString();
}

/// The kind of control a widget is, or "" if it is none, or part of one.
std::string kindOf(const QWidget * widget)
{
  if (qobject_cast<const QScrollBar *>(widget) || qobject_cast<const QHeaderView *>(widget)) {
    return "";
  }
  if (auto * button = qobject_cast<const QAbstractButton *>(widget)) {
    return qobject_cast<const QCheckBox *>(widget) ? "checkbox" :
           qobject_cast<const QRadioButton *>(widget) ? "radio" :
           button->isCheckable() ? "toggle" : "button";
  }
  if (qobject_cast<const QComboBox *>(widget)) {
    return "choice";
  }
  if (qobject_cast<const QSpinBox *>(widget) || qobject_cast<const QDoubleSpinBox *>(widget)) {
    return "number";
  }
  if (auto * line = qobject_cast<const QLineEdit *>(widget)) {
    return line->echoMode() == QLineEdit::Normal ? "text" : "password";
  }
  if (qobject_cast<const QTextEdit *>(widget) || qobject_cast<const QPlainTextEdit *>(widget)) {
    return "text";
  }
  if (qobject_cast<const QAbstractSlider *>(widget) &&
    !qobject_cast<const QAbstractItemView *>(widget))
  {
    return "slider";
  }
  if (qobject_cast<const QAbstractItemView *>(widget)) {
    return "list";
  }
  if (qobject_cast<const QProgressBar *>(widget)) {
    return "progress";
  }
  if (qobject_cast<const QAbstractSpinBox *>(widget)) {
    return "other";
  }
  auto * group = qobject_cast<const QGroupBox *>(widget);
  return group && group->isCheckable() ? "checkbox" : "";
}

/// Whether what is inside a widget is part of it and not controls by themselves.
bool whole(const QWidget * widget)
{
  return qobject_cast<const QAbstractSpinBox *>(widget) ||
         qobject_cast<const QComboBox *>(widget) || qobject_cast<const QLineEdit *>(widget) ||
         qobject_cast<const QTabBar *>(widget) || qobject_cast<const QScrollBar *>(widget) ||
         qobject_cast<const QHeaderView *>(widget);
}

/// Every widget shown in a window, in the order a panel made them.
void collectShown(QWidget * widget, std::vector<QWidget *> * all)
{
  if (!widget->isVisible()) {
    return;
  }
  all->push_back(widget);
  if (whole(widget)) {
    return;
  }
  for (auto * child : widget->children()) {
    auto * below = qobject_cast<QWidget *>(child);
    if (below && !below->isWindow()) {
      collectShown(below, all);
    }
  }
}

struct Called
{
  QString name;
  bool guessed = false;
  const QLabel * label = nullptr;  // the one it was taken from
};

/// The label a person would read as a control's name: the nearest to its left,
/// or else above it.
const QLabel * labelBeside(const QWidget * widget, const QWidget * root)
{
  const QRect own(widget->mapTo(root, QPoint()), widget->size());
  const QLabel * nearest = nullptr;
  int least = std::numeric_limits<int>::max();
  for (const auto * label : root->findChildren<QLabel *>()) {
    if (!label->isVisible() || plain(label->text()).isEmpty()) {
      continue;
    }
    const QRect at(label->mapTo(root, QPoint()), label->size());
    const int beside = std::min(at.bottom(), own.bottom()) - std::max(at.top(), own.top());
    const bool above = at.bottom() <= own.top() + 2 && at.left() < own.right() &&
      at.right() > own.left();
    int distance = std::numeric_limits<int>::max();
    if (beside > own.height() / 3 && at.left() < own.left()) {
      const int gap = std::max(0, own.left() - at.right());
      distance = gap < kLabelReach ? gap : distance;
    } else if (above) {
      const int gap = (own.top() - at.bottom()) * 4;
      // One to the left is preferred, however near this is.
      distance = gap < kLabelReach / 2 ? kLabelReach + gap : distance;
    }
    if (distance < least) {
      least = distance;
      nearest = label;
    }
  }
  return nearest;
}

Called calledIn(const QWidget * widget, const QWidget * root)
{
  if (auto * button = qobject_cast<const QAbstractButton *>(widget)) {
    if (!withoutMnemonic(button->text()).isEmpty()) {
      return {withoutMnemonic(button->text())};
    }
  }
  if (auto * group = qobject_cast<const QGroupBox *>(widget)) {
    return {withoutMnemonic(group->title())};
  }
  if (!widget->accessibleName().isEmpty()) {
    return {widget->accessibleName().simplified()};
  }
  for (const auto * label : root->findChildren<QLabel *>()) {
    if (label->buddy() == widget) {
      return {withoutMnemonic(plain(label->text())), false, label};
    }
  }
  for (const auto * form : root->findChildren<QFormLayout *>()) {
    const auto * label =
      qobject_cast<QLabel *>(form->labelForField(const_cast<QWidget *>(widget)));
    if (label && !label->text().isEmpty()) {
      return {plain(label->text()), false, label};
    }
  }
  const bool is_button = qobject_cast<const QAbstractButton *>(widget);
  if (is_button && !widget->toolTip().isEmpty()) {
    return {plain(widget->toolTip()), true};  // an icon explains itself this way
  }
  if (const auto * label = labelBeside(widget, root)) {
    return {plain(label->text()), true, label};
  }
  if (auto * line = qobject_cast<const QLineEdit *>(widget)) {
    if (!line->placeholderText().isEmpty()) {
      return {line->placeholderText().simplified(), true};
    }
  }
  if (!widget->toolTip().isEmpty()) {
    return {plain(widget->toolTip()), true};
  }
  if (!widget->objectName().isEmpty() && !widget->objectName().startsWith("qt_")) {
    return {widget->objectName(), true};
  }
  return {"", true};
}

/// What a row of a list says, its columns side by side.
QString rowText(const QAbstractItemModel * model, int row, const QModelIndex & parent)
{
  QStringList cells;
  for (int column = 0; column < model->columnCount(parent); ++column) {
    cells << model->index(row, column, parent).data().toString().simplified();
  }
  return cells.join(" | ");
}

/// The row a value names, by all of its text or by its first column.
QModelIndex rowNamed(const QAbstractItemView * view, const std::string & wanted)
{
  const auto * model = view->model();
  const QString text = QString::fromStdString(wanted);
  QModelIndex found;
  for (int row = 0; model && row < model->rowCount(view->rootIndex()); ++row) {
    const QModelIndex first = model->index(row, 0, view->rootIndex());
    if (rowText(model, row, view->rootIndex()) == text ||
      first.data().toString().simplified() == text)
    {
      if (found.isValid()) {
        return {};  // two alike: not to be guessed between
      }
      found = first;
    }
  }
  return found;
}

/// The option of a choice that reads `wanted`, or -1.
int optionNamed(const QComboBox * box, const std::string & wanted)
{
  int found = -1;
  for (int i = 0; i < box->count(); ++i) {
    if (box->itemText(i).toStdString() == wanted ||
      box->itemText(i).simplified().toStdString() == wanted)
    {
      if (found >= 0) {
        return -1;
      }
      found = i;
    }
  }
  return found;
}

void leave(QWidget * widget)
{
  // What a panel is told when the person goes on to something else, which is
  // when many take the new value.
  QFocusEvent left(QEvent::FocusOut, Qt::OtherFocusReason);
  QCoreApplication::sendEvent(widget, &left);
}

void typeInto(QLineEdit * line, const QString & text)
{
  line->selectAll();
  if (text.isEmpty()) {
    line->del();
  } else {
    line->insert(text);
  }
}

void setNow(QWidget * widget, const Json & value)
{
  QPointer<QWidget> alive(widget);
  if (auto * button = qobject_cast<QAbstractButton *>(widget)) {
    if (button->isChecked() != value.get<bool>()) {
      button->click();
    }
  } else if (auto * group = qobject_cast<QGroupBox *>(widget)) {
    if (group->isChecked() != value.get<bool>()) {
      group->setChecked(value.get<bool>());
      if (alive) {
        QMetaObject::invokeMethod(group, "clicked", Q_ARG(bool, value.get<bool>()));
      }
    }
  } else if (auto * box = qobject_cast<QComboBox *>(widget)) {
    const int index = optionNamed(box, value.get<std::string>());
    if (index < 0) {
      if (box->lineEdit()) {
        typeInto(box->lineEdit(), QString::fromStdString(value.get<std::string>()));
        if (alive) {
          leave(box->lineEdit());
        }
      }
      return;
    }
    const QString text = box->itemText(index);
    box->setCurrentIndex(index);
    // Said only of a person's choice, and what many panels wait for.
    if (alive) {
      QMetaObject::invokeMethod(box, "activated", Q_ARG(int, index));
    }
    if (alive) {
      QMetaObject::invokeMethod(box, "activated", Q_ARG(QString, text));
    }
    if (alive) {
      QMetaObject::invokeMethod(box, "textActivated", Q_ARG(QString, text));
    }
  } else if (auto * whole_number = qobject_cast<QSpinBox *>(widget)) {
    whole_number->setValue(static_cast<int>(std::lround(value.get<double>())));
    if (alive) {
      leave(widget);
    }
  } else if (auto * number = qobject_cast<QDoubleSpinBox *>(widget)) {
    number->setValue(value.get<double>());
    if (alive) {
      leave(widget);
    }
  } else if (auto * line = qobject_cast<QLineEdit *>(widget)) {
    typeInto(line, QString::fromStdString(value.get<std::string>()));
    if (alive) {
      leave(widget);
    }
  } else if (auto * rich = qobject_cast<QTextEdit *>(widget)) {
    rich->selectAll();
    rich->insertPlainText(QString::fromStdString(value.get<std::string>()));
  } else if (auto * text = qobject_cast<QPlainTextEdit *>(widget)) {
    text->selectAll();
    text->insertPlainText(QString::fromStdString(value.get<std::string>()));
  } else if (auto * slider = qobject_cast<QAbstractSlider *>(widget)) {
    slider->setSliderDown(true);
    if (alive) {
      slider->setSliderPosition(static_cast<int>(std::lround(value.get<double>())));
    }
    if (alive) {
      slider->setSliderDown(false);
    }
  } else if (auto * view = qobject_cast<QAbstractItemView *>(widget)) {
    const QModelIndex row = rowNamed(view, value.get<std::string>());
    if (row.isValid()) {
      view->setCurrentIndex(row);
      if (alive) {
        QMetaObject::invokeMethod(view, "clicked", Q_ARG(QModelIndex, row));
      }
    }
  }
}

/// This server's panel and questions, and the windows RViz has tools for.
bool isPanelOf(const QWidget * content, const char * package)
{
  const auto * panel = qobject_cast<const rviz_common::Panel *>(content);
  return panel && panel->getClassId().startsWith(QString(package) + "/");
}

QWidget * openedDialog()
{
  auto * dialog = QApplication::activeModalWidget();
  return dialog && !dialog->property(kOwnDialog).toBool() ? dialog : nullptr;
}

}  // namespace

bool WindowControls::mayAnswer(QWidget * dialog)
{
  if (dialog == allowed_dialog_) {
    return true;
  }
  for (QWidget * above = dialog->parentWidget(); above; above = above->parentWidget()) {
    if (above == allowed_dialog_) {
      return true;  // a dialog's own dialog
    }
    if (auto * dock = qobject_cast<QDockWidget *>(above)) {
      const QWidget * content = dock->widget();
      return content && !isPanelOf(content, "rviz_common") &&
             !isPanelOf(content, "rviz_mcp_server");
    }
  }
  return false;
}

std::vector<WindowControls::Place> WindowControls::places()
{
  std::vector<Place> all;
  if (auto * dialog = openedDialog()) {
    Place place;
    place.window.name = kDialogWindow;
    place.window.kind = "dialog";
    place.window.title = dialog->windowTitle().simplified().toStdString();
    if (mayAnswer(dialog)) {
      place.root = dialog;
      if (qobject_cast<QFileDialog *>(dialog)) {
        place.window.note =
          "A dialog for choosing a file: it can only be cancelled from here. The person at "
          "RViz can use it.";
      }
    } else {
      place.window.note =
        "This dialog is RViz's own, not a panel's, so the person at RViz has to answer it.";
    }
    all.push_back(std::move(place));
  }
  auto * main = main_window_();
  if (!main) {
    return all;
  }
  std::map<std::string, int> taken;
  for (auto * dock : main->findChildren<QDockWidget *>()) {
    QWidget * content = dock->widget();
    if (!content || isPanelOf(content, "rviz_common") ||
      isPanelOf(content, "rviz_mcp_server") ||
      qobject_cast<rviz_common::RenderPanel *>(content) ||
      QString(content->metaObject()->className()).endsWith("FailedPanel"))
    {
      continue;
    }
    auto * panel = qobject_cast<rviz_common::Panel *>(content);
    Place place;
    place.window.kind =
      panel && !panel->getClassId().isEmpty() ? "panel" : "display window";
    place.window.name = dock->windowTitle().simplified().toStdString();
    const int count = ++taken[place.window.name];
    if (count > 1) {
      place.window.name += " #" + std::to_string(count);
    }
    // One behind another in the same place is open, only not in front.
    place.window.visible = dock->toggleViewAction()->isChecked();
    place.root = content;
    all.push_back(std::move(place));
  }
  return all;
}

std::optional<WindowControls::Place> WindowControls::placeOf(QWidget * widget)
{
  for (auto & place : places()) {
    if (place.root && (place.root == widget || place.root->isAncestorOf(widget))) {
      // A dialog is a child of the window it was opened from, but not in it.
      if (place.root->window() == widget->window() || place.root == widget) {
        return std::move(place);
      }
    }
  }
  return std::nullopt;
}

std::vector<ControlWindow> WindowControls::windows()
{
  std::vector<ControlWindow> all;
  for (auto & place : places()) {
    all.push_back(std::move(place.window));
  }
  return all;
}

int WindowControls::idOf(QWidget * widget)
{
  for (auto each = known_.begin(); each != known_.end(); ) {
    if (each->second == widget) {
      return each->first;
    }
    each = each->second ? std::next(each) : known_.erase(each);
  }
  known_[++last_id_] = widget;
  return last_id_;
}

QWidget * WindowControls::widget(int id)
{
  const auto found = known_.find(id);
  return found == known_.end() ? nullptr : found->second.data();
}

std::vector<QWidget *> WindowControls::controlsIn(const Place & place)
{
  // What a file dialog holds is this computer's files, and on macOS not in it.
  if (qobject_cast<QFileDialog *>(place.root)) {
    return {place.root};
  }
  std::vector<QWidget *> shown;
  collectShown(place.root, &shown);
  shown.erase(
    std::remove_if(
      shown.begin(), shown.end(), [](const QWidget * each) {return kindOf(each).empty();}),
    shown.end());
  return shown;
}

Control WindowControls::describe(QWidget * widget, const Place & place)
{
  Control control;
  control.id = idOf(widget);
  control.window = place.window.name;
  if (qobject_cast<QFileDialog *>(widget)) {
    control.kind = "button";
    control.name = "Cancel";
    return control;
  }
  control.kind = kindOf(widget);
  const Called called = calledIn(widget, place.root);
  control.name = shortened(called.name);
  control.guessed = called.guessed;
  control.enabled = widget->isEnabled();
  if (auto * button = qobject_cast<QAbstractButton *>(widget)) {
    if (button->isCheckable()) {
      control.value = button->isChecked();
      auto * box = qobject_cast<QCheckBox *>(widget);
      if (box && box->checkState() == Qt::PartiallyChecked) {
        control.value = "partly";
      }
    }
  } else if (auto * group = qobject_cast<QGroupBox *>(widget)) {
    control.value = group->isChecked();
  } else if (auto * box = qobject_cast<QComboBox *>(widget)) {
    control.value = shortened(box->currentText().simplified());
    for (int i = 0; i < std::min(box->count(), kMostOptions); ++i) {
      control.options.push_back(shortened(box->itemText(i).simplified()));
    }
    control.option_count = static_cast<size_t>(box->count());
  } else if (auto * whole_number = qobject_cast<QSpinBox *>(widget)) {
    control.value = whole_number->value();
    control.min = whole_number->minimum();
    control.max = whole_number->maximum();
  } else if (auto * number = qobject_cast<QDoubleSpinBox *>(widget)) {
    // As it is shown, not the last digits of how it is kept.
    const double scale = std::pow(10.0, std::min(number->decimals(), 12));
    control.value = std::round(number->value() * scale) / scale;
    control.min = number->minimum();
    control.max = number->maximum();
  } else if (auto * line = qobject_cast<QLineEdit *>(widget)) {
    if (control.kind == "text") {
      control.value = shortened(line->text());
    }
  } else if (auto * rich = qobject_cast<QTextEdit *>(widget)) {
    control.value = boxText(rich->toPlainText(), rich->isReadOnly());
  } else if (auto * text = qobject_cast<QPlainTextEdit *>(widget)) {
    control.value = boxText(text->toPlainText(), text->isReadOnly());
  } else if (auto * view = qobject_cast<QAbstractItemView *>(widget)) {
    if (const auto * model = view->model()) {
      const QModelIndex root = view->rootIndex();
      control.option_count = static_cast<size_t>(model->rowCount(root));
      for (int row = 0; row < std::min(model->rowCount(root), kMostOptions); ++row) {
        control.options.push_back(shortened(rowText(model, row, root)));
      }
      const auto * selection = view->selectionModel();
      const QModelIndex current = view->currentIndex();
      if (selection && current.isValid() && current.parent() == root &&
        selection->isSelected(current))
      {
        control.value = shortened(rowText(model, current.row(), root));
      }
    }
  } else if (auto * slider = qobject_cast<QAbstractSlider *>(widget)) {
    control.value = slider->value();
    control.min = slider->minimum();
    control.max = slider->maximum();
  } else if (auto * progress = qobject_cast<QProgressBar *>(widget)) {
    control.value = progress->value();
    control.min = progress->minimum();
    control.max = progress->maximum();
  } else if (auto * other = qobject_cast<QAbstractSpinBox *>(widget)) {
    control.value = shortened(other->text());
  }
  return control;
}

namespace
{

/// Say which is which where several are alike.
void tellApart(std::vector<Control> * controls)
{
  std::map<std::pair<std::string, std::string>, int> count;
  for (const auto & control : *controls) {
    ++count[{control.kind, control.name}];
  }
  std::map<std::pair<std::string, std::string>, int> seen;
  for (auto & control : *controls) {
    const auto alike = std::make_pair(control.kind, control.name);
    if (count[alike] > 1) {
      control.which = std::to_string(++seen[alike]) + " of " + std::to_string(count[alike]);
    }
  }
}

}  // namespace

std::optional<WindowContents> WindowControls::read(
  const std::string & window, const std::string & tab, std::string * why)
{
  std::optional<Place> place;
  std::string names;
  for (auto & each : places()) {
    names += "\n  " + each.window.name;
    if (each.window.name == window) {
      place = std::move(each);
    }
  }
  if (!place) {
    *why = names.empty() ? "RViz has no window with controls to read." :
      "No window '" + window + "'. The windows are:" + names;
    return std::nullopt;
  }
  WindowContents contents;
  contents.window = place->window;
  if (!place->root) {
    if (auto * dialog = openedDialog()) {
      std::vector<QWidget *> shown;
      collectShown(dialog, &shown);
      for (auto * each : shown) {
        auto * label = qobject_cast<QLabel *>(each);
        if (label && !plain(label->text()).isEmpty()) {
          contents.text.push_back(shortened(plain(label->text())));
        }
      }
    }
    return contents;
  }
  if (!place->window.visible) {
    *why = "'" + window + "' is closed. " + (place->window.kind == "panel" ?
      "edit_panels can show it." : "The person at RViz can open it from the Panels menu.");
    return std::nullopt;
  }
  if (auto * dock = qobject_cast<QDockWidget *>(place->root->parentWidget())) {
    if (!place->root->isVisible() || dock->visibleRegion().isEmpty()) {
      dock->raise();
    }
  }
  std::vector<QWidget *> shown;
  if (!qobject_cast<QFileDialog *>(place->root)) {
    collectShown(place->root, &shown);
  }
  if (!tab.empty()) {
    QTabBar * bar = nullptr;
    int index = -1;
    std::string tabs;
    for (auto * each : shown) {
      auto * candidate = qobject_cast<QTabBar *>(each);
      for (int i = 0; candidate && i < candidate->count(); ++i) {
        const std::string name = withoutMnemonic(candidate->tabText(i)).toStdString();
        tabs += "\n  " + name;
        if (name == tab && candidate->isTabEnabled(i) && !bar) {
          bar = candidate;
          index = i;
        }
      }
    }
    if (!bar) {
      *why = tabs.empty() ? "'" + window + "' has no tabs." :
        "No tab '" + tab + "' that can be opened in '" + window + "'. The tabs are:" + tabs;
      return std::nullopt;
    }
    bar->setCurrentIndex(index);
    shown.clear();
    collectShown(place->root, &shown);
  }

  std::vector<const QLabel *> names_of_controls;
  std::vector<Control> controls;
  for (auto * each : controlsIn(*place)) {
    controls.push_back(describe(each, *place));
    if (!qobject_cast<QFileDialog *>(each)) {
      names_of_controls.push_back(calledIn(each, place->root).label);
    }
  }
  tellApart(&controls);
  contents.control_count = controls.size();
  if (controls.size() > kMostControls) {
    controls.resize(kMostControls);
  }
  contents.controls = std::move(controls);
  for (auto * each : shown) {
    if (auto * bar = qobject_cast<QTabBar *>(each)) {
      WindowTabs tabs;
      for (int i = 0; i < bar->count(); ++i) {
        tabs.names.push_back(withoutMnemonic(bar->tabText(i)).toStdString());
      }
      if (bar->currentIndex() >= 0) {
        tabs.current = tabs.names[static_cast<size_t>(bar->currentIndex())];
      }
      contents.tabs.push_back(std::move(tabs));
    }
    auto * label = qobject_cast<QLabel *>(each);
    if (!label || contents.text.size() >= kMostTexts || plain(label->text()).isEmpty() ||
      std::find(names_of_controls.begin(), names_of_controls.end(), label) !=
      names_of_controls.end())
    {
      continue;
    }
    contents.text.push_back(shortened(plain(label->text())));
  }
  return contents;
}

std::optional<Control> WindowControls::find(int id)
{
  QWidget * found = widget(id);
  if (!found || !found->isVisible()) {
    return std::nullopt;
  }
  const auto place = placeOf(found);
  if (!place) {
    return std::nullopt;
  }
  std::vector<Control> all;
  for (auto * each : controlsIn(*place)) {
    all.push_back(describe(each, *place));
  }
  tellApart(&all);
  for (auto & control : all) {
    if (control.id == id) {
      return std::move(control);
    }
  }
  return std::nullopt;
}

std::string WindowControls::whyNotPress(int id)
{
  auto * found = widget(id);
  if (qobject_cast<QFileDialog *>(found)) {
    return "";
  }
  auto * button = qobject_cast<QAbstractButton *>(found);
  if (!button) {
    return "it is not a button";
  }
  // Pressing would only turn it over, whichever way it is by then.
  const std::string kind = kindOf(button);
  if (kind == "checkbox" || kind == "radio" || kind == "toggle") {
    return std::string("it is on or off, so use 'set' with ") +
           (kind == "radio" ? "true" : "true or false");
  }
  auto * push = qobject_cast<QPushButton *>(button);
  auto * tool = qobject_cast<QToolButton *>(button);
  if ((push && push->menu()) ||
    (tool && tool->menu() && tool->popupMode() == QToolButton::InstantPopup))
  {
    return "it opens a menu, which cannot be used from here";
  }
  return "";
}

std::string WindowControls::whyNotSet(int id, const Json & value)
{
  auto * found = widget(id);
  if (!found || qobject_cast<QFileDialog *>(found)) {
    return "it takes no value";
  }
  const std::string kind = kindOf(found);
  if (kind == "checkbox" || kind == "radio" || kind == "toggle") {
    if (!value.is_boolean()) {
      return "it takes true or false";
    }
    return kind == "radio" && !value.get<bool>() ?
           "one of the others has to be chosen instead" : "";
  }
  if (kind == "number" || kind == "slider") {
    if (!value.is_number() || !std::isfinite(value.get<double>())) {
      return "it takes a number";
    }
    const double wanted = value.get<double>();
    if (kind == "slider" || qobject_cast<QSpinBox *>(found)) {
      if (wanted != std::floor(wanted)) {
        return "it takes a whole number";
      }
    }
    double low = 0.0;
    double high = 0.0;
    bool read_only = false;
    if (auto * whole_number = qobject_cast<QSpinBox *>(found)) {
      low = whole_number->minimum();
      high = whole_number->maximum();
      read_only = whole_number->isReadOnly();
    } else if (auto * number = qobject_cast<QDoubleSpinBox *>(found)) {
      low = number->minimum();
      high = number->maximum();
      read_only = number->isReadOnly();
    } else if (auto * slider = qobject_cast<QAbstractSlider *>(found)) {
      low = slider->minimum();
      high = slider->maximum();
    }
    if (read_only) {
      return "it cannot be changed";
    }
    if (wanted < low || wanted > high) {
      return "it takes " + Json(low).dump() + " to " + Json(high).dump();
    }
    return "";
  }
  if (!value.is_string()) {
    return kind == "button" ? "it is pressed, and takes no value" :
           kind == "password" ? "passwords are for the person at RViz to type" :
           "it takes a text";
  }
  if (auto * box = qobject_cast<QComboBox *>(found)) {
    return optionNamed(box, value.get<std::string>()) >= 0 || box->isEditable() ? "" :
           "it has no one option of that name";
  }
  if (kind == "list") {
    return rowNamed(qobject_cast<QAbstractItemView *>(found), value.get<std::string>()).isValid() ?
           "" : "it has no one row of that text";
  }
  if (kind == "password") {
    return "passwords are for the person at RViz to type";
  }
  auto * line = qobject_cast<QLineEdit *>(found);
  auto * rich = qobject_cast<QTextEdit *>(found);
  auto * text = qobject_cast<QPlainTextEdit *>(found);
  if ((line && line->isReadOnly()) || (rich && rich->isReadOnly()) ||
    (text && text->isReadOnly()))
  {
    return "it cannot be changed";
  }
  return line || rich || text ? "" : "it cannot be set from here";
}

void WindowControls::press(int id)
{
  QPointer<QWidget> found(widget(id));
  if (!found) {
    return;
  }
  QMetaObject::invokeMethod(
    found, [found] {
      if (auto * files = qobject_cast<QFileDialog *>(found.data())) {
        files->reject();
      } else if (auto * button = qobject_cast<QAbstractButton *>(found.data())) {
        button->click();
      }
    }, Qt::QueuedConnection);
}

void WindowControls::set(int id, const Json & value)
{
  QPointer<QWidget> found(widget(id));
  if (!found) {
    return;
  }
  QMetaObject::invokeMethod(
    found, [found, value] {
      if (found) {
        setNow(found, value);
      }
    }, Qt::QueuedConnection);
}

std::string openDialogName()
{
  auto * dialog = openedDialog();
  if (!dialog) {
    return "";
  }
  const std::string title = dialog->windowTitle().simplified().toStdString();
  return title.empty() ? "a dialog" : "the dialog '" + title + "'";
}

std::string WindowControls::openDialog() {return openDialogName();}

void WindowControls::allowDialog()
{
  allowed_dialog_ = openedDialog();
}

std::function<void()> WindowControls::outline(const std::vector<int> & ids)
{
  std::vector<QPointer<QWidget>> frames;
  for (const int id : ids) {
    auto * found = widget(id);
    if (!found || !found->parentWidget() || found->isWindow()) {
      continue;
    }
    auto * frame = new QFrame(found->parentWidget());
    frame->setAttribute(Qt::WA_TransparentForMouseEvents);
    frame->setFocusPolicy(Qt::NoFocus);
    frame->setStyleSheet("QFrame {border: 2px solid #ff00ff; background: transparent;}");
    frame->setGeometry(found->geometry().adjusted(-2, -2, 2, 2));
    frame->show();
    frame->raise();
    frames.push_back(frame);
  }
  return [frames] {
           for (const auto & frame : frames) {
             delete frame.data();
           }
         };
}

}  // namespace rviz_mcp_server

#endif  // RVIZ_NO_QT_WIDGETS
