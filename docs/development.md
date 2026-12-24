# Development

## Building

An ordinary ament package; `BUILD_SHARED_LIBS=OFF` gives static libraries for
iOS, where the panel is not built because there is no widget layer. Without
RViz, `-DRVIZ_MCP_WITH_RVIZ=OFF` builds the protocol alone. `nlohmann/json` and
`cpp-httplib` are single headers, vendored under `third_party/` with their
licences, so nothing has to be found on the machine and an iOS build has nothing
to cross-compile for them.

```bash
colcon build --packages-select rviz_mcp_server --cmake-args -DBUILD_TESTING=ON
```

The tools also build against an RViz without Qt widgets
(`RVIZ_NO_QT_WIDGETS`), where there is no panel; ROS does not ship one, the
author's macOS and iPad app uses it. To check against such a build, with a static
`rviz_default_plugins`, put its install prefix first for CMake and for the
loader. On macOS, a workspace's setup puts the desktop libraries on
`DYLD_LIBRARY_PATH`, which the loader takes before an rpath: the test then loads
the desktop `librviz_common`, whose classes are laid out differently, and fails
in ways that look like bugs.

```bash
PREFIX=/path/to/rviz-without-widgets/install
AMENT_PREFIX_PATH=$PREFIX:$AMENT_PREFIX_PATH colcon build --packages-select rviz_mcp_server \
  --cmake-args -DCMAKE_PREFIX_PATH="$PREFIX;$CMAKE_PREFIX_PATH"
DYLD_LIBRARY_PATH=$PREFIX/lib:$DYLD_LIBRARY_PATH ctest   # in the build directory
```

On Ubuntu 24.04 with Jazzy, in a container or on a runner,
`ci/deb_build_deps.sh` (as root) and then `ci/build_deb.sh <output directory>`
make the Debian package, and `ci/check_deb.sh <package.deb>` installs, runs and
removes it. A tag such as `0.1.0` that matches `package.xml` makes CI draft a
release with the packages.

`ci/test.sh <work directory>` builds the package and runs its tests the way CI
does, on Linux or on macOS (`ROS_PREFIX` names the ROS 2 to use). CI's macOS job
builds on the package of
[ros2-macos-build](https://github.com/nicholaslu/ros2-macos-build) named in
`ci/ros2_macos.env`.

The protocol tests need no RViz and no network beyond the loopback interface;
the tools' tests build RViz's properties and displays, on Qt's offscreen
platform, so they need no window system either.

## Trying it on a broken scene

[`scripts/fake_laser_scan.py`](../scripts/fake_laser_scan.py) publishes a
LaserScan in the frame `laser` and, by default, no transform for it. With RViz's
Fixed Frame set to `map` and a LaserScan display on `/scan`, the display reports
`No transform from [laser] to [map]`, which is what an agent should find with
`list_displays` and `list_tf_frames`. `--with-tf` adds the missing
`map -> laser` transform, so the same scene can be shown fixed.

```bash
python3 scripts/fake_laser_scan.py            # broken: no transform
python3 scripts/fake_laser_scan.py --with-tf  # fixed
```
