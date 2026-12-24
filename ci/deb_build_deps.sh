#!/usr/bin/env bash
# Install what ci/build_deb.sh needs, on Ubuntu 24.04 with ROS 2 Jazzy. As root:
# it changes the system, so it is meant for a container or a CI runner.
set -euo pipefail

repo=$(cd "$(dirname "$0")/.." && pwd -P)
export DEBIAN_FRONTEND=noninteractive
apt-get update
apt-get install -y python3-bloom python3-colcon-common-extensions debhelper fakeroot dpkg-dev \
  git xvfb xauth
rosdep update --rosdistro jazzy
rosdep install --from-paths "$repo" --ignore-src --rosdistro jazzy -y
