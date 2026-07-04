# wincap

Small Windows window capture library with a Python API and a native C++ backend.

`wincap` is currently focused on exact capture by `HWND`: find a visible window,
read its client area into a NumPy BGRA frame, and use that frame in automation,
OCR, computer vision, or debugging tools.

The project is alpha-quality. The current backend uses GDI/PrintWindow as a
bootstrap capture path. It works for normal windows and some borderless games,
but may return black frames for exclusive fullscreen, protected, or unusual
DirectX/OpenGL/Vulkan rendering paths. OBS-style injected game capture is on the
roadmap.

## Install

```powershell
python -m pip install wincap
```

For the debug PNG command, install the optional OpenCV extra:

```powershell
python -m pip install "wincap[debug]"
```

The first published wheel is Windows x64 only because it includes
`wincap_native.dll`.

## Quick Start

```python
from wincap import WinCapSession

session = WinCapSession.from_title("Grand Theft Auto V")
print(session.window)

frame = session.read_frame()
print(frame.width, frame.height, frame.bgra.shape)
```

Capture by an exact window handle:

```python
from wincap import WinCapSession

session = WinCapSession.from_hwnd(203493516)
frame = session.read_frame()
```

List visible windows:

```python
from wincap import enumerate_windows

for window in enumerate_windows(title_contains="Grand Theft Auto"):
    print(window)
```

## Debug CLI

List matching windows:

```powershell
python -m wincap.debug_capture "Grand Theft Auto" --list
python -m wincap.debug_capture --pid 38636 --list
```

Capture one frame:

```powershell
python -m wincap.debug_capture --hwnd 203493516 --output debug-wincap/frame.png
```

Some games require the terminal/Python process to run elevated before Windows
allows enumeration or capture of the target window.

## Native Build

The PyPI wheel includes a prebuilt Windows x64 DLL. To rebuild it yourself:

```powershell
cmd.exe /d /c 'call "D:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat" x64 && cmake -S wincap/native -B build/wincap_native -G Ninja -DCMAKE_CXX_COMPILER=cl.exe && cmake --build build/wincap_native'
```

Then copy `build/wincap_native/wincap_native.dll` to `wincap/native/`.

The current native library exports:

- `wc_find_window_by_title`
- `wc_get_window_info`
- `wc_probe_hook`
- `wc_capture_window_bgra`

## OBS Game-Capture Roadmap

OBS game capture is not normal window capture. Its Windows implementation uses
`plugins/win-capture/game-capture.c`, `graphics-hook/`, `inject-helper/`, and
`shared/obs-hook-config/graphics-hook-info.h`.

The rough flow is:

1. Resolve target `HWND`, process id, thread id, and architecture.
2. Inject `graphics-hook32.dll` or `graphics-hook64.dll`.
3. Hook D3D8/D3D9/DXGI/D3D12/OpenGL/Vulkan present paths.
4. Publish frame metadata through named events and file mappings.
5. Transfer frames through shared D3D texture handles or shared memory buffers.

Planned native milestones:

1. Port the minimal OBS-style injector/helper.
2. Build a graphics hook DLL.
3. Implement shared-memory frame readback.
4. Add D3D11 shared-texture readback for high-FPS capture.

## License

MIT
