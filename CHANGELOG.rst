^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
Changelog for package rviz_mcp_server
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

Forthcoming
-----------
* The panel has *Start automatically*, a setting of the person's that is not kept
  in ``.rviz`` files. A server started that way accepts only this computer.
* ``Autostart: true`` in a ``.rviz`` file no longer starts the server.
* On macOS a second server is no longer started on a port already in use when one
  of the two is open to the network and the other is not.

0.1.0 (2026-12-24)
------------------
* First release: an MCP server as an RViz panel, for ROS 2 Jazzy.
* An AI agent can read the displays and their status, the global options, the TF
  tree and the 3D view; change displays, the view and the current tool; and read,
  save and load ``.rviz`` files.
* Goals, pose estimates and clicked points are sent only once the person at RViz
  allows them, unless confirmations are switched off.
* Contributors: Lu Zhiyuan
