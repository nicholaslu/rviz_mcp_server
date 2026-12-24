#!/usr/bin/env bash
# Check a built package on a clean Ubuntu 24.04 with ROS 2 Jazzy, as root: it
# installs and removes packages, so it is meant for a container.
#
#   ci/check_deb.sh <package.deb>
#
# Installs it with its dependencies, starts RViz with the panel under a virtual
# display, asks the server for its version, its tools and a picture of the view,
# then removes the package and installs it twice more.
set -euo pipefail

deb=$(readlink -f "${1:?usage: ci/check_deb.sh <package.deb>}")
name=ros-jazzy-rviz-mcp-server
export DEBIAN_FRONTEND=noninteractive
apt-get update
apt-get install -y xvfb xauth
apt-get install -y "$deb"
dpkg -s "$name" | grep -E '^(Version|Architecture|Depends):'
files=$(dpkg -L "$name")
version=$(dpkg-query -W -f='${Version}' "$name")

home=$(mktemp -d)
mkdir -p "$home/.config/rviz_mcp_server"
printf '[General]\nStartAutomatically=true\n' > "$home/.config/rviz_mcp_server/rviz_mcp_server.ini"
cat > "$home/panel.rviz" <<'RVIZ'
Panels:
  - {Class: rviz_mcp_server/MCP Server, Name: MCP Server}
Visualization Manager:
  Displays:
    - {Class: rviz_default_plugins/Grid, Enabled: true, Name: Grid}
  Global Options: {Fixed Frame: map}
RVIZ
cat > "$home/ask.py" <<'PY'
import base64, json, sys, time, urllib.request
def post(method, params=None):
    body = json.dumps({"jsonrpc": "2.0", "id": 1, "method": method, "params": params or {}}).encode()
    request = urllib.request.Request("http://127.0.0.1:8931/mcp", body, {"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(request, timeout=30))["result"]
for attempt in range(90):
    try:
        tools = post("tools/list")["tools"]
        break
    except OSError:
        time.sleep(1)
else:
    sys.exit("the panel's server did not answer")
assert len(tools) == 34, f"{len(tools)} tools"
version = post("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "check", "version": "0"}})["serverInfo"]["version"]
assert version == sys.argv[1], f"the server says it is {version}, the package {sys.argv[1]}"
time.sleep(3)
picture = [c for c in post("tools/call", {"name": "capture_view", "arguments": {}})["content"] if c["type"] == "image"]
size = len(base64.b64decode(picture[0]["data"]))
assert size > 1000, f"a picture of {size} bytes"
print(f"version {version}; {len(tools)} tools; capture_view gave a picture of {size} bytes")
PY
# Nothing but ROS itself is sourced, as after an install by hand.
HOME=$home VERSION=${version%%-*} LIBGL_ALWAYS_SOFTWARE=1 timeout 200 xvfb-run -a bash -c '
  source /opt/ros/jazzy/setup.bash
  rviz2 -d "$HOME/panel.rviz" > "$HOME/rviz.log" 2>&1 &
  pid=$!
  trap "kill $pid 2>/dev/null; wait $pid 2>/dev/null || true" EXIT
  python3 "$HOME/ask.py" "$VERSION" || { tail -30 "$HOME/rviz.log"; exit 1; }
'

apt-get remove -y "$name"
left=0
while read -r path; do
  if [[ -f $path || -L $path || ($path == */rviz_mcp_server && -e $path) ]]; then
    echo "left behind: $path"
    left=1
  fi
done <<< "$files"
[[ $left == 0 ]]
apt-get install -y "$deb"
apt-get install -y --reinstall "$deb"
dpkg --verify "$name"
echo "installed, checked, removed cleanly and installed again: $(basename "$deb")"
