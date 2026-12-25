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

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "rviz_mcp_server/operate.hpp"

#include "editing_common.hpp"  // NOLINT(build/include_subdir): private, beside this file
#include "one_line.hpp"  // NOLINT(build/include_subdir): private, beside this file

namespace rviz_mcp_server
{

namespace
{

using std::chrono::milliseconds;

constexpr size_t kMostSteps = 10;
constexpr size_t kLongestName = 80;
// Of a text to be typed in, which the person is shown whole.
constexpr size_t kLongestText = 2000;

// A control is worked just after it is told to be, so it is looked at later.
constexpr milliseconds kAfterControl{120};
// Some controls are greyed out until what an earlier step began is over.
constexpr milliseconds kEnablePoll{100};
constexpr int kEnablePolls = 30;
// A drag in parts, as a hand's: some nodes keep only the last message of a
// burst, and would miss where the marker was put.
constexpr int kDragParts = 5;
constexpr milliseconds kDragPart{50};
constexpr milliseconds kHold{200};
// MoveIt puts a marker back from where the arm cannot reach within a second.
constexpr milliseconds kSettle{1300};
constexpr milliseconds kButtonHeld{100};
// How long the panels have to show what the last step did.
constexpr milliseconds kWatch{800};

constexpr double kThere = 1e-3;     // metres
constexpr double kTurned = 1e-2;    // radians

enum class Action {press, set, move, click, menu};

struct Step
{
  Action action = Action::press;
  Control control;  // as it was when the plan was made
  Json value;
  MarkerInfo marker;
  std::string marker_control;
  MarkerPose target;
  std::vector<std::string> item;

  bool onControl() const {return action == Action::press || action == Action::set;}
};

/// Text from a panel or a node, made fit to put before the person: one line,
/// and not so long as to push the rest out of sight.
std::string shown(const std::string & text)
{
  std::string line = onOneLine(text);
  if (line.size() > kLongestName) {
    size_t end = kLongestName;
    while (end > 0 && (static_cast<unsigned char>(line[end]) & 0xc0) == 0x80) {
      --end;  // not in the middle of a character
    }
    line = line.substr(0, end) + "...";
  }
  return line;
}

std::string inQuotes(const std::string & text) {return "\"" + shown(text) + "\"";}

std::string shownValue(const Json & value)
{
  return value.is_string() ? inQuotes(value.get<std::string>()) :
         value.is_null() ? "nothing" :
         value.is_boolean() ? (value.get<bool>() ? "on" : "off") : value.dump();
}

size_t letters(const std::string & text)
{
  return static_cast<size_t>(std::count_if(text.begin(), text.end(), [](char c) {
           return (static_cast<unsigned char>(c) & 0xc0) != 0x80;
    }));
}

std::string place(const MarkerPose & pose)
{
  std::array<double, 3> at = pose.position;
  for (double & each : at) {
    each = std::round(each * 1000.0) / 1000.0 + 0.0;  // not "-0.000"
  }
  char text[96];
  std::snprintf(text, sizeof(text), "(%.3f, %.3f, %.3f)", at[0], at[1], at[2]);
  return text;
}

std::string pathOf(const std::vector<std::string> & item)
{
  std::string path;
  for (const auto & each : item) {
    path += (path.empty() ? "" : " > ") + shown(each);
  }
  return path;
}

/// What a step does. `whole` is for the question: nobody can agree to a text of
/// which they see only the beginning.
std::string describe(const Step & step, bool whole = false)
{
  if (step.onControl()) {
    const auto & control = step.control;
    std::string name = control.kind + " " + inQuotes(control.name);
    if (!control.which.empty()) {
      name += " (" + control.which + ")";
    }
    if (control.guessed) {
      name += " (named after what is beside it)";
    }
    const std::string where = shown(control.window) + ": ";
    return step.action == Action::press ? where + "press " + name :
           where + "set " + name + ": " + shownValue(control.value) + " \u2192 " +
           (whole && step.value.is_string() ?
           "\"" + onOneLine(step.value.get<std::string>()) + "\"" : shownValue(step.value));
  }
  const std::string name = "marker " + inQuotes(step.marker.name);
  if (step.action == Action::click) {
    return "Click " + inQuotes(step.marker_control) + " of " + name;
  }
  if (step.action == Action::menu) {
    return "Choose \"" + pathOf(step.item) + "\" in the menu of " + name;
  }
  std::string text = "Drag " + name + ": " + place(step.marker.pose) + " \u2192 " +
    place(step.target) + " in " + shown(step.marker.frame);
  const double turned = angleBetween(step.marker.pose, step.target) * 180.0 / 3.14159265358979;
  if (turned > 0.5) {
    text += ", turned by " + std::to_string(std::lround(turned)) + "\u00b0";
  }
  return text;
}

std::optional<std::vector<double>> numbers(const Json & value, size_t count)
{
  if (!value.is_array() || value.size() != count) {
    return std::nullopt;
  }
  std::vector<double> all;
  for (const auto & each : value) {
    if (!each.is_number() || !std::isfinite(each.get<double>()) ||
      std::fabs(each.get<double>()) > 1e6)
    {
      return std::nullopt;
    }
    all.push_back(each.get<double>());
  }
  return all;
}

bool hasItem(const std::vector<MarkerMenuItem> & menu, const std::vector<std::string> & path)
{
  const std::vector<MarkerMenuItem> * items = &menu;
  const MarkerMenuItem * found = nullptr;
  for (const auto & title : path) {
    found = nullptr;
    for (const auto & item : *items) {
      if (item.title == title) {
        if (found) {
          return false;
        }
        found = &item;
      }
    }
    if (!found) {
      return false;
    }
    items = &found->children;
  }
  return found && found->children.empty();
}

/// Makes steps out of a call's arguments, refusing what could not be done.
class Planner
{
public:
  Planner(Controls * controls, Markers * markers)
  : controls_(controls), markers_(markers) {}

  std::optional<ToolResult> plan(const Json & arguments, std::vector<Step> * steps)
  {
    if (!arguments.contains("steps") || !arguments["steps"].is_array() ||
      arguments["steps"].empty())
    {
      return ToolResult::error("Give the 'steps' to take, in order.");
    }
    if (arguments["steps"].size() > kMostSteps) {
      return ToolResult::error(
        "That is more than " + std::to_string(kMostSteps) + " steps, too many for the person at "
        "RViz to look over. Do it in parts.");
    }
    for (const auto & given : arguments["steps"]) {
      Step step;
      const std::string why = read(given, *steps, &step);
      if (!why.empty()) {
        return ToolResult::error(
          "Step " + std::to_string(steps->size() + 1) + ": " + why +
          " Nothing was done.");
      }
      steps->push_back(std::move(step));
    }
    const auto & first = steps->front();
    const std::string why = blocked(first);
    if (!why.empty()) {
      return ToolResult::error("Step 1: " + why + " Nothing was done.");
    }
    if (first.onControl() && !first.control.enabled) {
      return ToolResult::error(
        "Step 1: " + inQuotes(first.control.name) + " is greyed out. Nothing was done.");
    }
    return std::nullopt;
  }

  /// Why an open dialog keeps a person, and so this, from a step; or empty.
  std::string blocked(const Step & step) const
  {
    const std::string dialog = controls_ ? controls_->openDialog() : "";
    if (dialog.empty() || (step.onControl() && step.control.window == kDialogWindow)) {
      return "";
    }
    return dialog + " is open and has to be answered first; read_controls shows it as the "
           "window '" + kDialogWindow + "'.";
  }

private:
  /// `earlier` are the steps before this one, which starts from where they end.
  std::string read(const Json & given, const std::vector<Step> & earlier, Step * step)
  {
    if (!given.is_object()) {
      return "it is not an object.";
    }
    const std::string action = detail::stringArgument(given, "action").value_or("");
    if (action == "press" || action == "set") {
      return controls_ ? readControl(given, action, earlier, step) :
             "there are no panels to work here, only markers.";
    }
    if (action == "move" || action == "click" || action == "menu") {
      return readMarker(given, action, earlier, step);
    }
    return std::string("'action' is ") + (controls_ ? "press or set for a control, and " : "") +
           "move, click or menu for a marker.";
  }

  std::string readControl(
    const Json & given, const std::string & action, const std::vector<Step> & earlier, Step * step)
  {
    if (!given.contains("control") || !given["control"].is_number_integer()) {
      return "'control' has to be an id from read_controls.";
    }
    const auto name = detail::stringArgument(given, "name");
    if (!name) {
      return "give the control's 'name' too, as read_controls has it.";
    }
    const auto found = controls_->find(given["control"].get<int>());
    if (!found) {
      return "no control with the id " + given["control"].dump() + " is shown now. Read the "
             "window again, and with 'tab' if it is on another tab.";
    }
    if (found->name != *name) {
      return "the control " + given["control"].dump() + " is " + inQuotes(found->name) + ", not " +
             inQuotes(*name) + ".";
    }
    step->control = *found;
    for (const auto & before : earlier) {
      if (before.action == Action::set && before.control.id == found->id) {
        step->control.value = before.value;
      }
    }
    std::string why;
    if (action == "press") {
      step->action = Action::press;
      why = controls_->whyNotPress(found->id);
    } else {
      step->action = Action::set;
      if (!given.contains("value")) {
        return "give the 'value' to set.";
      }
      step->value = given["value"];
      if (step->value.is_string() && letters(step->value.get<std::string>()) > kLongestText) {
        return "the text for " + inQuotes(found->name) + " is longer than " +
               std::to_string(kLongestText) + " characters.";
      }
      why = controls_->whyNotSet(found->id, step->value);
    }
    return why.empty() ? "" : inQuotes(found->name) + ": " + why + ".";
  }

  std::string readMarker(
    const Json & given, const std::string & action, const std::vector<Step> & earlier, Step * step)
  {
    const auto name = detail::stringArgument(given, "marker");
    if (!name) {
      return "give the 'marker', as list_interactive_markers names it.";
    }
    const auto display = detail::stringArgument(given, "display");
    std::vector<MarkerInfo> found;
    for (auto & each : markers_->list()) {
      if (each.name == *name && (!display || each.display == *display)) {
        found.push_back(std::move(each));
      }
    }
    if (found.empty()) {
      return "there is no interactive marker " + inQuotes(*name) + ".";
    }
    if (found.size() > 1) {
      return std::to_string(found.size()) + " markers are named " + inQuotes(*name) +
             "; say of which 'display'.";
    }
    step->marker = std::move(found.front());
    for (const auto & before : earlier) {
      if (before.action == Action::move && before.marker.name == step->marker.name &&
        before.marker.display == step->marker.display)
      {
        // Its controls' axes may have turned with it; whyNotMove() allows for
        // that with any marker that can be turned.
        step->marker.pose = before.target;
      }
    }
    if (action == "menu") {
      return readMenu(given, step);
    }
    return action == "click" ? readClick(given, step) : readMove(given, step);
  }

  std::string readMenu(const Json & given, Step * step)
  {
    step->action = Action::menu;
    if (given.contains("item") && given["item"].is_array()) {
      for (const auto & each : given["item"]) {
        if (each.is_string()) {
          step->item.push_back(each.get<std::string>());
        }
      }
    }
    if (!hasItem(step->marker.menu, step->item)) {
      return "'item' has to be the titles that lead to one item of the menu, as "
             "list_interactive_markers gives them.";
    }
    return "";
  }

  std::string readClick(const Json & given, Step * step)
  {
    step->action = Action::click;
    const auto wanted = detail::stringArgument(given, "control");
    std::vector<std::string> buttons;
    for (const auto & control : step->marker.controls) {
      if (control.mode == "button" && (!wanted || control.name == *wanted)) {
        buttons.push_back(control.name);
      }
    }
    if (buttons.size() != 1) {
      return buttons.empty() ? "the marker has no such button to click." :
             "say in 'control' which button to click.";
    }
    step->marker_control = buttons.front();
    return "";
  }

  std::string readMove(const Json & given, Step * step)
  {
    step->action = Action::move;
    step->target = step->marker.pose;
    const std::string frame =
      detail::stringArgument(given, "frame").value_or(step->marker.frame);
    std::string why;
    // What is not given stays as it is, which is known in the marker's frame.
    if (!markers_->transform(step->marker.frame, frame, &step->target, &why)) {
      return why + ".";
    }
    if (!given.contains("position") && !given.contains("orientation")) {
      return "give the 'position' to move it to, the 'orientation', or both.";
    }
    if (given.contains("position")) {
      const auto position = numbers(given["position"], 3);
      if (!position) {
        return "'position' is [x, y, z] in metres.";
      }
      std::copy(position->begin(), position->end(), step->target.position.begin());
    }
    if (given.contains("orientation")) {
      const auto turn = numbers(given["orientation"], 4);
      double size = 0.0;
      for (const double each : turn.value_or(std::vector<double>())) {
        size += each * each;
      }
      size = std::sqrt(size);
      if (!turn || std::fabs(size - 1.0) > 0.01) {
        return "'orientation' is a unit quaternion, [x, y, z, w].";
      }
      for (size_t i = 0; i < 4; ++i) {
        step->target.orientation[i] = (*turn)[i] / size;
      }
    }
    if (!markers_->transform(frame, step->marker.frame, &step->target, &why)) {
      return why + ".";
    }
    why = whyNotMove(step->marker, step->target);
    if (!why.empty()) {
      return "the marker cannot be dragged there: " + why + ".";
    }
    // The control a hand would use: the freest of those that move it.
    int best = -1;
    for (const auto & control : step->marker.controls) {
      const int rank = control.mode == "move_rotate_3d" ? 3 :
        control.mode == "move_3d" || control.mode == "rotate_3d" ? 2 :
        control.mode == "button" || control.mode == "menu" || control.mode == "none" ? -1 : 1;
      if (rank > best) {
        best = rank;
        step->marker_control = control.name;
      }
    }
    return "";
  }

  Controls * controls_;
  Markers * markers_;
};

/// Whether what the person was asked about is still so.
std::string changedSince(const std::vector<Step> & asked, const std::vector<Step> & now)
{
  for (size_t i = 0; i < asked.size() && i < now.size(); ++i) {
    const auto & before = asked[i];
    const auto & after = now[i];
    if (before.onControl() &&
      (before.control.window != after.control.window ||
      before.control.kind != after.control.kind || before.control.which != after.control.which))
    {
      return inQuotes(before.control.name) + " is not what it was";
    }
    if (before.action == Action::set && before.control.value != after.control.value) {
      return inQuotes(before.control.name) + " went from " + shownValue(before.control.value) +
             " to " + shownValue(after.control.value);
    }
    if (!before.onControl() && before.marker.frame != after.marker.frame) {
      return "the marker " + inQuotes(before.marker.name) + " is in another frame";
    }
  }
  return "";
}

/// A call's steps on their way. Every part of it runs on RViz's thread, with
/// RViz running in between, so nothing is taken to be as it was before.
class Run : public std::enable_shared_from_this<Run>
{
public:
  Run(Controls * controls, Markers * markers, std::vector<Step> steps)
  : controls_(controls), markers_(markers), planner_(controls, markers), steps_(std::move(steps))
  {
    for (const auto & step : steps_) {
      if (step.action == Action::set) {
        expected_.emplace(step.control.id, step.control.value);
      }
      if (step.onControl() && !before_.count(step.control.window)) {
        std::string why;
        if (auto contents = controls_->read(step.control.window, "", &why)) {
          before_.emplace(step.control.window, std::move(*contents));
        }
      }
    }
    dialog_ = openDialog();
  }

  ToolResult begin()
  {
    if (at_ == steps_.size()) {
      // A drag has had its time to show already.
      return steps_.back().action == Action::move ? finish("") :
             later(kWatch, &Run::finished);
    }
    const Step & step = steps_[at_];
    const std::string why = planner_.blocked(step);
    if (!why.empty()) {
      return finish(why);
    }
    if (step.onControl()) {
      return workControl();
    }
    return workMarker();
  }

private:
  using Part = ToolResult (Run::*)();

  /// Go on with `part` after a pause; or, if the rest is not wanted, end.
  ToolResult later(milliseconds pause, Part part)
  {
    ToolResult more;
    more.pause = pause;
    more.next = [self = shared_from_this(), part](const std::string & stop) {
        if (stop.empty()) {
          try {
            return (self.get()->*part)();
          } catch (...) {
            self->markers_->release();  // whatever went wrong, not held any more
            throw;
          }
        }
        return self->finish(stop);
      };
    return more;
  }

  ToolResult finished() {return finish("");}

  std::string openDialog() const {return controls_ ? controls_->openDialog() : "";}

  ToolResult workControl()
  {
    const Step & step = steps_[at_];
    const auto now = controls_->find(step.control.id);
    const std::string name = inQuotes(step.control.name);
    if (!now) {
      return finish(name + " is not shown any more.");
    }
    if (now->name != step.control.name || now->window != step.control.window ||
      now->kind != step.control.kind)
    {
      return finish(name + " has become " + now->kind + " " + inQuotes(now->name) + ".");
    }
    if (!now->enabled) {
      if (at_ > 0 && ++polls_ <= kEnablePolls) {
        return later(kEnablePoll, &Run::workControl);
      }
      return finish(name + " is greyed out.");
    }
    polls_ = 0;
    if (step.action == Action::press) {
      const std::string why = controls_->whyNotPress(now->id);
      if (!why.empty()) {
        return finish(name + ": " + why + ".");
      }
      begun_ = true;
      controls_->press(now->id);
    } else {
      const Json & expected = expected_[now->id];
      if (now->value != expected) {
        return finish(
          name + " is " + shownValue(now->value) + ", and no longer " + shownValue(expected) + ".");
      }
      const std::string why = controls_->whyNotSet(now->id, step.value);
      if (!why.empty()) {
        return finish(name + ": " + why + ".");
      }
      steps_[at_].control.value = now->value;  // for what is said of the step
      begun_ = true;
      controls_->set(now->id, step.value);
    }
    return later(kAfterControl, &Run::controlWorked);
  }

  ToolResult controlWorked()
  {
    const Step & step = steps_[at_];
    const auto now = controls_->find(step.control.id);
    Json entry{{"did", describe(step)}};
    std::string why;
    if (now && !now->value.is_null()) {
      expected_[now->id] = now->value;
      entry["value"] = now->value;
      if (step.action == Action::set && !same(now->value, step.value) &&
        !(now->kind == "list" && isFirstColumn(step.value, now->value)))
      {
        why = inQuotes(step.control.name) + " holds " + shownValue(now->value) + ", not the " +
          shownValue(step.value) + " it was given.";
      }
    }
    return stepped(std::move(entry), why);
  }

  /// Whether a control holds what it was given; long text is read cut short.
  static bool same(const Json & holds, const Json & given)
  {
    if (holds.is_number() && given.is_number()) {
      return std::fabs(holds.get<double>() - given.get<double>()) < 1e-9;
    }
    if (holds.is_string() && given.is_string()) {
      const auto held = holds.get<std::string>();
      const auto wanted = given.get<std::string>();
      const bool cut = held.size() > 3 && held.compare(held.size() - 3, 3, "...") == 0 &&
        wanted.size() > held.size() - 3;
      return held == wanted || (cut && wanted.compare(0, held.size() - 3, held, 0,
             held.size() - 3) == 0);
    }
    return holds == given;
  }

  /// Whether a row was named by its first column alone, as set allows.
  static bool isFirstColumn(const Json & given, const Json & row)
  {
    return given.is_string() && row.is_string() &&
           row.get<std::string>().rfind(given.get<std::string>() + " | ", 0) == 0;
  }

  std::optional<MarkerInfo> markerNow() const
  {
    const auto & wanted = steps_[at_].marker;
    for (auto & each : markers_->list()) {
      if (each.name == wanted.name && each.display == wanted.display &&
        each.frame == wanted.frame)
      {
        return std::move(each);
      }
    }
    return std::nullopt;
  }

  ToolResult gone()
  {
    return finish("the marker " + inQuotes(steps_[at_].marker.name) + " is not there any more.");
  }

  ToolResult workMarker()
  {
    const Step & step = steps_[at_];
    const auto now = markerNow();
    if (!now) {
      return gone();
    }
    if (step.action == Action::menu) {
      if (!hasItem(now->menu, step.item) || !markers_->choose(*now, step.item)) {
        return finish("\"" + pathOf(step.item) + "\" is not in the marker's menu any more.");
      }
      begun_ = true;
      return later(kAfterControl, &Run::markerWorked);
    }
    if (step.action == Action::move) {
      // It, or its controls, may have moved since.
      const std::string why = whyNotMove(*now, step.target);
      if (!why.empty()) {
        return finish("the marker cannot be dragged there now: " + why + ".");
      }
      from_ = now->pose;
      steps_[at_].marker.pose = now->pose;  // for what is said of the step
    }
    if (!markers_->grab(*now, step.marker_control)) {
      return gone();
    }
    begun_ = true;
    parts_ = 0;
    return later(
      kButtonHeld, step.action == Action::move ? &Run::dragOn : &Run::clickIt);
  }

  ToolResult clickIt()
  {
    if (!markers_->click()) {
      return gone();
    }
    // Letting go sends more, and a node that keeps only the last message would
    // not see the click.
    return later(kButtonHeld, &Run::clicked);
  }

  ToolResult clicked()
  {
    markers_->release();
    return later(kAfterControl, &Run::markerWorked);
  }

  ToolResult dragOn()
  {
    ++parts_;
    const double along = static_cast<double>(parts_) / kDragParts;
    if (!markers_->drag(poseBetween(from_, steps_[at_].target, along))) {
      return gone();
    }
    return parts_ < kDragParts ? later(kDragPart, &Run::dragOn) : later(kHold, &Run::letGo);
  }

  ToolResult letGo()
  {
    markers_->release();
    return later(kSettle, &Run::dragged);
  }

  ToolResult dragged()
  {
    const auto now = markerNow();
    if (!now) {
      return gone();
    }
    const auto & target = steps_[at_].target;
    std::string why;
    if (distanceBetween(now->pose, target) > kThere || angleBetween(now->pose, target) > kTurned) {
      why = "The marker did not stay where it was put; it is at " + place(now->pose) + " in " +
        shown(now->frame) + ". What serves it may not allow it there: with a robot arm, it may "
        "be out of reach.";
    }
    Json entry{{"did", describe(steps_[at_])}};
    entry["now"] = poseJson(now->pose);
    return stepped(std::move(entry), why);
  }

  ToolResult markerWorked()
  {
    return stepped(Json{{"did", describe(steps_[at_])}}, "");
  }

  /// A step was taken. `why` says what about it did not come out as asked.
  ToolResult stepped(Json entry, const std::string & why)
  {
    const bool by_control = steps_[at_].onControl();
    begun_ = false;
    ++at_;
    const std::string dialog = openDialog();
    const bool opened = !dialog.empty() && dialog != dialog_;
    dialog_ = dialog;
    if (opened) {
      entry["opened"] = dialog;
      if (by_control) {
        controls_->allowDialog();
      }
    }
    done_.push_back(std::move(entry));
    if (!why.empty()) {
      return finish(why, true);
    }
    if (opened && at_ < steps_.size() && steps_[at_].control.window != kDialogWindow) {
      return finish(dialog + " opened, and the rest was not planned with that.", true);
    }
    return begin();
  }

  /// End the call: `why` is empty if it all went as asked, and `after` says
  /// that it is about the last step taken.
  ToolResult finish(const std::string & why, bool after = false)
  {
    markers_->release();
    const bool any = begun_ || !done_.empty();
    if (!why.empty() && !any) {
      return ToolResult::error("Step 1: " + why + " Nothing was done.");
    }
    Json result{{"steps_done", done_.size()}, {"steps", std::move(done_)}};
    if (!why.empty()) {
      result["stopped"] =
        (begun_ ? "In the middle of step " + std::to_string(at_ + 1) :
        after ? "After step " + std::to_string(at_) :
        "Before step " + std::to_string(at_ + 1)) + ": " + why;
      if (!begun_ && at_ < steps_.size()) {
        result["not_done"] = steps_.size() - at_;
      }
    }
    Json changed = Json::array();
    for (const auto & each : before_) {
      changes(each.first, each.second, &changed);
    }
    if (!changed.empty()) {
      result["changed"] = std::move(changed);
    }
    const std::string dialog = openDialog();
    if (!dialog.empty()) {
      result["dialog"] = dialog + " is open; read_controls shows it as the window '" +
        std::string(kDialogWindow) + "'.";
    }
    if (why.empty()) {
      result["note"] =
        "The controls were worked. Whether that had the effect wanted, on a robot above all, is "
        "for the panel's text or for what is seen to tell.";
    }
    ToolResult ended = ToolResult::json(result);
    ended.is_error = !why.empty();
    ended.partly = !why.empty();
    return ended;
  }

  /// What a window shows that it did not before.
  void changes(const std::string & window, const WindowContents & before, Json * changed)
  {
    std::string why;
    const auto after = controls_->read(window, "", &why);
    if (!after) {
      if (window != kDialogWindow) {
        changed->push_back(Json{{"window", window}, {"closed", true}});
      }
      return;
    }
    Json entry{{"window", window}};
    for (const auto & text : after->text) {
      if (std::find(before.text.begin(), before.text.end(), text) == before.text.end()) {
        entry["text"].push_back(text);
      }
    }
    for (const auto & control : after->controls) {
      const auto old = std::find_if(
        before.controls.begin(), before.controls.end(),
        [&](const Control & each) {return each.id == control.id;});
      if (old != before.controls.end() && old->value == control.value &&
        old->enabled == control.enabled && old->name == control.name)
      {
        continue;
      }
      Json now{{"id", control.id}, {"kind", control.kind}, {"name", control.name},
        {"enabled", control.enabled}};
      if (!control.value.is_null()) {
        now["value"] = control.value;
      }
      entry["controls"].push_back(std::move(now));
    }
    if (entry.size() > 1) {
      changed->push_back(std::move(entry));
    }
  }

  Controls * controls_;
  Markers * markers_;
  Planner planner_;
  std::vector<Step> steps_;
  size_t at_ = 0;
  bool begun_ = false;  // the step at `at_` has done something, but is not over
  Json done_ = Json::array();
  std::map<int, Json> expected_;  // what controls to be set hold, as far as is known
  std::map<std::string, WindowContents> before_;
  std::string dialog_;
  int polls_ = 0;
  MarkerPose from_;
  int parts_ = 0;
};

/// What may be more than it seems, and has to be said so.
bool mayRunAnything(const std::vector<Step> & steps)
{
  return std::any_of(
    steps.begin(), steps.end(), [](const Step & step) {
      return step.action == Action::press || step.action == Action::menu ||
             step.action == Action::click ||
             (step.action == Action::set && step.control.kind == "toggle");  // a button too
    });
}

std::string question(const std::vector<Step> & steps)
{
  // First what must not be missed, as a long list may have to be scrolled.
  std::string message;
  if (mayRunAnything(steps)) {
    message += "RViz cannot tell what a button or a menu item does. It may also run a program on "
      "this computer.\n\n";
  }
  if (steps.size() > 1) {
    message += std::to_string(steps.size()) + " steps:\n";
  }
  for (size_t i = 0; i < steps.size(); ++i) {
    message += (steps.size() > 1 ? std::to_string(i + 1) + ". " : "") + describe(steps[i],
          true) + "\n";
  }
  message.pop_back();
  return message;
}

Json schema(bool with_controls)
{
  const Json text{{"type", "string"}};
  Json step{
    {"action", Json{{"type", "string"}, {"enum", with_controls ?
          Json::array({"press", "set", "move", "click", "menu"}) :
          Json::array({"move", "click", "menu"})}}},
    {"marker", Json{{"type", "string"},
        {"description", "For move, click and menu: from list_interactive_markers."}}},
    {"display", Json{{"type", "string"},
        {"description", "The marker's, where several have its name."}}},
    {"position", Json{{"type", "array"}, {"items", Json{{"type", "number"}}},
        {"description", "For move: [x, y, z] in metres; stays if left out."}}},
    {"orientation", Json{{"type", "array"}, {"items", Json{{"type", "number"}}},
        {"description", "For move: [x, y, z, w]; stays if left out."}}},
    {"frame", Json{{"type", "string"}, {"description", "Of the pose; else the marker's."}}},
    {"item", Json{{"type", "array"}, {"items", text},
        {"description", "For menu: the titles that lead to the item."}}},
  };
  if (with_controls) {
    step["control"] = Json{{"type", Json::array({"integer", "string"})},
      {"description", "For press and set: an id from read_controls. For click: the name of a "
        "marker's button."}};
    step["name"] = Json{{"type", "string"},
      {"description", "For press and set: the control's name, to be sure it is that one."}};
    step["value"] = Json{{"description",
      "For set: what the control is to hold; true or false for a checkbox, radio or toggle; "
      "for a choice or a list, the option's text."}};
  } else {
    step["control"] = Json{{"type", "string"},
      {"description", "For click: the name of a marker's button."}};
  }
  return detail::objectSchema(
    Json{{"steps", Json{{"type", "array"}, {"minItems", 1}, {"maxItems", kMostSteps},
        {"items", detail::objectSchema(std::move(step), {"action"})}}}}, {"steps"});
}

}  // namespace

void registerOperateTool(ToolRegistry & tools, Controls * controls, Markers & markers)
{
  Markers * m = &markers;
  Tool tool;
  tool.name = "operate";
  tool.title = controls ? "Work panels and markers" : "Work interactive markers";
  tool.description = std::string(controls ?
    "Press buttons and set controls that read_controls gives, and drag, click or choose from "
    "the menu of interactive markers" :
    "Drag, click or choose from the menu of interactive markers") +
    ", as the person's hand would. A robot may move: use it only for what the user asked for. "
    "The steps are taken in order, after one question that lists them all, and stop at the first "
    "that does not come out as asked. Gives what then changed in the panels.";
  tool.input_schema = schema(controls != nullptr);
  tool.read_only = false;
  tool.publishes = true;

  tool.confirmation = [controls, m](const Json & arguments, Confirmation & ask)
    -> std::optional<ToolResult> {
      std::vector<Step> steps;
      if (auto refusal = Planner(controls, m).plan(arguments, &steps)) {
        return refusal;
      }
      ask.title = "Let the AI do this in RViz? The robot may move.";
      ask.message = question(steps);
      ask.in_view = true;
      std::vector<int> ids;
      std::vector<std::pair<std::string, MarkerPose>> targets;
      for (const auto & step : steps) {
        if (step.onControl()) {
          ids.push_back(step.control.id);
        } else if (step.action == Action::move) {
          targets.push_back({step.marker.frame, step.target});
        }
      }
      ask.show = [controls, m, ids, targets]() {
          const auto outlined = ids.empty() ? nullptr : controls->outline(ids);
          const auto drawn = targets.empty() ? nullptr : m->showTargets(targets);
          return std::function<void()>(
            [outlined, drawn] {
              if (outlined) {
                outlined();
              }
              if (drawn) {
                drawn();
              }
            });
        };
      ask.still = [controls, m, arguments, asked = steps]() -> std::optional<ToolResult> {
          std::vector<Step> now;
          if (auto refusal = Planner(controls, m).plan(arguments, &now)) {
            return refusal;
          }
          const std::string why = changedSince(asked, now);
          if (why.empty()) {
            return std::nullopt;
          }
          ToolResult changed = ToolResult::error(
            "While the person was being asked, " + why + ", so nothing was done. Look again, and "
            "ask again if it is still wanted.");
          changed.outcome = "changed";
          return changed;
        };
      ask.note = [](ToolResult & done) {
          Json result = done.structured;
          result["confirmation"] = "allowed by the person at RViz";
          const bool is_error = done.is_error;
          done = ToolResult::json(result);
          done.is_error = is_error;
          done.partly = is_error;
          done.outcome = is_error ? "stopped part way" : "done";
        };
      ask.consequence = "Worked with nobody checking: " + describe(steps.front()) +
        (steps.size() > 1 ? " and " + std::to_string(steps.size() - 1) + " more." : ".");
      ask.unasked_outcome = "done without asking";
      ask.otherwise = "The person can do it themselves in RViz.";
      return std::nullopt;
    };

  tool.handler = [controls, m](const Json & arguments) {
      std::vector<Step> steps;
      if (auto refusal = Planner(controls, m).plan(arguments, &steps)) {
        return *refusal;
      }
      return std::make_shared<Run>(controls, m, std::move(steps))->begin();
    };
  tools.add(std::move(tool));
}

}  // namespace rviz_mcp_server
