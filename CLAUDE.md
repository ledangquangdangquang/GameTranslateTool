# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

**Read `AGENTS.md` first.** It is the detailed agent guide (platform mapping table, fonts on Linux,
local model, web API, deadlock trap). `SPEC.md` is the product spec + required invariants,
`README.md` the end-user guide (Vietnamese), `ROADMAP.md` per-game technical notes. This file is the
short version; when they disagree, `AGENTS.md`/`SPEC.md` are newer than `README.md` (e.g. README still
says 4 engines; Unreal is the 5th).

## What it is

UnityTL: C++17 tool that translates games into Vietnamese by **rewriting the game's own files** (no
mod/hook). Engines: Unity, GameMaker, Godot 4, Ren'Py, Unreal. One `Project` core (`src/project.cpp`)
behind three front-ends: `unitytl` (Windows-only ImGui+DX11, `src/gui.cpp`), `unitytl-cli`
(`src/cli.cpp`), `unitytl-web` (HTTP server on `127.0.0.1:8750`, `src/webgui.cpp`; page embedded as
`kIndexHtml` in `src/webgui_html.cpp`, so UI edits need a rebuild).

## Build

- **Windows** (the owner's machine): `build.bat` (MinGW + CMake via scoop) → `dist\unitytl.exe`,
  `unitytl-cli.exe`, `unitytl-web.exe`. Incremental: `cmake --build build\cm -j 8`. A running exe is
  locked, so close the app before copying to `dist\`.
- **Linux** (CLI + web only): `make -j` (or `./build.sh`) → `dist/unitytl-cli`, `dist/unitytl-web`.
  `make tests -j` → `build/linux/tests/*`. No cmake on Linux; use the Makefile. The Makefile's
  `-I/usr/include -L/usr/lib/x86_64-linux-gnu` are needed (Nix gcc doesn't search `/usr`), keep them.
  After header signature changes causing odd link errors: `make clean`.
- New core `.cpp` files must be added to **both** `CORE_SRC` in `Makefile` and `unitytl_core` in
  `CMakeLists.txt` (Linux-only shims `fontsys`/`stb_impl` are Makefile-only).

## Tests

No test framework and almost no data-free tests. Each `tests/*.cpp` is a standalone `main` whose header
comment gives its usage (and often a one-off Windows `g++` command). Build one on Linux with
`make build/linux/tests/<name>`.
- Data-free: `etatest`, `tagtest` (tag-preservation rules of `translation_ok`).
- Need a real game file: `selftest <file.assets|bundle>` (Unity byte-exact round-trip), `gmtest`,
  `godottest`, `gdctest`, `renpytest`, `ttftest`, `debug_diff` (find round-trip mismatches).
- `dltest plan|resume|verify` (downloader without re-downloading), `tltest` (needs local model server).

CLI for end-to-end checks: `unitytl-cli scan|translate|inject|restore|log|probe <game dir>`
(`translate --local [--port N]` needs `llama-server` running; `probe` finds English text when `scan` finds nothing).

## Architecture in one pass

- `Project` holds `sources` and `entries` `{id, src, key, en, vi}`; `id = file|node|pathId|key` is the
  stable key (CSV import matches on it). State saved to `<game>/_unitytl.json`, glossary to
  `<game>/_unitytl_glossary.json`.
- Unity pipeline: `bundle` (UnityFS, LZ4) → `serialized` (SerializedFile) → `typetree` → `formats`
  (text kinds: I2, StringTable, Dialogue System, TSV, loose CSV/JSON…) → `catalog` (disable Addressables
  CRC for edited bundles). Other engines are one file each (`gamemaker`, `godot`, `renpy`, `unreal`).
- `translate`: Google, Claude Code (`claude -p`, batched) or an OpenAI-compatible local server (llama.cpp `llama-server` + GGUF, reused if
  already running on the port), tag protection, glossary, context. `downloader` fetches pinned llama.cpp
  + model with SHA-256 checks. Fonts: `ttf` (add glyphs to real TTF), `unity_font` (TMP SDF atlas).
- Web GUI: one detached thread per connection; long jobs run on a background thread via `WebApp::run()`,
  the page polls `/api/state` and `/api/log`.

## Invariants (do not break)

1. Unity read→write with no edits is **byte-identical** (`selftest`).
2. Every write rebuilds from the `.bak` of the original, never on top of an already-edited file.
3. A translation that loses a tag (`<...>`, `{0}`, `[c_red]`, `%s`, SmartFormat) stays English.
4. Font patching appends glyphs; never repack/touch unrelated glyphs or assets.
5. Keep every `#ifdef _WIN32` branch; add Linux as a parallel `#else`. Real UTF-16 data uses
   `char16_t`/`plat::utf8_to_utf16`, not `wchar_t` (32-bit on Linux). Shims live in `src/platform.h`.
6. `proj.mu` is a non-recursive mutex: never call a self-locking helper (e.g. `translated_count()`)
   while holding it.

## Conventions

- JSON via `src/json.h` (order-preserving): `Json::object/array`, `j["k"]=Json(...)`, `push`, `dump`.
- User-facing text (logs, HTML, README) is Vietnamese. Keep existing "why" comments (per-game/format
  rationale) when refactoring.
- Where to edit for common changes is listed at the end of `AGENTS.md`.
