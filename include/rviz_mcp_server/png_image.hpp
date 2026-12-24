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

#ifndef RVIZ_MCP_SERVER__PNG_IMAGE_HPP_
#define RVIZ_MCP_SERVER__PNG_IMAGE_HPP_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace rviz_mcp_server
{

/// A picture as 8-bit RGBA, row by row from the top.
struct Image
{
  int width = 0;
  int height = 0;
  std::vector<uint8_t> rgba;
};

/// Read a PNG: 8 bits a channel, RGB or RGBA, not interlaced, which is what
/// RViz's render window writes. Anything else, or anything damaged, gives
/// nothing; there is no partial result.
std::optional<Image> decodePng(const std::string & png);

/// Write an image as an RGBA PNG.
std::string encodePng(const Image & image);

/// Set every pixel's alpha to full, and say whether any was not. A window on
/// screen takes no notice of alpha, but what is left there, as under a Camera
/// display's overlay, makes a picture of it see-through.
bool makeOpaque(Image & image);

/// Shrink to `width` pixels across, keeping the proportions, by averaging the
/// source pixels each new one covers. An image no wider than `width` is
/// returned as it is.
Image scaleToWidth(const Image & image, int width);

}  // namespace rviz_mcp_server

#endif  // RVIZ_MCP_SERVER__PNG_IMAGE_HPP_
