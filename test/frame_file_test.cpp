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

#include <gtest/gtest.h>

#include <QString>  // NOLINT: cpplint cannot handle the include order here

#include "frame_file.hpp"  // NOLINT(build/include_subdir): private to the package
#include "rviz_common/yaml_config_reader.hpp"

namespace rviz_mcp_server
{
namespace
{

const char kMcp[] = "rviz_mcp_server/McpPanel";

SplitPanels split(const char * yaml)
{
  rviz_common::Config config;
  rviz_common::YamlConfigReader reader;
  reader.readString(config, yaml);
  EXPECT_FALSE(reader.error());
  return splitPanels(config.mapGetChild("Panels"), kMcp);
}

QString nameAt(const rviz_common::Config & list, int i, const char * key = "Name")
{
  QString value;
  list.listChildAt(i).mapGetString(key, &value);
  return value;
}

TEST(SplitPanelsTest, TakesTheOneClassOutAndRemembersItsNameAndPlace)
{
  const auto result = split(
    "Panels:\n"
    "  - {Class: rviz_common/Displays, Name: Displays, Splitter Ratio: 0.5}\n"
    "  - {Class: rviz_mcp_server/McpPanel, Name: Agent, Port: 9}\n"
    "  - {Class: rviz_common/Views, Name: Views}\n");
  EXPECT_TRUE(result.found);
  EXPECT_EQ("Agent", result.name);
  EXPECT_EQ(1, result.index);
  ASSERT_EQ(2, result.others.listLength());
  EXPECT_EQ("Displays", nameAt(result.others, 0));
  EXPECT_EQ("0.5", nameAt(result.others, 0, "Splitter Ratio"));  // settings come with it
  EXPECT_EQ("Views", nameAt(result.others, 1));
}

TEST(SplitPanelsTest, OnlyTheFirstOfSeveralIsTheOneKept)
{
  const auto result = split(
    "Panels:\n"
    "  - {Class: rviz_mcp_server/McpPanel, Name: First}\n"
    "  - {Class: rviz_mcp_server/McpPanel, Name: Second}\n");
  EXPECT_EQ("First", result.name);
  EXPECT_EQ(0, result.others.listLength());
}

TEST(SplitPanelsTest, AFileWithoutItOrWithoutPanelsGivesAList)
{
  const auto without = split("Panels:\n  - {Class: rviz_common/Time, Name: Time}\n");
  EXPECT_FALSE(without.found);
  EXPECT_EQ(1, without.others.listLength());

  const auto none = split("Visualization Manager: {}\n");
  EXPECT_FALSE(none.found);
  EXPECT_EQ(rviz_common::Config::List, none.others.getType());
  EXPECT_EQ(0, none.others.listLength());
}

}  // namespace
}  // namespace rviz_mcp_server
