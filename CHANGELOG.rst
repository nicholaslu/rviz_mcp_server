^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
Changelog for package rviz_mcp_server
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

Forthcoming
-----------
* An application that shows other packages' panels in a way of its own can give
  the server their controls: ``McpHost::Application::make_controls``.
* ``operate`` no longer reports a failure after choosing a row of a list with
  several columns by its first one.

0.2.0 (2026-12-25)
------------------
* Panels of other packages and interactive markers can be worked: Navigation 2's
  panels, MoveIt's *MotionPlanning*, an arm's end effector marker.
  ``read_controls`` and ``list_interactive_markers`` show what there is;
  ``operate`` presses buttons, sets values, drags markers and chooses from their
  menus, up to ten steps after one question that lists them.
* ``publish_goal_pose`` can send through another goal tool, such as Navigation
  2's, whose panel then shows the progress and can cancel.
* What a person can do in the Displays panel, an agent can too: ``add_display``
  takes a topic, properties and a group, and duplicates a display;
  ``rename_display``, ``move_display`` and ``reset`` are new; ``set_property``
  sets several properties at once; ``list_display_classes`` gives the message
  types each class takes.
* So with the toolbar, the panels, the saved views and pausing:
  ``edit_toolbar``, ``list_panels``, ``edit_panels``, ``edit_saved_view`` and
  ``set_paused``.
* ``pick`` reads the 3D point and the objects at a place in the view, and
  ``capture_view`` can capture an Image or Camera display's window. Its pictures
  are opaque now.
* Changed: results are shorter. They are not indented, and ``add_display`` and
  ``set_property`` leave out the properties' descriptions, which ``get_display``
  still gives.
* Changed: while a dialog is open in RViz, displays, tools and panels are not
  removed and no configuration is loaded, as RViz crashed when what had opened the
  dialog was gone.
* Fixed: a question could not be answered while a dialog was open, and was off the
  screen when RViz's window was taller than that.
* Fixed: ``add_display`` could not add InteractiveMarkers where MoveIt is loaded.
* Contributors: Lu Zhiyuan

0.1.0 (2026-12-24)
------------------
* First release: an MCP server as an RViz panel, for ROS 2 Jazzy.
* An AI agent can read the displays and their status, the global options, the TF
  tree and the 3D view; change displays, the view and the current tool; and read,
  save and load ``.rviz`` files.
* Goals, pose estimates and clicked points are sent only once the person at RViz
  allows them, unless confirmations are switched off.
* The panel can start the server automatically, for this computer only; that
  choice is the person's and is not kept in ``.rviz`` files.
* Contributors: Lu Zhiyuan
