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

#ifndef ONE_LINE_HPP_
#define ONE_LINE_HPP_

#include <string>

namespace rviz_mcp_server
{

/// A name or path from outside, made unable to add lines to what the person is
/// shown, or to change the order it is shown in: control characters, Unicode's
/// line breaks and its marks for the direction of text become '?'.
inline std::string onOneLine(const std::string & text)
{
  std::string line;
  for (size_t i = 0; i < text.size(); ++i) {
    const auto byte = [&text](size_t at) {
        return at < text.size() ? static_cast<unsigned char>(text[at]) : 0;
      };
    const unsigned char c = byte(i);
    if (c < 0x20 || c == 0x7f) {
      line += '?';
    } else if (c == 0xc2 && byte(i + 1) >= 0x80 && byte(i + 1) <= 0x9f) {
      line += '?';  // the C1 controls, next line among them
      i += 1;
    } else if (c == 0xd8 && byte(i + 1) == 0x9c) {
      line += '?';  // U+061C
      i += 1;
    } else if (c == 0xe2 && byte(i + 1) == 0x80 &&  // NOLINT(readability/braces)
      ((byte(i + 2) >= 0xa8 && byte(i + 2) <= 0xae) || byte(i + 2) == 0x8e || byte(i + 2) == 0x8f))
    {
      line += '?';  // U+2028 and 2029, which break lines; U+202A to 202E, 200E and 200F
      i += 2;
    } else if (c == 0xe2 && byte(i + 1) == 0x81 && byte(i + 2) >= 0xa6 && byte(i + 2) <= 0xa9) {
      line += '?';  // U+2066 to 2069
      i += 2;
    } else {
      line += text[i];
    }
  }
  return line;
}

}  // namespace rviz_mcp_server

#endif  // ONE_LINE_HPP_
