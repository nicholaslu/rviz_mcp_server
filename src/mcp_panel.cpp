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
#include <QHBoxLayout>  // NOLINT
#include <QHeaderView>  // NOLINT
#include <QLabel>  // NOLINT
#include <QLineEdit>  // NOLINT
#include <QMainWindow>  // NOLINT
#include <QMessageBox>  // NOLINT
#include <QMetaObject>  // NOLINT
#include <QPointer>  // NOLINT
#include <QPushButton>  // NOLINT
#include <QSpinBox>  // NOLINT
#include <QStatusBar>  // NOLINT
#include <QTableWidget>  // NOLINT
#include <QTimer>  // NOLINT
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
// The newest calls are kept; a long session does not grow the table without bound.
constexpr int kMaxCallRows = 500;
// How long before a question about the robot can be allowed, and how far from
// the window's lower edge it is put.
constexpr int kArmDelayMs = 1500;
constexpr int kArmMargin = 40;
const char kWarningStyle[] =
  "background: #c0392b; color: white; font-weight: bold; padding: 4px; border-radius: 4px;";

QLineEdit * readOnlyLine(const QString & placeholder)
{
  auto * line = new QLineEdit();
  line->setReadOnly(true);
  line->setPlaceholderText(placeholder);
  return line;
}

QWidget * withCopyButton(QLineEdit * line)
{
  auto * row = new QWidget();
  auto * layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(line);
  auto * copy = new QPushButton("Copy");
  QObject::connect(
    copy, &QPushButton::clicked, line, [line] {
      QApplication::clipboard()->setText(line->text());
    });
  layout->addWidget(copy);
  return row;
}

}  // namespace

McpPanel::McpPanel(QWidget * parent)
: rviz_common::Panel(parent)
{
  auto * layout = new QVBoxLayout(this);

  toggle_ = new QPushButton("Start server");
  toggle_->setCheckable(true);
  layout->addWidget(toggle_);

  auto * form = new QFormLayout();
  port_ = new QSpinBox();
  port_->setRange(1, 65535);
  port_->setValue(kDefaultPort);
  form->addRow("Port", port_);

  network_ = new QCheckBox("Allow other computers on the network");
  network_->setToolTip(
    "Listens on every network interface instead of this computer only. Needs the token below.");
  form->addRow(network_);

  url_ = readOnlyLine("The address appears when the server is running");
  form->addRow("Address", withCopyButton(url_));
  token_text_ = readOnlyLine("A token is made when the network is allowed");
  form->addRow("Token", withCopyButton(token_text_));
  command_ = readOnlyLine("The command to add this server to Claude Code");
  form->addRow("Claude Code", withCopyButton(command_));
  layout->addLayout(form);

  status_ = new QLabel("Stopped.");
  status_->setWordWrap(true);
  layout->addWidget(status_);

  unasked_ = new QCheckBox("Publish without asking");
  unasked_->setToolTip(
    "Goals, pose estimates and points from the AI are sent without asking you. "
    "The AI can turn this on too. Not saved, and off again when the server stops.");
  layout->addWidget(unasked_);
  warning_ = new QLabel(
    "The AI can send goals, pose estimates and points without asking. "
    "A robot may move with nobody checking.");
  warning_->setWordWrap(true);
  warning_->setStyleSheet(kWarningStyle);
  layout->addWidget(warning_);

  calls_ = new QTableWidget(0, 6);
  calls_->setHorizontalHeaderLabels({"Time", "Client", "Call", "Arguments", "Result", "ms"});
  calls_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  calls_->setSelectionBehavior(QAbstractItemView::SelectRows);
  calls_->verticalHeader()->hide();
  calls_->horizontalHeader()->setStretchLastSection(false);
  calls_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
  layout->addWidget(calls_, 1);

  connect(toggle_, &QPushButton::toggled, this, &McpPanel::toggleServer);
  // toggled, not clicked: assistive technology toggles without clicking.
  connect(
    unasked_, &QCheckBox::toggled, this, [this](bool on) {
      if (host_) {
        host_->setPublishWithoutAsking(on);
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
  showSwitch();
}

void McpPanel::showSwitch()
{
  const bool on = host_ && host_->publishesWithoutAsking();
  unasked_->setEnabled(static_cast<bool>(host_));
  {
    const QSignalBlocker ours(unasked_);  // showing it is not choosing it
    unasked_->setChecked(on);
  }
  warning_->setVisible(on);
  if (!on) {
    delete badge_.data();  // no need of RViz, which may be on its way out
    return;
  }
  auto * manager = getDisplayContext()->getWindowManager();
  auto * window = manager ? dynamic_cast<QMainWindow *>(manager->getParentWindow()) : nullptr;
  if (!badge_ && window) {
    badge_ = new QLabel("MCP: publishing without asking");
    badge_->setStyleSheet(kWarningStyle);
    window->statusBar()->addPermanentWidget(badge_);
  }
}

bool McpPanel::start()
{
  if (!getDisplayContext()) {
    setStatus("The panel is not attached to RViz yet.", true);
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
    setStatus(
      QString("Could not start: %1. Another program may be using port %2.")
      .arg(QString::fromStdString(error)).arg(port_->value()), true);
    return false;
  }
  showUrl();
  setStatus(
    network_->isChecked() ?
    "Running, and open to the network: every request needs the token." :
    "Running, for this computer only.");
  return true;
}

void McpPanel::stop()
{
  if (host_) {
    const bool unasked = host_->publishesWithoutAsking();
    host_->stop();
    if (unasked) {
      showCall(host_->calls().front());  // its listener would be heard too late
    }
    host_.reset();
    showSwitch();
  }
  if (url_) {
    url_->clear();
    token_text_->clear();
    command_->clear();
    setStatus("Stopped.");
  }
}

void McpPanel::showUrl()
{
  url_->setText(QString::fromStdString(host_->url()));
  token_text_->setText(QString::fromStdString(host_->token()));
  command_->setText(QString::fromStdString(host_->claudeCommand()));
}

void McpPanel::setStatus(const QString & text, bool is_error)
{
  status_->setText(text);
  status_->setStyleSheet(is_error ? "color: #c0392b;" : "");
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

  calls_->insertRow(0);
  const QStringList cells = {
    QDateTime::fromMSecsSinceEpoch(when).toString("hh:mm:ss"),
    QString::fromStdString(record.client),
    call,
    QString::fromStdString(record.arguments),
    !record.outcome.empty() ? QString::fromStdString(record.outcome) :
    record.is_error ? QString("error") : QString("ok"),
    QString::number(record.duration_ms, 'f', 0),
  };
  for (int column = 0; column < cells.size(); ++column) {
    calls_->setItem(0, column, new QTableWidgetItem(cells[column]));
  }
  while (calls_->rowCount() > kMaxCallRows) {
    calls_->removeRow(calls_->rowCount() - 1);
  }
}

}  // namespace rviz_mcp_server

PLUGINLIB_EXPORT_CLASS(rviz_mcp_server::McpPanel, rviz_common::Panel)
