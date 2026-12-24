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

#include "rviz_mcp_server/png_image.hpp"

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

namespace rviz_mcp_server
{

namespace
{

// Far past any window; keeps a damaged header from asking for gigabytes.
constexpr uint32_t kMaxSide = 16384;
constexpr uint64_t kMaxPixels = 40ull * 1000 * 1000;

const unsigned char kSignature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};

uint32_t be32(const std::string & s, size_t at)
{
  return (static_cast<uint32_t>(static_cast<uint8_t>(s[at])) << 24) |
         (static_cast<uint32_t>(static_cast<uint8_t>(s[at + 1])) << 16) |
         (static_cast<uint32_t>(static_cast<uint8_t>(s[at + 2])) << 8) |
         static_cast<uint32_t>(static_cast<uint8_t>(s[at + 3]));
}

void putBe32(std::string & s, uint32_t value)
{
  for (int shift = 24; shift >= 0; shift -= 8) {
    s.push_back(static_cast<char>((value >> shift) & 0xFF));
  }
}

void putChunk(std::string & out, const char * type, const std::string & data)
{
  putBe32(out, static_cast<uint32_t>(data.size()));
  const size_t start = out.size();
  out.append(type, 4);
  out += data;
  const uLong crc = crc32(
    crc32(0L, Z_NULL, 0), reinterpret_cast<const Bytef *>(out.data() + start), 4 + data.size());
  putBe32(out, static_cast<uint32_t>(crc));
}

int paeth(int a, int b, int c)
{
  const int p = a + b - c;
  const int pa = std::abs(p - a);
  const int pb = std::abs(p - b);
  const int pc = std::abs(p - c);
  if (pa <= pb && pa <= pc) {
    return a;
  }
  return pb <= pc ? b : c;
}

}  // namespace

std::optional<Image> decodePng(const std::string & png)
{
  if (png.size() < 33 || png.compare(0, 8, std::string(
        reinterpret_cast<const char *>(kSignature), 8)) != 0)
  {
    return std::nullopt;
  }
  uint32_t width = 0;
  uint32_t height = 0;
  int channels = 0;
  bool have_header = false;
  std::string compressed;

  size_t at = 8;
  while (at + 12 <= png.size()) {
    const uint32_t length = be32(png, at);
    const std::string type = png.substr(at + 4, 4);
    if (length > png.size() || at + 12 + length > png.size()) {
      return std::nullopt;  // a chunk that runs past the end of the file
    }
    const size_t data = at + 8;
    if (type == "IHDR") {
      if (length != 13) {
        return std::nullopt;
      }
      width = be32(png, data);
      height = be32(png, data + 4);
      const uint8_t depth = static_cast<uint8_t>(png[data + 8]);
      const uint8_t color = static_cast<uint8_t>(png[data + 9]);
      const uint8_t compression = static_cast<uint8_t>(png[data + 10]);
      const uint8_t filter = static_cast<uint8_t>(png[data + 11]);
      const uint8_t interlace = static_cast<uint8_t>(png[data + 12]);
      if (depth != 8 || (color != 2 && color != 6) || compression != 0 || filter != 0 ||
        interlace != 0)
      {
        return std::nullopt;
      }
      channels = color == 2 ? 3 : 4;
      have_header = true;
    } else if (type == "IDAT") {
      compressed.append(png, data, length);
    } else if (type == "IEND") {
      break;
    }
    at += 12 + length;
  }
  if (!have_header || compressed.empty() || width == 0 || height == 0 ||
    width > kMaxSide || height > kMaxSide ||
    static_cast<uint64_t>(width) * height > kMaxPixels)
  {
    return std::nullopt;
  }

  const size_t stride = static_cast<size_t>(width) * channels;
  const size_t expected = (stride + 1) * height;
  std::vector<uint8_t> raw(expected);
  uLongf raw_size = static_cast<uLongf>(expected);
  if (uncompress(
      raw.data(), &raw_size, reinterpret_cast<const Bytef *>(compressed.data()),
      static_cast<uLong>(compressed.size())) != Z_OK || raw_size != expected)
  {
    return std::nullopt;
  }

  // Undo each row's filter in place, against the row above it.
  std::vector<uint8_t> previous(stride, 0);
  Image image;
  image.width = static_cast<int>(width);
  image.height = static_cast<int>(height);
  image.rgba.resize(static_cast<size_t>(width) * height * 4);
  for (uint32_t y = 0; y < height; ++y) {
    uint8_t * row = raw.data() + y * (stride + 1);
    const uint8_t filter = row[0];
    uint8_t * line = row + 1;
    for (size_t x = 0; x < stride; ++x) {
      const int left = x >= static_cast<size_t>(channels) ? line[x - channels] : 0;
      const int up = previous[x];
      const int up_left = x >= static_cast<size_t>(channels) ? previous[x - channels] : 0;
      int value = line[x];
      switch (filter) {
        case 0:
          break;
        case 1:
          value += left;
          break;
        case 2:
          value += up;
          break;
        case 3:
          value += (left + up) / 2;
          break;
        case 4:
          value += paeth(left, up, up_left);
          break;
        default:
          return std::nullopt;
      }
      line[x] = static_cast<uint8_t>(value & 0xFF);
    }
    uint8_t * out = image.rgba.data() + static_cast<size_t>(y) * width * 4;
    for (uint32_t x = 0; x < width; ++x) {
      out[x * 4] = line[x * channels];
      out[x * 4 + 1] = line[x * channels + 1];
      out[x * 4 + 2] = line[x * channels + 2];
      out[x * 4 + 3] = channels == 4 ? line[x * channels + 3] : 255;
    }
    std::copy(line, line + stride, previous.begin());
  }
  return image;
}

std::string encodePng(const Image & image)
{
  const size_t stride = static_cast<size_t>(image.width) * 4;
  // Every row filtered "Sub" - each byte less the one a pixel to its left - which
  // zlib packs far better than raw rows where a picture is smooth.
  std::string raw;
  raw.reserve((stride + 1) * image.height);
  for (int y = 0; y < image.height; ++y) {
    const uint8_t * row = image.rgba.data() + static_cast<size_t>(y) * stride;
    raw.push_back(1);
    for (size_t x = 0; x < stride; ++x) {
      const uint8_t left = x >= 4 ? row[x - 4] : 0;
      raw.push_back(static_cast<char>(static_cast<uint8_t>(row[x] - left)));
    }
  }
  uLongf packed_size = compressBound(static_cast<uLong>(raw.size()));
  std::string packed(packed_size, '\0');
  compress2(
    reinterpret_cast<Bytef *>(&packed[0]), &packed_size,
    reinterpret_cast<const Bytef *>(raw.data()), static_cast<uLong>(raw.size()), 6);
  packed.resize(packed_size);

  std::string header;
  putBe32(header, static_cast<uint32_t>(image.width));
  putBe32(header, static_cast<uint32_t>(image.height));
  header.push_back(8);  // bits a channel
  header.push_back(6);  // RGBA
  header.push_back(0);
  header.push_back(0);
  header.push_back(0);

  std::string out(reinterpret_cast<const char *>(kSignature), 8);
  putChunk(out, "IHDR", header);
  putChunk(out, "IDAT", packed);
  putChunk(out, "IEND", "");
  return out;
}

namespace
{

/// One axis of an area-average resample: for output index i, the source
/// indices it covers and how much of each.
struct Span
{
  int first;
  std::vector<float> weights;
};

std::vector<Span> spans(int source, int target)
{
  std::vector<Span> out(target);
  const double scale = static_cast<double>(source) / target;
  for (int i = 0; i < target; ++i) {
    const double begin = i * scale;
    const double end = (i + 1) * scale;
    const int first = static_cast<int>(std::floor(begin));
    const int last = std::min(source - 1, static_cast<int>(std::ceil(end)) - 1);
    out[i].first = first;
    double total = 0.0;
    for (int s = first; s <= last; ++s) {
      const double overlap = std::min<double>(end, s + 1) - std::max<double>(begin, s);
      out[i].weights.push_back(static_cast<float>(overlap));
      total += overlap;
    }
    for (auto & weight : out[i].weights) {
      weight = static_cast<float>(weight / total);
    }
  }
  return out;
}

}  // namespace

bool makeOpaque(Image & image)
{
  bool changed = false;
  for (size_t at = 3; at < image.rgba.size(); at += 4) {
    changed = changed || image.rgba[at] != 255;
    image.rgba[at] = 255;
  }
  return changed;
}

Image scaleToWidth(const Image & image, int width)
{
  if (width <= 0 || image.width <= width || image.height <= 0) {
    return image;
  }
  const int height = std::max(
    1, static_cast<int>(std::lround(static_cast<double>(image.height) * width / image.width)));

  // Across first, into floats, then down: the same result as a two-dimensional
  // average, for far less work.
  const auto across = spans(image.width, width);
  std::vector<float> wide(static_cast<size_t>(width) * image.height * 4);
  for (int y = 0; y < image.height; ++y) {
    const uint8_t * row = image.rgba.data() + static_cast<size_t>(y) * image.width * 4;
    float * out = wide.data() + static_cast<size_t>(y) * width * 4;
    for (int x = 0; x < width; ++x) {
      float sum[4] = {0, 0, 0, 0};
      for (size_t k = 0; k < across[x].weights.size(); ++k) {
        const uint8_t * pixel = row + (across[x].first + k) * 4;
        for (int c = 0; c < 4; ++c) {
          sum[c] += pixel[c] * across[x].weights[k];
        }
      }
      for (int c = 0; c < 4; ++c) {
        out[x * 4 + c] = sum[c];
      }
    }
  }

  const auto down = spans(image.height, height);
  Image result;
  result.width = width;
  result.height = height;
  result.rgba.resize(static_cast<size_t>(width) * height * 4);
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width * 4; ++x) {
      float sum = 0;
      for (size_t k = 0; k < down[y].weights.size(); ++k) {
        sum += wide[(static_cast<size_t>(down[y].first) + k) * width * 4 + x] * down[y].weights[k];
      }
      result.rgba[static_cast<size_t>(y) * width * 4 + x] =
        static_cast<uint8_t>(std::min(255.0f, std::max(0.0f, sum + 0.5f)));
    }
  }
  return result;
}

}  // namespace rviz_mcp_server
