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

#include <memory>

#include "rviz_mcp_server/controls.hpp"

#ifndef RVIZ_NO_QT_WIDGETS
#include "rviz_common/display_context.hpp"
#include "rviz_common/window_manager_interface.hpp"
#include "window_controls.hpp"  // NOLINT(build/include_subdir): private, beside this file
#endif

namespace rviz_mcp_server
{

#ifdef RVIZ_NO_QT_WIDGETS

std::unique_ptr<Controls> makeContextControls(rviz_common::DisplayContext *) {return nullptr;}

#else

std::unique_ptr<Controls> makeContextControls(rviz_common::DisplayContext * context)
{
  return std::make_unique<WindowControls>(
    [context]() -> QWidget * {
      auto * windows = context->getWindowManager();
      return windows ? windows->getParentWindow() : nullptr;
    });
}

#endif

}  // namespace rviz_mcp_server
