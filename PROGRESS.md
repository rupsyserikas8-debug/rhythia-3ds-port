# PROGRESS.md — Rhythia3DS milestone log

Updated after each milestone. "Verified" means observed command output, not assumed.

## Milestone 0 — Baseline (before toolchain work) — 2026-12-11

- Project state: platform-independent core complete and host-tested (66/66 checks, incl. real
  `.rhm`/`.sspm` samples). 3DS app shell written but never compiled for ARM. See RESEARCH.md.
- Environment inventory (verified):
  - `C:\devkitPro` **absent**, `DEVKITPRO`/`DEVKITARM` env vars unset → no 3DS toolchain yet.
  - **Azahar 2127.1 installed** at `C:\Program Files\Azahar` (registry DisplayVersion 2127.1).
  - Disk C: ~271 GB free. Host `g++` (MinGW-w64 WinLibs) present; no host zlib (core ships own inflate).
- Plan: install devkitPro via official NSIS installer (silent if possible), then bootstrap
  `3ds-dev` packages with the bundled pacman in a single transaction (devkitPro rate-limits
  pacman syncs — avoid repeated `pacman -Sy`).

## Milestone 1 — devkitPro installation — COMPLETE (2026-12-11)

- Attempt A (official NSIS installer `devkitProUpdater-3.0.3.exe`, Authenticode-valid,
  signed by devkitPro): silent run `/S /D=C:\devkitPro` exited 0 after downloading
  `msys-2.10.0.1.7z` (112 MB) but **installed nothing** (no `C:\devkitPro` created) —
  component selection defaults to nothing in silent mode (matches known winget issue).
  Not retried further; no partial state left.
- Attempt B (completed): user already has MSYS2 at `C:\msys64` (installed 2026-07-28).
  Following https://devkitpro.org/wiki/devkitPro_pacman "Customising Existing Pacman
  Install" for MSYS2:
  - Backup `C:\msys64\etc\pacman.conf.bak-rhythia3ds`; appended `[dkp-libs]`
    (`https://pkg.devkitpro.org/packages`) and `[dkp-windows]`
    (`https://pkg.devkitpro.org/packages/windows/$arch/`) to `C:\msys64\etc\pacman.conf`.
  - `pacman-key --recv BC26F752D25B92CE272E0F44F7FD5492264BB9D0 --keyserver
    keyserver.ubuntu.com` (imported, locally signed), `pacman -U
    https://pkg.devkitpro.org/devkitpro-keyring.pkg.tar.zst`
    (`devkitpro-keyring-20241017-2`), `pacman-key --populate devkitpro`.
  - `pacman -Syu --noconfirm` (two-phase as usual: first pass updated MSYS2 core
    runtime and closed the shell; second pass completed) then one
    `pacman -S --needed --noconfirm 3ds-dev` — rc=0. (One transient SSL download
    error for `perl` during the update; transaction still completed.)
  - Installed (20 pkgs): devkitARM r68 / arm-none-eabi-gcc 16.1.0, libctru 2.7.1,
    citro2d 1.7.0, citro3d 1.7.1, 3dstools 1.3.1, tex3ds 2.3.0, picasso, catnip,
    3dslink, 3ds-examples, devkitarm-cmake/crtls/newlib, 3ds-cmake/pkg-config.
  - Later: `pacman -S --needed --noconfirm make` (make 4.4.1) from already-synced
    DBs (no extra `-Sy`) — MSYS2 base lacked `make`.
  - Env: login shell sources `/etc/profile.d/devkit-env.sh` →
    `DEVKITPRO=/opt/devkitpro`, `DEVKITARM=/opt/devkitpro/devkitARM`, PATH+=tools/bin.

## Milestone 2 — Toolchain verification — COMPLETE (2026-12-11)

- `arm-none-eabi-gcc.exe (devkitARM) 16.1.0` runs; `/opt/devkitpro/tools/bin` has
  `3dsxtool`, `smdhtool`, `3dslink`, `tex3ds`, `picasso`, `bin2s`, `mkromfs3ds`.
- Headers: `/opt/devkitpro/libctru/include/3ds.h`, `citro2d.h`, `citro3d.h`
  (citro* headers now live in libctru include, not portlibs). Rules file is
  `/opt/devkitpro/devkitARM/3ds_rules` (no `libctru/3ds_rules` in libctru 2.7.1).

## Milestone 3 — First `.3dsx` build — COMPLETE (2026-12-11)

- `Makefile` rewritten to the modern `$(DEVKITARM)/3ds_rules` template (sources
  `src/core src/3ds`, include `src/core`, `-std=gnu++17`, `-specs=3dsx.specs`,
  SMDH title "Rhythia3DS"). The previous hand-written Makefile included a
  non-existent rules path and used host `$(CXX)`.
- ARM compile fixes (no functionality removed):
  - `src/core/judgment.cpp`: `std::max<std::uint32_t>(...)` ×2 — on ARM newlib
    `uint32_t` is `long unsigned` ≠ `unsigned int`, breaking template deduction
    (host Windows typedef masked this).
  - `src/3ds/main.cpp` → citro2d/citro3d 1.7 APIs: `C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)`,
    `C2D_Init(C2D_DEFAULT_MAX_OBJECTS)`; text via `C2D_TextBufNew(8192)` +
    `C2D_TextFontParse` + `C2D_TextBufClear` every frame + `C2D_WithColor`;
    system font `nullptr` instead of removed `C2D_SYSFONT_TEXT` /
    `C2D_FontLoadSystem` (avoids cfguInit); `<unistd.h>` for `rmdir`;
    `static_cast<unsigned int>` for `%u` snprintf args.
- Build (MSYS2 bash, login shell): `cd /c/Users/paul6/Rhythia3DS && make -j4` →
  `Rhythia3DS.3dsx` **333,952 bytes** + `Rhythia3DS.smdh` 14,016 bytes.
  `file` reports: "Nintendo 3DS Homebrew Application (3DSX)" — genuine
  devkitPro-built artifact, linked against real libctru/citro2d/citro3d.
  Remaining diagnostics are harmless GCC param-passing notes.
- Host tests re-run after fixes (WinLibs g++): **66 passed, 0 failed** incl.
  sample `.rhm`/`.sspm`.

## Milestone 4 — Azahar verification + input test — PARTIAL (2026-12-11)

- **Original-3DS configuration**: hand-editing `is_new_3ds=false` in
  `%APPDATA%\Azahar\config\qt-config.ini` does **not** persist — Azahar's frontend
  rewrites `true` on startup (verified 3× incl. byte-level edit; backup of the
  original file at `qt-config.ini.bak-rhythia3ds`). The GUI toggle works:
  Configure (Ctrl+,) → System → "New 3DS-Modus aktivieren" unchecked via UI
  Automation → persisted `is_new_3ds=false`. (An elevated idle Azahar instance
  from 16:59 also rewrote the config and could not be closed from a
  non-elevated shell — UIPI/access-denied; user closed it manually.)
- **Boot verified on original Nintendo 3DS model** (Azahar 2127.1):
  `System_IsNew3ds: false` in log; window title `Azahar 2127.1 | Rhythia3DS`,
  process responding after 12 s; `Cubeb Audio Stream Started` (NDSP init OK);
  expected non-fatal 3DSX notices (`SelfNCCH … might be a 3dsx file`,
  `Failed to find title id for ROM`); `ConfigureNew3DSCPU` unimplemented by
  Azahar (libctru startup call — stubbed, non-fatal). App created its SD dirs
  in the emulated card: `sdmc/3ds/Rhythia3DS/{import,maps,skins}`.
  Screenshot saved to `%TEMP%\kilo\azahar-rhythia3ds.png` for manual inspection.
- **Not yet verified (needs human/hardware)**: touchscreen-as-tablet cursor
  movement, gameplay rendering details, and any audio output (no decoder yet).
  Azahar maps host mouse to the bottom-screen touch panel for manual testing.
  Also note: the app currently has no console/debug output, so headless
  verification is limited to emulator log + side effects (SD dirs).
## Tablet setup + visual polish (2026-12-11)

- **Tablet Setup screen** (menu: **SELECT**; also touch rows). Rows: Mode
  (Relative/Absolute), Sensitivity, Abs. sensitivity, Tablet width, Tablet
  height, Center X, Center Y, Reset. D-Pad up/down select, left/right or A
  adjust, B or START back; bottom-screen rows have `[-]`/`[+]` touch zones.
  Every change auto-saves to `sdmc:/3ds/Rhythia3DS/settings.json`, loaded at boot.
- **Mapping**: the tablet rect (center + size, defaults 0.5/0.5 and 90%x70% of
  the bottom screen) is the calibration area. Absolute mode: tablet center ->
  play-area center, tablet edges -> play bounds (x abs. sensitivity) — i.e. the
  tablet area maps 1:1 onto the play area. Relative mode: drag speed scales
  inversely with tablet size fractions (full-screen tablet = previous feel).
- **Verified**: host tests 70/70 (new: half-width tablet doubles relative
  speed; tablet center -> play center; tablet edge -> bounds; tablet defaults).
  Azahar (original 3DS): SELECT opened setup, adjustment wrote
  `settings.json` (`absoluteInput:true` from the test toggle — reset via the
  Reset row or delete the file in the emulated SD). `.3dsx` rebuilt (370,200 B).
- **Polish**: dark panels with pink accent lines in menu/results/settings;
  zebra map rows with black-on-pink selection; playfield grid lines + bounds
  outline; notes with approach rings and white cores; cursor trail + layered
  cursor; HUD song-progress bar + outlined health bar; pause/fail panels;
  bottom tablet rect drawn from settings with center crosshair and mode label.
  Look deliberately plain/functional (system font, flat colors) rather than
  textured. Screenshot: `%TEMP%\kilo\azahar-settings.png`.

## Milestone 5 — Audio (NDSP Vorbis/MP3) — PENDING
## Milestone 6 — Map Store — IN PROGRESS (connectivity + download done, 2026-12-11)

- New 3DS HTTP client `src/3ds/netapi.{hpp,cpp}` over libctru `httpc`:
  `httpPostJson` / `httpGet` with redirect following (≤5), 32 MB GET cap,
  error strings carrying the hex `Result` code. TLS cert verification disabled
  (`SSLCOPT_DisableVerify`, same pattern as devkitPro's http examples — needed
  for https to work at all here; revisit before any release).
- Menu wiring: **R** = fetch ranked beatmaps page 1 (`POST
  https://production.rhythia.com/api/getBeatmaps` via core
  `buildGetBeatmapsRequest`/`parseBeatmapList`), **A** on an online entry
  downloads its `beatmapFile` into `sdmc:/3ds/Rhythia3DS/import/` and runs the
  existing import/install pipeline; **L** back to local list. Every attempt
  writes `sdmc:/3ds/Rhythia3DS/net_status.txt` (status/bytes/parse result).
  Requests are synchronous (UI freezes during transfer) — acceptable v1.
- **Schema fix found live**: server expects `creator` as a *number* (creator id)
  or omitted; `""` → HTTP 400, `0` → only creator 0's maps. Core changed:
  `BeatmapQuery::creatorId` (long long, 0 = omit field).
- **Verified end-to-end in Azahar (original 3DS model)**: R fetch → HTTP 200,
  65,212-byte response, `total=1223`, 50 items parsed (first: "onoken –
  Sagashi Mono (BMS Edit)" by yoru). A download → `rhythia-269274-….sspm`
  16,677,663 bytes saved to import/, parsed and installed as PHXM folder
  `maps/Don Omar - Virtual Diva (Cut Ver.)/` (`metadata.json`,
  `objects.phxmo`, `audio.mp3`, `cover.png`). Host tests still 66/66.
- Remaining for M6: search/filter/sort UI, pagination beyond page 1, nicer
  error/progress display, rate-limit friendliness (fetch is manual, 1 req).
  Note: project was moved by the user to `C:\Users\paul6\Downloads\Rhythia3DS`
  (copy also in `Music\Rhythia3DS - Kopie`); build from the Downloads path.
## Milestone 7 — Skin Store — PENDING

## Menu/settings UI overflow fix + hollow notes (2026-12-11)

- `drawText` now measures with `C2D_TextGetDimensions` (scratch buffer cleared
  per measurement) and auto-shrinks (min 0.34) or truncates with `...` to a
  `maxWidth`; added `drawTextRight`. Menu/settings rebuilt with header/footer
  bands and shared row constants (`kMenuRowY/H`, `kSetRowY/H`) so drawn rows
  match touch hit-testing.
- Notes are now hollow rings (`drawHollowCircle`, 28-segment triangle ring,
  thickness ~32% of radius): the expanding approach ring and the solid
  hit-flash circle were removed (hit/miss text remains). Cursor is a hollow
  white ring with a small note-colored center dot.
- Tablet Setup extended 8 → 11 rows: Note size (0.30–2.00 slider), Note color
  (Pink/White/Cyan/Yellow/Lime/Orange/Purple/Red), Background
  (Midnight/Black/Navy/Plum/Forest/Maroon/Slate/Teal, applied to the play
  screen clear color). New `noteColorIndex`/`bgColorIndex` persisted in
  `settings.json`; row height compressed to 17px to fit.
- Verified: ARM `.3dsx` rebuilt (378,440 bytes), host tests 70/70, Azahar
  (original 3DS) settings navigation cycles note color → White (1) and
  background → Black (1) with persistence; `is_new_3ds=false` unchanged.
  Screenshot: `%TEMP%\kilo\azahar-hollow-notes.png`.

## Reference-look redesign (2026-12-11, from `the pictures/` screenshots)

- Screenshots analyzed programmatically (assistant cannot view images): dominant
  colors, brightness-grid layout, and OCR text positions. Gameplay reference:
  pure-black background, title + `mm:ss / mm:ss` top-center, vertical health
  bar at the left edge, multiplier left, ACCURACY bottom-left, right column
  SCORE / POINTS / MISSES / NOTES, pale blue-grey grid, cyan notes. Menu
  reference: map list on the right (title / mapper / stars+length per entry),
  selected-map details with cover art bottom-left, PLAY button.
- Gameplay HUD rebuilt to match that layout (inspired, not copied): top-center
  title + timer, thin progress line at the very top, left-edge vertical health
  bar, left multiplier/combo + ACCURACY, right SCORE (comma-grouped) / POINTS
  (multiplier progress) / MISSES / NOTES (judged/total). Grid lines recolored
  to pale blue-grey (`#516872` center).
- Menu top screen rebuilt: slim header, left details panel (placeholder cover
  art drawn as hollow note rings -- no textures, keeps o3DS RAM/perf safe),
  title/artist/difficulty/stars/notes/length, PLAY or DOWNLOAD button in the
  note color; right compact two-line map list; status + key hints bottom-right.
  Bottom screen keeps the touch list; tablet gameplay unchanged.
- Defaults changed to the reference look: background = Black, note color =
  Cyan (existing saved `settings.json` values still win).
- Verified: ARM `.3dsx` rebuilt (384,068 bytes), host tests 70/70. Azahar
  visual check pending: user's Azahar instance was open during the build, so
  no second instance was launched over it.

## Stacked-note scatter fix + gray edge ring (2026-12-11)

- Notes were projected with approach depth `wz` (perspective), so notes
  behind a stack on one tile fanned out from screen center instead of
  aligning on their tile. Notes now project at fixed `wz = 0` (exact tile
  position) and only grow (50%→100% radius) and fade in while approaching.
- Added a thin gray ring (1.5 px) flush on the outer edge of each note ring
  (not outside it) for visibility, drawn for notes with radius ≥ 5 px.
- Rebuilt ARM `.3dsx` (384,060 bytes); Azahar visual check pending (user's
  instance open/empty, not disturbed).

## Windows resource monitor + FPS (2026-12-11)

- In-game FPS counter: smoothed frame-rate (EMA of `osGetTime` deltas) drawn
  bottom-right on the play screen (`%u FPS`), gated by `settings.displayFps`
  (default on, now persisted in `settings.json`).
- Companion Windows tool `tools\monitor-azahar.ps1`: finds the Azahar
  process and prints per-second RAM (working set + private), CPU % (delta
  over elapsed / core count), and optionally GPU % via `\GPU Engine(*)`
  counters for that PID. GPU sampling is opt-in (`-Gpu`) because enumerating
  GPU-engine counters takes ~60 s per sample on this system; PresentMon is
  detected/reported if installed (FPS itself is shown in-game).
- Tested read-only against the running Azahar (PID 48628, ~494 MB RAM,
  ~21–35% CPU idle-empty). ARM `.3dsx` rebuilt (385,472 bytes).

## 3D approach motion + autostereoscopic 3D (2026-12-11)

- Notes again fly toward the player: projected with depth
  `wz = -4 * (1 - travelled)` (shallower than the old -15, so stacked notes
  fan out much less than before) with perspective-scaled radius. The gray
  edge ring is kept. Hollow circles now use 48 segments (smoother at native
  resolution; the panel itself is fixed 400×240 per eye on hardware).
- Real stereoscopic 3D (hardware-only feature): `gfxSet3D(true)` at startup,
  left+right top targets created, and the whole top-screen scene is rendered
  per eye when the physical 3D slider is up (`osGet3DSliderState() > 0.05`).
  Separation (5 px × slider) is applied inside `project()` scaled by
  perspective, so approaching notes get depth disparity while HUD/text stays
  flat. With the slider at 0 only the left eye renders (full 2D, no extra
  cost). Azahar emulates the slider state (0 unless its 3D option is used).
- ARM `.3dsx` rebuilt (383,940 bytes). Not boot-verified by assistant: user's
  Azahar instance (PID 48628) was running the game, left undisturbed.
- Camera parallax (Rewrite-style): the playfield/grid/notes/cursor shift a
  few px with the cursor (max ~6 px at default `cameraParallax` 0.25, scaled
  by perspective), smoothed with a per-frame lerp so it glides. Applied in
  `project()` via `parX/parY`. Rebuilt (384,516 bytes).
- Tilted-plane motion + overlay order (from new reference screenshot in
  `the pictures\`, analyzed programmatically): playfield vertically squashed
  (×0.8 in `project()`) for a perspective-plane feel; notes now travel from a
  vanishing point above center (`horizonY = centerY - 78`, perspective factor
  `camZ/(camZ+6*(1-travelled))`) down to their exact tile, growing as they
  approach. Notes are drawn far-to-near (reverse time order) so nearer notes
  overlay farther ones; grid stays behind notes and the cursor stays on top.
  Rebuilt (384,548 bytes).
- Bigger 3D play box + smoother edges: `pxPerWorld` 62→76 (box ~208×166 px
  on the 400×240 top screen; notes/cursor scale with it). The box now has a
  back face scaled toward the horizon point, shaded side walls (triangles),
  and soft double-drawn connector edges, so it reads as a 3D box the notes
  travel into. Hollow circles use 96 segments now; true MSAA is not available
  on the LCD screen target in citro2d, so smoother geometry is used instead.
  Rebuilt (386,312 bytes).
- Frame-cost optimization for stable 60 Hz: text widths are now cached
  (`textWidthPx` unordered_map keyed by string+scale, single system font),
  since every `drawText` previously re-parsed glyphs into the scratch buffer
  every frame (×2 eyes in stereo). The panel itself is fixed 60 Hz hardware;
  this keeps the frame cheap enough to hold it. Rebuilt (393,364 bytes).
- Lag-hitch optimizations: `judgeNotes` and the note draw loop previously
  scanned the whole map every frame; both now use sliding windows
  (`firstIdx`/`drawFirst`/`drawEnd`, notes are time-sorted) so per-frame cost
  is independent of map length. Hollow-circle segments adapt to radius
  (12–64 instead of fixed 96/48) and the gray edge ring only draws at
  radius ≥ 8. Rebuilt (393,984 bytes).
- Real music playback (sleep-session work, completed): NDSP streaming via
  new `src/3ds/audio.{hpp,cpp}`. Vorbis (Tremor), MP3 (mpg123, forced stereo
  PCM16) and WAV decoders behind one interface; a worker thread decodes
  4096-frame chunks and queues exactly one wave buffer at a time
  (Clear + Add) on a wall-clock deadline schedule, pre-decodes chunk 1
  during the approach lead-in and releases it at song-time zero.
  Probing in Azahar showed why: libctru's NDSP completion signaling
  (status sync, sample position, frame callbacks, `dspFrames`) never
  fires under Azahar's HLE DSP, and `ndspChnWaveBufAdd` blocks once
  ~5 buffers are pending — the chunked single-buffer model sidesteps
  both and also works on hardware. PAUSE uses `ndspChnSetPaused` +
  deadline shifting; position stays within one chunk of the song timer.
  Synthesized hit (~990 Hz) / miss (~150 Hz) SFX on channel 1 with
  per-setting enable/volume. Diagnostics in `audio_status.txt`
  (chunks queued, thread stage/heartbeat, decoded position).
- Gameplay quick fixes: menu note counts from metadata only (boot scan no
  longer keeps every map's notes in RAM; selected map reloads on play),
  early-hit window (notes hittable up to 55 ms early, `localOffsetMs`
  applied to judging), B pauses while playing / quits while paused,
  health-empty now fails to Results, Results shows letter grade
  (SS/S/A/B/C/D/F), timing settings (`cameraParallax`, `localOffsetMs`,
  `approachRate`, `approachDistance`, `noFail`) persisted in
  `settings.json`. Host tests 70/70 pass; build 806,136 bytes
  (mpg123 + Tremor statically linked). Verified in Azahar (original-3DS
  mode): menu â†’ play â†’ pause/resume â†’ B-pause â†’ B-quit, music stream
  advancing in sync with the song timer.
- Cover art in the menu left panel (completed): safe PNG decoder
  (`src/3ds/cover.{hpp,cpp}`, own inflate, gates: file ≤ 2 MiB, dims
  ≤ 2048, inflated ≤ 16 MiB, no interlace; JPEG stays placeholder),
  box-average downscale to ≤256, center-cropped to the 162×82 panel
  aspect and drawn with LINEAR filtering + clamp-to-edge. Oversized
  covers (e.g. Don Omar 3072×3072) keep the hollow-rings placeholder.
  GPU format findings from synthetic texture probes in Azahar:
  `C3D_TexUpload` does a plain memcpy, and the PICA200 fetches texels
  in tiled order (8×8 tiles row-major across the width, Morton order
  within a tile) with ABGR byte order — so `loadPngCover` now emits
  ready-to-upload tiled ABGR data (POT clamped to ≥8). Verified in
  Azahar: Kobaryo "True Hero" cover renders with correct colours,
  tiling and orientation (0.86 correlation vs expected crop, flipped
  variants ≈0); Don Omar still shows the placeholder. Host tests
  70/70 pass; build 820,760 bytes.
- Square playfield + search/star filter + settings page 2 + DIY keyboard
  (2026-12-12): removed the `0.8` Y-squash in `project()`, set
  `pxPerWorld = 66`, `centerY = topH/2 + 12`; verified in Azahar from a Play
  screenshot: playfield outline 377×377 px, aspect 1.000 (was 1.25).
  Menu search/filter: `searchText` + star presets (`Any stars`, `0-5`, `0-3`,
  `3-5`, `5+`, `6+`); D-Pad Left/Right cycles presets, ZR or bottom-left footer
  touch opens search, ZL clears search+preset. Local filtering is instant
  (`mapMatchesFilter`); online fetch passes `textFilter`/`minStars`/`maxStars`.
  Verified in Azahar: `3-5 stars` correctly emptied the 0★ list
  (`No maps match filter.`, `0/0`), and cycling back restored maps.
  Settings page 2 (L/R toggles pages, `SETTINGS 1/2` / `2/2`): approach rate,
  approach distance, local offset, camera parallax, No fail, hit sound,
  miss sound, Show FPS, grid guides, hit popups, miss popups; persisted in
  `settings.json` and wired into play (grid guides + popup toggles, plus the
  prior timing settings). Page 1 verified visually in Azahar; page 2 shares
  the same adjust/save path and its keys are present in the emulated
  `settings.json` after the new build saved.
  SWKBD abandoned: triggering the software keyboard crashed/failed to appear
  under Azahar in tests and was unreliable for this port, so it was replaced
  with a built-in touch/D-Pad keyboard (`Screen::Search`, QWERTY rows, shift,
  DEL, Space/Clear/Done; START commits, B cancels). Built and wired (ZR key
  and footer touch), but full Azahar end-to-end typing verification was not
  completed because repeatedly launched test instances were closed at the PC
  before synthetic input could be trusted; treat DIY keyboard + Settings
  page 2 as code-verified, hardware/user-session verification pending.
  Final build: `EXIT:0`, `Rhythia3DS.3dsx` 834,912 bytes (2026-12-12
  12:18:32); host tests 70/70 pass. Azahar config left intact
  (`is_new_3ds=false`), no Azahar process left running by the assistant.
- Note-speed fix to match Rewrite (2026-12-12): user reported note speed
  differed from the real game. Root cause was visual, not the 0.5 s window:
  notes were projected at `wz = 0` and then faked toward a horizon point
  (`centerY - 78`) with scale `camZ/(camZ + 6*(1-travelled))`, i.e. only
  6 world units of depth and the wrong vanishing point/velocity curve.
  Replaced with the decompiled `NoteRenderer` formula: remaining distance
  `dist = untilHitMs/(1000*ApproachTime)*ApproachDistance/Speed` (15 units
  at spawn → 0 at the plane → −1.65 pushback at +55 ms), projected with the
  real camera (`camZ = 3.75`, `wz = -dist`, scale `3.75/(3.75+dist)` =
  0.20 at spawn, notes converging to screen centre like upstream).
  Formula lives in `Settings::noteDistance()` with 4 new host checks
  (500 ms→15, 250 ms→7.5, 0 ms→0, −55 ms→−1.65). Host tests 74/74 pass;
  ARM build `EXIT:0`, `Rhythia3DS.3dsx` 834,980 bytes (13:22:03).
  Azahar visual re-check pending (no instance launched over the user's
  session); defaults remain ApproachRate 30 / ApproachDistance 15.
- Optimization + UI modernization pass (2026-12-12, gameplay unchanged):
  - `drawHollowCircle` no longer calls trig per segment per note: a static
    256-point unit-circle table is built once; the gray edge ring now caps
    at 24 segments (sub-pixel difference at note radii).
  - `drawText` now parses each unique string once into a persistent
    `C2D_Text` cache (cap 240 entries / 8192 glyphs, clear-and-retry on
    overflow) instead of re-parsing glyphs every frame; the string copy is
    also skipped when the text fits without truncation.
  - Menu cover lookup no longer rescans the selected map folder with
    `listFiles()` every frame — the cover path is cached per folder and
    only rescanned when the selection changes folder.
  - Makefile `-O2` → `-O3` (ARM11/o3DS arch flags unchanged).
  - Look: `drawPanel` is now a rounded panel with a soft drop shadow and
    1 px border ring; the menu left/right panels, selected-row highlight,
    PLAY/DOWNLOAD button and status box are rounded; menu/settings/search
    screens (top+bottom) get a subtle 8-band vertical gradient behind the
    panels. Play screen rendering is untouched apart from the trig-table
    optimization (identical geometry).
  - Clean ARM build `EXIT:0` (pre-existing warnings only),
    `Rhythia3DS.3dsx` 863,668 bytes; host tests 74/74 pass. Visual check
    pending in the user's own Azahar/hardware session (no instance
    launched by the assistant).
