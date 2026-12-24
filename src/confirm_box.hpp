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

#ifndef CONFIRM_BOX_HPP_
#define CONFIRM_BOX_HPP_

#include <functional>

#include "rviz_mcp_server/tool.hpp"

class QObject;
class QWidget;

namespace rviz_mcp_server
{

/// The property this server's own dialogs carry, so that they are told apart
/// from everyone else's.
constexpr char kOwnDialog[] = "rviz_mcp_server_own";

/// Put a question to the person in a box over `window`, and return at once.
/// `answer` is called once, unless `owner` goes first; what is returned takes
/// the box away.
std::function<void()> askInBox(
  const Confirmation & question, QWidget * window, QObject * owner,
  std::function<void(bool)> answer);

}  // namespace rviz_mcp_server

#endif  // CONFIRM_BOX_HPP_
