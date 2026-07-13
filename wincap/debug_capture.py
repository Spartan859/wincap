from __future__ import annotations

import argparse
from pathlib import Path

import cv2

from .core import ObsHookSession, WinCapSession, WindowInfo, WindowNotFoundError, enumerate_windows


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Capture one frame from a window.")
    parser.add_argument("title", nargs="?", help="Visible window title substring.")
    parser.add_argument("--hwnd", type=lambda value: int(value, 0), help="Capture this HWND.")
    parser.add_argument("--pid", type=int, help="Filter/list windows by process id.")
    parser.add_argument(
        "--obs-hook",
        action="store_true",
        help="Use OBS graphics-hook injection instead of GDI/PrintWindow.",
    )
    parser.add_argument(
        "--obs-capture-dir",
        help=(
            "Directory containing OBS graphics-hook64.dll, inject-helper64.exe, "
            "and get-graphics-offsets64.exe."
        ),
    )
    parser.add_argument(
        "--list",
        action="store_true",
        help="List matching windows instead of capturing a frame.",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=Path("debug-wincap/frame.png"),
        help="Output PNG path.",
    )
    return parser.parse_args()


def format_window(window: WindowInfo) -> str:
    return (
        f"hwnd={window.hwnd} pid={window.pid} tid={window.thread_id} "
        f"x64={window.is_64_bit} title={window.title!r}"
    )


def main() -> None:
    args = parse_args()
    if args.list:
        windows = enumerate_windows(title_contains=args.title, pid=args.pid)
        if not windows:
            raise SystemExit("No matching visible windows.")
        for window in windows:
            print(format_window(window))
        return

    try:
        session_cls = ObsHookSession if args.obs_hook else WinCapSession
        if args.hwnd is not None:
            session = session_cls.from_hwnd(args.hwnd, args.obs_capture_dir) if args.obs_hook else session_cls.from_hwnd(args.hwnd)
        elif args.title:
            session = session_cls.from_title(args.title, args.obs_capture_dir) if args.obs_hook else session_cls.from_title(args.title)
        elif args.pid is not None:
            windows = enumerate_windows(pid=args.pid)
            if not windows:
                raise SystemExit(f"No visible windows for pid {args.pid}.")
            session = session_cls(windows[0], args.obs_capture_dir) if args.obs_hook else session_cls(windows[0])
        else:
            raise SystemExit("Pass a title substring, --hwnd, --pid, or --list.")
    except WindowNotFoundError as exc:
        raise SystemExit(str(exc)) from exc
    frame = session.read_frame()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    if not cv2.imwrite(str(args.output), frame.bgra[:, :, :3]):
        raise SystemExit(f"Could not write {args.output}")
    print(f"window={format_window(session.window)}")
    if hasattr(session, "status"):
        print(f"status={session.status()}")
    else:
        print("status=obs_hook")
    print(f"frame={frame.width}x{frame.height} stride={frame.stride}")
    print(f"saved={args.output.resolve()}")


if __name__ == "__main__":
    main()
