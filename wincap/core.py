from __future__ import annotations

import ctypes
import time
from ctypes import wintypes
from dataclasses import dataclass
from enum import IntEnum
from pathlib import Path
from typing import Any

import numpy as np


if ctypes.sizeof(ctypes.c_void_p) != 8:
    raise RuntimeError("wincap currently expects 64-bit Python")


kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
user32 = ctypes.WinDLL("user32", use_last_error=True)

PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
SYNCHRONIZE = 0x00100000
FILE_MAP_READ = 0x0004
FILE_MAP_WRITE = 0x0002
WAIT_OBJECT_0 = 0

EVENT_HOOK_READY = "CaptureHook_HookReady"
SHMEM_HOOK_INFO = "CaptureHook_HookInfo"
OBS_WIN_CAPTURE_FILES = (
    "graphics-hook64.dll",
    "inject-helper64.exe",
    "get-graphics-offsets64.exe",
)


class CaptureType(IntEnum):
    MEMORY = 0
    TEXTURE = 1


class WindowNotFoundError(LookupError):
    pass


class _D3D8Offsets(ctypes.Structure):
    _fields_ = [("present", ctypes.c_uint32)]


class _D3D9Offsets(ctypes.Structure):
    _fields_ = [
        ("present", ctypes.c_uint32),
        ("present_ex", ctypes.c_uint32),
        ("present_swap", ctypes.c_uint32),
        ("d3d9_clsoff", ctypes.c_uint32),
        ("is_d3d9ex_clsoff", ctypes.c_uint32),
    ]


class _D3D12Offsets(ctypes.Structure):
    _fields_ = [("execute_command_lists", ctypes.c_uint32)]


class _DXGIOffsets(ctypes.Structure):
    _fields_ = [
        ("present", ctypes.c_uint32),
        ("resize", ctypes.c_uint32),
        ("present1", ctypes.c_uint32),
    ]


class _DXGIOffsets2(ctypes.Structure):
    _fields_ = [("release", ctypes.c_uint32)]


class _DDrawOffsets(ctypes.Structure):
    _fields_ = [
        ("surface_create", ctypes.c_uint32),
        ("surface_restore", ctypes.c_uint32),
        ("surface_release", ctypes.c_uint32),
        ("surface_unlock", ctypes.c_uint32),
        ("surface_blt", ctypes.c_uint32),
        ("surface_flip", ctypes.c_uint32),
        ("surface_set_palette", ctypes.c_uint32),
        ("palette_set_entries", ctypes.c_uint32),
    ]


class _GraphicsOffsets(ctypes.Structure):
    _fields_ = [
        ("d3d8", _D3D8Offsets),
        ("d3d9", _D3D9Offsets),
        ("dxgi", _DXGIOffsets),
        ("ddraw", _DDrawOffsets),
        ("dxgi2", _DXGIOffsets2),
        ("d3d12", _D3D12Offsets),
    ]


@dataclass(frozen=True)
class WindowInfo:
    hwnd: int
    title: str
    pid: int
    thread_id: int
    is_64_bit: bool


@dataclass(frozen=True)
class HookInfo:
    ready: bool
    capture_type: CaptureType | None
    width: int
    height: int
    pitch: int
    format: int
    map_id: int
    map_size: int
    flip: bool
    force_shmem: bool


@dataclass(frozen=True)
class CaptureStatus:
    window: WindowInfo
    hook: HookInfo | None


@dataclass(frozen=True)
class Frame:
    width: int
    height: int
    stride: int
    bgra: np.ndarray


class _NativeFrameInfo(ctypes.Structure):
    _fields_ = [
        ("width", ctypes.c_uint32),
        ("height", ctypes.c_uint32),
        ("stride", ctypes.c_uint32),
    ]


class _HookInfoStruct(ctypes.Structure):
    _fields_ = [
        ("hook_ver_major", ctypes.c_uint32),
        ("hook_ver_minor", ctypes.c_uint32),
        ("type", ctypes.c_int),
        ("window", ctypes.c_uint32),
        ("format", ctypes.c_uint32),
        ("cx", ctypes.c_uint32),
        ("cy", ctypes.c_uint32),
        ("unused_base_cx", ctypes.c_uint32),
        ("unused_base_cy", ctypes.c_uint32),
        ("pitch", ctypes.c_uint32),
        ("map_id", ctypes.c_uint32),
        ("map_size", ctypes.c_uint32),
        ("flip", ctypes.c_bool),
        ("frame_interval", ctypes.c_uint64),
        ("unused_use_scale", ctypes.c_bool),
        ("force_shmem", ctypes.c_bool),
        ("capture_overlay", ctypes.c_bool),
        ("allow_srgb_alias", ctypes.c_bool),
        ("offsets", _GraphicsOffsets),
        ("reserved", ctypes.c_uint32 * 126),
    ]


assert ctypes.sizeof(_HookInfoStruct) == 648

EnumWindowsProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

user32.EnumWindows.argtypes = [EnumWindowsProc, wintypes.LPARAM]
user32.EnumWindows.restype = wintypes.BOOL
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.IsWindowVisible.restype = wintypes.BOOL
user32.GetWindowTextLengthW.argtypes = [wintypes.HWND]
user32.GetWindowTextLengthW.restype = ctypes.c_int
user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.GetWindowTextW.restype = ctypes.c_int
user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
user32.GetWindowThreadProcessId.restype = wintypes.DWORD
user32.IsWindow.argtypes = [wintypes.HWND]
user32.IsWindow.restype = wintypes.BOOL

kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
kernel32.OpenProcess.restype = wintypes.HANDLE
kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
kernel32.CloseHandle.restype = wintypes.BOOL
kernel32.OpenEventW.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR]
kernel32.OpenEventW.restype = wintypes.HANDLE
kernel32.OpenFileMappingW.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR]
kernel32.OpenFileMappingW.restype = wintypes.HANDLE
kernel32.MapViewOfFile.argtypes = [
    wintypes.HANDLE,
    wintypes.DWORD,
    wintypes.DWORD,
    wintypes.DWORD,
    ctypes.c_size_t,
]
kernel32.MapViewOfFile.restype = wintypes.LPVOID
kernel32.UnmapViewOfFile.argtypes = [wintypes.LPCVOID]
kernel32.UnmapViewOfFile.restype = wintypes.BOOL
kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
kernel32.WaitForSingleObject.restype = wintypes.DWORD


class _Rect(ctypes.Structure):
    _fields_ = [
        ("left", ctypes.c_long),
        ("top", ctypes.c_long),
        ("right", ctypes.c_long),
        ("bottom", ctypes.c_long),
    ]


user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(_Rect)]
user32.GetClientRect.restype = wintypes.BOOL


def _native_candidates() -> list[Path]:
    root = Path(__file__).resolve().parents[1]
    return [
        root / "build" / "wincap_native" / "wincap_native.dll",
        root / "build" / "wincap_native" / "libwincap_native.dll",
        Path(__file__).with_name("native") / "wincap_native.dll",
        root / "build" / "hwndshot_native" / "hwndshot_native.dll",
        root / "build" / "hwndshot_native" / "libhwndshot_native.dll",
        Path(__file__).with_name("native") / "hwndshot_native.dll",
        root / "build" / "wingrab_native" / "wingrab_native.dll",
        root / "build" / "wingrab_native" / "libwingrab_native.dll",
        Path(__file__).with_name("native") / "wingrab_native.dll",
        root / "build" / "obs_game_capture_native" / "obs_game_capture_native.dll",
        root / "build" / "obs_game_capture_native" / "libobs_game_capture_native.dll",
        Path(__file__).with_name("native") / "obs_game_capture_native.dll",
    ]


def bundled_obs_capture_dir() -> Path:
    path = Path(__file__).with_name("vendor") / "obs-win-capture"
    missing = [name for name in OBS_WIN_CAPTURE_FILES if not (path / name).exists()]
    if missing:
        joined = ", ".join(missing)
        raise FileNotFoundError(
            f"Bundled OBS win-capture runtime is incomplete at {path}: missing {joined}"
        )
    return path


def _native_function(native: ctypes.CDLL, *names: str) -> Any:
    for name in names:
        try:
            return getattr(native, name)
        except AttributeError:
            pass
    joined = ", ".join(names)
    raise AttributeError(f"native DLL exports none of: {joined}")


def _load_native() -> ctypes.CDLL:
    for candidate in _native_candidates():
        if candidate.exists():
            native = ctypes.CDLL(str(candidate))
            capture_window_bgra = _native_function(
                native,
                "wc_capture_window_bgra",
                "hs_capture_window_bgra",
                "wg_capture_window_bgra",
                "ogc_capture_window_bgra",
            )
            capture_window_bgra.argtypes = [
                ctypes.c_size_t,
                ctypes.POINTER(ctypes.c_uint8),
                ctypes.c_uint32,
                ctypes.POINTER(_NativeFrameInfo),
            ]
            capture_window_bgra.restype = ctypes.c_int
            native.capture_window_bgra = capture_window_bgra
            try:
                native.wc_obs_start_hook.argtypes = [
                    ctypes.c_size_t,
                    wintypes.LPCWSTR,
                    ctypes.POINTER(ctypes.c_size_t),
                ]
                native.wc_obs_start_hook.restype = ctypes.c_int
                native.wc_obs_stop_hook.argtypes = [ctypes.c_size_t]
                native.wc_obs_stop_hook.restype = None
                native.wc_obs_capture_frame_bgra.argtypes = [
                    ctypes.c_size_t,
                    ctypes.POINTER(ctypes.c_uint8),
                    ctypes.c_uint32,
                    ctypes.POINTER(_NativeFrameInfo),
                ]
                native.wc_obs_capture_frame_bgra.restype = ctypes.c_int
                native.wc_last_error_stage.argtypes = []
                native.wc_last_error_stage.restype = wintypes.LPCWSTR
            except AttributeError:
                pass
            return native
    searched = "\n".join(str(path) for path in _native_candidates())
    raise FileNotFoundError(
        "wincap native DLL was not found. Build it with:\n"
        'cmd.exe /d /c \'call "D:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\'
        'VC\\Auxiliary\\Build\\vcvarsall.bat" x64 && cmake -S wincap/native '
        "-B build/wincap_native -G Ninja -DCMAKE_CXX_COMPILER=cl.exe && "
        "cmake --build build/wincap_native'\n\n"
        f"Searched:\n{searched}"
    )


def _window_title(hwnd: int) -> str:
    length = user32.GetWindowTextLengthW(hwnd)
    if length <= 0:
        return ""
    buffer = ctypes.create_unicode_buffer(length + 1)
    user32.GetWindowTextW(hwnd, buffer, length + 1)
    return buffer.value


def _client_size(hwnd: int) -> tuple[int, int]:
    rect = _Rect()
    if not user32.GetClientRect(hwnd, ctypes.byref(rect)):
        raise OSError(ctypes.get_last_error(), "GetClientRect failed")
    return max(1, int(rect.right - rect.left)), max(1, int(rect.bottom - rect.top))


def _is_process_64_bit(pid: int) -> bool:
    process = kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not process:
        return ctypes.sizeof(ctypes.c_void_p) == 8
    try:
        is_wow64 = wintypes.BOOL()
        fn = getattr(kernel32, "IsWow64Process")
        if not fn(process, ctypes.byref(is_wow64)):
            return ctypes.sizeof(ctypes.c_void_p) == 8
        return not bool(is_wow64.value)
    finally:
        kernel32.CloseHandle(process)


def get_window_info(hwnd: int) -> WindowInfo:
    if not user32.IsWindow(hwnd):
        raise WindowNotFoundError(f"Invalid HWND: {hwnd}")
    pid = wintypes.DWORD()
    thread_id = user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    if not thread_id or not pid.value:
        raise OSError(ctypes.get_last_error(), "GetWindowThreadProcessId failed")
    return WindowInfo(
        hwnd=int(hwnd),
        title=_window_title(hwnd),
        pid=int(pid.value),
        thread_id=int(thread_id),
        is_64_bit=_is_process_64_bit(int(pid.value)),
    )


def enumerate_windows(
    title_contains: str | None = None,
    pid: int | None = None,
    visible_only: bool = True,
) -> list[WindowInfo]:
    needle = title_contains.casefold() if title_contains else None
    found: list[WindowInfo] = []

    @EnumWindowsProc
    def callback(hwnd: int, _lparam: int) -> bool:
        if visible_only and not user32.IsWindowVisible(hwnd):
            return True

        title = _window_title(hwnd)
        if needle and needle not in title.casefold():
            return True

        try:
            info = get_window_info(int(hwnd))
        except OSError:
            return True
        except WindowNotFoundError:
            return True

        if pid is not None and info.pid != pid:
            return True

        found.append(info)
        return True

    user32.EnumWindows(callback, 0)
    return found


def find_window(title_contains: str) -> WindowInfo:
    found = enumerate_windows(title_contains=title_contains)
    if not found:
        raise WindowNotFoundError(f'No visible window contains "{title_contains}"')
    return found[0]


def _open_named_event(prefix: str, pid: int) -> int:
    return int(kernel32.OpenEventW(SYNCHRONIZE, False, f"{prefix}{pid}") or 0)


def _read_hook_info(pid: int) -> HookInfo | None:
    mapping = kernel32.OpenFileMappingW(
        FILE_MAP_READ | FILE_MAP_WRITE,
        False,
        f"{SHMEM_HOOK_INFO}{pid}",
    )
    if not mapping:
        return None
    try:
        view = kernel32.MapViewOfFile(
            mapping,
            FILE_MAP_READ | FILE_MAP_WRITE,
            0,
            0,
            ctypes.sizeof(_HookInfoStruct),
        )
        if not view:
            return None
        try:
            raw = _HookInfoStruct.from_address(view)
            capture_type = None
            if raw.type in (CaptureType.MEMORY, CaptureType.TEXTURE):
                capture_type = CaptureType(raw.type)
            ready_handle = _open_named_event(EVENT_HOOK_READY, pid)
            try:
                ready = bool(
                    ready_handle
                    and kernel32.WaitForSingleObject(ready_handle, 0) == WAIT_OBJECT_0
                )
            finally:
                if ready_handle:
                    kernel32.CloseHandle(ready_handle)
            return HookInfo(
                ready=ready,
                capture_type=capture_type,
                width=int(raw.cx),
                height=int(raw.cy),
                pitch=int(raw.pitch),
                format=int(raw.format),
                map_id=int(raw.map_id),
                map_size=int(raw.map_size),
                flip=bool(raw.flip),
                force_shmem=bool(raw.force_shmem),
            )
        finally:
            kernel32.UnmapViewOfFile(view)
    finally:
        kernel32.CloseHandle(mapping)


class WinCapSession:
    def __init__(self, window: WindowInfo):
        self.window = window

    @classmethod
    def from_title(cls, title_contains: str) -> "WinCapSession":
        return cls(find_window(title_contains))

    @classmethod
    def from_hwnd(cls, hwnd: int) -> "WinCapSession":
        return cls(get_window_info(hwnd))

    def status(self) -> CaptureStatus:
        return CaptureStatus(self.window, _read_hook_info(self.window.pid))

    def start(self) -> None:
        raise NotImplementedError(
            "OBS-style injection and graphics API hooks require the native C++ "
            "hook DLL. This Python API currently exposes discovery/status only."
        )

    def read_frame(self) -> Frame:
        native = _load_native()
        width, height = _client_size(self.window.hwnd)
        size = width * height * 4
        buffer = (ctypes.c_uint8 * size)()
        info = _NativeFrameInfo()
        result = native.capture_window_bgra(
            self.window.hwnd,
            buffer,
            size,
            ctypes.byref(info),
        )
        if result:
            raise OSError(result, "wc_capture_window_bgra failed")
        used = info.stride * info.height
        array = np.frombuffer(buffer, dtype=np.uint8, count=used)
        bgra = array.reshape((info.height, info.stride // 4, 4))[:, : info.width, :].copy()
        return Frame(int(info.width), int(info.height), int(info.stride), bgra)


class ObsHookSession:
    def __init__(self, window: WindowInfo, obs_capture_dir: str | None = None):
        self.window = window
        self.obs_capture_dir = str(Path(obs_capture_dir)) if obs_capture_dir else str(bundled_obs_capture_dir())
        self._native = _load_native()
        if not hasattr(self._native, "wc_obs_start_hook"):
            raise RuntimeError("This wincap native DLL does not include OBS hook support")
        handle = ctypes.c_size_t()
        result = self._native.wc_obs_start_hook(
            self.window.hwnd,
            self.obs_capture_dir,
            ctypes.byref(handle),
        )
        if result:
            stage = ""
            if hasattr(self._native, "wc_last_error_stage"):
                stage = self._native.wc_last_error_stage() or ""
            raise OSError(result, f"wc_obs_start_hook failed at {stage}")
        self._handle = int(handle.value)

    @classmethod
    def from_title(
        cls,
        title_contains: str,
        obs_capture_dir: str | None = None,
    ) -> "ObsHookSession":
        return cls(find_window(title_contains), obs_capture_dir)

    @classmethod
    def from_hwnd(
        cls,
        hwnd: int,
        obs_capture_dir: str | None = None,
    ) -> "ObsHookSession":
        return cls(get_window_info(hwnd), obs_capture_dir)

    def close(self) -> None:
        handle = getattr(self, "_handle", 0)
        if handle:
            self._native.wc_obs_stop_hook(handle)
            self._handle = 0

    def __enter__(self) -> "ObsHookSession":
        return self

    def __exit__(self, _exc_type: object, _exc: object, _tb: object) -> None:
        self.close()

    def __del__(self) -> None:
        try:
            self.close()
        except Exception:
            pass

    def read_frame(self) -> Frame:
        if not self._handle:
            raise RuntimeError("OBS hook session is closed")

        # The hook fills dimensions only after a frame is ready. Start with a
        # generously sized buffer for common desktop/game resolutions and retry
        # if native reports the exact required size.
        size = 7680 * 4320 * 4
        buffer = (ctypes.c_uint8 * size)()
        info = _NativeFrameInfo()
        deadline = time.monotonic() + 3.0
        while True:
            result = self._native.wc_obs_capture_frame_bgra(
                self._handle,
                buffer,
                size,
                ctypes.byref(info),
            )
            if not result or time.monotonic() >= deadline:
                break
            if result not in (2, 1237):
                break
            time.sleep(0.05)
        if result:
            raise OSError(result, "wc_obs_capture_frame_bgra failed")
        used = info.stride * info.height
        array = np.frombuffer(buffer, dtype=np.uint8, count=used)
        bgra = array.reshape((info.height, info.stride // 4, 4))[:, : info.width, :].copy()
        return Frame(int(info.width), int(info.height), int(info.stride), bgra)


def native_source_dir() -> Path:
    return Path(__file__).with_name("native")


GameCaptureSession = WinCapSession
