# Design

## The parts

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
another application can put its own. One does, the author's RViz app for macOS
and iPad, called RViz Mercury in the source and not released. `rviz_mcp_panel` is
the RViz panel. The tools need RViz; the panel needs it built with widgets.

The host is given the one thing only an application knows: how to run a task on
the thread that may touch RViz. The panel does it with Qt; an application without
Qt's event loop does it with its own, such as Grand Central Dispatch.

Except for `read_controls` and `operate`'s part in panels, which are about widgets
and left out where there are none, the tools use Qt only through the types RViz's
own headers expose (`QString`, `QVariant`, `QColor`, `QObject`), so they build
against a substitute for Qt that provides those. They use none of Qt's image, buffer, file or random-number
classes: `capture_view` has RViz write a PNG and reads it back, takes the size
from its header, shrinks it to `max_width` with a small PNG reader, resampler and
writer (`png_image.hpp`, on the system's zlib) and encodes it in base64 itself.
The same code runs wherever the server does.

A tool runs on RViz's thread and must not hold it up. One that takes time, as
`operate` does to drag a marker, returns after each part what to do next and
after how long; the endpoint waits in between, and stops it if the client has
gone, the server stops, or it was not asked about and *Skip confirmations* is
turned off.

## What the model is told

The server's instructions (`McpHost::instructions()`) say once what holds for
several tools. A tool's description keeps what is needed to decide on that call,
as not every client passes the instructions to the model.

## Protocol

Revision 2026-07-28 of MCP has no handshake and no sessions: every request
carries its own protocol version and client identity. This server speaks it,
and also the handshake revisions before it (2025-11-25 to 2025-03-26), without
sessions, because clients in the field still use them. There is no official C++
SDK, so this implements the part a tools-only server needs: `server/discover`,
`tools/list`, `tools/call`, `ping`, and `initialize` for the older clients.

Streamable HTTP, one endpoint, POST only; `GET` and `DELETE` get `405`.
Responses are always a single JSON object, never a stream.

## Checks on requests

- Before it binds, the listener connects to the port on this computer and takes
  it for used if anything answers. macOS alone would not say: it binds a loopback
  listener beside one on every interface, where Linux refuses.
- The listener binds `127.0.0.1` unless told otherwise, and refuses to bind
  anything else without a token. The token is checked as a bearer token on
  every request.
- The `Origin` header is validated on every request, whatever the method:
  loopback origins and the ones the host lists are served, the rest get `403`.
  That is the defense against DNS rebinding from a web page.
- A request's body may be 1 MiB at most, sent in chunks too; a compressed one
  is refused with `415` rather than unpacked. At most 100 headers of 8 KiB each
  are read, and reading or writing may stall for 10 seconds.
- There is no check of the `Host` header. A page that reaches this server by DNS
  rebinding still sends its own `Origin` with a POST, and is refused by that.
- Each call is reported to an observer with the client's name, the tool and a
  short summary of the arguments, for the host to show.
