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

#ifndef RVIZ_MCP_SERVER__NETWORK_ADDRESS_HPP_
#define RVIZ_MCP_SERVER__NETWORK_ADDRESS_HPP_

#include <string>

namespace rviz_mcp_server
{

/// This computer's IPv4 address on the local network, as dotted decimal, or an
/// empty string if it has none.
///
/// What another computer types to reach it. Of the interfaces that are up it
/// takes the first with a real address - not loopback, not link-local - and
/// prefers the ones named for Ethernet and Wi-Fi (en0, eth0, wlan0) over the
/// tunnels, bridges and peer-to-peer links a Mac or a phone also has.
std::string localNetworkAddress();

}  // namespace rviz_mcp_server

#endif  // RVIZ_MCP_SERVER__NETWORK_ADDRESS_HPP_
