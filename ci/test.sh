#!/usr/bin/env bash
# Build the package and run its tests, as CI does. The same on your own computer:
#
#   ci/test.sh <work directory>
#
# ROS_PREFIX is the ROS 2 Jazzy to build on (default /opt/ros/jazzy). Build,
# install and log directories go into the work directory, nothing anywhere else.
# On Linux without a display the tests run under xvfb-run; on macOS they use
# Qt's offscreen platform, so no test needs a window server.
set -euo pipefail

repo=$(cd "$(dirname "$0")/.." && pwd -P)
work=${1:?usage: ci/test.sh <work directory>}
prefix=${ROS_PREFIX:-/opt/ros/jazzy}
mkdir -p "$work"
work=$(cd "$work" && pwd -P)

set +u  # the setup scripts read variables that may not be set
# shellcheck disable=SC1091
source "$prefix/setup.bash"
set -u

display=()
if [[ $(uname) == Darwin ]]; then
  export QT_QPA_PLATFORM=offscreen
elif [[ -z ${DISPLAY:-} ]]; then
  display=(xvfb-run -a)
fi

cd "$work"
colcon --log-base "$work/log" build --base-paths "$repo" --event-handlers console_cohesion+ \
  --cmake-args -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
# ament_cppcheck fails where there is no cppcheck, as on GitHub's Macs.
skip=()
if ! command -v cppcheck > /dev/null; then
  echo "cppcheck is not installed, so its test is left out"
  skip=(--ctest-args -E '^cppcheck$')
fi
${display[@]+"${display[@]}"} colcon --log-base "$work/log" test --base-paths "$repo" \
  --event-handlers console_cohesion+ ${skip[@]+"${skip[@]}"}
colcon test-result --test-result-base "$work/build" --verbose
