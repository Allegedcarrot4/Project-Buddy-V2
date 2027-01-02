# Host Face Simulator — Visible Window Version

Renders the Project Buddy V2 RoboEyes animated face in a real window using
[Raylib](https://www.raylib.com/). No ESP32 hardware required.

## Files

| File | Purpose |
|------|---------|
| `minimal_gfx.h` | Arduino-free GFX base class with `drawPixel`, `fillRect`, `fillRoundRect`, `fillTriangle` |
| `host_canvas.h/.cpp` | Raylib-backed canvas: draws to a 320×172 buffer, renders to a scaled window |
| `host_face.cpp` | Main program: runs RoboEyes face modes in a window |
| `build.bat` | Windows build script using clang++ + Raylib MSVC build |
| `raylib_msvc/` | Raylib 6.2 Win64 MSVC build (headers + lib + DLL) |
| `raylib.dll` | Raylib runtime DLL (copied next to the executable) |

## Build

Requires [LLVM clang++](https://llvm.org/) at
`C:\Program Files\LLVM\bin\clang++.exe` and the vendored RoboEyes + Adafruit
GFX libraries already present in the project.

```bash
cd firmware/test/host/face_sim
build.bat
```

This produces `face_sim.exe` and copies `raylib.dll` next to it.

## Usage

Run all face modes sequentially (window pops up, cycles through each mode,
loops forever until you close the window):

```powershell
.\face_sim.exe
```

Run a single mode for N frames:

```powershell
.\face_sim.exe idle 150
.\face_sim.exe speaking 100
.\face_sim.exe laugh 60
.\face_sim.exe confused 60
```

Valid modes: `idle`, `listening`, `thinking`, `speaking`, `laugh`,
`confused`, `retry`, `quota`, `sleeping`, `auth`

### Controls
- **Close the window** or press **Esc** to exit early

## Face Modes

| Mode | Look | Behavior |
|------|------|----------|
| idle | DEFAULT | Autoblinker + idle gaze + curiosity |
| listening | DEFAULT | Attentive, curious, autoblinking, no idle |
| thinking | DEFAULT | Looking up (N), no idle |
| speaking | HAPPY | Eyes open, smiling |
| laugh | HAPPY + center-first vertical bounce | One-shot bounce, ~2s |
| confused | DEFAULT + center-first horizontal shake | One-shot shake, ~2s |
| retry | TIRED | Waiting to retry |
| quota | TIRED + closed | GPU quota exceeded |
| sleeping | DEFAULT + closed | Service unavailable |
| auth | ANGRY | Invalid API key |

## Geometry (matches firmware)

- Display: 320×172 (landscape)
- Eyes: 36×36 px, border radius 8, spacing 10
- Gaze targets stay at least 8 px from the display edge
- Centered at (119, 68)
- Window: 960×516 (3× scale)
- Frame rate: 30 fps (~33ms per frame)

## Notes

- The first frame of each mode starts with eyes closed; they open smoothly —
  that is RoboEyes' intended behaviour, exactly matching the firmware.
- Window title shows the current mode.
- `raylib.dll` must be next to `face_sim.exe` at runtime.
- Device Guard or similar endpoint protection may block execution of
  `face_sim.exe` on some corporate machines.  If blocked, compile and run on
  an unrestricted machine.
