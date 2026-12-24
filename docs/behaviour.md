# How it behaves

## The panel

- **Server** has the port, *Allow other computers* and *Skip confirmations*.
- **Connect** appears while the server runs, with the address and, if there is
  one, the token, each with a button that copies it.
- **Calls** lists every call, newest first, with the tool, what became of it
  (`published`, `published without asking`, `replaced without asking`,
  `changes discarded without asking`, `declined`, `no answer`,
  `cancelled`, `changed`, `server stopped`, `on`/`off` for the switch, or
  `ok`/`error`) and the time. Open a row for who made it, a short summary of the
  arguments and how long it took.
- The panel saves the port and the network choice into the `.rviz` file.
  *Start automatically* is not part of it: it is kept for the person, as
  `StartAutomatically` in `~/.config/rviz_mcp_server/rviz_mcp_server.ini`.
- A server that starts by itself has *Allow other computers* unticked first, so
  the file's choice of the network takes effect only when a person starts it.
  If the port is taken, the panel says so; no box opens.
- `load_config` keeps the panel and what it serves. RViz's own File > Open makes
  every panel anew, which stops a running server; with *Start automatically* the
  new panel starts one again, for this computer only, unless the person had
  stopped it and not started it since.

An application that only pauses the server, as one on an iPad must in the
background, keeps its token and *Skip confirmations*.

## Saving and loading

Only absolute paths (or `~/...`) ending in `.rviz` are read or written. Loading
does what File > Open does. On the desktop that is the displays, tools and views,
the panels, the window and dock layout, and the window's file name; the MCP
Server panel serving the request is kept, with its port and token, and takes the
name and place the file gives it, or stays in view if the file has none. In an
application without widgets it is the displays, tools and views, as its own Open
reads.

"Saved" means written whole to some file, not necessarily the open one. It is
judged by RViz's own mark together with the server's record of what its tools
changed, as RViz does not notice changes made just after a load. `save_config` to
another file than the open one leaves the window marked as modified, so closing
RViz still asks about the open file; the copy is remembered until anything
changes. No answer in two minutes, or no, leaves everything as it was, and the
reply says what can be done without asking. The check is made again as the file
is written or loaded.

## Sending something to a robot

The publishing tools are the only ones that reach beyond RViz. There is no
tool for other topics, services, actions, parameters or velocity commands.

**Every call asks the person at RViz, unless confirmations are skipped.**
No answer in two minutes, "Don't Allow", or a host with no way to ask sends
nothing.

The question names what would be sent in its title, then the topic, the position
with its frame and, for a pose, the heading in degrees; it says so when nothing is
listening on the topic. While it is open a magenta arrow or ball in the 3D view
marks the place. The mark is only drawn: it is not published, not saved and not
listed with the displays. The question does not cover the view and can be left
open while the view is turned: on the desktop it is a small window of its own.
No button is its default, and "Allow" can be
pressed only a moment after it appears.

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

*Skip confirmations* skips the asking and nothing else: wrong arguments, a frame
that is not the Fixed Frame, a missing tool and a file that cannot be read or
written are refused as before. A result for which the person would have been
asked says so, and what was done, such as which file was replaced; the call list
says the same. Turning it off has the next such call asked about again, and
turning it on answers no question already open.

## The TF tree

The parent of a frame comes from the TF buffer behind RViz's TF transformer,
as RViz's own TF display gets it. With another transformer in use there are
frame names and no tree, and the result says so.
