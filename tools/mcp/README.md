# ares MCP server

Lets an MCP client such as Claude Code drive a running copy of ares: load games, press buttons for an exact
number of frames, take screenshots, use save states, and change settings while a game is running.

It has two parts:

- **The control server inside ares** (`desktop-ui/control`). Off by default. Turn it on with
  *Settings > Developer > Control Server*, or for one run with
  `--setting Developer/ControlServerEnabled=true`. The port is `Developer/ControlServerPort` (9124).
- **`ares_mcp.py`**, which exposes it as MCP tools. `ares_launch` turns the control server on by itself.

## Setup

```
pip install -r requirements.txt
claude mcp add ares --env ARES_EXE=C:/path/to/ares.exe -- python C:/path/to/ares/tools/mcp/ares_mcp.py
```

## Good to know

- Setting changes are temporary unless made with `permanent=True`; temporary values are never written to
  `settings.bml`. Settings that decide who can connect to ares can only be changed in ares.
- `ares_play` always ends paused. Booting a game can vary by a frame between runs, so load a save state first when
  a result has to be exactly repeatable.
- Only one client can be connected at a time.
- `protect_saves=True` plays a temporary copy of the ROM and its saves, so that testing cannot change the originals.
- `ares_log` shows what an N64 homebrew game prints with `debugf`, for an ares started by `ares_launch`.
- While a client is connected, ares keeps running when its window loses focus.

## Security

The control server only listens on this computer (`[::1]`), and refuses web browsers. There is no password: while it
is on, any program running on this computer can control ares, including loading files and writing `.png` files with
your permissions. Leave it off when you are not using it.

The protocol is described in `desktop-ui/control/control.hpp`.
