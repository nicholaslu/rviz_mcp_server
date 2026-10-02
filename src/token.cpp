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

#include "rviz_mcp_server/token.hpp"

#include <cstdint>
#include <random>
#include <string>

namespace rviz_mcp_server
{

std::string randomToken()
{
  // std::random_device reads the operating system's generator (arc4random or
  // /dev/urandom here), which is what a token that stands between the network
  // and RViz needs; no Qt, so the same code serves a build without it.
  static const char digits[] = "0123456789abcdef";
  std::random_device device;
  std::string token;
  for (int i = 0; i < 4; ++i) {
    uint32_t word = device();
    for (int shift = 28; shift >= 0; shift -= 4) {
      token.push_back(digits[(word >> shift) & 0xF]);
    }
  }
  return token;
}

}  // namespace rviz_mcp_server
