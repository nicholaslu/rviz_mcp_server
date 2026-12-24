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

The first six read RViz; the next ones change what it shows and publish nothing.
The last ones send one message to a robot, after a yes at RViz unless that
questions have been switched off, see
[Skipping the questions](#skipping-the-questions).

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
| `publish_goal_pose` | As 2D Goal Pose: `x`, `y`, `yaw` (radians) in `frame`. Asks, see below |
| `publish_pose_estimate` | As 2D Pose Estimate, the same arguments; it moves where the robot thinks it is. Asks |
| `publish_point` | As Publish Point: `x`, `y`, `z` in `frame`. Asks |
| `set_skip_confirmations` | Turns every question off (`enabled: true`) or on again; without `enabled` it says how it is |

Only absolute paths (or `~/...`) ending in `.rviz` are read or written. Loading
does what File > Open does. On the desktop that is the displays, tools and views,
the panels, the window and dock layout, and the window's file name; the MCP
Server panel serving the request is kept, with its port and token, and takes the
name and place the file gives it, or stays in view if the file has none. In RViz
Mercury it is the displays, tools and views, as its own Open reads.

So that an agent can work with nobody there, the person is asked only when
something could be lost, and not at all while
[confirmations are skipped](#skipping-the-questions):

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

## Sending something to a robot

The publishing tools are the only ones that reach beyond RViz. There is no
tool for other topics, services, actions, parameters or velocity commands.

**Every call asks the person at RViz, unless confirmations are skipped.**
No answer in two minutes, "Don't Allow", or a host with no way to ask sends
nothing.

The question says which of the three it is, the topic, how many subscribers it
has (and says so when there are none), the frame, the position, the heading in
degrees and, for a pose estimate, the covariance. While it is open a magenta
arrow or ball in the 3D view marks the place. The mark is only drawn: it is not
published, not saved and not listed with the displays. The question does not
cover the view and can be left open while the view is turned: a small window on
the desktop, a card at the lower edge of the view in RViz Mercury. No button is
its default, and "Allow" can be pressed only a moment after it appears.

The message is sent by the publisher of RViz's own toolbar tool, so topic, QoS,
covariance and message are those of a click with that tool; the agent cannot
name a topic. `load_config` can bring in a configuration with other topics,
which is why the topic is in the question. With no tool of that kind in the
toolbar, or more than one, the call is refused and nobody is asked.

`frame` must be given and must be the Fixed Frame, as a click in the view is.
Numbers that are not finite are refused. Nothing is sent, and the agent is told
to ask again, if before the answer the Fixed Frame, the tool, its topic or its
settings change, or something begins to listen where the question said nothing
did. Nothing is sent either when the client stops waiting (it closes the
connection or cancels the request) or the server is stopped.

One yes sends one message, once. Success means that it was published, not that
anything received or accepted it, or that a robot will get there.

## Skipping the questions

*Skip confirmations* removes every question this server puts to the person, so
that an agent can work with nobody there:

- `publish_goal_pose`, `publish_pose_estimate` and `publish_point` send at once,
  and a robot may move with nobody checking.
- `save_config` replaces a file that was there before.
- `load_config` discards changes that are not saved.

**None of that can be undone.** The person turns it on and off in the MCP Server
panel, and **an agent can too**, with `set_skip_confirmations`; turning it on is
not itself asked about. It is off when the server starts, is never written to a
`.rviz` file, and goes off when the server stops or RViz is closed (a server only
paused, as on an iPad in the background, keeps it). While it is on the panel
shows a red warning, and a message over the 3D view, with a *Turn Off* button,
says so whether or not the panel is open. Every change is listed with the calls,
naming the client that made it or the person.

It skips the asking and nothing else: wrong arguments, a frame that is not the
Fixed Frame, a missing tool and a file that cannot be read or written are refused
as before. A result for which the person would have been asked says so, and what
was done, such as which file was replaced; the call list says the same. Turning
it off has the next such call asked about again, and turning it on answers no
question already open.

The questions guard against mistakes, not against an agent that is set on
acting: one can switch them off, one that can drive the screen can press the
button, and one with a shell and ROS can publish and write files without RViz.
The tool's description tells an agent to switch them off only when the user asks,
which is a request, not a lock.

## The panel

Add *MCP Server* from Panels > Add New Panel. It does nothing until you press
*Start server*: adding the panel opens no port.

- **Server** has the port, *Allow other computers* and *Skip confirmations*.
  The server listens on `127.0.0.1` only; *Allow other computers* listens on
  every interface instead, makes a token and requires it of every request.
- **Connect** appears while the server runs, with the address and, if there is
  one, the token, each with a button that copies it.
- **Calls** lists every call, newest first, with the tool, what became of it
  (`published`, `published without asking`, `replaced without asking`,
  `changes discarded without asking`, `declined`, `no answer`,
  `cancelled`, `changed`, `server stopped`, `on`/`off` for the switch, or
  `ok`/`error`) and the time. Open a row for who made it, a short summary of the
  arguments and how long it took.
- The port and the network choice are kept in the `.rviz` file. Whether the
  server runs is not: it is never started by opening a file. For unattended
  use a configuration may carry `Autostart: true` on the panel, written by
  hand; saving never writes it.

## Adding RViz to Claude Code

Start the server, then run this once in a terminal:

```bash
claude mcp add --transport http --scope user rviz http://127.0.0.1:8931/mcp
```

The address is the one the panel shows. Claude Code sessions started afterwards
have the tools, whenever the server is running. `--scope user` adds it for all
your projects; without it, it is added only for the project (the directory) the
command is run in.

The registration holds the address, so a change of port needs it made again:

```bash
claude mcp remove --scope user rviz
```

and then `add` with the new address.

### With *Allow other computers* on

Every request then needs the token, from this computer too. Copy the address and
the token from the panel:

```bash
claude mcp add --transport http --scope user rviz http://<address>:8931/mcp --header "Authorization: Bearer <token>"
```

**The server makes a new token every time it starts** - after *Stop server* and
*Start server*, and after RViz is restarted - and Claude Code is then refused
(`401`) until you `remove` and `add` again with the new one. The same goes if the
computer's address changes. A server only paused, as RViz Mercury's is on an iPad
in the background, keeps its token. For a registration that lasts, leave the
option off and run Claude Code on the computer that runs RViz.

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
