^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
Changelog for package rviz_mcp_server
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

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
