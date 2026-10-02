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

#include "rviz_mcp_server/network_address.hpp"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include <string>

namespace rviz_mcp_server
{

namespace
{

bool startsWith(const std::string & text, const char * prefix)
{
  return text.rfind(prefix, 0) == 0;
}

/// Ethernet and Wi-Fi, by the names the systems give them.
bool isPreferred(const std::string & name)
{
  return startsWith(name, "en") || startsWith(name, "eth") || startsWith(name, "wl");
}

/// Interfaces that carry no one else's traffic to this computer: tunnels,
/// bridges to virtual machines, Apple's peer-to-peer links.
bool isInternal(const std::string & name)
{
  for (const char * prefix : {"lo", "utun", "bridge", "awdl", "llw", "ap", "gif", "stf",
      "docker", "veth", "virbr", "vmnet", "tun", "tap"})
  {
    if (startsWith(name, prefix)) {
      return true;
    }
  }
  return false;
}

}  // namespace

std::string localNetworkAddress()
{
  struct ifaddrs * list = nullptr;
  if (getifaddrs(&list) != 0) {
    return "";
  }
  std::string preferred;
  std::string other;
  for (const struct ifaddrs * entry = list; entry; entry = entry->ifa_next) {
    if (!entry->ifa_addr || entry->ifa_addr->sa_family != AF_INET) {
      continue;
    }
    if (!(entry->ifa_flags & IFF_UP) || (entry->ifa_flags & IFF_LOOPBACK)) {
      continue;
    }
    const std::string name = entry->ifa_name ? entry->ifa_name : "";
    if (isInternal(name)) {
      continue;
    }
    const auto * address = reinterpret_cast<const struct sockaddr_in *>(entry->ifa_addr);
    const uint32_t host = ntohl(address->sin_addr.s_addr);
    if ((host >> 16) == 0xA9FE) {
      continue;  // 169.254.x.x: link-local, an address no router gave it
    }
    char text[INET_ADDRSTRLEN] = {0};
    if (!inet_ntop(AF_INET, &address->sin_addr, text, sizeof(text))) {
      continue;
    }
    if (isPreferred(name)) {
      if (preferred.empty()) {
        preferred = text;
      }
    } else if (other.empty()) {
      other = text;
    }
  }
  freeifaddrs(list);
  return preferred.empty() ? other : preferred;
}

}  // namespace rviz_mcp_server
