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

To check the tools against the build RViz Mercury uses, which has no widget layer
and a static `rviz_default_plugins`, put that prefix first for CMake and for the
loader. `activate` puts the desktop libraries on `DYLD_LIBRARY_PATH`, and the
loader takes that before an rpath: the test then loads the desktop
`librviz_common`, whose classes are laid out differently, and fails in ways that
look like bugs.

```bash
MERC=~/Developer/ros2_jazzy/install/apple/mercury-macos
AMENT_PREFIX_PATH=$MERC:$AMENT_PREFIX_PATH colcon build --packages-select rviz_mcp_server \
  --cmake-args -DCMAKE_PREFIX_PATH="$MERC;$CMAKE_PREFIX_PATH"
DYLD_LIBRARY_PATH=$MERC/lib:$DYLD_LIBRARY_PATH ctest   # in the build directory
```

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
