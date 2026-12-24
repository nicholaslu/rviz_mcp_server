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

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include <QString>  // NOLINT: cpplint cannot handle the include order here

#include "frame_file.hpp"  // NOLINT(build/include_subdir): private to the package
#include "rviz_common/yaml_config_reader.hpp"

namespace rviz_mcp_server
{
namespace
{

const char kMcp[] = "rviz_mcp_server/MCP Server";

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
    "  - {Class: rviz_mcp_server/MCP Server, Name: Agent, Port: 9}\n"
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
    "  - {Class: rviz_mcp_server/MCP Server, Name: First}\n"
    "  - {Class: rviz_mcp_server/MCP Server, Name: Second}\n");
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

TEST(SameFileTest, HoweverTheFileIsWritten)
{
  char pattern[] = "/tmp/rviz_mcp_same_XXXXXX";
  const std::string directory = mkdtemp(pattern);
  const std::string path = directory + "/a.rviz";
  std::ofstream(path) << "x\n";
  std::ofstream(directory + "/b.rviz") << "x\n";
  std::filesystem::create_symlink(path, directory + "/link.rviz");

  EXPECT_TRUE(sameFile(path, path));
  EXPECT_TRUE(sameFile(path, directory + "/./a.rviz"));
  EXPECT_TRUE(sameFile(path, directory + "/link.rviz"));
  EXPECT_TRUE(sameFile(path, std::filesystem::relative(path).string()));
  setenv("HOME", directory.c_str(), 1);
  EXPECT_TRUE(sameFile(path, "~/a.rviz"));
  if (std::filesystem::exists(directory + "/A.rviz")) {  // a filesystem that ignores case
    EXPECT_TRUE(sameFile(path, directory + "/A.rviz"));
  }
  EXPECT_FALSE(sameFile(path, directory + "/b.rviz"));  // the same contents, another file
  EXPECT_FALSE(sameFile(path, directory + "/missing.rviz"));
  EXPECT_FALSE(sameFile(path, ""));
  std::filesystem::remove_all(directory);
}

}  // namespace
}  // namespace rviz_mcp_server
