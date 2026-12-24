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

#include "rviz_mcp_server/mcp_panel.hpp"

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <utility>

#include <QApplication>  // NOLINT: cpplint cannot handle the include order here
#include <QCheckBox>  // NOLINT
#include <QClipboard>  // NOLINT
#include <QDateTime>  // NOLINT
#include <QFormLayout>  // NOLINT
#include <QGroupBox>  // NOLINT
#include <QHBoxLayout>  // NOLINT
#include <QHeaderView>  // NOLINT
#include <QLabel>  // NOLINT
#include <QLineEdit>  // NOLINT
#include <QMainWindow>  // NOLINT
#include <QMessageBox>  // NOLINT
#include <QMetaObject>  // NOLINT
#include <QPainter>  // NOLINT
#include <QPainterPath>  // NOLINT
#include <QPointer>  // NOLINT
#include <QPushButton>  // NOLINT
#include <QResizeEvent>  // NOLINT
#include <QScrollArea>  // NOLINT
#include <QScrollBar>  // NOLINT
#include <QSpinBox>  // NOLINT
#include <QStatusBar>  // NOLINT
#include <QStyle>  // NOLINT
#include <QStyledItemDelegate>  // NOLINT
#include <QTextDocument>  // NOLINT
#include <QTextLayout>  // NOLINT
#include <QTimer>  // NOLINT
#include <QToolButton>  // NOLINT
#include <QTreeWidget>  // NOLINT
#include <QtMath>  // NOLINT
#include <QVBoxLayout>  // NOLINT

#include "pluginlib/class_list_macros.hpp"
#include "frame_file.hpp"  // NOLINT(build/include_subdir): private, beside this file
#include "rviz_common/config.hpp"
#include "rviz_common/display_context.hpp"
#include "rviz_common/visualization_frame.hpp"
#include "rviz_common/visualization_manager.hpp"
#include "rviz_common/window_manager_interface.hpp"

namespace rviz_mcp_server
{

namespace
{

constexpr int kDefaultPort = 8931;
// The newest calls are kept; a long session does not grow the list without bound.
constexpr int kMaxCallRows = 500;
// The columns of the list of calls.
constexpr int kCallColumn = 0;
constexpr int kResultColumn = 1;
constexpr int kTimeColumn = 2;
// How long before a question about the robot can be allowed, and how far from
// the window's lower edge it is put.
constexpr int kArmDelayMs = 1500;
constexpr int kArmMargin = 40;
// The notice in RViz's status bar. It has no padding above or below: the bar is
// to stay as high as it was, and the text on the line of the others in it.
const char kBadgeStyle[] =
  "background: #c0392b; color: white; font-weight: bold; padding: 0px 6px; border-radius: 4px;";

// The red of the warning beside the switch: darker on a light window, lighter
// on a dark one, to be read on either. Looked up when painting, so that it
// follows a change of appearance.
QColor warningColour(const QPalette & palette)
{
  return palette.color(QPalette::Window).lightness() < 128 ?
         QColor(0xff, 0x6b, 0x60) : QColor(0xc0, 0x39, 0x2b);
}

// A warning triangle, standing on the first line of the text beside it.
class WarningSign : public QWidget
{
public:
  WarningSign()
  {
    QFont bold = font();
    bold.setBold(true);
    setFont(bold);
    const int line = fontMetrics().height();
    setFixedSize(line, line);
  }

protected:
  void paintEvent(QPaintEvent *) override
  {
    const qreal foot = fontMetrics().ascent();
    const qreal high = fontMetrics().capHeight() + 3.0;
    const qreal middle = width() / 2.0;
    const qreal half = qMin(high * 0.6, middle - 1.0);
    QPainterPath sign;
    sign.moveTo(middle, foot - high);
    sign.lineTo(middle + half, foot);
    sign.lineTo(middle - half, foot);
    sign.closeSubpath();
    // The exclamation mark is a hole in it.
    sign.addRect(QRectF(middle - 0.8, foot - high * 0.68, 1.6, high * 0.36));
    sign.addEllipse(QPointF(middle, foot - high * 0.16), 0.9, 0.9);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor colour = warningColour(palette());
    painter.setPen(QPen(colour, 1.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(colour);
    painter.drawPath(sign);
  }
};

// Bold text in the warning's red, on the window's own background.
class WarningText : public QLabel
{
public:
  explicit WarningText(const QString & text)
  : QLabel(text)
  {
    QFont bold = font();
    bold.setBold(true);
    setFont(bold);
    setWordWrap(true);
  }

protected:
  void paintEvent(QPaintEvent *) override
  {
    QPainter painter(this);
    painter.setPen(warningColour(palette()));
    painter.drawText(contentsRect(), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, text());
  }
};

/// A small button that copies a line. Its two sheets are drawn when it is
/// painted, in the palette's colour, so they follow a light or dark appearance.
class CopyButton : public QToolButton
{
public:
  explicit CopyButton(QLineEdit * line)
  {
    setAutoRaise(true);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    connect(
      this, &QToolButton::clicked, line, [line] {
        QApplication::clipboard()->setText(line->text());
      });
  }

  QSize sizeHint() const override
  {
    const int side = fontMetrics().height() + 8;
    return QSize(side, side);
  }

  QSize minimumSizeHint() const override {return sizeHint();}

protected:
  void paintEvent(QPaintEvent * event) override
  {
    QToolButton::paintEvent(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal unit = height() / 20.0;
    painter.translate((width() - 20 * unit) / 2, 0);
    painter.setPen(
      QPen(
        palette().color(QPalette::ButtonText), 1.3 * unit, Qt::SolidLine, Qt::RoundCap,
        Qt::RoundJoin));
    // The sheet in front, and what shows of the one behind it.
    painter.drawRoundedRect(QRectF(7 * unit, 7 * unit, 8 * unit, 9 * unit), unit, unit);
    const QPointF behind[] = {
      {7 * unit, 13 * unit}, {4 * unit, 13 * unit}, {4 * unit, 4 * unit},
      {12 * unit, 4 * unit}, {12 * unit, 7 * unit}};
    painter.drawPolyline(behind, 5);
  }
};

QWidget * lineWithCopyButton(QLineEdit ** line, const QString & name)
{
  *line = new QLineEdit();
  (*line)->setReadOnly(true);
  (*line)->setAccessibleName(name);
  auto * row = new QWidget();
  auto * layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(4);
  layout->addWidget(*line);
  auto * copy = new CopyButton(*line);
  copy->setToolTip("Copy");
  copy->setAccessibleName("Copy " + name);
  layout->addWidget(copy);
  return row;
}

/// From the start, which is what tells two addresses apart, and in full on hover.
void showText(QLineEdit * line, const QString & text)
{
  line->setText(text);
  line->setCursorPosition(0);
  line->setToolTip(Qt::mightBeRichText(text) ? Qt::convertFromPlainText(text) : text);
}

// A form that fills the panel's width, on the Mac too.
QFormLayout * leftForm()
{
  auto * form = new QFormLayout();
  form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
  form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  return form;
}

/// Wraps the text of the list of calls rather than cut it: in a narrow panel a
/// tool's name, an outcome or the arguments would otherwise end in "...".
class WrappingDelegate : public QStyledItemDelegate
{
public:
  explicit WrappingDelegate(QTreeWidget * tree)
  : QStyledItemDelegate(tree), tree_(tree) {}

  QSize sizeHint(const QStyleOptionViewItem & option, const QModelIndex & index) const override
  {
    QStyleOptionViewItem item = option;
    initStyleOption(&item, index);
    const int margin = margins(item);
    if (index.column() == kTimeColumn && !index.parent().isValid()) {
      return QSize(
        item.fontMetrics.horizontalAdvance(item.text) + 2 * margin + 1,
        item.fontMetrics.height() + 4);
    }
    int width = tree_->columnWidth(index.column());
    if (index.parent().isValid()) {
      width = tree_->header()->length() - 2 * tree_->indentation();
    } else if (index.column() == kCallColumn) {
      width -= tree_->indentation();
    }
    QTextLayout layout;
    const int height = qCeil(layOut(layout, item.text, item.font, width - 2 * margin));
    return QSize(width, height + 4);
  }

  void paint(
    QPainter * painter, const QStyleOptionViewItem & option,
    const QModelIndex & index) const override
  {
    QStyleOptionViewItem item = option;
    initStyleOption(&item, index);
    const QString text = item.text;
    item.text.clear();
    const QStyle * style = item.widget ? item.widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &item, painter, item.widget);

    const int margin = margins(item);
    const QRect area = item.rect.adjusted(margin, 2, -margin, -2);
    QTextLayout layout;
    layOut(layout, text, item.font, area.width());
    painter->save();
    painter->setClipRect(item.rect);
    painter->setPen(item.palette.color(QPalette::Text));
    layout.draw(painter, area.topLeft());
    painter->restore();
  }

private:
  static int margins(const QStyleOptionViewItem & item)
  {
    const QStyle * style = item.widget ? item.widget->style() : QApplication::style();
    return style->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, item.widget) + 1;
  }

  // Lines of at most `width`, broken after a word or an underscore and, for
  // what has neither, anywhere. Returns their height.
  static qreal layOut(QTextLayout & layout, QString text, const QFont & font, int width)
  {
    text.replace('_', QString("_") + QChar(0x200B));
    text.replace('\n', QChar::LineSeparator);
    QTextOption wrap;
    wrap.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setText(text);
    layout.setFont(font);
    layout.setTextOption(wrap);
    qreal height = 0;
    layout.beginLayout();
    for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
      line.setLineWidth(qMax(width, 1));
      line.setPosition(QPointF(0, height));
      height += line.height();
    }
    layout.endLayout();
    return height;
  }

  QTreeWidget * tree_;
};

// The calls, in three columns. Call and Result share what Time leaves, but Call
// is not made narrower than the longest word in a tool's name.
class CallTree : public QTreeWidget
{
public:
  // A few rows and the header. It takes what else the panel has, but the panel
  // does not ask for more than this before it starts to scroll.
  QSize sizeHint() const override
  {
    const int rows = 5 * (fontMetrics().height() + 4);
    return QSize(
      QTreeWidget::sizeHint().width(), header()->sizeHint().height() + rows + 2 * frameWidth());
  }

  QSize minimumSizeHint() const override
  {
    return QSize(QTreeWidget::minimumSizeHint().width(), sizeHint().height());
  }

protected:
  void resizeEvent(QResizeEvent * event) override
  {
    QTreeWidget::resizeEvent(event);
    const int margin = style()->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, this) + 1;
    const int word = fontMetrics().horizontalAdvance("confirmations") +
      indentation() + 2 * margin + 1;
    const int rest = viewport()->width() - columnWidth(kTimeColumn);
    setColumnWidth(
      kCallColumn, qMax(rest / 2, qMin(word, rest - header()->minimumSectionSize())));
  }
};

// The whole panel, which scrolls up and down when it is too low to show all of
// it. It is as wide as its contents need, so it never scrolls sideways.
class PanelScroll : public QScrollArea
{
public:
  QSize minimumSizeHint() const override
  {
    const bool overlaid = style()->styleHint(QStyle::SH_ScrollBar_Transient, nullptr, this);
    const int bar = overlaid ? 0 : verticalScrollBar()->sizeHint().width();
    return QSize(
      widget()->minimumSizeHint().width() + bar + 2 * frameWidth(),
      QScrollArea::minimumSizeHint().height());
  }

protected:
  bool eventFilter(QObject * object, QEvent * event) override
  {
    if (object == widget() && event->type() == QEvent::LayoutRequest) {
      updateGeometry();  // the contents may need another width now
    }
    return QScrollArea::eventFilter(object, event);
  }
};

}  // namespace

McpPanel::McpPanel(QWidget * parent)
: rviz_common::Panel(parent)
{
  // The groups, their order and their words are those of RViz Mercury's panel.
  auto * contents = new QWidget();
  auto * layout = new QVBoxLayout(contents);

  toggle_ = new QPushButton("Start server");
  toggle_->setCheckable(true);
  layout->addWidget(toggle_);

  auto * server = new QGroupBox("Server");
  auto * server_layout = new QVBoxLayout(server);
  auto * port_form = leftForm();
  port_ = new QSpinBox();
  port_->setRange(1, 65535);
  port_->setValue(kDefaultPort);
  port_form->addRow("Port", port_);
  server_layout->addLayout(port_form);

  network_ = new QCheckBox("Allow other computers");
  network_->setToolTip(
    "Listens on every network interface instead of this computer only. "
    "Every request then needs the token.");
  server_layout->addWidget(network_);

  skip_ = new QCheckBox("Skip confirmations");
  skip_->setToolTip(
    "Nothing the AI does asks you first: goals, pose estimates and points are sent, files are "
    "replaced and unsaved changes discarded. The AI can turn this on too. Not saved, and off "
    "again when the server stops.");
  server_layout->addWidget(skip_);
  warning_ = new QWidget();
  auto * warning_layout = new QHBoxLayout(warning_);
  warning_layout->setContentsMargins(0, 0, 0, 0);
  warning_layout->setSpacing(6);
  warning_layout->addWidget(new WarningSign(), 0, Qt::AlignTop);
  // In the words of RViz Mercury's panel.
  warning_layout->addWidget(
    new WarningText(
      "The AI can move the robot, overwrite files and discard unsaved changes without asking."),
    1);
  server_layout->addWidget(warning_);

  error_ = new QLabel();
  error_->setWordWrap(true);
  error_->setStyleSheet("color: #c0392b;");
  error_->hide();
  server_layout->addWidget(error_);
  status_ = new QLabel();
  status_->setWordWrap(true);
  server_layout->addWidget(status_);
  layout->addWidget(server);

  connection_ = new QGroupBox("Connect");
  auto * connection_form = leftForm();
  connection_->setLayout(connection_form);
  connection_form->addRow("Address", lineWithCopyButton(&url_, "Address"));
  token_row_ = lineWithCopyButton(&token_text_, "Token");
  token_label_ = new QLabel("Token");
  connection_form->addRow(token_label_, token_row_);
  layout->addWidget(connection_);

  auto * calls = new QGroupBox("Calls");
  auto * calls_layout = new QVBoxLayout(calls);
  no_calls_ = new QLabel();
  no_calls_->setWordWrap(true);
  no_calls_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  calls_layout->addWidget(no_calls_);
  calls_ = new CallTree();
  calls_->setColumnCount(3);
  calls_->setHeaderLabels({"Call", "Result", "Time"});
  calls_->setItemDelegate(new WrappingDelegate(calls_));
  calls_->setSelectionMode(QAbstractItemView::NoSelection);
  calls_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  calls_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  calls_->setIndentation(14);
  calls_->setExpandsOnDoubleClick(false);  // a click already does
  calls_->header()->setSectionsMovable(false);
  calls_->header()->setStretchLastSection(false);
  calls_->header()->setMinimumSectionSize(40);
  calls_->header()->setSectionResizeMode(kCallColumn, QHeaderView::Fixed);
  calls_->header()->setSectionResizeMode(kResultColumn, QHeaderView::Stretch);
  calls_->header()->setSectionResizeMode(kTimeColumn, QHeaderView::ResizeToContents);
  calls_layout->addWidget(calls_, 1);
  layout->addWidget(calls, 1);

  auto * scroll = new PanelScroll();
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scroll->setWidgetResizable(true);
  scroll->setWidget(contents);
  // The background stays the panel's own.
  scroll->viewport()->setAutoFillBackground(false);
  contents->setAutoFillBackground(false);
  auto * outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->addWidget(scroll);

  // A row's height depends on how wide its columns are.
  connect(
    calls_->header(), &QHeaderView::sectionResized, this, [this] {
      QMetaObject::invokeMethod(calls_, "doItemsLayout", Qt::QueuedConnection);
    });
  connect(
    calls_, &QTreeWidget::itemClicked, this, [](QTreeWidgetItem * item) {
      if (!item->parent()) {
        item->setExpanded(!item->isExpanded());
      }
    });
  connect(network_, &QCheckBox::toggled, this, &McpPanel::showStatus);
  connect(toggle_, &QPushButton::toggled, this, &McpPanel::toggleServer);
  // toggled, not clicked: assistive technology toggles without clicking.
  connect(
    skip_, &QCheckBox::toggled, this, [this](bool on) {
      if (host_) {
        host_->setSkipConfirmations(on);
      }
      showSwitch();
    });
  updateEnabledControls();
}

McpPanel::~McpPanel()
{
  stop();
}

McpHost::Application McpPanel::application()
{
  McpHost::Application application;
  application.confirmer =
    [this](const Confirmation & question, std::function<void(bool)> answer) {
      auto * box = new QMessageBox(
        QMessageBox::Question, QString::fromStdString(question.title),
        QString::fromStdString(question.message), QMessageBox::NoButton, window());
      box->setTextFormat(Qt::PlainText);  // a path is not markup
      box->setText(QString::fromStdString(question.title));
      box->setInformativeText(QString::fromStdString(question.message));
      auto * allow = box->addButton("Allow", QMessageBox::AcceptRole);
      auto * refuse = box->addButton("Don't Allow", QMessageBox::RejectRole);
      box->setDefaultButton(refuse);
      box->setEscapeButton(refuse);
      if (question.in_view) {
        // The person may want to look at where it goes, so this one is beside
        // the window and stays above it, and blocks nothing.
        box->setWindowModality(Qt::NonModal);
        box->setWindowFlags(box->windowFlags() | Qt::Tool);
        box->setAttribute(Qt::WA_MacAlwaysShowToolWindow);
        // Not to be allowed by a click that was meant for what was there before.
        allow->setEnabled(false);
        QTimer::singleShot(kArmDelayMs, allow, [allow] {allow->setEnabled(true);});
      }
      QObject::connect(
        box, &QDialog::finished, this, [box, allow, answer] {
          answer(box->clickedButton() == allow);
          box->deleteLater();
        });
      if (question.in_view) {
        box->show();
        const QRect around = window()->frameGeometry();
        box->move(
          around.center().x() - box->width() / 2, around.bottom() - box->height() - kArmMargin);
        QApplication::alert(window());
      } else {
        box->open();
      }
      QPointer<QMessageBox> shown(box);
      return std::function<void()>(
        [shown] {
          if (shown) {
            shown->reject();
          }
        });
    };

  auto * frame = dynamic_cast<rviz_common::VisualizationFrame *>(
    getDisplayContext()->getWindowManager());
  auto * manager =
    dynamic_cast<rviz_common::VisualizationManager *>(getDisplayContext());
  if (frame && manager) {
    application.files.current = [frame] {return currentFile(*frame);};
    // The whole window's configuration, panels and geometry too, as Save does.
    auto saves = std::make_shared<FrameSaves>(*frame, *manager);
    application.files.save = [saves](const std::string & path, std::string * error) {
        return saves->save(path, error);
      };
    application.files.unsaved = [saves] {return saves->unsaved();};
    application.files.load =
      [this, frame, manager](const std::string & path, std::string * error) {
        return openKeepingPanel(*frame, *manager, *this, getClassId(), path, error);
      };
    application.files.load_note =
      "The panels, window and layout become the file's, as with File > Open, and its name the "
      "window's; this MCP Server panel stays, and the connection with it.";
  }
  return application;
}

void McpPanel::onInitialize()
{
  if (autostart_) {
    toggle_->setChecked(true);
  }
}

void McpPanel::load(const rviz_common::Config & config)
{
  rviz_common::Panel::load(config);
  int port = kDefaultPort;
  if (config.mapGetInt("Port", &port) && port >= 1 && port <= 65535) {
    port_->setValue(port);
  }
  bool network = false;
  if (config.mapGetBool("Network", &network)) {
    network_->setChecked(network);
  }
  config.mapGetBool("Autostart", &autostart_);
  // Panels are loaded after they are initialized, so this is the moment the
  // setting is known; onInitialize() covers the other order.
  if (autostart_ && getDisplayContext()) {
    toggle_->setChecked(true);
  }
}

void McpPanel::save(rviz_common::Config config) const
{
  rviz_common::Panel::save(config);
  config.mapSetValue("Port", port_->value());
  config.mapSetValue("Network", network_->isChecked());
}

void McpPanel::toggleServer(bool on)
{
  if (on) {
    if (!start()) {
      // Leaving the button pressed would say it runs.
      QSignalBlocker blocker(toggle_);
      toggle_->setChecked(false);
    }
  } else {
    stop();
  }
  updateEnabledControls();
}

void McpPanel::updateEnabledControls()
{
  const bool running = static_cast<bool>(host_);
  toggle_->setText(running ? "Stop server" : "Start server");
  port_->setEnabled(!running);
  network_->setEnabled(!running);
  connection_->setVisible(running);
  showStatus();
  showNoCalls();
  showSwitch();
}

void McpPanel::showStatus()
{
  status_->setText(
    network_->isChecked() ?
    "Other computers can connect, with the token below. Every request needs it." :
    "Only this computer can connect.");
}

void McpPanel::showNoCalls()
{
  const bool none = calls_->topLevelItemCount() == 0;
  no_calls_->setText(host_ ? "No client has called yet." : "Nothing yet.");
  no_calls_->setVisible(none);
  calls_->setVisible(!none);
}

void McpPanel::showSwitch()
{
  const bool on = host_ && host_->skipsConfirmations();
  skip_->setEnabled(static_cast<bool>(host_));
  {
    const QSignalBlocker ours(skip_);  // showing it is not choosing it
    skip_->setChecked(on);
  }
  warning_->setVisible(on);
  if (!on) {
    delete badge_.data();  // no need of RViz, which may be on its way out
    return;
  }
  auto * manager = getDisplayContext()->getWindowManager();
  auto * window = manager ? dynamic_cast<QMainWindow *>(manager->getParentWindow()) : nullptr;
  if (!badge_ && window) {
    // In the words of RViz Mercury's notice. They do not say where to turn it
    // off, so the tooltip does.
    badge_ = new QLabel("AI acts without asking");
    badge_->setToolTip("Skip confirmations is on. Turn it off in the MCP Server panel.");
    badge_->setStyleSheet(kBadgeStyle);
    window->statusBar()->addPermanentWidget(badge_);
  }
}

bool McpPanel::start()
{
  if (!getDisplayContext()) {
    setError("The panel is not attached to RViz yet.");
    return false;
  }
  // The executor and the call listener are called from the server's threads;
  // both hand their work to this widget's thread, which is RViz's.
  host_ = std::make_unique<McpHost>(
    getDisplayContext(),
    [this](std::function<void()> task) {
      QMetaObject::invokeMethod(this, std::move(task), Qt::QueuedConnection);
    },
    application());
  host_->setCallListener(
    [this](const CallRecord & record) {
      QMetaObject::invokeMethod(
        this, [this, record] {showCall(record);}, Qt::QueuedConnection);
    });

  McpHost::Options options;
  options.port = port_->value();
  options.allow_network = network_->isChecked();
  std::string error;
  if (!host_->start(options, &error)) {
    host_.reset();
    setError(
      QString("Could not start: %1. Another program may be using port %2.")
      .arg(QString::fromStdString(error)).arg(port_->value()));
    return false;
  }
  showUrl();
  setError(QString());
  return true;
}

void McpPanel::stop()
{
  if (host_) {
    const bool skipping = host_->skipsConfirmations();
    host_->stop();
    if (skipping) {
      showCall(host_->calls().front());  // its listener would be heard too late
    }
    host_.reset();
    showSwitch();
  }
  url_->clear();
  token_text_->clear();
}

void McpPanel::showUrl()
{
  showText(url_, QString::fromStdString(host_->url()));
  const QString token = QString::fromStdString(host_->token());
  showText(token_text_, token);
  token_label_->setVisible(!token.isEmpty());
  token_row_->setVisible(!token.isEmpty());
}

void McpPanel::setError(const QString & text)
{
  error_->setText(text);
  error_->setVisible(!text.isEmpty());
}

void McpPanel::showCall(const CallRecord & record)
{
  // A call that arrives after the server has stopped is not worth showing.
  if (!host_) {
    return;
  }
  showSwitch();
  const auto when = std::chrono::duration_cast<std::chrono::milliseconds>(
    record.time.time_since_epoch()).count();
  const QString call = record.tool.empty() ?
    QString::fromStdString(record.method) : QString::fromStdString(record.tool);

  auto * item = new QTreeWidgetItem(
    QStringList{
      call,
      !record.outcome.empty() ? QString::fromStdString(record.outcome) :
      record.is_error ? QString("error") : QString("ok"),
      QDateTime::fromMSecsSinceEpoch(when).toString("hh:mm:ss")});
  if (record.is_error) {
    item->setForeground(kResultColumn, QBrush(QColor("#e0483a")));
  }
  QStringList details{
    "Client: " + (record.client.empty() ?
    QString("unknown client") : QString::fromStdString(record.client))};
  if (!record.arguments.empty()) {
    details << "Arguments: " + QString::fromStdString(record.arguments);
  }
  if (!record.unasked.empty()) {
    details << "Without asking: " + QString::fromStdString(record.unasked);
  }
  details << "Took: " + QString::number(record.duration_ms, 'f', 0) + " ms";
  for (const auto & detail : details) {
    new QTreeWidgetItem(item, QStringList{detail});
  }

  // Someone who has scrolled down is reading: what is at the top of the list
  // stays there. At the top, the newest call comes into view.
  QScrollBar * bar = calls_->verticalScrollBar();
  QTreeWidgetItem * first = bar->value() > 0 ? calls_->itemAt(0, 0) : nullptr;
  const int first_y = first ? calls_->visualItemRect(first).y() : 0;

  calls_->insertTopLevelItem(0, item);
  for (int i = 0; i < item->childCount(); ++i) {
    item->child(i)->setFirstColumnSpanned(true);
  }
  while (calls_->topLevelItemCount() > kMaxCallRows) {
    QTreeWidgetItem * oldest = calls_->topLevelItem(calls_->topLevelItemCount() - 1);
    if (first && (first == oldest || first->parent() == oldest)) {
      first = nullptr;
    }
    delete oldest;
  }
  showNoCalls();
  if (first) {
    calls_->doItemsLayout();
    bar->setValue(bar->value() + calls_->visualItemRect(first).y() - first_y);
  }
}

}  // namespace rviz_mcp_server

PLUGINLIB_EXPORT_CLASS(rviz_mcp_server::McpPanel, rviz_common::Panel)
