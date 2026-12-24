# rviz_mcp_server

A [Model Context Protocol](https://modelcontextprotocol.io/) server for RViz:
an AI agent connected to it can see what RViz is showing, change it, and, with
your yes, move your robot: send a goal, press the buttons of the Navigation 2 and
MoveIt panels, or drag an arm's interactive marker.

Typical use: "Why does my LaserScan not show?" The agent finds `No transform from
[laser] to [map]` in the display's status and says which transform is missing.
Or "Move the gripper 10 cm up": it drags the marker, presses *Plan* and, if that
succeeds, *Execute*.

It does not reach topics, services, parameters or bags otherwise; other MCP
servers do, and this one is meant to be used beside them.

![A simulated TurtleBot driving to a goal the AI sent, between the Navigation 2 panel and the MCP Server panel, which lists the AI's calls](docs/images/rviz_mcp_server.png)

**TurtleBot3 with Navigation 2:** send a goal, then cancel it from the panel.

https://github.com/user-attachments/assets/fb448816-11bd-41e3-9c31-4d8ef59b0397

**Panda arm with MoveIt 2:** raise the gripper 10 cm, planning before executing.

https://github.com/user-attachments/assets/9c225e6a-d620-4188-99aa-4b66fba134c5

Both are simulated and shown at real speed. A script clicks *Allow* here;
normally you do.

> [!WARNING]
> **Whoever can connect can use it.** By default the server listens only on this
> computer and asks for no password, so any program on this computer can
> connect. With *Allow other computers* it listens on every network interface,
> protected only by a token, over plain HTTP: **nothing is encrypted**, and
> whoever can watch the network can read the token. Use that only on a network
> you trust. A yes at RViz is needed to move a robot, but
> [that can be switched off](#skipping-the-questions), by the AI too.

## Install

### The .deb package

For Ubuntu 24.04 with ROS 2 Jazzy installed from the ROS apt repository, and
nothing else. `dpkg --print-architecture` says which of the two you need:
`amd64` for the usual PC, `arm64` for a 64-bit ARM computer.

Download `ros-jazzy-rviz-mcp-server_0.2.0-0noble_<architecture>.deb` from
[Releases](https://github.com/nicholaslu/rviz_mcp_server/releases), then in the
directory it was saved to:

```bash
sudo apt update
sudo apt install ./ros-jazzy-rviz-mcp-server_0.2.0-0noble_amd64.deb
```

`apt` brings what it depends on. The same command updates an older version.
Start RViz as usual:

```bash
source /opt/ros/jazzy/setup.bash
rviz2
```

To remove it:

```bash
sudo apt remove ros-jazzy-rviz-mcp-server
```

### From source

On ROS 2 Jazzy. Tested on Ubuntu 24.04 (in the `osrf/ros:jazzy-desktop`
container) and on macOS 27 with Jazzy built from source; no other ROS
distribution has been tried.

```bash
mkdir -p ~/ros2_ws/src
cd ~/ros2_ws/src
git clone https://github.com/nicholaslu/rviz_mcp_server.git
cd ~/ros2_ws
source /opt/ros/jazzy/setup.bash
rosdep update
rosdep install --from-paths src --ignore-src -y
colcon build --packages-select rviz_mcp_server
source install/setup.bash
rviz2
```

`rosdep` needs `sudo rosdep init` once on a computer that has not used it.

## Start and connect

1. Start RViz and add *MCP Server* from Panels > Add New Panel. Adding the panel
   opens no port, unless you have ticked *Start automatically* before.
2. Press *Start server*.
3. Connect your agent to the address the panel shows. For Claude Code, run once
   in a terminal:

```bash
claude mcp add --transport http --scope user rviz http://127.0.0.1:8931/mcp
```

Claude Code sessions started afterwards have the tools whenever the server is
running. `--scope user` adds it for all your projects; without it, only for the
directory the command is run in. The registration holds the address, so after a
change of port run `claude mcp remove --scope user rviz` and add it again.

With *Start automatically* ticked, the server starts whenever the panel is
created: when RViz opens a file that has it, or when you add it. A server started
this way accepts only this computer, whatever the file says, and after you press
*Stop server* opening a file does not start it again until you start it yourself
or restart RViz. The choice is yours on this computer and is not written into
`.rviz` files.

Opening a file with File > Open stops a running server, because RViz makes its
panels anew; with *Start automatically* it starts again, for this computer only.
An agent's `load_config` does not interrupt it.

The port and the network choice are kept in the `.rviz` file, and whether the
server runs is not. So a file from someone else can come with *Allow other
computers* ticked: look before you press *Start server*.

### From another computer

The server listens on this computer only. With *Allow other computers* on, it
listens on every network interface, and every request needs the token, from this
computer too. Copy both from the panel:

```bash
claude mcp add --transport http --scope user rviz http://<address>:8931/mcp --header "Authorization: Bearer <token>"
```

**The server makes a new token every time it starts**, and Claude Code is then
refused (`401`) until you `remove` and `add` again. The same goes if the
computer's address changes. For a registration that lasts, leave the option off
and run Claude Code on the computer that runs RViz.

## What it can do

Only the three `publish_` tools and `operate` do anything outside RViz: they can
move a robot. The others read RViz or change what it shows.

| Tool | What it gives |
|---|---|
| `list_displays` | Each display's name, class, whether it is enabled, and its status: the worst level and every message, such as `No transform from [laser] to [map]` |
| `get_display` | One display's whole property tree, each property with name, type, value and description |
| `get_global_options` | Fixed frame, background color, frame rate, the global status, and whether RViz is paused |
| `set_fixed_frame` | Changes the fixed frame; nothing is published and no robot moves |
| `list_tf_frames` | The TF frames with their parents, and whether each has a transform to the fixed frame, with the reason when it does not |
| `capture_view` | A PNG of the 3D view, or with `display`, of an Image or Camera display's window, scaled to at most `max_width` pixels |
| `pick` | What is at a pixel, or in a rectangle, of `capture_view`'s picture of the 3D view: the 3D point in the fixed frame, and each object there with its display and what the Selection panel shows. It selects them, as the Select tool does |
| `list_display_classes` | The kinds of display that can be added, with the message types each takes |
| `add_display` | As the Displays panel's Add or Duplicate: by `class_id`, by `topic` (which picks the class), or `copy_of` another, with the name, group and properties in the same call. Nothing is added if any part is wrong |
| `remove_display`, `set_display_enabled` | As Remove and the checkbox |
| `rename_display`, `move_display` | Renames; reorders, and moves into or out of a group |
| `set_property` | One setting or several of a display or of Global Options (`Topic`, `Topic/Reliability Policy`, `Color`, ...), each checked against its kind; read-only ones are refused |
| `reset` | Clears what one display has received, or without a `display`, as RViz's Reset button: all displays, TF and the time |
| `get_view`, `set_view` | The view type, camera settings and saved views; change the type and the settings |
| `edit_saved_view` | Keeps the current view under a name, as the Views panel's Save, or renames or removes a saved view; `set_view` switches to one with `saved` |
| `list_tools`, `set_current_tool` | The tools with their settings, which is current, and the classes that can be added. A tool acts only when the person clicks in the view |
| `edit_toolbar` | Adds or removes a tool, as the toolbar's + and -; `set_property` with `tool` changes its settings, such as the topic that `publish_goal_pose`, and your own clicks, send to |
| `set_paused` | The Time panel's Pause. TF and Axes displays stand still, but new messages are still shown, and markers go on moving with TF |
| `list_panels`, `edit_panels` | The panels and whether each is shown; adds a panel, or shows, hides or removes one. The panel the server runs in is not closed, and Nav2's Selector and Docking panels are not removed, since destroying them crashes RViz |
| `read_config` | The configuration as it is, or a `.rviz` file's contents |
| `save_config`, `load_config` | Write or load a `.rviz` file. The person at RViz is asked **when something could be lost** |
| `read_controls` | The buttons, fields and texts of a panel another package adds, such as Nav2's, of a window a display opens, such as MoveIt's *MotionPlanning*, or of a dialog that is open. Without a `window`, lists them. Passwords are not read |
| `list_interactive_markers` | The markers that can be dragged, clicked or have a menu, such as the one on a robot arm's end effector: the pose, how the controls move it and the menu |
| `operate` | Up to ten steps in one call: press a button, set a control, drag or click an interactive marker, choose from its menu. Stops at the first step that does not come out as asked, and says what then changed. Asks |
| `publish_goal_pose` | As 2D Goal Pose: `x`, `y`, `yaw` (radians) in `frame`. `tool` sends it through another tool instead: through Nav2's own, its panel can follow and cancel the navigation. Asks |
| `publish_pose_estimate` | As 2D Pose Estimate, the same arguments; it moves where the robot thinks it is. Asks |
| `publish_point` | As Publish Point: `x`, `y`, `z` in `frame`. Asks |
| `set_skip_confirmations` | Turns every question off (`enabled: true`) or on again; without `enabled` it says how it is |

## Confirmations and safety

You are asked at RViz before anything is sent to a robot, before a panel or a
marker is worked for you, and before something could be lost:

| Call | Asked? |
| --- | --- |
| `publish_goal_pose`, `publish_pose_estimate`, `publish_point` | Every time |
| `operate` | Every time, once for all its steps, which are listed |
| `load_config`, no changes that are not saved | No |
| `load_config`, changes that are not saved, or no telling | Yes |
| `save_config` to a file that does not exist | No |
| `save_config` over a file that exists | Yes |
| `save_config` over a file this server made since it was started, unchanged by anything else | No |

No answer in two minutes, or *Don't Allow*, does nothing. One yes sends one
message, or takes the steps that were listed; success means that it was published
or the controls were worked, not that the robot did it. While you are asked, the
place is marked in the 3D view, and the controls are outlined. An agent may save your unsaved work into a new file and then load another
over it without asking: nothing is lost, but it is in the new file, not the one
that was open.

**RViz cannot tell what a button or a menu item does**, and nor can this server:
the question says what will be pressed, not what comes of it. That can be more
than moving a robot. RViz itself runs a program when an interactive marker's menu
item is made to, whatever node published the marker. The question says so where
there is a button or a menu item among the steps.

`set_current_tool` can make 2D Goal Pose, 2D Pose Estimate or Publish Point
current. That sends nothing, but your next click in the view then does, and can
move a robot.

### Skipping the questions

*Skip confirmations* removes every question, so that an agent can work with
nobody there: robot messages are sent and panels and markers worked with nobody
checking, **which may also run programs on this computer**, `save_config` replaces
files and `load_config` discards changes that are not saved. **None of that can be
undone.**

You turn it on and off in the panel, and **an agent can too**, with
`set_skip_confirmations`; turning it on is not itself asked about. It is off when
the server starts, is never written to a `.rviz` file, and goes off when the
server stops or RViz is closed. While it is on the panel shows a red warning, and
a message over the 3D view, with a *Turn Off* button, says so whether or not the
panel is open. Every change is listed with the calls, naming who made it.

**The questions guard against mistakes, not against an agent that is set on
acting**: one can switch them off, one that can drive the screen can press the
button, and one with a shell and ROS can publish and write files without RViz.
The tool's description tells an agent to switch them off only when you ask,
which is a request, not a lock.

### Who can connect

The server listens on `127.0.0.1` unless you allow other computers, and will not
listen elsewhere without a token. Requests from web pages of other origins are
refused. Anyone who holds the token can do all of the above, so treat it as a
password; the connection is not encrypted.

## More

- [How it behaves](docs/behaviour.md): what the panel shows, saving and loading,
  and what is sent to a robot
- [Design](docs/design.md): the parts, the protocol and the checks on requests
- [Development](docs/development.md): building, tests and a broken scene to try

## License

[Apache 2.0](LICENSE), Copyright 2026 Lu Zhiyuan. The package carries
[cpp-httplib](third_party/httplib/LICENSE) and
[nlohmann/json](third_party/nlohmann/LICENSE.MIT), and the
[Model Context Protocol logo](icons/NOTICE.md) as its icon, all under the MIT
license.
