"""
ares MCP server.

Lets an MCP client (Claude Code, Claude Desktop, ...) drive a running copy of ares: load games, press
buttons for an exact number of frames, take screenshots, and change settings. It talks to the control
server built into ares (desktop-ui/control), which only listens on this computer and is off by default.

Run:   python ares_mcp.py          (stdio transport)
Env:   ARES_EXE           ares executable for ares_launch (must be a build with the control server)
       ARES_CONTROL_PORT  control server port, default 9124
"""

from __future__ import annotations

import os
import shutil
import socket
import subprocess
import tempfile
import threading
import time
from typing import Any

try:  # mcp >= 2
    from mcp.server.mcpserver import Image, MCPServer as _Server
    from mcp.server.mcpserver.exceptions import ToolError
except ImportError:  # mcp 1.x
    from mcp.server.fastmcp import FastMCP as _Server, Image
    from mcp.server.fastmcp.exceptions import ToolError

PORT = int(os.environ.get("ARES_CONTROL_PORT", "9124"))
EXE = os.environ.get("ARES_EXE", "")
MAX_FRAMES = 36000
LOG = os.path.join(tempfile.gettempdir(), f"ares-control-{PORT}.log")
COPIES = os.path.join(tempfile.gettempdir(), "ares-test-copies")
SAVES = (".ram", ".eeprom", ".flash", ".pak", ".rtc")


class AresError(Exception):
    pass


class NotRunning(AresError):
    pass


def _escape(text: str) -> str:
    return text.replace("\\", "\\\\").replace("\t", "\\t").replace("\n", "\\n").replace("\r", "\\r")


def _unescape(text: str) -> str:
    out, chars = [], iter(text)
    for c in chars:
        if c == "\\":
            c = next(chars, "\\")
            c = {"t": "\t", "n": "\n", "r": "\r"}.get(c, c)
        out.append(c)
    return "".join(out)


class Ares:
    """One connection to ares, reopened when needed. ares serves a single client at a time."""

    def __init__(self, port: int = PORT):
        self.port = port
        self.lock = threading.RLock()
        self.sock: socket.socket | None = None
        self.buffer = b""
        self.next_id = 1

    def close(self) -> None:
        with self.lock:
            if self.sock:
                self.sock.close()
            self.sock, self.buffer = None, b""

    def _connect(self) -> None:
        try:
            self.sock = socket.create_connection(("::1", self.port), timeout=2)
        except OSError as e:
            self.sock = None
            raise NotRunning(
                f"Unable to reach ares on port {self.port}. Start it with ares_launch, or turn on "
                "Settings > Developer > Control Server in ares. ares accepts one client at a time."
            ) from e
        self.buffer = b""
        try:
            self.sock.sendall(b"ares-control 1\n")
            self._reply("0", 5)
        except (AresError, OSError) as e:
            self.close()
            raise NotRunning(f"Something is listening on port {self.port}, but it did not answer as ares: {e}") from e

    def _reply(self, wanted: str, timeout: float) -> list[str]:
        deadline = time.monotonic() + timeout
        while True:
            while b"\n" in self.buffer:
                line, self.buffer = self.buffer.split(b"\n", 1)
                fields = [_unescape(f) for f in line.decode("utf-8", "replace").split("\t")]
                if fields[0] != wanted:
                    continue  # late reply to a request which timed out
                if fields[1] == "ok":
                    return fields[2:]
                raise AresError(fields[2] if len(fields) > 2 else "unknown error")
            left = deadline - time.monotonic()
            if left <= 0:
                raise TimeoutError
            self.sock.settimeout(left)
            data = self.sock.recv(65536)
            if not data:
                raise ConnectionError("ares closed the connection")
            self.buffer += data

    def call(self, *command: Any, timeout: float = 10) -> list[str]:
        with self.lock:
            fresh = self.sock is None
            if fresh:
                self._connect()
            request = str(self.next_id)
            self.next_id += 1
            line = "\t".join(_escape(str(f)) for f in (request, *command)) + "\n"
            try:
                self.sock.sendall(line.encode())
                return self._reply(request, timeout)
            except TimeoutError:
                raise AresError(
                    f"ares did not finish '{command[0]}' within {timeout:.0f}s. It may be waiting on a dialog box "
                    "or halted in the debugger: check ares_status."
                ) from None
            except OSError as e:
                self.close()
                raise NotRunning(f"Lost the connection to ares ({e}); it may have been closed or have crashed.") from e

    def fields(self, *command: Any, timeout: float = 10) -> dict[str, str]:
        return dict(f.split("=", 1) for f in self.call(*command, timeout=timeout))


ares = Ares()
server = _Server(
    "ares",
    instructions=(
        "Controls the ares emulator. Typical use: ares_launch or ares_load a ROM with paused=True, "
        "then ares_play with a list of steps; it returns a screenshot and leaves the game paused so nothing happens "
        "between calls. Setting changes are temporary unless permanent=True. If a call reports a dialog box, the "
        "user has to answer it in ares."
    ),
)


def _call(function, *args: Any, **kwargs: Any) -> Any:
    try:
        return function(*args, **kwargs)
    except AresError as e:
        raise ToolError(str(e)) from e


def _screenshot() -> Image:
    handle, path = tempfile.mkstemp(suffix=".png", prefix="ares-")
    os.close(handle)
    try:
        _call(ares.call, "screenshot", path.replace("\\", "/"))
        with open(path, "rb") as f:
            return Image(data=f.read(), format="png")
    finally:
        os.unlink(path)


def _input_values(step: dict[str, Any]) -> list[str]:
    buttons = step.get("buttons") or []
    if isinstance(buttons, str):
        buttons = [buttons]
    values = [f"{name}=1" for name in buttons]
    if step.get("stick") is not None:
        try:
            x, y = (max(-100.0, min(100.0, float(v))) for v in step["stick"])
        except (TypeError, ValueError):
            raise ToolError("stick must be [x, y], each from -100 to 100") from None
        # ares axes are positive towards the right and the bottom
        values += [f"X-Axis={round(x * 327.67)}", f"Y-Axis={round(-y * 327.67)}"]
    for name, value in (step.get("axes") or {}).items():
        values.append(f"{name}={int(value)}")
    return values


def _port(step: dict[str, Any]) -> str:
    port = step.get("port", 1)
    return f"Controller Port {port}" if isinstance(port, int) else str(port)


@server.tool()
def ares_status() -> dict[str, str]:
    """Report what ares is doing: loaded game, paused, frame count, speed, and whether a dialog box is open."""
    return _call(ares.fields, "status")


@server.tool()
def ares_launch(rom: str = "", system: str = "", paused: bool = False, settings_file: str = "", mute: bool = False,
                protect_saves: bool = False) -> dict[str, str]:
    """Start ares with its control server on, optionally loading a ROM. Fails if ares is already reachable.

    paused: stop before the first frame, so that ares_play controls the game from power-on.
    settings_file: use this settings.bml in place of the normal one.
    protect_saves: play a temporary copy, so that the user's save files cannot change (see ares_load).
    """
    try:
        ares.call("status")
    except NotRunning:
        pass
    except AresError as e:
        raise ToolError(str(e)) from e
    else:
        raise ToolError("ares is already running; use ares_load to change game")
    if not os.path.isfile(EXE):
        raise ToolError(f"Set the ARES_EXE environment variable to the ares executable (currently {EXE!r})")
    if rom and not os.path.exists(rom):
        raise ToolError(f"ROM not found: {rom}")
    command = [EXE, "--setting", "Developer/ControlServerEnabled=true", "--setting", f"Developer/ControlServerPort={PORT}"]
    if mute:
        command += ["--setting", "Audio/Mute=true"]
    if settings_file:
        command += ["--settings-file", os.path.abspath(settings_file)]
    with open(LOG, "wb") as log:
        process = subprocess.Popen(
            command, cwd=os.path.dirname(os.path.abspath(EXE)),
            stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
            creationflags=getattr(subprocess, "DETACHED_PROCESS", 0) | getattr(subprocess, "CREATE_NEW_PROCESS_GROUP", 0),
        )
    deadline = time.monotonic() + 20
    while True:
        try:
            ares.call("status")
            break
        except NotRunning:
            if process.poll() is not None:
                raise ToolError(f"ares exited straight away (code {process.returncode})") from None
            if time.monotonic() > deadline:
                raise ToolError("ares started, but its control server did not answer: is this build too old?") from None
            time.sleep(0.2)
    if rom:
        return ares_load(rom, system, paused, protect_saves)
    return ares_status()


def _protected_copy(rom: str) -> str:
    """Copy a ROM and the save files next to it to a temporary folder, and return the copy's path."""
    status = _call(ares.fields, "status")
    if status.get("loaded") == "true":
        _call(ares.call, "unload")  # writes the old game's saves, which must not happen after copying
    folder = os.path.join(COPIES, os.path.basename(os.path.dirname(rom)))
    os.makedirs(folder, exist_ok=True)
    target = os.path.join(folder, os.path.basename(rom))
    shutil.copy2(rom, target)
    for extension in SAVES:
        source, copy = (os.path.splitext(path)[0] + extension for path in (rom, target))
        if os.path.isfile(source):
            shutil.copy2(source, copy)
        elif os.path.isfile(copy):
            os.unlink(copy)
    return target


@server.tool()
def ares_load(rom: str, system: str = "", paused: bool = False, protect_saves: bool = False) -> dict[str, str]:
    """Load a ROM, replacing any loaded game. Load the same path again to pick up a rebuilt ROM.

    system: such as "Nintendo 64"; only needed when ares cannot tell. paused: stop before the first frame.
    protect_saves: play a temporary copy of the ROM and its save files, made afresh by each load, so that nothing
    done here can change the user's own saves or save states. Use it for testing.
    """
    path = os.path.abspath(rom)
    if not os.path.isfile(path):
        raise ToolError(f"ROM not found: {path}")
    if protect_saves:
        path = _protected_copy(path)
    path = path.replace("\\", "/")
    return _call(ares.fields, "load", path, system, str(paused).lower(), timeout=30)


@server.tool()
def ares_control(action: str) -> dict[str, str]:
    """Control emulation. action: pause, resume, reset, unload, fast_on, fast_off, release_inputs, cancel_step or quit.

    unload and quit write the game's save data, exactly as closing the game by hand does.
    """
    commands = {
        "pause": ("pause",), "resume": ("resume",), "reset": ("reset",), "unload": ("unload",),
        "fast_on": ("fast", "true"), "fast_off": ("fast", "false"),
        "release_inputs": ("release",), "cancel_step": ("cancel",), "quit": ("quit",),
    }
    if action not in commands:
        raise ToolError(f"action must be one of: {', '.join(commands)}")
    _call(ares.call, *commands[action])
    if action == "quit":
        ares.close()
        return {"running": "false"}
    return ares_status()


@server.tool()
def ares_inputs() -> dict[str, str]:
    """List the connected controllers of the loaded game and the names of their inputs."""
    return _call(ares.fields, "inputs")


@server.tool()
def ares_play(steps: list[dict[str, Any]], fast: bool = True, screenshot: bool = True):  # an annotation would make mcp try to turn the image into JSON
    """Run an exact number of frames with the given inputs, then pause. Works while ares is in the background.

    Each step is {"frames": 10, "buttons": ["A", "C-Up"], "stick": [x, y], "port": 1}; only frames is required.
    stick is -100..100, with positive y up. While a step names any input, everything else on that controller is
    released. A game usually needs a button held for 2 or more frames to notice it. 60 frames is about one second
    (50 for PAL games). Booting a game can vary by a frame between runs: for exactly repeatable results, start
    each run by loading a save state.
    Example, press Start and then wait a second: [{"frames": 4, "buttons": ["Start"]}, {"frames": 60}]
    fast: run as quickly as possible instead of at normal speed.
    """
    plan = []
    for step in steps:
        frames = int(step.get("frames", 1))
        if not 1 <= frames <= MAX_FRAMES:
            raise ToolError(f"frames must be 1 to {MAX_FRAMES}")
        unknown = set(step) - {"frames", "buttons", "stick", "axes", "port"}
        if unknown:
            raise ToolError(f"unknown step fields: {', '.join(sorted(unknown))}")
        plan.append((frames, _port(step), _input_values(step)))
    result: dict[str, str] = {}
    _call(ares.call, "pause")
    for frames, port, values in plan:
        # always take over the controller, so that the user's own input cannot affect a scripted run
        _call(ares.call, "input", port, frames, *values)
        result = _call(ares.fields, "step", frames, str(fast).lower(), timeout=frames / 10 + 15)
    if not screenshot:
        return [result]
    try:
        return [result, _screenshot()]
    except ToolError as e:  # the frames did run: a game draws nothing for its first few
        return [result, f"No screenshot: {e}"]


@server.tool()
def ares_hold(buttons: list[str] | None = None, stick: list[float] | None = None, port: int = 1, frames: int = 0) -> str:
    """Hold inputs while the game runs normally, for a number of frames or (0) until release_inputs.

    Use this with a running game; for scripted runs, prefer ares_play.
    """
    step = {"buttons": buttons, "stick": stick, "port": port}
    _call(ares.call, "input", _port(step), int(frames), *_input_values(step))
    return "held"


@server.tool()
def ares_screenshot() -> Image:
    """Capture the game's latest frame straight from the emulator, even if its window is covered or paused.

    Shaders and window scaling are not included: they are applied afterwards, when drawing to the window.
    """
    return _screenshot()


@server.tool()
def ares_log(contains: str = "", lines: int = 60) -> str:
    """Read the newest lines of what the game printed (N64 homebrew: debugf over ISViewer) and of ares' messages.

    Only for an ares started by ares_launch, and starts empty with each launch. contains: only lines with this text.
    """
    try:
        with open(LOG, "rb") as f:
            text = f.read().decode("utf-8", "replace")
        age = time.time() - os.path.getmtime(LOG)
    except OSError:
        raise ToolError("There is no log: start ares with ares_launch") from None
    found = [line for line in text.splitlines() if contains in line]
    shown = found[-max(1, lines):]
    return "\n".join([f"{len(shown)} of {len(found)} matching lines; last written {age:.0f}s ago", *shown])


@server.tool()
def ares_state(action: str, slot: int) -> str:
    """Save or load a save state. action: save or load. slot: 1 to 9.

    These are the user's own slots for this game: saving replaces what was in the slot, so ask before using one
    which may matter to them. Loading does not resume a paused game.
    """
    if action not in ("save", "load"):
        raise ToolError("action must be save or load")
    _call(ares.call, f"state.{action}", slot)
    return f"{action} slot {slot}: done"


@server.tool()
def ares_settings_get(prefix: str = "") -> dict[str, str]:
    """Read settings whose path starts with prefix, such as "Video/", "Nintendo64/" or "Audio/Volume"."""
    if not prefix:
        # the full list is mostly key bindings for every system
        settings = _call(ares.fields, "settings.list")
        groups: dict[str, int] = {}
        for path in settings:
            groups[path.split("/")[0] + "/"] = groups.get(path.split("/")[0] + "/", 0) + 1
        return {group: f"{count} settings" for group, count in groups.items()}
    return _call(ares.fields, "settings.list", prefix)


@server.tool()
def ares_settings_set(changes: dict[str, Any], permanent: bool = False) -> dict[str, str]:
    """Change settings while ares is running. The reply says whether each applies now or when a game is next loaded.

    changes: path to value, such as {"Nintendo64/Quality": "HD", "Audio/Mute": true}.
    permanent: also save to the user's settings file. Otherwise changes last until ares closes or
    ares_settings_revert. Only use permanent when the user asked for a lasting change.
    """
    mode = "permanent" if permanent else "temporary"
    results = {}
    for path, value in changes.items():
        text = str(value).lower() if isinstance(value, bool) else str(value)
        try:
            reply = ares.fields("settings.set", path, mode, text, timeout=120)  # large shaders compile slowly
            results[path] = f"{reply['value']} (applies {reply['applies']})"
        except NotRunning as e:
            raise ToolError(str(e)) from e
        except AresError as e:
            results[path] = f"FAILED: {e}"
    if results and all(r.startswith("FAILED") for r in results.values()):
        raise ToolError("; ".join(results.values()))
    return results


@server.tool()
def ares_settings_revert() -> dict[str, str]:
    """Undo every temporary setting change. Settings which the user has changed since are left alone."""
    return _call(ares.fields, "settings.revert")


if __name__ == "__main__":
    server.run()
