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

#include <gtest/gtest.h>

#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "manifest_types.hpp"

namespace rviz_mcp_server
{
namespace
{

TEST(ManifestTypesTest, ReadsTheTypesOfDisplaysOnly)
{
  char name[] = "/tmp/rviz_mcp_manifest_XXXXXX";
  ASSERT_GE(mkstemp(name), 0);
  std::ofstream(name) <<
    "<class_libraries><library path='x'>"
    "<class name='a/TF' type='a::TF' base_class_type='rviz_common::Display'>"
    "<message_type>tf2_msgs/msg/TFMessage</message_type></class>"
    "<class name='a/TF' type='a::Transformer' base_class_type='rviz_common::Transformer'/>"
    "<class type='a::Scan' base_class_type='rviz_common::Display'>"
    "<message_type>sensor_msgs/LaserScan</message_type></class>"
    "</library><library path='y'>"
    "<class name='b/Grid' type='b::Grid'/>"
    "</library></class_libraries>";
  auto types = manifestMessageTypes(name);
  std::remove(name);
  EXPECT_EQ(std::vector<std::string>{"tf2_msgs/msg/TFMessage"}, types["a/TF"]);
  EXPECT_EQ(std::vector<std::string>{"sensor_msgs/msg/LaserScan"}, types["a::Scan"]);
  EXPECT_EQ(1u, types.count("b/Grid"));
  EXPECT_TRUE(types["b/Grid"].empty());
  EXPECT_TRUE(manifestMessageTypes("/nonexistent.xml").empty());
}

}  // namespace
}  // namespace rviz_mcp_server
