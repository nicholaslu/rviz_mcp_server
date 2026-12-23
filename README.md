# rviz_mcp_server

A [Model Context Protocol](https://modelcontextprotocol.io/) server for RViz's
own state. An AI agent connected to it can read what RViz is showing - each
display's status and errors, the global options, the TF tree, the picture
itself - and in later phases change it. It does not reach topics, services,
parameters or bags; other MCP servers do, and this one is meant to be used
beside them.

Typical use: "why does my LaserScan not show?" The agent reads the display's
status, `No transform from [laser] to [map]`, looks at the TF tree, and says
which transform is missing.

## What is here

`rviz_mcp_core` is the protocol and the transport, and nothing about RViz or
Qt:

- `McpEndpoint` turns an HTTP request into an HTTP response. It owns no
  socket, so it is tested without one.
- `HttpListener` serves it over HTTP on its own threads.
- `ToolRegistry` and `Tool` are what a host registers; a tool's handler runs
  on the thread the host's executor chooses, which for RViz is the main
  thread, because only that thread may touch RViz's objects.

`rviz_mcp_tools` holds the tools and `McpHost`, which is the server, its tools and
its call log with no user interface: the panel puts one on it for the desktop, and
RViz Mercury will for the Mac and the iPad. `rviz_mcp_panel` is the RViz panel. The
tools need RViz; the panel needs it built with widgets.

The host is given the one thing only an application knows: how to run a task on
the thread that may touch RViz. The panel does it with Qt; an application without
Qt's event loop does it with its own, such as Grand Central Dispatch.

The tools use Qt only through the types RViz's own headers expose (`QString`,
`QVariant`, `QColor`, `QObject`), so they build against a substitute for Qt that
provides those. They use none of Qt's image, buffer, file or random-number classes:
`capture_view` has RViz write a PNG and reads it back, takes the size from its
header, shrinks it to `max_width` with a small PNG reader, resampler and writer
(`png_image.hpp`, on the system's zlib) and encodes it in base64 itself. The
same code runs wherever the server does.

## Tools

The first six read RViz; the rest change what it shows. None publishes anything.

| Tool | What it gives |
|---|---|
| `list_displays` | Each display's name, class, whether it is enabled, and its status: the worst level and every message, such as `No transform from [laser] to [map]` |
| `get_display` | One display's whole property tree, each property with name, type, value and description |
| `get_global_options` | Fixed frame, background colour, frame rate, and the global status |
| `set_fixed_frame` | Changes the fixed frame; nothing is published and no robot moves |
| `list_tf_frames` | The TF frames with their parents, and whether each has a transform to the fixed frame, with the reason when it does not |
| `capture_view` | A PNG of the 3D view, scaled to at most `max_width` pixels |
| `list_display_classes` | The kinds of display that can be added |
| `add_display`, `remove_display`, `set_display_enabled` | As the Displays panel's Add, Remove and checkbox |
| `set_property` | One setting of a display or of Global Options (`Topic`, `Topic/Reliability Policy`, `Color`, ...), checked against its kind; read-only ones are refused |
| `get_view`, `set_view` | The view type, camera settings and saved views; change the type and the settings |
| `list_tools`, `set_current_tool` | The tools, and which is current. A tool acts only when the person clicks in the view |
| `read_config` | The configuration as it is, or a `.rviz` file's contents |
| `save_config`, `load_config` | Write or load a `.rviz` file. The person at RViz is asked **when something could be lost**, see below |

Only absolute paths (or `~/...`) ending in `.rviz` are read or written. Loading
does what File > Open does. On the desktop that is the displays, tools and views,
the panels, the window and dock layout, and the window's file name; the MCP
Server panel serving the request is kept, with its port and token, and takes the
name and place the file gives it, or stays in view if the file has none. In RViz
Mercury it is the displays, tools and views, as its own Open reads.

So that an agent can work with nobody there, the person is asked only when
something could be lost:

| Call | Asked? |
| --- | --- |
| `load_config`, no changes that are not saved | No |
| `load_config`, changes that are not saved, or no telling | Yes |
| `save_config` to a file that does not exist | No |
| `save_config` over a file that exists | Yes |
| `save_config` over a file this server made since it was started, unchanged by anything else | No |

"Saved" means written whole to some file, not necessarily the open one. It is
judged by RViz's own mark together with the server's record of what its tools
changed, as RViz does not notice changes made just after a load. `save_config` to
another file than the open one leaves the window marked as modified, so closing
RViz still asks about the open file; the copy is remembered until anything changes. No answer in two minutes, or no,
leaves everything as it was, and the reply says what can be done without asking.
The check is made again as the file is written or loaded.

Note what follows: an agent may save the person's unsaved work into a new file
and then load another over it without a question. Nothing is lost, but it is in
the new file, not the one that was open.

`set_current_tool` can make 2D Goal Pose or Publish Point current. That sends
nothing, but the person's next click in the view then does, and can move a robot.

The parent of a frame comes from the TF buffer behind RViz's TF transformer,
as RViz's own TF display gets it. With another transformer in use there are
frame names and no tree, and the result says so.

## The panel

Add *MCP Server* from Panels > Add New Panel. It does nothing until you press
*Start server*: adding the panel opens no port.

- It listens on `127.0.0.1` only. *Allow other computers on the network*
  listens on every interface instead, makes a token, and requires it of every
  request; the token and the command to give Claude Code are shown beside the
  address.
- Every call is listed with who made it, the tool, a short summary of the
  arguments, and how long it took.
- The port and the network choice are kept in the `.rviz` file. Whether the
  server runs is not: it is never started by opening a file. For unattended
  use a configuration may carry `Autostart: true` on the panel, written by
  hand; saving never writes it.

```bash
claude mcp add --transport http rviz http://127.0.0.1:8931/mcp
```

## Trying it on a broken scene

`scripts/fake_laser_scan.py` publishes a LaserScan in the frame `laser` and, by
default, no transform for it. With RViz's Fixed Frame set to `map` and a
LaserScan display on `/scan`, the display reports `No transform from [laser] to
[map]`, which is what an agent should find with `list_displays` and
`list_tf_frames`. `--with-tf` adds the missing `map -> laser` transform, so the
same scene can be shown fixed.

```bash
python3 scripts/fake_laser_scan.py            # broken: no transform
python3 scripts/fake_laser_scan.py --with-tf  # fixed
```

## Protocol

Revision 2026-07-28 of MCP has no handshake and no sessions: every request
carries its own protocol version and client identity. This server speaks it,
and also the handshake revisions before it (2025-11-25 to 2025-03-26), without
sessions, because clients in the field still use them. There is no official C++
SDK, so this implements the part a tools-only server needs: `server/discover`,
`tools/list`, `tools/call`, `ping`, and `initialize` for the older clients.

Streamable HTTP, one endpoint, POST only; `GET` and `DELETE` get `405`.
Responses are always a single JSON object, never a stream.

## Security

- The listener binds `127.0.0.1` unless told otherwise, and refuses to bind
  anything else without a token. The token is checked as a bearer token on
  every request.
- The `Origin` header is validated on every request, whatever the method:
  loopback origins and the ones the host lists are served, the rest get `403`.
  That is the defence against DNS rebinding from a web page.
- Each call is reported to an observer with the client's name, the tool and a
  short summary of the arguments, for the host to show.

## Building

An ordinary ament package; `BUILD_SHARED_LIBS=OFF` gives static libraries for
iOS, where the panel is not built because there is no widget layer. Without
RViz, `-DRVIZ_MCP_WITH_RVIZ=OFF` builds the protocol alone. `nlohmann/json` and `cpp-httplib` are single headers, vendored under
`third_party/` with their licences, so nothing has to be found on the machine
and an iOS build has nothing to cross-compile for them.

```bash
colcon build --packages-select rviz_mcp_server --cmake-args -DBUILD_TESTING=ON
```

To check the tools against the build RViz Mercury uses, which has no widget layer
and a static `rviz_default_plugins`, put that prefix first for CMake and for the
loader. `activate` puts the desktop libraries on `DYLD_LIBRARY_PATH`, and the loader
takes that before an rpath: the test then loads the desktop `librviz_common`, whose
classes are laid out differently, and fails in ways that look like bugs.

```bash
MERC=~/Developer/ros2_jazzy/install/apple/mercury-macos
AMENT_PREFIX_PATH=$MERC:$AMENT_PREFIX_PATH colcon build --packages-select rviz_mcp_server \
  --cmake-args -DCMAKE_PREFIX_PATH="$MERC;$CMAKE_PREFIX_PATH"
DYLD_LIBRARY_PATH=$MERC/lib:$DYLD_LIBRARY_PATH ctest   # in the build directory
```

The protocol tests need no RViz and no network beyond the loopback interface;
the tools' tests build RViz's properties and displays, on Qt's offscreen
platform, so they need no window system either.
