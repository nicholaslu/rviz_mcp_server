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

#ifndef MANIFEST_TYPES_HPP_
#define MANIFEST_TYPES_HPP_

#include <map>
#include <string>
#include <vector>

namespace rviz_mcp_server
{

/// The message types each display class of a plugin description file says it
/// shows, by class id. rviz_common reads these files itself for Add Display's
/// "By topic" tab, in a factory whose header it keeps to itself.
std::map<std::string, std::vector<std::string>> manifestMessageTypes(const std::string & path);

/// "pkg/Type", as some descriptions still write it, as "pkg/msg/Type".
std::string fullTypeName(const std::string & type);

}  // namespace rviz_mcp_server

#endif  // MANIFEST_TYPES_HPP_
