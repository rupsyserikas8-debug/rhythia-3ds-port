# Rhythia3DS

A native Nintendo 3DS homebrew rhythm game inspired by **Rhythia Rewrite**, reimplemented in
C++ with devkitARM/libctru. **RESEARCH.md** documents the reverse-engineering findings this
project is built on (engine identification, beatmap/skin formats, exact scoring formulas, and
the real rhythia.com API — verified against the live site, endpoints are not guessed).

> Status: **early**. The platform-independent core (parsers, scoring, input, store models) is
> complete and host-tested (66/66 checks pass, including against real `.rhm`/`.sspm` samples
> downloaded from rhythia.com). The 3DS app provides the local map library, importer and a
> dual-screen play loop with a **silent practice clock — the audio decoder is not wired yet**,
> and the in-game Map/Skin Stores are the next milestone. The `.3dsx` build has not yet been
> produced in the current environment because devkitPro is not installed here (see Build).

## Controls

| Input | Menu | Gameplay |
|---|---|---|
| D-Pad ↑/↓ or tap row | select map | — |
| A | play selected map | — |
| X | import new maps from the import folder | — |
| Y (twice) | delete selected map | — |
| Stylus drag on lower screen | — | move cursor (relative tablet mode; lift & retouch anywhere, cursor does not jump) |
| START | exit app | pause / resume |
| B | — | quit to menu |

Lower screen during play is the stylus tablet; upper screen is the playfield (pseudo-3D note
approach matching the original's camera math), HUD, combo/score/accuracy/health.

## SD card layout

```
sdmc:/3ds/Rhythia3DS/
  import/      drop .rhm / .sspm / .phxm / .txt maps here, press X in the menu to import
  maps/        installed maps (PHXM folders: metadata.json + objects.phxmo + audio.<ext> + cover.png)
  skins/       installed skins (folder layout, see RESEARCH.md section 6)
```

Installed maps are listed automatically. Import validates each file (RHM zip JSON / `SS+m`
SSPM / PHXM zip / SSMapV1 text), decodes notes, and installs a PHXM folder; the source file is
removed only after a successful install.

## Build

### 3DS target (.3dsx)

1. Install **devkitPro** for Windows from https://devkitpro.org (includes devkitARM + pacman).
2. In the MSYS2 shell provided by devkitPro, install the 3DS packages if not already present:

   ```
   pacman -S 3ds-dev
   ```

   (This provides libctru, citro2d/citro3d and `3dsxtool`. Audio codec ports — libvorbis/tremor
   and mpg123 — are the pending dependency to verify for the audio milestone; see RESEARCH.md §9.)
3. With `DEVKITPRO` set (the installer sets it to `C:\devkitPro`), run:

   ```
   make
   ```

   Output: `Rhythia3DS.3dsx` (copy to `sdmc:/3ds/`). A `.cia` can be produced afterwards with
   `makerom`/`bannertool` once the `.3dsx` milestone is verified on hardware.

### Host core tests (no devkitPro needed)

The core library in `src/core` is platform-independent C++17. With any host `g++`:

PowerShell:

```powershell
./tests/build-host-tests.ps1
./tests/host_tests.exe <sample.rhm> <sample.sspm>   # sample paths optional
```

or directly:

```bash
g++ -std=c++17 -O2 -Wall -Wextra -Isrc/core \
  src/core/json.cpp src/core/inflate.cpp src/core/zip.cpp \
  src/core/parse_maps.cpp src/core/judgment.cpp src/core/store_api.cpp \
  tests/host_tests.cpp -o host_tests
./host_tests [sample.rhm] [sample.sspm]
```

## What works today

- Beatmap parsers: RHM (zip + JSON), SSPM v1/v2, PHXM (zip + folder, `objects.phxmo`),
  SSMapV1 text — validated against real samples (469-note RHM, 343-note SSPM).
- Core: own inflate + zip reader (no zlib dependency), minimal JSON parser.
- Gameplay rules identical to the original: overlap hit test (±0.07 box), 55 ms window,
  timing-based score gain, combo/multiplier (1–8) progression, accuracy truncation, health/fail.
- Stylus tablet input: relative mode with lift-to-reposition, absolute mode with calibration
  area, sensitivity/smoothing settings, bounds clamping.
- Store protocol models: `getBeatmaps` / `getSkinAssets` request builders and tolerant response
  parsers for the verified production API (anonymous listing; downloads via `static.rhythia.com`).
- 3DS app shell: map library scanning, importer, delete, dual-screen play loop, results screen.

## Roadmap (next milestones, in order)

1. Produce and test the first `.3dsx` with devkitPro; fix toolchain issues.
2. NDSP audio: Ogg Vorbis + MP3 streaming decoders driven by a sample-accurate song clock;
   hit/miss sounds; then remove the silent practice clock.
3. Skin loading (folder skins: cursor/note/grid images, colorsets, sounds) + `.rhs` importer.
4. Map Store UI over HTTPS (`httpc`): search/filter/sort, details, download with progress +
   cancel, install + duplicate detection via `mapHash`.
5. Skin Store UI: asset types (`rhs`/`cursor`/`note`/`border`/`colorset`), preview, install.
6. Settings screen (all defaults from RESEARCH.md §4.4), personal bests per map, calibration UI.
7. `.cia` packaging; on-hardware latency/timing tuning for Old3DS and New3DS.

## Notes on compatibility & licensing

Rhythia3DS reimplements behaviour and file formats; it contains no code or assets from the
original game. Community maps/skins remain their creators' property — rhythia.com warns that
uploads are not guaranteed to be correctly licensed, and the stores preserve creator names.
