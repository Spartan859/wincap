# wincap

Windows window and game capture library with a Python API and a native C++
backend.

`wincap` can capture normal windows by `HWND` and can also use an OBS-compatible
graphics hook for DirectX games. The wheel is self-contained: users do not need
to install OBS separately. The package vendors the required OBS win-capture
runtime files:

- `graphics-hook64.dll`
- `inject-helper64.exe`
- `get-graphics-offsets64.exe`

The project is alpha-quality and currently targets Windows x64 with 64-bit
Python.

## Install

```powershell
python -m pip install wincap
```

For the debug PNG command, install the optional OpenCV extra:

```powershell
python -m pip install "wincap[debug]"
```

## Quick Start

Capture a normal window:

```python
from wincap import WinCapSession

session = WinCapSession.from_title("Grand Theft Auto V")
frame = session.read_frame()
print(frame.width, frame.height, frame.bgra.shape)
```

Capture a game through the bundled OBS graphics hook:

```python
from wincap import ObsHookSession

with ObsHookSession.from_title("Grand Theft Auto V") as session:
    frame = session.read_frame()
    print(frame.width, frame.height, frame.bgra.shape)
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

Capture one frame with the normal window backend:

```powershell
python -m wincap.debug_capture --hwnd 203493516 --output debug-wincap/frame.png
```

Capture one frame with the bundled OBS graphics hook:

```powershell
python -m wincap.debug_capture --obs-hook --hwnd 203493516 --output debug-wincap/obs-hook-frame.png
```

You can override the bundled hook runtime if you need to test another OBS build:

```powershell
python -m wincap.debug_capture --obs-hook --hwnd 203493516 `
  --obs-capture-dir "C:\Program Files\obs-studio\data\obs-plugins\win-capture" `
  --output debug-wincap/obs-hook-frame.png
```

Some games require the terminal/Python process to run elevated before Windows
allows injection, module access, or frame capture.

## Native Build

The PyPI wheel includes a prebuilt Windows x64 DLL. To rebuild it yourself:

```powershell
cmd.exe /d /c 'call "D:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat" x64 && cmake -S wincap/native -B build/wincap_native -G Ninja -DCMAKE_CXX_COMPILER=cl.exe && cmake --build build/wincap_native'
```

Then copy `build/wincap_native/wincap_native.dll` to `wincap/native/`.

## License

GPL-2.0-only.

This package vendors OBS Studio win-capture binaries and uses OBS-compatible
graphics hook behavior. OBS Studio is licensed under GPLv2, so distributed
`wincap` wheels that include those binaries are GPLv2 as well.
