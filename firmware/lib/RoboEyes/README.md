# RoboEyes (vendored)

Exact upstream source from
[FluxGarage/RoboEyes](https://github.com/FluxGarage/RoboEyes) tag `v1.1.2`:

- `src/FluxGarage_RoboEyes.h` (upstream header still carries the string
  "V 1.1.1"; tag `v1.1.2` is the pinned release)
- `LICENSE.txt` — GNU General Public License v3.0
- `library.properties` — upstream metadata

RoboEyes is licensed under **GPL-3.0**. See `LICENSE.txt`; any firmware
binary distributed with RoboEyes linked in is subject to GPL-3.0.

The header defines `BGCOLOR`, `MAINCOLOR` and the `DEFAULT`/`TIRED`/`ANGRY`/
`HAPPY`/`ON`/`OFF`/`N`/... macros at global scope and is therefore included
by exactly one translation unit (`src/face_controller.cpp`).
