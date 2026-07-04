# wincap

Experimental Windows window capture library with a small Python API and a native
C++ backend.

`wincap` currently provides:

- Visible window enumeration by title or process id.
- Exact capture by `HWND`.
- One-frame BGRA capture through a native GDI/PrintWindow bootstrap backend.
- OBS-compatible game-capture status probing for future injected hook work.

The name is intentionally generic: the first consumer is `gta-menu-reader`, but
the package is meant to be reusable by any Windows automation or OCR project
that needs to grab a specific window.

## Python Usage

```python
from wincap import WinCapSession

session = WinCapSession.from_title("Grand Theft Auto V")
print(session.window)
print(session.status())
frame = session.read_frame()
print(frame.bgra.shape)
```

`read_frame()` returns a `Frame` whose `bgra` field is a NumPy array. The current
native backend is expected to work for normal windows and some borderless games,
but it can still return black for exclusive/fullscreen or protected rendering
paths. True OBS-style game capture remains a native milestone.

## Debug Capture

One-frame capture by title:

```powershell
.\scripts\micromamba-e.ps1 run -n gta-menu-reader python -m wincap.debug_capture "Grand Theft Auto" --output debug-wincap/gta-frame.png
```

List matching visible windows, optionally filtered by PID:

```powershell
.\scripts\micromamba-e.ps1 run -n gta-menu-reader python -m wincap.debug_capture "Grand Theft Auto" --list
.\scripts\micromamba-e.ps1 run -n gta-menu-reader python -m wincap.debug_capture --pid 29060 --list
```

Capture a known window handle directly. This is preferred when multiple windows
match the same title:

```powershell
.\scripts\micromamba-e.ps1 run -n gta-menu-reader python -m wincap.debug_capture --hwnd 5050532 --output debug-wincap/gta-frame.png
```

Some games may require the command prompt/Python process to run elevated before
Windows allows enumeration or capture of the target window.

## Native Build

```powershell
cmd.exe /d /c 'call "D:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat" x64 && cmake -S wincap/native -B build/wincap_native -G Ninja -DCMAKE_CXX_COMPILER=cl.exe && cmake --build build/wincap_native'
```

The current native library exports:

- `wc_find_window_by_title`
- `wc_get_window_info`
- `wc_probe_hook`
- `wc_capture_window_bgra`

For compatibility, the Python loader can also use previous
`hwndshot_native.dll`, `wingrab_native.dll`, or `obs_game_capture_native.dll`
builds if they exist.

## OBS Game-Capture Roadmap

OBS game capture is not normal window capture. The Windows implementation lives
primarily in:

- `plugins/win-capture/game-capture.c`
- `plugins/win-capture/graphics-hook/`
- `plugins/win-capture/inject-helper/`
- `shared/obs-hook-config/graphics-hook-info.h`

The OBS flow is:

1. Resolve the target window to `HWND`, process id, thread id, and process
   architecture.
2. Inject `graphics-hook32.dll` or `graphics-hook64.dll` into the target process.
3. Hook D3D8/D3D9/DXGI/D3D12/OpenGL/Vulkan present paths.
4. Publish frame metadata through named events and mappings such as
   `CaptureHook_HookInfo<pid>` and `CaptureHook_HookReady<pid>`.
5. Transfer frames through shared D3D texture handles or shared memory buffers.

Next native milestones:

1. Port OBS `inject-helper` and the minimal `inject_library` wrapper.
2. Build a hook DLL based on the OBS `graphics-hook` design.
3. Implement shared-memory frame readback first.
4. Add shared-texture readback through D3D11 for high-FPS capture.
