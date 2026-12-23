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
#include <string>
#include <utility>

#include <QApplication>  // NOLINT: cpplint cannot handle the include order here
#include <QCheckBox>  // NOLINT
#include <QClipboard>  // NOLINT
#include <QDateTime>  // NOLINT
#include <QFileInfo>  // NOLINT
#include <QFormLayout>  // NOLINT
#include <QHBoxLayout>  // NOLINT
#include <QHeaderView>  // NOLINT
#include <QLabel>  // NOLINT
#include <QLineEdit>  // NOLINT
#include <QMessageBox>  // NOLINT
#include <QMetaObject>  // NOLINT
#include <QPointer>  // NOLINT
#include <QPushButton>  // NOLINT
#include <QSpinBox>  // NOLINT
#include <QTableWidget>  // NOLINT
#include <QTimer>  // NOLINT
#include <QVBoxLayout>  // NOLINT

#include "pluginlib/class_list_macros.hpp"
#include "rviz_common/config.hpp"
#include "rviz_common/display_context.hpp"
#include "rviz_common/visualization_frame.hpp"
#include "rviz_common/visualization_manager.hpp"
#include "rviz_common/yaml_config_reader.hpp"

namespace rviz_mcp_server
{

namespace
{

constexpr int kDefaultPort = 8931;
// The newest calls are kept; a long session does not grow the table without bound.
constexpr int kMaxCallRows = 500;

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

/// The parts of RViz's window that know which file is open, which it keeps to
/// its subclasses. Reached through pointers to members, so that RViz itself
/// needs no change and this works with any rviz_common that has them; one that
/// renames them fails to compile here. Never constructed.
struct FrameFile : rviz_common::VisualizationFrame
{
  static std::string current(const rviz_common::VisualizationFrame & frame)
  {
    return frame.*(&FrameFile::display_config_file_);
  }

  /// Open `path` as the window's File > Open does - its name, the recent files,
  /// and not counted as a change - but for the displays, tools and views alone:
  /// the menu also rebuilds the panels, and this one is serving the request.
  static bool load(
    rviz_common::VisualizationFrame & frame, rviz_common::VisualizationManager & manager,
    const std::string & path, std::string * error)
  {
    rviz_common::Config config;
    rviz_common::YamlConfigReader reader;
    reader.readFile(config, QString::fromStdString(path));
    if (reader.error()) {
      *error = reader.errorMessage().toStdString();
      return false;
    }
    // While this is set, what the displays report as they settle does not mark
    // the window modified; the window's own timer clears it.
    frame.*(&FrameFile::loading_) = true;
    bool loaded = true;
    try {
      manager.load(config.mapGetChild("Visualization Manager"));
    } catch (const std::exception & problem) {
      *error = problem.what();
      loaded = false;
    }
    if (loaded) {
      // Cleared before the name is set, as File > Open does: the title is made
      // with whatever the flag says at that moment.
      frame.setWindowModified(false);
      (frame.*(&FrameFile::markRecentConfig))(path);
      (frame.*(&FrameFile::setDisplayConfigFile))(path);
      frame.*(&FrameFile::last_config_dir_) =
        QFileInfo(QString::fromStdString(path)).absolutePath().toStdString();
    }
    (frame.*(&FrameFile::post_load_timer_))->start(1000);
    return loaded;
  }
};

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

  calls_ = new QTableWidget(0, 6);
  calls_->setHorizontalHeaderLabels({"Time", "Client", "Call", "Arguments", "Result", "ms"});
  calls_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  calls_->setSelectionBehavior(QAbstractItemView::SelectRows);
  calls_->verticalHeader()->hide();
  calls_->horizontalHeader()->setStretchLastSection(false);
  calls_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
  layout->addWidget(calls_, 1);

  connect(toggle_, &QPushButton::toggled, this, &McpPanel::toggleServer);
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
      QObject::connect(
        box, &QDialog::finished, this, [box, allow, answer] {
          answer(box->clickedButton() == allow);
          box->deleteLater();
        });
      box->open();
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
    application.files.current = [frame] {return FrameFile::current(*frame);};
    // The whole window's configuration, panels and geometry too, as Save does.
    application.files.save = [frame](const std::string & path, std::string * error) {
        if (frame->saveDisplayConfig(QString::fromStdString(path))) {
          return true;
        }
        *error = frame->getErrorMessage().toStdString();
        return false;
      };
    application.files.load = [frame, manager](const std::string & path, std::string * error) {
        return FrameFile::load(*frame, *manager, path, error);
      };
    application.files.load_note =
      "The window takes that file's name, so saving in RViz afterwards writes into it, with "
      "the panels and window layout as they are now; the ones in the file are not applied.";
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
    host_->stop();
    host_.reset();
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
