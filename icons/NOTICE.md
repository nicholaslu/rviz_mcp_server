# Icons

`classes/MCP Server.svg` is the Model Context Protocol logo, shown beside the
*MCP Server* panel in RViz's Add New Panel dialog. RViz finds a class's icon at
`package://<package>/icons/classes/<ClassName>.svg`.

- Source: https://commons.wikimedia.org/wiki/File:Model_Context_Protocol_logo.svg
  (downloaded from upload.wikimedia.org, 973 bytes)
- Changed here: a white outline is drawn under the three strokes, and the view box is
  widened to hold it. The strokes themselves, in black, are the original paths. The
  original is in the file's history, at the commit that added it.
- Author: Model Context Protocol
- Licence: MIT (Expat), as given on the Wikimedia Commons file page
- The page also carries a trademark notice: the licence covers the file, not the
  mark. The logo is used here only to identify the Model Context Protocol.

The original is black strokes on a transparent ground, which cannot be seen on a dark
theme, and RViz has no way to choose an icon by theme. The outline is what RViz's own
Grid icon does: a dark shape with white round it, readable on either ground.
