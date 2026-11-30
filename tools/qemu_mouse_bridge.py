
#!/usr/bin/env python3
"""Forward host left-mouse events over QEMU UART1 to LVGL as pointer input.

The QEMU window remains the display. This helper only supplies pointer
coordinates and left-button state through the second emulated serial port.
"""

from __future__ import annotations

import argparse
import ctypes
import os
import re
import shutil
import socket
import subprocess
import sys
import threading
import time
from ctypes import wintypes
from pathlib import Path
from typing import Optional, Tuple

from pynput import mouse

SYNC = (0xA5, 0x5A)


def project_display_dimensions() -> Tuple[int, int]:
    """Read the project's LVGL resolution constants; fall back to 320x240."""
    header = (
        Path(__file__).resolve().parent.parent
        / "components"
        / "lvgl_display"
        / "lvgl_graphics"
        / "include"
        / "lvgl_buffer_init.hpp"
    )

    try:
        source = header.read_text(encoding="utf-8")
        width = re.search(
            r"constexpr\s+uint32_t\s+LCD_H_RES\s*=\s*(\d+)\s*;",
            source,
        )
        height = re.search(
            r"constexpr\s+uint32_t\s+LCD_V_RES\s*=\s*(\d+)\s*;",
            source,
        )

        if width and height:
            return int(width.group(1)), int(height.group(1))

        print(
            f"Warning: resolution constants not found in {header}; "
            "using 320x240",
            file=sys.stderr,
        )

    except OSError:
        print(
            f"Warning: cannot read {header}; using 320x240",
            file=sys.stderr,
        )

    return 320, 240


class POINT(ctypes.Structure):
    _fields_ = [
        ("x", wintypes.LONG),
        ("y", wintypes.LONG),
    ]


class RECT(ctypes.Structure):
    _fields_ = [
        ("left", wintypes.LONG),
        ("top", wintypes.LONG),
        ("right", wintypes.LONG),
        ("bottom", wintypes.LONG),
    ]


class Win32WindowFinder:
    """Find the QEMU client area under the mouse cursor on Windows."""

    GA_ROOT = 2

    def __init__(self, title_part: str) -> None:
        self.title_part = title_part.casefold()
        self.user32 = ctypes.WinDLL("user32", use_last_error=True)

        self.user32.WindowFromPoint.argtypes = [POINT]
        self.user32.WindowFromPoint.restype = wintypes.HWND

        self.user32.GetAncestor.argtypes = [
            wintypes.HWND,
            wintypes.UINT,
        ]
        self.user32.GetAncestor.restype = wintypes.HWND

        self.user32.GetClientRect.argtypes = [
            wintypes.HWND,
            ctypes.POINTER(RECT),
        ]

        self.user32.ClientToScreen.argtypes = [
            wintypes.HWND,
            ctypes.POINTER(POINT),
        ]

        self.user32.GetWindowTextLengthW.argtypes = [wintypes.HWND]
        self.user32.GetWindowTextLengthW.restype = ctypes.c_int

        self.user32.GetWindowTextW.argtypes = [
            wintypes.HWND,
            wintypes.LPWSTR,
            ctypes.c_int,
        ]
        self.user32.GetWindowTextW.restype = ctypes.c_int

        self.user32.GetClientRect.restype = wintypes.BOOL
        self.user32.ClientToScreen.restype = wintypes.BOOL

        # Make pynput and Win32 coordinates use the same physical-pixel space.
        try:
            self.user32.SetProcessDPIAware()
        except Exception:
            pass

    def _title(self, hwnd: int) -> str:
        length = self.user32.GetWindowTextLengthW(hwnd)

        if length <= 0:
            return ""

        buf = ctypes.create_unicode_buffer(length + 1)
        self.user32.GetWindowTextW(hwnd, buf, length + 1)

        return buf.value

    def rect_at(
        self,
        screen_x: int,
        screen_y: int,
    ) -> Optional[Tuple[int, int, int, int]]:
        hwnd = self.user32.WindowFromPoint(POINT(screen_x, screen_y))

        if not hwnd:
            return None

        hwnd = self.user32.GetAncestor(hwnd, self.GA_ROOT) or hwnd

        title = self._title(hwnd)

        if self.title_part not in title.casefold():
            return None

        client = RECT()

        if not self.user32.GetClientRect(hwnd, ctypes.byref(client)):
            return None

        origin = POINT(0, 0)

        if not self.user32.ClientToScreen(hwnd, ctypes.byref(origin)):
            return None

        width = client.right - client.left
        height = client.bottom - client.top

        if width <= 0 or height <= 0:
            return None

        return origin.x, origin.y, width, height



class X11WindowFinder:
    """Find a visible QEMU X11/XWayland window under WSLg."""

    def __init__(self, title_part: str) -> None:
        self.title_part = title_part.casefold()
        self._cached_at = 0.0
        self._cached_rect: Optional[Tuple[int, int, int, int]] = None
        self._cache_seconds = 0.25

    @staticmethod
    def _run(*command: str) -> str:
        result = subprocess.run(
            command,
            check=False,
            capture_output=True,
            text=True,
            timeout=1.0,
        )

        if result.returncode != 0:
            return ""

        return result.stdout.strip()

    def _find_rect(self) -> Optional[Tuple[int, int, int, int]]:
        ids_text = self._run(
            "xdotool",
            "search",
            "--onlyvisible",
            "--name",
            self.title_part,
        )

        if not ids_text:
            return None

        # Prefer the last matching visible window.
        for window_id in reversed(ids_text.splitlines()):
            name = self._run(
                "xdotool",
                "getwindowname",
                window_id,
            )

            if self.title_part not in name.casefold():
                continue

            # IMPORTANT:
            # xdotool getwindowgeometry may return coordinates relative
            # to the parent window under WSLg.
            #
            # xwininfo provides the absolute root-screen coordinates
            # needed to match pynput's mouse coordinates.
            info = self._run(
                "xwininfo",
                "-id",
                window_id,
            )

            if not info:
                continue

            values = {}

            for line in info.splitlines():
                match = re.search(
                    r"^\s*(Absolute upper-left X|Absolute upper-left Y|Width|Height):\s*(-?\d+)",
                    line,
                )

                if match:
                    values[match.group(1)] = int(match.group(2))

            try:
                left = values["Absolute upper-left X"]
                top = values["Absolute upper-left Y"]
                width = values["Width"]
                height = values["Height"]

            except KeyError:
                continue

            if width > 0 and height > 0:
                return left, top, width, height

        return None

    def rect_at(
        self,
        screen_x: int,
        screen_y: int,
    ) -> Optional[Tuple[int, int, int, int]]:
        now = time.monotonic()

        if now - self._cached_at >= self._cache_seconds:
            self._cached_rect = self._find_rect()
            self._cached_at = now

        rect = self._cached_rect

        if rect is None:
            return None

        left, top, width, height = rect

        if (
            left <= screen_x < left + width
            and top <= screen_y < top + height
        ):
            return rect

        return None



def make_frame(x: int, y: int, pressed: bool) -> bytes:
    """Build a framed UART packet containing X, Y, button state and checksum."""
    values = [
        x & 0xFF,
        (x >> 8) & 0xFF,
        y & 0xFF,
        (y >> 8) & 0xFF,
        1 if pressed else 0,
    ]

    checksum = 0

    for value in values:
        checksum ^= value

    return bytes((*SYNC, *values, checksum))


def map_coordinate(
    screen_x: int,
    screen_y: int,
    rect: Tuple[int, int, int, int],
    display_width: int,
    display_height: int,
    offset_x: int = 0,
    offset_y: int = 0,
) -> Tuple[int, int]:
    """Map desktop coordinates to LVGL pixels and apply calibration offsets."""
    left, top, width, height = rect

    if width <= 0 or height <= 0:
        return 0, 0

    # Convert desktop coordinates into coordinates relative to the QEMU window.
    # Clamp them so dragging outside the window remains on its nearest edge.
    rel_x = min(max(screen_x - left, 0), width - 1)
    rel_y = min(max(screen_y - top, 0), height - 1)

    # Scale the window coordinates to the LVGL display resolution.
    x = round(
        rel_x * (display_width - 1) / max(width - 1, 1)
    )
    y = round(
        rel_y * (display_height - 1) / max(height - 1, 1)
    )

    # Apply calibration offsets.
    # Positive X moves right; positive Y moves down.
    x += offset_x
    y += offset_y

    # Keep the final coordinates inside the LVGL display.
    x = min(max(x, 0), display_width - 1)
    y = min(max(y, 0), display_height - 1)

    return x, y


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Send QEMU-window left clicks and pointer coordinates "
            "to LVGL over UART1."
        )
    )

    default_width, default_height = project_display_dimensions()

    parser.add_argument(
        "--host",
        default="127.0.0.1",
        help="QEMU TCP serial host (default: 127.0.0.1)",
    )

    parser.add_argument(
        "--port",
        type=int,
        default=5556,
        help="QEMU UART1 TCP port (default: 5556)",
    )

    parser.add_argument(
        "--width",
        type=int,
        default=default_width,
        help=(
            "LVGL display width (read from lvgl_buffer_init.hpp; "
            f"default: {default_width})"
        ),
    )

    parser.add_argument(
        "--height",
        type=int,
        default=default_height,
        help=(
            "LVGL display height (read from lvgl_buffer_init.hpp; "
            f"default: {default_height})"
        ),
    )

    parser.add_argument(
        "--offset-x",
        type=int,
        default=int(os.environ.get("QEMU_MOUSE_OFFSET_X", "0")),
        help="Touch calibration offset in LVGL pixels; positive moves right",
    )

    parser.add_argument(
        "--offset-y",
        type=int,
        default=int(os.environ.get("QEMU_MOUSE_OFFSET_Y", "0")),
        help="Touch calibration offset in LVGL pixels; positive moves down",
    )

    parser.add_argument(
        "--window-title",
        default="QEMU",
        help="QEMU window title substring",
    )

    parser.add_argument(
        "--rate",
        type=int,
        default=60,
        help="Maximum pointer update rate in Hz (default: 60)",
    )

    parser.add_argument(
        "--rect",
        nargs=4,
        type=int,
        metavar=("LEFT", "TOP", "WIDTH", "HEIGHT"),
        help=(
            "Manual desktop client-area rectangle; useful on Linux/macOS "
            "or when auto-detection fails"
        ),
    )

    return parser.parse_args()


def main() -> int:
    args = parse_args()

    if (
        args.width < 1
        or args.height < 1
        or not (1 <= args.rate <= 240)
    ):
        print(
            "Invalid display dimensions or update rate",
            file=sys.stderr,
        )
        return 2

    if args.rect and (args.rect[2] <= 0 or args.rect[3] <= 0):
        print(
            "Manual rectangle width and height must be positive",
            file=sys.stderr,
        )
        return 2

    lock = threading.Lock()

    mouse_state = {
        "x": 0,
        "y": 0,
        "left": False,
        "capture": False,
    }

    def on_move(x: int, y: int) -> None:
        with lock:
            mouse_state["x"] = int(x)
            mouse_state["y"] = int(y)

    def on_click(
        x: int,
        y: int,
        button: mouse.Button,
        pressed: bool,
    ) -> None:
        if button != mouse.Button.left:
            return

        with lock:
            mouse_state["x"] = int(x)
            mouse_state["y"] = int(y)

            if pressed:
                rect = (
                    fixed_rect
                    if fixed_rect
                    else finder.rect_at(int(x), int(y))
                )

                inside = False

                if rect is not None:
                    left, top, width, height = rect

                    inside = (
                        left <= int(x) < left + width
                        and top <= int(y) < top + height
                    )

                mouse_state["capture"] = inside
                mouse_state["left"] = inside

            else:
                mouse_state["left"] = False
                mouse_state["capture"] = False

    if args.rect:
        fixed_rect = tuple(args.rect)
        finder = None

        print(f"Using manual QEMU client rectangle: {fixed_rect}")

    else:
        fixed_rect = None

        if sys.platform == "win32":
            finder = Win32WindowFinder(args.window_title)

        elif sys.platform.startswith("linux"):
            if not os.environ.get("DISPLAY"):
                print(
                    "DISPLAY is not set. Run this inside a WSLg session "
                    "with XWayland enabled.",
                    file=sys.stderr,
                )
                return 2

            if not shutil.which("xdotool"):
                print(
                    "xdotool is required on Linux. "
                    "Install it with: sudo apt install xdotool",
                    file=sys.stderr,
                )
                return 2

            finder = X11WindowFinder(args.window_title)

        else:
            print(
                "Automatic detection is supported on Windows and "
                "Linux/XWayland; use --rect on other systems.",
                file=sys.stderr,
            )
            return 2

    try:
        listener = mouse.Listener(
            on_move=on_move,
            on_click=on_click,
        )
        listener.start()

    except Exception as exc:
        print(
            f"Could not start mouse listener: {exc}",
            file=sys.stderr,
        )
        return 1

    print(
        f"Connecting to QEMU UART1 at {args.host}:{args.port} ..."
    )

    if sys.platform.startswith("linux") and not args.rect:
        print(
            "Looking for visible X11/XWayland window matching: "
            f"{args.window_title!r}"
        )

    print(
        f"LVGL resolution: {args.width}x{args.height}"
    )

    print(
        f"Touch calibration offset: "
        f"X={args.offset_x:+d}, Y={args.offset_y:+d} pixels"
    )

    print(
        "Positive X moves right; positive Y moves down."
    )

    print(
        "Move the pointer over the QEMU RGB window; "
        "hold the left button to touch. Ctrl+C exits."
    )

    sock: Optional[socket.socket] = None

    last_rect: Optional[Tuple[int, int, int, int]] = None
    last_state: Optional[Tuple[int, int, bool]] = None

    last_tx = 0.0
    period = 1.0 / args.rate
    last_connect_attempt = 0.0

    try:
        while listener.is_alive():
            now = time.monotonic()

            with lock:
                sx = mouse_state["x"]
                sy = mouse_state["y"]
                held = mouse_state["left"]
                capture = mouse_state["capture"]

            current_rect = (
                fixed_rect
                if fixed_rect
                else finder.rect_at(sx, sy)
            )

            if current_rect is not None:
                last_rect = current_rect

            active = current_rect is not None

            if capture and last_rect is not None:
                # Continue sending drag input even when the pointer leaves
                # the QEMU window. map_coordinate() clamps it to the edge.
                x, y = map_coordinate(
                    sx,
                    sy,
                    last_rect,
                    args.width,
                    args.height,
                    args.offset_x,
                    args.offset_y,
                )

                should_send = True
                pressed = held

            elif active and current_rect is not None:
                # Normal pointer movement while the cursor is inside QEMU.
                left, top, width, height = current_rect

                rel_x = sx - left
                rel_y = sy - top

                if (
                    0 <= rel_x < width
                    and 0 <= rel_y < height
                ):
                    x, y = map_coordinate(
                        sx,
                        sy,
                        current_rect,
                        args.width,
                        args.height,
                        args.offset_x,
                        args.offset_y,
                    )

                    should_send = True
                    pressed = False

                else:
                    should_send = False
                    x = y = 0
                    pressed = False

            else:
                # Outside QEMU and not dragging: release the pointer.
                should_send = (
                    last_state is not None and last_state[2]
                )

                if last_state is None:
                    x = y = 0
                else:
                    x, y, _ = last_state

                pressed = False

            if should_send and (now - last_tx >= period):
                state = (
                    int(x),
                    int(y),
                    bool(pressed),
                )

                changed = state != last_state

                # Send a heartbeat every 100 ms while over QEMU.
                heartbeat_due = (
                    (active or capture)
                    and (now - last_tx >= 0.10)
                )

                if (
                    changed
                    or heartbeat_due
                    or (
                        last_state is not None
                        and last_state[2]
                        and not pressed
                    )
                ):
                    if (
                        sock is None
                        and now - last_connect_attempt >= 1.0
                    ):
                        last_connect_attempt = now

                        try:
                            sock = socket.create_connection(
                                (args.host, args.port),
                                timeout=1.0,
                            )

                            sock.settimeout(1.0)

                            print(
                                "Connected. Mouse input bridge is active."
                            )

                        except OSError as exc:
                            print(
                                f"Waiting for QEMU UART1 ({exc})"
                            )

                    if sock is not None:
                        try:
                            sock.sendall(
                                make_frame(
                                    state[0],
                                    state[1],
                                    state[2],
                                )
                            )

                            last_state = state
                            last_tx = now

                        except OSError as exc:
                            print(
                                f"QEMU UART1 connection lost: {exc}"
                            )

                            try:
                                sock.close()
                            except OSError:
                                pass

                            sock = None
                            last_state = None
                            last_connect_attempt = 0.0

            time.sleep(min(period / 2, 0.008))

    except KeyboardInterrupt:
        pass

    finally:
        # Always send an explicit release before shutting down the bridge.
        if sock is not None:
            try:
                x, y, _ = last_state or (0, 0, False)

                sock.sendall(
                    make_frame(x, y, False)
                )

                sock.close()

            except OSError:
                pass

        listener.stop()

    print("QEMU mouse bridge stopped.")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
