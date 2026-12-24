^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
Changelog for package rviz_mcp_server
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

Forthcoming
-----------
* ``add_display`` can take a topic, from which it picks the display class,
  properties and a group, and can copy a display.
* ``list_display_classes`` gives the message types each class takes, and lists
  Group.
* ``set_property`` can set several properties at once.
* New tools ``rename_display``, ``move_display`` and ``reset``.
* Results take fewer bytes: they are no longer indented, and ``add_display`` and
  ``set_property`` leave out the properties' descriptions, which
  ``get_display`` still gives.
* ``capture_view`` can capture an Image or Camera display's window.
* Pictures from ``capture_view`` are opaque; a Camera display's window could
  come out see-through.
* New tool ``pick`` reads the 3D point and the objects at a place in the view.
* New tool ``edit_saved_view``, and ``set_view`` can switch to a saved view.
* New tool ``edit_toolbar``; ``list_tools`` gives each tool's settings, and
  ``set_property`` changes them.
* New tools ``list_panels`` and ``edit_panels``.
* New tool ``set_paused``, and ``get_global_options`` says whether RViz is
  paused.
* The question about a goal, a pose estimate or a point can be answered while a
  dialog is open in RViz; before, it could not be clicked. It stays on the screen
  when RViz's window is taller than that.
* New tools ``read_controls``, for the panels other packages add and for dialogs,
  ``list_interactive_markers``, and ``operate``, which works both: it presses
  buttons, sets values, drags markers and chooses from their menus, after one
  question that lists the steps.
* ``publish_goal_pose`` can send through another goal tool, such as Navigation
  2's, whose panel can then cancel it.
* Displays, tools and panels are not removed, nor a configuration loaded, while a
  dialog is open: what opened it was destroyed, and RViz crashed.
* ``add_display`` can add InteractiveMarkers where MoveIt is loaded.
* ``list_panels`` leaves out windows that MoveIt's displays open for themselves.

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
