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

#include <cstdint>
#include <string>

#include "rviz_mcp_server/png_image.hpp"

namespace rviz_mcp_server
{
namespace
{

// Two 8x8 PNGs written by a script that does not share this package's code, one
// row for each of the five filters PNG defines (none, sub, up, average, Paeth),
// so a decoder that gets any one wrong gives the wrong pixels. Row y is filter
// y % 5 in the RGB one and (y + 2) % 5 in the RGBA one.
const unsigned char kRgbAllFilters[] = {
  0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
  0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08,
  0x08, 0x02, 0x00, 0x00, 0x00, 0x4b, 0x6d, 0x29, 0xdc, 0x00, 0x00, 0x00,
  0x91, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0x60, 0x60, 0xe0, 0x55,
  0x65, 0xe5, 0xf5, 0xe2, 0xe2, 0xcd, 0xe7, 0xe7, 0x9d, 0x22, 0xc2, 0xbb,
  0x53, 0x92, 0xf7, 0x9e, 0x1c, 0x2f, 0xb3, 0x32, 0x2f, 0x23, 0xb7, 0x29,
  0x50, 0x82, 0x1d, 0x13, 0x31, 0x71, 0x9b, 0x32, 0x70, 0x9b, 0xb2, 0x73,
  0x9b, 0xf2, 0x71, 0x9b, 0x8a, 0x72, 0x9b, 0xca, 0x70, 0x9b, 0x2a, 0x73,
  0x9b, 0x6a, 0x71, 0x9b, 0x1a, 0x32, 0x8b, 0x65, 0xb1, 0x4b, 0xc8, 0xf2,
  0x49, 0xc8, 0x0a, 0x49, 0xc8, 0x8a, 0x4a, 0xc8, 0x4a, 0x4a, 0xc8, 0xca,
  0x48, 0xc8, 0x2a, 0xcc, 0x90, 0x55, 0x66, 0x01, 0xe9, 0x60, 0x65, 0xe7,
  0x66, 0xe5, 0xe3, 0x66, 0x15, 0xe5, 0x66, 0x95, 0x81, 0x20, 0x55, 0x56,
  0x19, 0x06, 0x73, 0x4e, 0xde, 0x18, 0x3e, 0x83, 0x46, 0xe1, 0xe0, 0x65,
  0x12, 0x65, 0xa7, 0x65, 0x67, 0x7e, 0x50, 0xda, 0x23, 0xaa, 0x7e, 0xdf,
  0x4a, 0x87, 0x89, 0xd1, 0xc9, 0x0e, 0x68, 0xb9, 0x16, 0x26, 0xc2, 0x69,
  0x39, 0x00, 0xb5, 0xd0, 0x1a, 0x72, 0xa9, 0xc6, 0xd3, 0x33, 0x00, 0x00,
  0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

const unsigned char kRgbaAllFilters[] = {
  0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
  0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08,
  0x08, 0x06, 0x00, 0x00, 0x00, 0xc4, 0x0f, 0xbe, 0x8b, 0x00, 0x00, 0x00,
  0xbf, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0x62, 0x60, 0xe0, 0x4d,
  0x51, 0x65, 0xe5, 0x6d, 0xf4, 0xe2, 0xe2, 0x9d, 0x97, 0xcf, 0xcf, 0xbb,
  0x7b, 0x8a, 0x08, 0xef, 0x8d, 0x9d, 0x92, 0xbc, 0x5f, 0xef, 0xc9, 0xf1,
  0x0a, 0x31, 0x2b, 0xf3, 0xea, 0x33, 0x73, 0x9b, 0xb2, 0x9b, 0x4a, 0xc8,
  0xb2, 0x0b, 0x48, 0xc8, 0x72, 0x03, 0x31, 0x1f, 0x10, 0x0b, 0x01, 0xb1,
  0x28, 0x10, 0x4b, 0x4e, 0x98, 0x21, 0x2b, 0x23, 0xc0, 0xc2, 0x6d, 0xca,
  0xc0, 0xcc, 0xcd, 0xca, 0x0e, 0xc4, 0x7c, 0x58, 0x31, 0x83, 0xe2, 0x7c,
  0xde, 0x5c, 0xb7, 0x25, 0x4a, 0x5d, 0xd9, 0x2b, 0xcd, 0x97, 0x4f, 0x58,
  0xe7, 0x73, 0x64, 0xeb, 0xe6, 0xc4, 0x87, 0xb7, 0x76, 0x94, 0xfd, 0xfb,
  0xbf, 0xb7, 0x5b, 0x5a, 0xe5, 0xd0, 0x02, 0x0b, 0x46, 0x9d, 0x2b, 0xbc,
  0x05, 0xaa, 0xac, 0x32, 0xb2, 0xb8, 0x30, 0x13, 0xd8, 0x0a, 0x53, 0xa0,
  0x15, 0xa6, 0x40, 0x23, 0x4d, 0x45, 0x81, 0x58, 0x06, 0x88, 0x95, 0x81,
  0x58, 0x0b, 0x88, 0x0d, 0x99, 0x99, 0xd5, 0xad, 0xd8, 0x6d, 0x81, 0x0e,
  0x02, 0x3a, 0x4a, 0x06, 0x88, 0x15, 0x80, 0x58, 0x19, 0x88, 0xd5, 0x81,
  0x0e, 0xd4, 0x02, 0xd2, 0x7a, 0xe8, 0x8e, 0x04, 0x9a, 0xc0, 0x0a, 0x34,
  0x81, 0x55, 0x99, 0x59, 0x95, 0xd5, 0x10, 0x48, 0x1b, 0x32, 0x03, 0x00,
  0x89, 0xb3, 0x2b, 0x78, 0x28, 0x60, 0x71, 0xfe, 0x00, 0x00, 0x00, 0x00,
  0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

std::string bytes(const unsigned char * data, size_t size)
{
  return std::string(reinterpret_cast<const char *>(data), size);
}

// What the script put in each pixel.
uint8_t expected(int x, int y, int channel)
{
  switch (channel) {
    case 0: return static_cast<uint8_t>(x * 37 + y * 11);
    case 1: return static_cast<uint8_t>(x * 5 + y * 53);
    case 2: return static_cast<uint8_t>(x * y * 7 + 13);
    default: return static_cast<uint8_t>(x * 29 + y * 3 + 100);
  }
}

Image gradient(int width, int height)
{
  Image image;
  image.width = width;
  image.height = height;
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      for (int c = 0; c < 4; ++c) {
        image.rgba.push_back(expected(x, y, c));
      }
    }
  }
  return image;
}

TEST(PngImageTest, DecodesEveryRowFilterInRgb)
{
  const auto image = decodePng(bytes(kRgbAllFilters, sizeof(kRgbAllFilters)));
  ASSERT_TRUE(image.has_value());
  ASSERT_EQ(8, image->width);
  ASSERT_EQ(8, image->height);
  for (int y = 0; y < 8; ++y) {
    for (int x = 0; x < 8; ++x) {
      const uint8_t * pixel = &image->rgba[(y * 8 + x) * 4];
      for (int c = 0; c < 3; ++c) {
        ASSERT_EQ(expected(x, y, c), pixel[c]) << "x " << x << " y " << y << " channel " << c;
      }
      ASSERT_EQ(255, pixel[3]);  // no alpha in the file, so opaque
    }
  }
}

TEST(PngImageTest, DecodesEveryRowFilterInRgba)
{
  const auto image = decodePng(bytes(kRgbaAllFilters, sizeof(kRgbaAllFilters)));
  ASSERT_TRUE(image.has_value());
  for (int y = 0; y < 8; ++y) {
    for (int x = 0; x < 8; ++x) {
      for (int c = 0; c < 4; ++c) {
        ASSERT_EQ(expected(x, y, c), image->rgba[(y * 8 + x) * 4 + c])
          << "x " << x << " y " << y << " channel " << c;
      }
    }
  }
}

TEST(PngImageTest, EncodesWhatItDecodes)
{
  const Image original = gradient(37, 23);  // sizes that are not round
  const auto again = decodePng(encodePng(original));
  ASSERT_TRUE(again.has_value());
  EXPECT_EQ(original.width, again->width);
  EXPECT_EQ(original.height, again->height);
  EXPECT_EQ(original.rgba, again->rgba);
}

TEST(PngImageTest, RefusesWhatItCannotReadWithoutGuessing)
{
  const std::string good = bytes(kRgbAllFilters, sizeof(kRgbAllFilters));
  EXPECT_FALSE(decodePng("").has_value());
  EXPECT_FALSE(decodePng("not a png at all, but long enough to be looked at closely").has_value());
  EXPECT_FALSE(decodePng(good.substr(0, good.size() / 2)).has_value());  // cut off

  std::string sixteen_bit = good;
  sixteen_bit[24] = 16;  // the bit depth in IHDR
  EXPECT_FALSE(decodePng(sixteen_bit).has_value());

  std::string palette = good;
  palette[25] = 3;  // colour type 3: palette
  EXPECT_FALSE(decodePng(palette).has_value());

  std::string interlaced = good;
  interlaced[28] = 1;
  EXPECT_FALSE(decodePng(interlaced).has_value());

  std::string huge = good;
  huge[19] = static_cast<char>(0xFF);  // a width of 255 << 8 and more: far too large
  huge[18] = static_cast<char>(0xFF);
  EXPECT_FALSE(decodePng(huge).has_value());

  std::string damaged = good;
  damaged[damaged.size() / 2] ^= 0x5A;  // inside the compressed data
  const auto result = decodePng(damaged);
  if (result) {
    // A flipped bit that still inflates must not have produced a picture of
    // another size.
    EXPECT_EQ(8, result->width);
  }
}

TEST(PngImageTest, ScalingAveragesWhatEachNewPixelCovers)
{
  // A checkerboard of black and white pixels, halved: every new pixel covers
  // two of each, so it is mid grey.
  Image board;
  board.width = 8;
  board.height = 8;
  for (int y = 0; y < 8; ++y) {
    for (int x = 0; x < 8; ++x) {
      const uint8_t v = ((x + y) % 2) ? 255 : 0;
      board.rgba.insert(board.rgba.end(), {v, v, v, 255});
    }
  }
  const Image half = scaleToWidth(board, 4);
  ASSERT_EQ(4, half.width);
  ASSERT_EQ(4, half.height);
  for (size_t i = 0; i < half.rgba.size(); i += 4) {
    EXPECT_NEAR(127.5, half.rgba[i], 1.0);
    EXPECT_EQ(255, half.rgba[i + 3]);
  }
}

TEST(PngImageTest, ScalingKeepsAFlatColourAndTheProportions)
{
  Image flat;
  flat.width = 1640;
  flat.height = 1474;
  flat.rgba.assign(static_cast<size_t>(flat.width) * flat.height * 4, 0);
  for (size_t i = 0; i < flat.rgba.size(); i += 4) {
    flat.rgba[i] = 48;
    flat.rgba[i + 1] = 100;
    flat.rgba[i + 2] = 200;
    flat.rgba[i + 3] = 255;
  }
  const Image small = scaleToWidth(flat, 800);
  EXPECT_EQ(800, small.width);
  EXPECT_EQ(719, small.height);  // 1474 * 800 / 1640 = 719.0
  for (size_t i = 0; i < small.rgba.size(); i += 4) {
    ASSERT_EQ(48, small.rgba[i]);
    ASSERT_EQ(100, small.rgba[i + 1]);
    ASSERT_EQ(200, small.rgba[i + 2]);
    ASSERT_EQ(255, small.rgba[i + 3]);
  }
}

TEST(PngImageTest, MakesASeeThroughPictureOpaque)
{
  Image image;
  image.width = 2;
  image.height = 1;
  image.rgba = {150, 160, 170, 64, 10, 20, 30, 255};
  EXPECT_TRUE(makeOpaque(image));
  EXPECT_EQ((std::vector<uint8_t>{150, 160, 170, 255, 10, 20, 30, 255}), image.rgba);
  EXPECT_FALSE(makeOpaque(image));
}

TEST(PngImageTest, AnImageNoWiderThanTheLimitIsReturnedAsItIs)
{
  const Image image = gradient(10, 6);
  EXPECT_EQ(image.rgba, scaleToWidth(image, 10).rgba);
  EXPECT_EQ(image.rgba, scaleToWidth(image, 4096).rgba);
  EXPECT_EQ(10, scaleToWidth(image, 0).width);  // a limit that means nothing
}

TEST(PngImageTest, ATallThinImageKeepsAtLeastOneRow)
{
  Image strip = gradient(400, 1);
  const Image small = scaleToWidth(strip, 50);
  EXPECT_EQ(50, small.width);
  EXPECT_EQ(1, small.height);
}

}  // namespace
}  // namespace rviz_mcp_server
