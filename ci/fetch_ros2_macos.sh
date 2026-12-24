#!/usr/bin/env bash
# Download the macOS package named in ros2_macos.env, check it, and unpack it.
#
#   ci/fetch_ros2_macos.sh <new directory>
#
# Leaves the ROS 2 prefix at <new directory>/prefix. An artifact of another
# repository is only given to a signed-in caller: set GH_TOKEN.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd -P)
# shellcheck source=ci/ros2_macos.env
source "$here/ros2_macos.env"
into=${1:?usage: ci/fetch_ros2_macos.sh <new directory>}
mkdir "$into"
cd "$into"

auth=()
if [[ $ROS2_MACOS_URL == https://api.github.com/* && -n ${GH_TOKEN:-} ]]; then
  auth=(-H "Authorization: Bearer $GH_TOKEN")
fi
# curl does not pass the header on to the host the download redirects to.
curl --fail --location --silent --show-error --retry 3 \
  ${auth[@]+"${auth[@]}"} --output download "$ROS2_MACOS_URL"
echo "$ROS2_MACOS_SHA256  download" | shasum -a 256 -c -

# A CI artifact is a zip around the archive; a release file is the archive.
mkdir unpacked
if [[ $(head -c 2 download) == PK ]]; then
  unzip -q download -d artifact
  tar -xf artifact/*.tar.* -C unpacked
else
  tar -xf download -C unpacked
fi
mv unpacked/* prefix
test -f prefix/setup.bash
