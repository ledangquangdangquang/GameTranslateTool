# SPEC.md — UnityTL specification

Describes **what UnityTL does** and the **invariants that must hold**. For the end-user guide see
`README.md`; for per-game technical notes see `ROADMAP.md`; for how to edit the code see `AGENTS.md`.

## 1. Goal

Localize games into Vietnamese **without mods/hooks/BepInEx/XUnity**. The app finds text already present
in the game files, translates it to Vietnamese, **writes it straight back into the game files**, and
patches fonts so Vietnamese diacritics render. Each distributable is a standalone executable, no extra
install.

Non-goals: runtime translation, editing images/audio, languages other than Vietnamese (the translation
core can change `to`, but the glossary/font work is designed for Vietnamese).

## 2. Supported engines & formats

Engine is auto-detected from folder contents (no manual choice).

### Unity (Mono & IL2CPP)
Detected when a `<Name>_Data` folder exists. Reads `*.assets`, UnityFS bundles (uncompressed / LZ4 / LZ4HC)
under `StreamingAssets`, `data.unity3d`, and loose files. Text kinds:
- **I2 Localization** (`LanguageSourceAsset`) — works even when the file is **typetree-stripped** (auto
  probes the layout, verifies read/write is byte-exact).
- **Unity Localization** (StringTable) — one table per language, English by default.
- **Multi-language JSON** inside a TextAsset (`{"English": {...}, ...}`).
- **Pixel Crushers Dialogue System** (`en`/`Dialogue Text`/`Menu Text` fields).
- **`locstring`** (many scattered `LocalizedStringSO` → gathered into one source).
- **`bigtsv`** (one large multi-language table in a TextAsset, TSV/CSV with a header).
- **Loose files** `StreamingAssets/Localization/<lang>/*.csv` (`key;text` lines) and
  `StreamingAssets/Translations/<Language>/*.json` (`{"guid":"text"}` + `languages.json`).
- Disables the CRC check in `catalog.bin`/`catalog.json` (Addressables) for patched bundles.

### GameMaker
Detected when `data.win` exists. Reads `translations.ini` (`[english]` section), `localization.json`
(`eng`/`english`), `.csv` with an `English` column. With none of those, the text compiled into the code
(`STRG` chunk of `data.win`): the English block of a game with one function per language (`set_de`, `set_en`…,
Tales of the Moon), else every ASCII string with a space. Translations are appended after the last chunk and
only the STRG table entry is repointed (asset names point at the original bytes, which stay).

### Godot 4
Detected when `<name>.pck` sits next to `<name>.exe`, or the pack is embedded in `<name>.exe` (trailer
u64 size + "GDPC"). Reads English `.json` inside the `.pck`. Without JSON: text tables in compiled GDScript
(`.gdc` token buffer, `const TEXT = {"English": "translation"}` per language): Vietnamese replaces one
language's values (first of it/pl/es/fr/cs/hu/pt/nl found), and that language's name in other scripts
becomes "Tiếng Việt". Encrypted (AES) `.pck` is not yet readable.

### Ren'Py
Detected when `renpy/` + `game/` sit next to `<name>.py`. Uses **the game's own Ren'Py engine** to generate
the template (`translate vietnamese`), writes translations to `game/tl/vietnamese/*.rpy`. Handles games
with only `.rpyc`, and also scans on-screen strings (buttons/tooltips) Ren'Py misses.

### Unreal Engine
Detected when `Content/Paks/*.pak` exists. Translates `.locres` via `UnrealLocres` + `repak`, packaged into
a supplementary pak. A separate button **forces Culture=vi** in the user's `Engine.ini` (the in-game menu
doesn't list Vietnamese).
IoStore games (`.utoc/.ucas`) with the "LocalizeSystem" plugin keep text in `DA_LocalizeTextData_*` assets
instead (Drunken Goddess Reflux, UE 5.8): `retoc` (`tools/retoc.exe`) extracts them from the original
containers (hard-linked to `_unitytl_unreal/zen_src`, never our own `zzz_*` mods), the **English column is
overwritten** in place, and the edited assets are repacked into `zzz_vitext_P.utoc/.ucas/.pak`. No culture
switch: the player keeps English selected. `ltdtest` checks the byte-exact round-trip.

## 3. Font patching

Runs only when there are non-ASCII translated lines pending a write.
- **GameMaker**: fonts are pre-rendered bitmaps → redraw Vietnamese letters with a system font, overwrite
  the CJK font's slots in `data.win` (no byte shifting). Fonts share a whole CJK page; when no CJK font record
  is big enough, the glyph table goes into a new record appended after the last chunk.
- **Godot / Ren'Py**: real `.ttf`/`.otf` fonts → add the missing glyphs (compose base letter + mark; hook/
  horn marks taken from an available font). Existing glyph indices are kept.
- **Unity (TextMeshPro, static SDF atlas)**: render each glyph, compute the SDF (Euclidean distance
  transform), insert into **new rows at the bottom** of the atlas per that font's `_GradientScale` — no old
  glyph/byte touched.

Not supported: multi-channel MSDF; CFF (`OTTO`) fonts; GameMaker games with no CJK font to borrow slots;
encrypted `.pck`.

## 4. Translation

- **Engine**: Google (free `gtx` endpoint, one request per line) or a **local model** (Tencent Hy-MT2-1.8B
  via `llama-server`, OpenAI API at `127.0.0.1:<port>`), or **Claude Code** (`claude -p` with the user's own
  sign-in, batches of up to 40 lines, 4 processes; `ANTHROPIC_API_KEY` is never used).
- **Tag protection**: `<color=…>`, `{0}`, `[player]`, Scribble `[c_red]`, SmartFormat `{X:plural:a|b}`,
  line breaks. A translation that drops a tag is **kept as English**, not written.
- **Glossary** `_unitytl_glossary.json`: `keep` (never translated), `terms` (fixed in-sentence term),
  `whole` (exact full-line translation).
- **Case fix** when the engine returns all-caps. **Duplicate lines translated once** (cache keyed by `en`).
- **Context translation** (local model, optional, off by default): feed up to 3 preceding
  translated lines into `messages` as prior chat turns so pronouns/tone stay consistent; the model outputs
  only the current line's translation. Sequential by nature.
- **Parallel local translation** (context off): 4 requests at once, each distinct source line once;
  llama-server is started with `-np 4 -c 8192` (2048 tokens per slot).

## 5. Writing to the game & restore

- The first write **backs up the original to `.bak`**. Every later write **rebuilds from `.bak`** then
  applies translations → re-writing any number of times never corrupts the file.
- **Restore**: copy `.bak` over the game file; translations stay in `_unitytl.json`.
- Translation progress is saved to `<game>/_unitytl.json`.
- Requirement: do the first scan while the game is **still the original English** (so `.bak` is the
  original). Disable other translation mods.

## 6. Model download (local translation when the machine has none)

- Detects GPU (`nvidia-smi`/DXGI) + VRAM, picks: model Q8_0 (≥3 GB VRAM) or Q4_K_M; and a matching
  llama.cpp build (Windows: CUDA 13.4/12.4/Vulkan; Linux: CUDA 13.4/12.8/Vulkan/CPU).
- Lists files + source + size for confirmation. Download with progress, **resumable** on network drops
  (HTTP Range / `curl -C -`). Verifies **SHA-256** (lfs.oid from HuggingFace, digest from GitHub). Extracts
  and auto-fills the path.
- Pins a tested llama.cpp build (b11960). An existing `.safetensors` model can be reused by converting to
  GGUF.

## 7. Front-ends

- **Windows GUI** (`unitytl`): Dear ImGui + DirectX 11. Native folder/CSV pickers.
- **CLI** (`unitytl-cli`): `scan | translate [--all] [--limit N] [--local [--port]] | inject [--font]
  [--fold3] | restore | log | probe [--top N]`.
- **Web GUI** (`unitytl-web`, cross-platform — Windows & Linux): local HTTP server (default
  `http://127.0.0.1:8750`) + embedded HTML, opened in a browser. Adds an in-page glossary editor and a
  compact dashboard mode.

Both GUIs share the same feature set (logic lives in `Project`, so they can't drift): source list,
editable text table, translate (untranslated / all / filtered rows), context toggle, write/restore,
GameMaker font options (incl. `gmFold3`), Unreal Culture=vi, download/start model (plan shows source, size,
free disk), reopen last game on start, and the review tools:
  - **QA**: count & filter *tag errors / suspected-untranslated (copy of source) / abnormal length /
    inconsistent translations*.
  - **Unify**: group identical source strings translated differently → pick one to apply to the whole group.
  - **Find/Replace** across translations in bulk (with preview, optionally limited to filtered rows).
  - **Export/Import CSV** (`id,key,en,vi`, re-matched by `id`, BOM tolerated) for collaboration/offline review.

## 8. Data model

- `TextSource`: one text source (`file`, `node`, `pathId`, `kind`, `options`, `chosen`, `enabled`, `count`).
- `Entry`: `{ id, src, key, en, vi }`, `id = file|node|pathId|key` (stable identifier).
- Storage: `<game>/_unitytl.json` (progress), `<game>/_unitytl_glossary.json` (glossary), `.bak` (originals).

## 9. Required invariants

1. **Byte-exact round-trip**: reading then writing a SerializedFile/bundle with no edits must be
   **byte-identical** (`tests/selftest`).
2. **Rebuild from `.bak`** on every write — never write cumulatively onto an already-edited file.
3. **Never break tags**: if `translation_ok` fails, keep the English.
4. **Never touch unrelated glyphs/assets** when patching fonts (append, don't repack).
5. **Keep the Windows code path**; add Linux in parallel (`#ifdef _WIN32` / `#else`).
6. **No `proj.mu` deadlock** (non-recursive mutex; don't call a self-locking function while holding it).

## 10. Out of scope / not done

LZMA-compressed bundles; very old Addressables `catalog.json`; typetree-stripped Dialogue System/StringTable
(needs typetree generation from `Managed/*.dll`); encrypted Godot `.pck` (needs the AES key); multi-channel
MSDF; runtime translation. The DirectX GUI has no Linux build (use the web GUI there).
