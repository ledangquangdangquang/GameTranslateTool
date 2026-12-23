# AGENTS.md — guide for coding agents

For AI/agents editing the **UnityTL** repo. Read alongside `SPEC.md` (product description),
`README.md` (end-user guide, per-engine detail) and `ROADMAP.md` (per-game technical notes).

## What this repo is

A tool that localizes games into Vietnamese by **writing straight into the game files** (no
mod/hook), C++17. Supports 5 engines: Unity, GameMaker, Godot 4, Ren'Py, Unreal. Three front-ends
share one `Project` core:
- `unitytl` — Windows GUI (Dear ImGui + DirectX 11), `src/gui.cpp`. **Windows-only build.**
- `unitytl-cli` — command line, `src/cli.cpp`. Both Windows and Linux.
- `unitytl-web` — web GUI (HTTP server + embedded HTML page), `src/webgui.cpp` + `src/webgui_html.cpp`.
  **Cross-platform** (Winsock + `CreateProcessW` on Windows, POSIX sockets + `posix_spawn` elsewhere).
  Built by both `make` (Linux) and `CMakeLists.txt` (Windows, links `ws2_32`, normal `main()` so no `-municode`).

## Build

### Linux (CLI + web) — current primary dev environment
```sh
make -j            # -> dist/unitytl-cli, dist/unitytl-web
make tests -j      # -> build/linux/tests/*
make clean
```
- The compiler is **gcc on Nix**: it does **not** search `/usr/include` or `/usr/lib` by default. The
  Makefile adds `-I/usr/include` and `-L/usr/lib/x86_64-linux-gnu` for `zlib`. Keep those flags.
- `cmake` is **not available** on this Linux box; use the `Makefile`. (Windows still uses `CMakeLists.txt`.)
- The Makefile uses `-MMD -MP` so header edits rebuild correctly. If you hit odd link errors after
  changing a signature in a header, `make clean` then rebuild.

### Windows (GUI + CLI)
`build.bat` (needs MinGW + CMake via scoop) → `dist/unitytl.exe`, `dist/unitytl-cli.exe`, `dist/unitytl-web.exe`.
Do not delete `CMakeLists.txt`/`build.bat`; they are the Windows build path.

## Source layout (`src/`)

| Group | Files | Role |
|---|---|---|
| Binary core | `bytes` `json` `lz4` `bzip2` `csv` | I/O, order-preserving JSON, decompression, CSV/TSV |
| Unity | `bundle` `serialized` `typetree` `formats` `catalog` | UnityFS, SerializedFile, typetree, text kinds, catalog CRC |
| Other engines | `gamemaker` `godot` `renpy` `unreal` | per-engine read/write |
| Fonts | `ttf` `unity_font` | add Vietnamese glyphs to real TTF / TMP SDF atlas |
| Translation | `translate` | Google + local model + Claude Code (`claude -p`), tag protection, glossary, **context** |
| Orchestration | `project` | scan/save/inject/restore for all 5 engines |
| Model download | `downloader` | pick + download GGUF + llama.cpp, verify SHA-256 |
| Diagnostics | `probe` | scan files for English-looking runs when `scan` finds nothing |
| Front-ends | `gui` `cli` `webgui` `webgui_html` | Win GUI, CLI, web GUI |
| **Linux shims** | `platform` `fontsys` `stb_impl` | I/O+UTF+crypto, system-font lookup, stb implementations |

`third_party/`: `zstd` (decompression), `imgui` (Windows GUI), `stb` (`stb_image`, `stb_image_write`,
`stb_truetype` — used by the Linux build).

## Platform conventions (VERY IMPORTANT)

The original code is Windows-native. The Linux port was added **next to** the Windows code, not replacing
it. Rules:

- **Always keep the existing `#ifdef _WIN32` branch intact**, add a parallel `#else` (POSIX) branch. Do
  not delete Windows code.
- Windows APIs are mapped to:
  | Windows | Linux |
  |---|---|
  | `_wfopen`, `_fseeki64`, `_ftelli64` | `plat::fopen_path/fseek64/ftell64` (`platform.h`) |
  | BCrypt MD5/SHA-256 | `plat::md5` / `plat::Sha256` (self-contained, test-vectored) |
  | `MultiByteToWideChar` / `WideCharToMultiByte` | `plat::utf8_to_utf16/utf16_to_utf8/utf8_to_utf32` |
  | WinHTTP (local server) | POSIX socket in `translate.cpp`; HTTPS → shell out to `curl` |
  | WinHTTP downloads (HTTPS) | `curl` CLI (`downloader.cpp`) |
  | DXGI GPU detect | `nvidia-smi` |
  | WIC PNG | `stb_image` / `stb_image_write` (`gamemaker.cpp`) |
  | GDI (HFONT/HDC/GetGlyphOutline) | `stb_truetype` + `fontsys::find_font` (`ttf.cpp`, `unity_font.cpp`, `gamemaker.cpp`) |
  | CreateProcess | `posix_spawn` (`renpy.cpp`, `unreal.cpp`, `webgui.cpp`) |
  | Unreal `.exe` tools | run via `wine` (or a native Linux binary of the same name in `tools/`) |
- `wchar_t` is **16-bit on Windows, 32-bit on Linux**. For real UTF-16 data (Unreal FString, Win32
  interop) use `char16_t`/`plat::utf8_to_utf16`, **not** `wchar_t`. For Unicode code points (font
  rasterization, char classification) `wchar_t` on Linux = UTF-32 is correct.
- On Linux call `setlocale(LC_CTYPE, "")` at the top of `main` (done in `cli`/`webgui`) so
  `towupper/towlower` handle Vietnamese diacritics.

## Fonts on Linux

`fontsys::find_font(family, bold, italic, outPath, outIndex, actualFamily?)` maps a font name (including
Windows names like "Constantia"/"Cambria") to an installed font **with full Vietnamese coverage**, falling
back DejaVu → Liberation → Noto → Gentium (serif/sans by requested style). Three files use `stb_truetype`:
- `ttf.cpp` `Donor` — extract glyph **outlines** (font design units, Y up) to compose glyphs into real TTFs.
- `unity_font.cpp` — rasterize 8-bit coverage for the SDF.
- `gamemaker.cpp` — rasterize bitmaps (8-bit, or 1-bit for pixel fonts).

GDI→stbtt mapping: GDI `-em` ≈ `stbtt_ScaleForMappingEmToPixels(em)`; `gmptGlyphOrigin.y` = `-iy0`.

## Local translation model

- UnityTL talks to an **OpenAI-compatible server** at `127.0.0.1:<port>` (`/health`,
  `/v1/chat/completions`), usually llama.cpp's `llama-server` with a **GGUF** file. If a server is already
  running on that port, UnityTL **uses it as-is** (it does not have to start it).
- `downloader.cpp` pins tag `b11960`. Linux assets are `.tar.gz` (vulkan/CPU/CUDA), including Linux CUDA
  builds; extract with `tar`, find `llama-server` recursively (archive layout varies).
- A pre-existing HuggingFace `.safetensors` model can be reused by converting to GGUF
  (`convert_hf_to_gguf.py --outtype q8_0`) then running `llama-server` (no re-download of weights). The
  llama-server binary uses `RUNPATH=$ORIGIN` so it finds its `.so` next to it.
- The `llm/` dir (model + llama.cpp) lives next to the app or a parent (searched up to 4 levels), and is
  in `.gitignore`.

## Web API (`webgui.cpp`)

Cross-platform HTTP server (Winsock on Windows via `sock_t`/`CLOSESOCK`/`SOCK_SEND_FLAGS` macros, POSIX
sockets elsewhere), **one thread per connection** (detached). The HTML page is embedded in
`webgui_html.cpp` (the `kIndexHtml` string). Heavy work (translate/download) runs on a **background
thread** via `WebApp::run()`; the front-end polls `/api/state` + `/api/log`.

Endpoints: `state` `open` `scan` `probe` `translate` `inject` `restore` `gamelog` `entries` `entry`
`sources` `gmfont` `engine` `model-check` `model-download` `server-start/stop` `stop` `glossary`
`unreal-culture` · review: `qa` `consistency` `consistency-apply` `replace` · CSV: `export.csv` `import`.

**Deadlock trap:** `proj.mu` is a **non-recursive** `std::mutex`. Do not call a function that locks
`proj.mu` (e.g. `translated_count()`) while already holding `proj.mu`. Compute inline inside the same
lock scope. (This was a real bug: `state_json` hung when opening a game.)

## Data model & invariants

- `Project` holds `sources` (text sources) and `entries` (`{id, src, key, en, vi}`). `id = file|node|pathId|key`
  is the stable identifier (CSV import matches on `id`). `proj.mu` guards `entries[].vi` while a
  translation thread runs.
- Progress is saved to `<game>/_unitytl.json`; glossary to `<game>/_unitytl_glossary.json`.
- **Writes always rebuild from `.bak`**: the first write backs up the original to `.bak`, later writes
  rebuild from `.bak` → re-writing any number of times never corrupts the file. Do not break this.
- **Byte-exact round-trip**: `serialized`/`typetree` read-then-write must be byte-identical when nothing is
  edited. `tests/selftest.cpp` checks this on real game files.
- A translation that loses a tag (`<...>`, `{0}`, `[c_red]`, SmartFormat) is **kept as English**, not
  written (`translation_ok`). Duplicate source strings are translated once (cache keyed by `en`).

## Tests

`tests/*.cpp`, built via `make tests`. Each file has its original build command in a header comment.
Entry points are cross-platform (`#ifdef _WIN32 wmain #else main`). Most need a **real game file** as an
argument:
- `selftest <file.assets|bundle>` — Unity round-trip.
- `gmtest` / `godottest` / `renpytest` / `ttftest` — read/write + font patch per engine.
- `dltest plan|resume|verify` — downloader without re-downloading GBs.
- `tltest` — translate a JSON through the local model.
- `debug_diff` — locate round-trip mismatches.

There are no unit tests that need no external data; when editing the core, build a small file to check or
run against a real game.

## Style

- C++17, no exceptions on the hot path except `ParseError`/`runtime_error` for file-read errors.
- JSON uses `src/json.h` (order-preserving, raw UTF-8 output). Use `Json::object/array`, `j["k"]=Json(...)`,
  `push`, `dump`.
- Keep comments that explain **why** (the existing code has lots of rationale per game/format) — don't
  drop them when refactoring.
- User-facing messages are in Vietnamese (logs/README/HTML). Code comments may be English or Vietnamese,
  matching surrounding files.

## Common tasks & where to edit

- New Unity text kind → `formats.cpp` (read) + `Project::scan_unity_*`/`inject_unity_*` (`project.cpp`).
- New translation engine (e.g. API key) → a branch in `Translator::engine` (`translate.cpp`) + `EngineConfig`.
- New web button/screen → endpoint in `webgui.cpp` + UI in `webgui_html.cpp` (rebuild; the HTML is embedded
  in the binary).
- Model download format changes → `downloader.cpp` (both Windows and Linux branches: asset names, zip vs
  tar.gz).
