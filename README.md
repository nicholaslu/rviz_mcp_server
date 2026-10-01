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

The tools that read RViz, and the RViz panel that hosts the server, come in
later commits.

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

An ordinary ament package; `BUILD_SHARED_LIBS=OFF` gives a static library for
iOS. `nlohmann/json` and `cpp-httplib` are single headers, vendored under
`third_party/` with their licences, so nothing has to be found on the machine
and an iOS build has nothing to cross-compile for them.

```bash
colcon build --packages-select rviz_mcp_server --cmake-args -DBUILD_TESTING=ON
```

The tests need no RViz and no network beyond the loopback interface.
