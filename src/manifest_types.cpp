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

#include "manifest_types.hpp"

#include <tinyxml2.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace rviz_mcp_server
{

std::string fullTypeName(const std::string & type)
{
  const size_t slash = type.find('/');
  if (slash == std::string::npos || type.find('/', slash + 1) != std::string::npos) {
    return type;
  }
  return type.substr(0, slash) + "/msg" + type.substr(slash);
}

std::map<std::string, std::vector<std::string>> manifestMessageTypes(const std::string & path)
{
  std::map<std::string, std::vector<std::string>> types;
  tinyxml2::XMLDocument document;
  if (document.LoadFile(path.c_str()) != tinyxml2::XML_SUCCESS) {
    return types;
  }
  const tinyxml2::XMLElement * library = document.RootElement();
  if (library && std::string(library->Value()) == "class_libraries") {
    library = library->FirstChildElement("library");
  }
  for (; library; library = library->NextSiblingElement("library")) {
    for (auto * declared = library->FirstChildElement("class"); declared;
      declared = declared->NextSiblingElement("class"))
    {
      // A name need only be unique among classes of one base: the TF display and
      // the TF transformer of rviz_default_plugins share theirs.
      const char * base = declared->Attribute("base_class_type");
      if (base && std::string(base) != "rviz_common::Display") {
        continue;
      }
      const char * id = declared->Attribute("name");
      if (!id) {
        id = declared->Attribute("type");
      }
      if (!id) {
        continue;
      }
      auto & of_class = types[id];
      for (auto * type = declared->FirstChildElement("message_type"); type;
        type = type->NextSiblingElement("message_type"))
      {
        if (!type->GetText()) {
          continue;
        }
        const std::string full = fullTypeName(type->GetText());
        if (std::find(of_class.begin(), of_class.end(), full) == of_class.end()) {
          of_class.push_back(full);
        }
      }
    }
  }
  return types;
}

}  // namespace rviz_mcp_server
