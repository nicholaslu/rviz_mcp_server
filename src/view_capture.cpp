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

#include "rviz_mcp_server/view_capture.hpp"

#include <unistd.h>

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>

#ifdef RVIZ_MCP_QT_IMAGE_SCALING
#include <QBuffer>  // NOLINT: cpplint cannot handle the include order here
#include <QByteArray>  // NOLINT
#include <QImage>  // NOLINT
#endif

#include "rviz_common/display_context.hpp"
#include "rviz_common/render_panel.hpp"
#include "rviz_common/view_manager.hpp"
#include "rviz_rendering/render_window.hpp"

namespace rviz_mcp_server
{

namespace
{

namespace fs = std::filesystem;

/// A directory made for one capture and taken away with it.
class ScratchDirectory
{
public:
  ScratchDirectory()
  {
    std::error_code ignored;
    std::string pattern = (fs::temp_directory_path(ignored) / "rviz_mcp_XXXXXX").string();
    if (mkdtemp(&pattern[0])) {
      path_ = pattern;
    }
  }

  ~ScratchDirectory()
  {
    if (!path_.empty()) {
      std::error_code ignored;
      fs::remove_all(path_, ignored);
    }
  }

  ScratchDirectory(const ScratchDirectory &) = delete;
  ScratchDirectory & operator=(const ScratchDirectory &) = delete;

  bool valid() const {return !path_.empty();}
  std::string file(const std::string & name) const {return (fs::path(path_) / name).string();}

private:
  std::string path_;
};

std::optional<std::string> readFile(const std::string & path)
{
  std::ifstream stream(path, std::ios::binary);
  if (!stream) {
    return std::nullopt;
  }
  return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
}

}  // namespace

bool scalingAvailable()
{
#ifdef RVIZ_MCP_QT_IMAGE_SCALING
  return true;
#else
  return false;
#endif
}

bool pngSize(const std::string & png, int * width, int * height)
{
  // The signature, then the IHDR chunk: length, "IHDR", width, height.
  static const unsigned char signature[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  if (png.size() < 24 || png.compare(0, 8, std::string(
        reinterpret_cast<const char *>(signature), 8)) != 0 ||
    png.compare(12, 4, "IHDR") != 0)
  {
    return false;
  }
  auto be32 = [&](size_t at) {
      return (static_cast<uint32_t>(static_cast<uint8_t>(png[at])) << 24) |
             (static_cast<uint32_t>(static_cast<uint8_t>(png[at + 1])) << 16) |
             (static_cast<uint32_t>(static_cast<uint8_t>(png[at + 2])) << 8) |
             static_cast<uint32_t>(static_cast<uint8_t>(png[at + 3]));
    };
  const uint32_t w = be32(16);
  const uint32_t h = be32(20);
  if (w == 0 || h == 0 || w > 65535 || h > 65535) {
    return false;
  }
  *width = static_cast<int>(w);
  *height = static_cast<int>(h);
  return true;
}

std::optional<CapturedView> captureView(
  rviz_common::DisplayContext * context, int max_width, std::string * error)
{
  auto fail = [&](const std::string & reason) -> std::optional<CapturedView> {
      if (error) {
        *error = reason;
      }
      return std::nullopt;
    };
  auto * panel = context ? context->getViewManager()->getRenderPanel() : nullptr;
  if (!panel) {
    return fail("RViz has no 3D view to capture.");
  }
  ScratchDirectory directory;
  if (!directory.valid()) {
    return fail("Could not make a temporary directory for the capture.");
  }
  const std::string path = directory.file("view.png");
  try {
    panel->getRenderWindow()->captureScreenShot(path);
  } catch (const std::exception & problem) {
    return fail(std::string("Capturing the view failed: ") + problem.what());
  }
  auto bytes = readFile(path);
  CapturedView view;
  if (!bytes || !pngSize(*bytes, &view.full_width, &view.full_height)) {
    return fail("RViz did not produce an image of the view.");
  }
  view.png = std::move(*bytes);
  view.width = view.full_width;
  view.height = view.full_height;

#ifdef RVIZ_MCP_QT_IMAGE_SCALING
  if (view.full_width > max_width) {
    QImage image;
    if (image.loadFromData(
        reinterpret_cast<const uchar *>(view.png.data()), static_cast<int>(view.png.size()),
        "PNG"))
    {
      image = image.scaledToWidth(max_width, Qt::SmoothTransformation);
      QByteArray scaled;
      QBuffer buffer(&scaled);
      buffer.open(QIODevice::WriteOnly);
      if (image.save(&buffer, "PNG")) {
        view.png.assign(scaled.constData(), static_cast<size_t>(scaled.size()));
        view.width = image.width();
        view.height = image.height();
      }
    }
  }
#else
  (void)max_width;
#endif
  return view;
}

}  // namespace rviz_mcp_server
