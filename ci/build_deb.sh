#!/usr/bin/env bash
# Build the Debian package for Ubuntu 24.04 (noble) and ROS 2 Jazzy:
#
#   ci/build_deb.sh <output directory>
#
# Run it on that system after ci/deb_build_deps.sh. The tests run first; the
# package is then built without them, from what is committed, the way the ROS
# build farm does it: bloom writes the debian/ directory from package.xml.
set -euo pipefail

repo=$(cd "$(dirname "$0")/.." && pwd -P)
out=${1:?usage: ci/build_deb.sh <output directory>}
mkdir -p "$out"
out=$(cd "$out" && pwd -P)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

"$repo/ci/test.sh" "$work/test"

mkdir "$work/src"
# A checkout made by another user, as in a CI container, is still this repository.
git -c safe.directory="$repo" -C "$repo" archive HEAD | tar -x -C "$work/src"
cd "$work/src"
set +u  # the setup scripts read variables that may not be set
# shellcheck disable=SC1091
source /opt/ros/jazzy/setup.bash
set -u
# Its revision, 0noble, sorts before the 1noble.<date> of the ROS repositories,
# so their package replaces this one when they have it.
bloom-generate rosdebian --os-name ubuntu --os-version noble --ros-distro jazzy
cp ci/debian_copyright debian/copyright
DEB_BUILD_OPTIONS="nocheck noautodbgsym parallel=$(nproc)" dpkg-buildpackage -b -uc -us
cp "$work"/*.deb "$out/"
ls -l "$out"
