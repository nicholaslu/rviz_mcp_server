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

#ifndef RVIZ_MCP_SERVER__BASE64_HPP_
#define RVIZ_MCP_SERVER__BASE64_HPP_

#include <optional>
#include <string>

namespace rviz_mcp_server
{

/// Standard base64 with padding, as the protocol carries image data.
std::string base64Encode(const std::string & bytes);

/// The bytes `text` encodes, or nothing if it holds a character that is not
/// base64. Padding is optional on input.
std::optional<std::string> base64Decode(const std::string & text);

}  // namespace rviz_mcp_server

#endif  // RVIZ_MCP_SERVER__BASE64_HPP_
