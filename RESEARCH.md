# RESEARCH.md — Rhythia Rewrite (Windows) findings for Rhythia3DS

Date of investigation: 2026-12-11. All findings below come from **static inspection only**.
The supplied `Rhythia.exe` / DLLs were never executed. Samples downloaded from the official
site (`static.rhythia.com`) were opened as data files only.

> Licensing note: the original game's code and bundled assets are treated as proprietary.
> This project reimplements behaviour and file-format compatibility from observed formats;
> no original code or assets are copied into Rhythia3DS. Community maps/skins keep their
> creators' rights — the website itself warns uploads are not guaranteed correctly licensed.

---

## 1. What the Windows build actually is

Input: `C:\Users\paul6\Downloads\Windows\` (`Rhythia.exe` 170,199,872 bytes + `data_Rhythia_windows_x86_64\`).

| Fact | Evidence |
|---|---|
| Engine | **Godot 4.7.2, .NET (C#) export** — `GodotSharp/4.7.2` in `Rhythia.deps.json`; PCK header version fields `4 / 4 / 7 / 2` |
| Runtime | Self-contained **.NETCoreApp v10.0** (runtime pack 10.0.4, `coreclr.dll`, ~200 framework DLLs) |
| Game assembly | `data_...\Rhythia.dll` (561,152 bytes) + `Rhythia.pdb` (symbols/source paths). Assembly version `1.0.0.0`, product version `1.0.0+9200e164…`. Project version in PCK: `0.2.0` |
| PCK embedded in EXE | PE section `pck` at file offset **109,404,672**, size **60,795,200**. `GDPC` header, `file_base=112`, directory offset 60,742,320 (uint32 count = **588** entries), flags all 0 (unencrypted) |
| Alternative launch | `opengl3-compatibility.bat` → `Rhythia.exe --rendering-driver opengl3` (default is Forward+/Vulkan) |

Third-party libraries (from `Rhythia.deps.json`): GodotSharp 4.7.2, DiscordRichPresence 1.6.1.70,
Newtonsoft.Json 13.0.1, Octokit 14 + Updatum 1.3.2 (GitHub-release self-update),
sqlite-net-pcl 1.9.172 + SQLitePCLRaw/e_sqlite3 2.1.2, Semver 3.0.0, Tomlyn 0.20.0 (TOML).

Original source layout (from PDB paths, all under a `Client` project): `scripts/` mirrors the
structure in §4. The PCK contains the `.cs` sources only as 1-byte stubs (154 files); the real
code is in `Rhythia.dll`. `.tscn` scenes ship as binary `.scn` (`.remap` files point to them);
textures ship as Godot `.ctex` (S3TC), fonts as `.fontdata`, audio as `.mp3str`.
Bundled content highlights: 5 scenes (`main`, `main_menu`, `game`, `results`, `loading`),
12 background "spaces" (void, grid, squircles, waves, galaxy, tunnel, circulartunnel,
tritunnel, vortex, solid, relic, conspiracy), 15 `.gdshader` files, ~54 font files
(Montserrat/Nunito/Roboto/Ubuntu/Comfortaa), ~93 textures, 6 mp3 streams (menu music ×2,
hit/miss/fail/quiet), player meshes `meshes/{quad,tunnel,panoramic}.obj`.
Bundled user content: `user/skins/default/` (full default skin folder tree), 13 colorset `.txt`
files, `user/meshes/{cube,plane,square,squircle}`, empty `user/{maps,cache/maps,pbs,replays,
screenshots,profiles}`.

Autoloads (from `project.binary`): Constants, FileInitializer, DatabaseService (SQLite),
SettingsManager, SkinManager, MapManager, KeybindsManager, Rhythia, Lobby (multiplayer),
SoundManager, ToastNotification, MapParser. Main scene `uid://cyrs54b4ot1p8` (main_menu).

## 2. What can be reused vs. what must be recreated

**Cannot be reused on 3DS:** the EXE/DLLs, Godot runtime, .scn/.ctex/.fontdata assets,
shaders, Discord RPC, SQLite-net, Octokit/Updatum. A Windows x64 .NET binary cannot be
exported to ARM11 ARMv6K homebrew. **Rhythia3DS is a native C++ (devkitARM/libctru)
reimplementation** using the original only as a behavioural/format reference.

Realistically reusable *data* (with permission respected — formats, not assets):

- Beatmap files (`.rhm`, `.sspm`, `.phxm`, SSMapV1 `.txt`) — full compatibility is the goal.
- Skin folders (PNG textures, mp3 sounds, colorset `.txt`, `config.toml`) — PNGs need
  re-encoding to 3DS-friendly sizes; `.gdshader` skins elements cannot run on 3DS GPU3D/Citro2D.
- Colorsets (plain text hex lists) — trivial.
- `.rhs` skin packages — see §6.3 (compatibility work needed; the supplied build does **not** read them).

Must be recreated natively: rendering (2D/pseudo-3D notes instead of 3D spaces), audio
decoding+mixing (NDSP), input (touch-as-tablet), all UI, store networking (httpc),
persistence (SD files instead of SQLite/Godot user dir).

## 3. Runtime layout of the original (for reference)

User folder (Godot user dir, overridable via `user_folder_path.txt` pointer file):

```
<user>/data.db                  SQLite (Map cache table, Config)
<user>/settings.json            legacy nightly settings import source
<user>/profiles/<name>.json     settings profiles (SettingsProfile JSON)
<user>/current_profile.txt
<user>/maps/<name>/             installed maps (PHXM folder format, §5.4)
<user>/cache/maps/              legacy cache (converted on sight: "Old map cache detected!")
<user>/skins/<name>/            folder skins (§6.1)
<user>/colorsets/*.txt          note color lists (comma-separated hex, e.g. "ff0059,ffd8e6")
<user>/meshes/*.obj             player note meshes
<user>/pbs/<mapName>            personal-best leaderboard binaries (custom format, SHA256-sealed)
<user>/replays/*.phxr           replay recordings (binary, SHA256-sealed)
<user>/screenshots/, spaces/
```

Settings live in profiles as JSON (`SettingsProfileConverter`), stats in a `_STATS` record.

## 4. Gameplay (exact mechanics, from decompiled `Rhythia.dll`)

Static decompilation was used for verification (ILSpyCmd run against a *copy* of the DLL as
data; the game binary itself was never executed). Formulas below are paraphrased behaviour.

### 4.1 Playfield and notes

- 3×3 grid. World coordinates: `Constants.GRID_SIZE = 3.0`, note centres at `x,y ∈ {-1,0,1}`.
- Cursor clamped to `±BOUNDS`, `BOUNDS = GRID_SIZE/2 − CURSOR_SIZE/2 = 1.5 − 0.13125 = 1.36875`,
  `CURSOR_SIZE = 0.2625`. Camera at `(0,0,3.75)` looking down −Z (+CameraParallax offset).
- Notes are 3D objects travelling from `z = -ApproachDistance` toward the cursor plane over
  `ApproachTime = ApproachDistance / ApproachRate` seconds (defaults 15/30 = **0.5 s**).
  `FadeIn` (default 10) / `FadeOut` (75) are distances over which opacity ramps; `Pushback`
  (on) keeps notes visible past the plane.
- **Hit detection is overlap-based, no click needed:** a note hits when the cursor centre is
  inside the note cell (±0.5 in x and y) expanded by `HIT_BOX_SIZE = 0.07` — all four tests
  against `CursorPosition ± 0.07` vs `Note.X/Y ± 0.5`. A note misses when
  `note.Millisecond < Progress − HitWindow·Speed`, `HitWindow = 55` ms.
  (`Speed` is the playback-rate modifier 0.5×–2× etc.; progress runs in song-ms × Speed.)

### 4.2 Cursor movement (relative, tablet-style)

Mouse/tablet motion events give pixel deltas. In `CameraLock` (default camera mode):
`cursor += (dx, −dy) · sensitivity / 120`, then clamp to ±BOUNDS.
Effective sensitivity = `Sensitivity · FoV/70` (relative, default 0.5) or
`AbsoluteSensitivity · FoV/70` (absolute mode, default 1.0; absolute resets cursor to centre
and interprets deltas in absolute-area terms). `CursorDrift` (default on) decides whether the
clamped or raw position is carried forward. This is precisely the behaviour the 3DS
lower-screen stylus must reproduce (§8.2).

### 4.3 Scoring — `Runner.onHitResultChanged`, `Attempt`

- Accuracy: `floor(hits / judged · 10000) / 100` (truncates to 2 dp; judged = hits+misses so far).
- Score per hit: `dt = (progress − noteMs)/Speed` (signed ms error);
  `factor = 1 − max(0, dt − 25)/150`;
  `gain = (uint)(100 · ComboMultiplier · ModsMultiplier · factor · ((Speed−1)/2.5 + 1))`.
- Combo increments per hit. `ComboMultiplierIncrement = max(2, floor(noteCount/200))`.
  Multiplier goes 1→8: when progress reaches the increment and multiplier < 8, multiplier++
  and progress resets (at 7→8 progress stays full). **Miss:** combo = 0, progress = 0,
  multiplier = max(1, multiplier−1).
- Health: starts 100, `HealthStep` 15. Hit: `step = max(step/1.45, 15)`,
  `health = min(100, health + step/1.75)`. Miss: `health = max(0, health − step)`,
  `step = min(step·1.2, 100)`. Fail at health ≤ 0 (unless a fail/health modifier such as
  NoFail overrides — modifiers: Autoplay, Chaos, Earthquake, Ghost, HFlip, NoFail, Strobe,
  VFlip, Vortex).
- Qualifies = false when StartFrom > 0 or autoplay/replay. Personal bests and stats are only
  recorded for qualifying full-length attempts; `Attempt.Length = max(audio seconds·1000, mapLength+1000)`.
- `BREAK_TIME = 4000` ms is defined (results/skip logic). Difficulties:
  `["N/A", "Easy", "Medium", "Hard", "Insane", "Illogical"]` (indices 0–5).

### 4.4 Settings defaults that matter on 3DS

Sensitivity 0.5 · AbsoluteSensitivity 1.0 · AbsoluteInput off · ApproachRate 30 ·
ApproachDistance 15 · ApproachTime derived (=15/30 s) · CursorDrift on · FadeIn 10 ·
FadeOut 75 · Pushback on · CameraParallax 0.25 · HUDParallax 0 (unimplemented upstream) ·
FoV 70 · NoteOpacity 1.0 · NoteOpacityExponent 1.25 · NoteSize 0.875 · CursorScale 1.0 ·
CursorOpacity 1.0 · CursorRotation 0 · CursorTrail off · TrailTime 0.05 · HPLerpValue 60 ·
LocalOffset 0 ms · volumes all 50 (master/music/sfx/hit/miss/menu) · Hit/Miss/MenuMusic on ·
RecordReplays on · DisplayFPS on. Full list (58 items, sections Gameplay/Visual/Video/Audio/
Other) was extracted from `SettingsProfile` and is reproduced in Rhythia3DS's settings model.

## 5. Beatmap formats

Original decoder (`MapParser.Decode`) dispatches on extension: `phxm`, `sspm`, `txt`
(SSMapV1), `rhm`; a directory path means PHXM folder. Valid extensions: exactly those four.

### 5.1 RHM (current website format) — ZIP

Entries (verified on a downloaded sample, 1,809,716 bytes, SHA-256
`ca22ec1550b9e215db37219c7c336976e04347a9c14313463a85bcc0af7e1378`): `map` (deflate), `audio` (stored), `cover` (stored).

- `map` is UTF-8 JSON. Fields used by the original parser: `Notes[]` of
  `{Time:int ms, X:number, Y:number}` (grid coords, normally 0–2 but the editor allows slight
  overflow — the sample has 42 notes at −0.2…2.2, i.e. world −1.2…1.2), `Title` ("Artist - Title", split on
  first " - "), `Mappers[]`, `Difficulty:int` (0–5 index above), `CustomDifficultyName`,
  `ImagePath` (cover entry name, sample: `"cover"`), `AudioFileName` (fallback audio entry
  name, sample: `"audio.ogg"`; the literal entry `audio` wins if present).
  Sample also carries (ignored by the parser): `OnlineId`, `OnlineStatus`, `LegacyId`,
  `SongName`, `Tags[]`, `Duration` (ms), `StarRating`, `AudioTimingMode` (`"Native"`),
  `TimingPoints[]` (`{OffsetMs, Bpm}`).
- `audio` is raw Ogg Vorbis (sample) or MP3 bytes — no extension inside the zip.
- `cover` is a JPEG/PNG image.
- Coordinate transform on load: `worldX = X − 1`, `worldY = 1 − Y`. Map length := last note time.
  Notes are used in file order (assumed time-sorted).

### 5.2 SSPM (legacy Sound Space format) — binary `SS+m`

Dispatcher: magic `SS+m`, then **uint16 version** (1 or 2), else "Invalid SSPM version".
All integers little-endian, unaligned sequential reads (`FileParser`).

**v2** (validated byte-for-byte against a downloaded sample, 2,599,776 bytes): skip 4 + skip 20;
u32 `lengthMs`; u32 `noteCount`; skip 4; u8 `difficulty`; skip 2; u8 `hasAudio`; u8 `hasCover`;
skip 1; u64 `metaOffset` (difficulty_name record, may be 0); u64 ignored; u64 `audioOffset`;
u64 `audioLength`; u64 `coverOffset`; u64 `coverLength`; skip 16; u64 `notesOffset`; skip 8;
then u16-length-prefixed UTF-8 strings: map id, "Artist - Title", an audio-file-name string
(skipped by parser), u16 mapper count + each mapper u16-prefixed string.
Optional record at `metaOffset`: skip 2, u16-length string compared to `"difficulty_name"`;
if equal, u8 type (9 → u16 length, 11 → u32 length) then the custom difficulty name.
Audio/cover/notes are read by seeking to their offsets. Note record: u32 time(ms), u8 skipped,
u8 isFloat — if set: f32 x, f32 y; else u8 x, u8 y. Transform: `worldX = x−1`, `worldY = 1−y`.
Notes sorted by time and re-indexed. Sample check: length 57396 = last note time, 343 notes,
audio at 287 (ID3/MP3), cover PNG at 1911118, notes end exactly at EOF.

**v1**: skip 2 after version; line (id), line ("Artist - Title", split max 2), line (mappers
split on `&`/`,`); u32 length; u32 count; u8 difficulty; u8 coverType (cover present iff == 2)
→ u64 length + bytes; bool hasAudio → u64 length + bytes; notes as above (bytes, not u8 skip).

### 5.3 SSMapV1 — text `.txt`

First line split on commas; token 0 ignored; each later token is `a|b|ms` →
`worldX = 1 − a`, `worldY = b − 1` (note: different transform from RHM/SSPM — preserved as-is
on the original side), title from filename. Audio supplied externally or absent.

### 5.4 PHXM (Rewrite's installed/export format) — ZIP or folder

`.phxm` file = ZIP (stored entries) containing: `metadata.json`, `objects.phxmo`,
`audio.<ext>`, `cover.png`, optional `video.mp4`. A directory with the same contents is also
accepted. `metadata.json` keys (from `Map.EncodeMeta` / folder reader): `ID` (= map Name),
`Artist`, `ArtistLink`, `ArtistPlatform`, `Title`, `Rating`, `Mappers[]`, `Difficulty`,
`DifficultyName`, `Length`, `HasAudio`, `HasCover`, `HasVideo`, `AudioExt`.

`objects.phxmo`: u32 version written as **12**; u32 note count; per note: u32 ms, u8 isFloat
(1 if x/y non-integer or outside [−1,1]) then f32 x,y **or** u8 (x+1), u8 (y+1); then twelve
u32 zeros (48-byte trailer written by the encoder; the decoder ignores it). Decode transform
for byte form: `x = byte − 1`, `y = byte − 1` (already world-space; no Y flip here).

Installing any supported file in the original game re-encodes it to a PHXM folder under
`maps/<name>/` and records it in SQLite (`data.db`, SHA-256 of metadata+objects as
`MetadataObjectHash`). Rhythia3DS mirrors this: decode → PHXM folder on SD → local scan.

## 6. Skins

### 6.1 Folder skins (what the supplied build loads)

`skins/<name>/` under the user folder. `SkinManager` loads a **fixed list of relative paths**,
each falling back to `skins/default/<same path>` when missing in the selected skin, plus
`config.toml` (TOML, parsed with Tomlyn into `SkinConfig { ThemeColor, NoteColors(char[]?),
NoteMesh, GameSpace, MenuSpace }`; missing/invalid → defaults are written back).
Gameplay-critical paths: `game/cursor.png`, `game/grid.png`, `game/grid_guides.png`,
`game/visibility_assist.png`, `game/panel_left_background.png`,
`game/panel_right_background.png`, `game/health.png`, `game/health_background.png`,
`game/progress.png`, `game/progress_background.png`, `game/hits.png`, `game/misses.png`,
`game/miss_feedback.png`; sounds `hit.mp3`, `miss.mp3`, `fail.mp3`, `menu.mp3`;
`meshes/` (note mesh `.obj`), `colorsets/` (referenced from config),
`spaces/` (background scenes), UI/menu pngs under `ui/…`, modifier icons under `modifiers/…`.
Colorsets picked by name override `NoteColors`: `.txt` of comma-separated hex (`ff0059,ffd8e6`),
one color per note in rotation (note *i* uses `NoteColors[i mod len]`).

### 6.2 Website skin assets (multiple kinds)

`https://www.rhythia.com/skins` is served by the same SPA (§7). Asset types:
`rhs`, `cursor`, `note`, `border`, `colorset`. Single-asset kinds (png/txt) map directly onto
folder-skin overrides (`game/cursor.png`, note mesh image, border image, a colorset file) —
the easiest store items to support correctly on 3DS.

### 6.3 `.rhs` packages — discrepancy found (important)

A downloaded `.rhs` sample (119,577 bytes, SHA-256
`be834b4430f81d258820f5fe29985b96db4fb844b997524ade5429e0ad704764`) is a ZIP containing: `config` (JSON, 8,604 bytes — `{"Key":{"Value":…}}` shape
with absolute Windows paths from the author's machine, e.g. `NoteSkin`, `CursorSkin`,
`BackgroundImages[]`…), `borderSkin/<…>.png`, `interfaceFont/<…>.ttf`,
`backgrounds/0/<…>.png`. **The supplied Rewrite build contains no `.rhs` handling at all**
(zero references in the decompiled assembly; it only loads folder skins). So `.rhs` belongs to
a different/legacy client ecosystem. Rhythia3DS plan: import `.rhs` by mapping recognised
entry categories (cursor/note/border/background/font/colorset files by folder or extension)
into a local folder skin, taking only scalar settings from `config`; entries that don't map
are ignored and reported. Full folder-skin parity is not possible for every `.rhs`.

Textures inside skins are PNGs of arbitrary size (sample note/border pngs are small); on 3DS
they must be downscaled/cached as C2D images at install/preview time. Skin `.gdshader`
background-tile shaders and space scenes have no 3DS equivalent — fall back to flat colors.

## 7. Website & API (rhythia.com) — as actually implemented

The site is a React SPA on Cloudflare Pages (`/assets/index-<hash>.js`, ~4.4 MB).
Reverse-engineering the bundle (not guessing) gives:

- API base: `https://production.rhythia.com` (the bundle calls `setEnvironment("production")`
  at startup; `development.rhythia.com` is the dev twin).
- Transport: `createApi(name)` → **HTTP POST** to `/api/<name>` with a JSON body; the response
  is JSON (the web client profanity-censors it before parsing — irrelevant server-side).
  Errors come back as `{"error": "..."}`.
- **Maps listing** — `POST /api/getBeatmaps`, anonymous allowed (`session:""` works; a live
  verification on 2026-12-11 returned HTTP 200):
  request `{session, page, textFilter, authorFilter, tagsFilter, minStars, maxStars,
  status ("RANKED" default in UI), sort (newest|playCount|likeRatio|starRating|length),
  sortDirection (asc|desc), showExplicit}` plus optional **`creator` as a number**
  (creator id; omit entirely for "any" — sending `""`/`null` → HTTP 400, `0` → only
  creator 0's maps; verified live against the 3DS client build, 2026-12-11);
  response `{total, viewPerPage (50), currentPage, beatmaps[]}` with per-map
  `{id, tags, playcount, created_at, difficulty, title, ranked, length (ms), beatmapFile,
  image, previewImage{small,medium,large} (webp), starRating, owner, status, explicit,
  qualified, ownerUsername, videoUrl, mapHash}`.
  At verification time: **total = 1269** for `status:"RANKED"`. `beatmapFile` points at
  `https://static.rhythia.com/rhythia-<owner>-<ts>.rhm|.sspm` (page 1 sample: 39 `.sspm`, 11 `.rhm`).
  `length` is milliseconds. Downloads are plain GETs of that URL (content-type
  `application/octet-stream`; the web UI wraps collection downloads in a zip client-side).
- **Skins listing** — `POST /api/getSkinAssets` (also verified live):
  request `{session?, assetType (rhs|cursor|note|border|colorset), page?, itemsPerPage? (≤48),
  ownerId?, search?, sort (newest|downloads), sortDirection?}`;
  response `{assets[], page, itemsPerPage, total, totalPages}`, asset =
  `{id (uuid), assetType, name, fileName, url, previewUrl (nullable), colors (nullable hex list),
  downloadCount, contentType, sizeBytes, createdAt, owner{id, username, avatarUrl}}`.
  At verification time: **total = 1070** assets of type `rhs`. File URLs look like
  `https://static.rhythia.com/skin-assets/<ownerId>/<uuid>.rhs`.
- Share/download helper: `GET https://production.rhythia.com/api/getSkinAssetShare?assetId=<uuid>&download=1`.
- Uploads require a logged-in session JWT plus an anti-bot "intrinsic token" produced by a
  virtualised WASM module in the bundle — **Rhythia3DS will not implement uploads** (downloads
  and listing are anonymous).
- Auth/session (Supabase project `pfkajngbllcbdzoylrvp.supabase.co`, publishable key in bundle)
  is only needed for account features; the store in Rhythia3DS uses anonymous listing/download.
- Map details page data: `getBeatmapPageById`, comments `getBeatmapComments`, leaderboard
  `getLeaderboard` exist in the same API (52 `createApi` functions total in the bundle).

Rate-limit etiquette for Rhythia3DS: paginate lazily (one page = 50 maps), cache listings on
SD, back off on errors, never hammer. TLS note: all API/static traffic is HTTPS; on 3DS this
rides `httpc` with the system CA store — Cloudflare TLS 1.2+ is expected to work, but this is a
to-verify item on real hardware (§9).

## 8. 3DS adaptation design

### 8.1 Screens & rendering

- **Top screen (400×240):** gameplay. Pseudo-3D projection of the original 3D setup:
  camera at z=3.75 world-units, note z travels `−ApproachDistance → 0` over ApproachTime;
  project `(x,y,z)` with fov 70 → 240p. Draw with Citro2D: grid, notes (squircle-ish shapes,
  skin image if present), cursor ring, HUD (score/combo/accuracy/health/progress) on the
  sides mirroring PanelLeft/PanelRight, hit/miss popups. No video backgrounds (skip on 3DS);
  spaces become flat/gradient backdrops.
- **Bottom screen (320×240):** touch tablet during play (shows playfield silhouette + cursor
  ghost + pause button zone), and menus/list control elsewhere. Stylus is primary; buttons
  (Start pause, etc.) remain available.
- Performance guards: cap simultaneous drawn notes, no per-frame allocation, textures ≤256²
  cached, 60 fps target on Old3DS (citrous/citro2d 2D drawing is well within budget).

### 8.2 Stylus-as-tablet input (core feature)

Implemented platform-independently in `core/input` (unit-tested on host):

- **Relative mode (default):** while touching, `cursor += (Δtouch)·sensitivity/120` per-axis
  (same scale as the original mouse math), Y flipped, clamped to ±1.36875.
  **Lifting the stylus only resets the touch anchor — the cursor does not jump**, so the user
  can reposition their hand like a graphics tablet.
- **Absolute mode:** touch point maps linearly onto the playfield bounds (scaled by
  AbsoluteSensitivity around centre, with calibration insets).
- Smoothing: exponential smoothing of applied deltas (setting, default off-ish/light).
- Calibration: definable active-area rectangle for absolute mode.
- Optional Circle Pad mirror (accessibility) and button pause/restart.

### 8.3 Audio timing

NDSP output with a streaming decoder thread. Required decoders: Ogg Vorbis (RHM audio,
`.ogg` in PHXM folders) and MP3 (SSPM/PHXM/maps, skin sounds). devkitPro ports to verify at
install time (candidates: `3ds-libvorbis`/tremor, `3ds-mpg123`); the core hides this behind an
`AudioDecoder` interface. Song position = samples-consumed/rate (+LocalOffset ms), the 3DS
equivalent of Godot's stream position — this drives Progress/HitWindow exactly as in §4.
Hit/miss own sounds are short buffers mixed over music.

### 8.4 Stores (Map Store / Skin Store)

- Map Store: browse via `getBeatmaps` (search text, author, status RANKED/UNRANKED… filters,
  min/max stars, sorts), details from listing fields + `previewImage` webp (must be converted —
  WebP decode on 3DS is not in stock ports; fallback `image` JPEG/PNG or skip preview),
  Download → save `.rhm/.sspm` to a temp file with progress/cancel → validate (zip sniff /
  `SS+m` magic, parse header) → decode → PHXM folder install → duplicate check by
  `mapHash` (from API) and by name+hash of metadata/objects. Installed-map list allows
  delete and shows SD usage.
- Skin Store: browse via `getSkinAssets` per asset type; preview image (png/jpg/webp caution
  above); install `cursor`/`note`/`border` as overrides into the active skin folder,
  `colorset` as a `.txt` + select it, `rhs` via the §6.3 importer. Duplicate detection by
  asset UUID/name; deletion restores defaults.
- Integrity: verify sizes; parse before installing; never extract paths outside the target
  folder (zip-slip guard); keep creator attribution (`ownerUsername`) in the local metadata.

### 8.5 Deliberately out of v1 scope

Multiplayer Lobby (LAN UDP, default port probing in `Networking.cs`), Discord RPC,
replays (`.phxr` recorded cursor frames — format documented as future work; the *player* for
replays also exists upstream), video backgrounds (`video.mp4` in PHXM), 3D space scenes,
custom note meshes (`.obj`) beyond a default squircle, uploads/account features, self-update.

## 9. Build environment status & open risks

- This workstation currently has **no devkitPro** (`C:\devkitPro` absent, `DEVKITPRO` unset),
  so `.3dsx`/`.cia` cannot be produced here yet. Verified instead: the platform-independent
  core (`src/core`) compiles and its host tests pass with g++ (MinGW-w64). Install steps are in
  `README.md`; the first `.3dsx` build on a devkitPro machine is the explicit next milestone.
- Host zlib headers are absent → the core ships its own inflate (tested against Python zlib
  output on the samples) and needs no zlib port on 3DS either.
- To verify on hardware/toolchain: Audio codec ports available via pacman (vorbis/mp3),
  httpc TLS against `production.rhythia.com`/`static.rhythia.com`, WebP preview handling,
  touch sampling rate/latency on Old3DS vs New3DS, and NDSP clock drift vs note timing.
- API shapes may change; parsers are tolerant (unknown keys ignored, optional fields defaulted)
  and live-verified response shapes are recorded in §7.

## 10. Evidence index

- PCK: `Rhythia.exe` PE section `pck` off 109404672; header ints `[GDPC,4,4,7,2,2,112,0,60742320,…]`;
  directory uint32 count 588; all entry flags 0; extracted (to a temp analysis dir, not the repo)
  588 files, 60,736,582 bytes total payload.
- `Rhythia.deps.json`: GodotSharp 4.7.2, .NET 10.0.4 runtime pack, package list §1.
- `project.binary` application: name `Rhythia`, version `0.2.0`, autoload list §1.
- DLL strings/metadata: settings descriptions/defaults, skin path list, format error strings
  (`SSMapV1 file corrupted`, `SSPMV1/V2 file corrupted`, `RHM file corrupted`, …).
- Decompiled (temp-only, static): Constants (`HIT_WINDOW 55`, …), Note hit test,
  Runner scoring/health, Attempt multiplier increment, CameraLock cursor math (§4.2),
  SettingsProfile defaults (§4.4), MapParser RHM/SSPM/PHXM/PHXMO/SSMapV1 (§5),
  SkinManager folder loading (§6.1).
- Website bundle `/assets/index-I05NLOFP.js` (4,419,377 bytes): `createApi` transport,
  endpoint/schemas §7, `setEnvironment("production")`.
- Live API probes (2026-12-11, two POSTs): getBeatmaps → total 1269 ranked; getSkinAssets(rhs) → total 1070.
- Samples (temp-only, not redistributed): `sample.rhm` 1,809,716 B (zip: map/audio/cover;
  469 notes), `sample.sspm` 2,599,776 B (343 notes parsed to EOF; SHA-256 `1bee8848ff107b36fb76b31debc274c304f8d1fd721a5373e58f67a2c50d81a2`), `sample.rhs` 119,577 B (zip §6.3).
