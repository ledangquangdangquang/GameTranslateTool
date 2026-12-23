// A game being translated: finds <Game>_Data (Unity), data.win (GameMaker), <name>.pck (Godot) or renpy/ + game/ (Ren'Py), scans text sources,
// keeps progress in <game>/_unitytl.json, writes translations back (always rebuilding from the .bak originals).
#pragma once
#include <atomic>
#include <functional>
#include <map>
#include <mutex>

#include "formats.h"
#include "translate.h"

struct UnrealTools;

struct Entry {
    std::string id;  // file|node|pathId|key
    int src = -1;
    std::string key, en, vi;
};

using LogFn = std::function<void(const std::string&)>;

// ---- QA filters, shared by GUI/web. Filter ids: 0 all, 1 untranslated, 2 translated, 3 tag error,
// 4 copy of source, 5 abnormal length, 6 inconsistent, 7 italics/style lost (cosmetic).
bool qa_tag_error(const Entry& e);   // a real break: lost {0}/[name], unbalanced or empty tag
bool qa_style_lost(const Entry& e);  // only {i}..{/i}-style pairs dropped: shows fine, just plain
bool qa_copy(const Entry& e);    // translation is just the English again
bool qa_length(const Entry& e);  // suspicious length vs source (UI overflow / dropped text)
// 1 where the same `en` got more than one distinct translation. Caller holds proj.mu.
std::vector<char> qa_inconsistent_mask(const std::vector<Entry>& es);
// `inconsistent` = that entry's qa_inconsistent_mask value (only read for filter 6).
bool qa_match(const Entry& e, int filter, const std::string& search, bool inconsistent);

class Project {
public:
    fs::path root, dataDir;  // GameMaker: dataDir == root (folder of data.win)
    bool gm = false;         // GameMaker game: [english] section of an .ini + fonts patched in data.win
    std::string gmFont = "Constantia";  // Windows font drawn into data.win for missing Vietnamese letters
    std::string gmPixelFont = "Tahoma";  // same, without antialiasing, for pixel-art fonts
    bool gmFold3 = false;  // game crashes on 3-byte UTF-8 (Fields of Mistria): write ạ..ỹ as 2-byte stand-ins
    bool godot = false;    // Godot game: English .json files inside <name>.pck (dataDir == root, folder of the .pck)
    bool renpy = false;    // Ren'Py game: game/tl/<renpyLang>/*.rpy written from a template the game's engine generates
    std::string renpyName;                  // <root>/<renpyName>.py / .exe
    std::string renpyLang = "vietnamese";   // tl folder name; zz_unitytl_language.rpy selects it at start
    fs::path renpy_template() const { return root / "_unitytl_renpy" / u8path(renpyLang); }
    bool unreal = false;    // Unreal Engine game: <Project>/Content/Paks/*.pak, translated via a supplementary pak
    fs::path unrealPak;             // the game's own (untouched) main .pak
    std::string unrealProjectName;  // e.g. "VotV" - also the folder name under %LOCALAPPDATA%
    fs::path unreal_scratch() const { return root / "_unitytl_unreal"; }
    bool pz = false;  // Project Zomboid (Build 42+): media/lua/shared/Translate/EN/*.json rewritten in place
    std::string company, product;
    std::vector<TextSource> sources;
    std::vector<Entry> entries;
    std::map<std::string, uint64_t> catalogSizes;  // bundle rel path -> size last written to catalog
    Glossary glossary;
    mutable std::mutex mu;  // guards entries[].vi while a translation thread runs

    static bool locate(const fs::path& any, fs::path& root, fs::path& dataDir);
    bool open(const fs::path& any, std::string& err);  // also loads saved progress
    std::string name() const { return product.empty() ? pathstr(root.filename()) : product; }

    fs::path work_file() const { return root / "_unitytl.json"; }
    fs::path glossary_file() const { return root / "_unitytl_glossary.json"; }

    void scan(const LogFn& log);
    void load();
    void save() const;
    void reload_glossary();

    // Machine-translate entries with empty vi (or all). Stops when *stop becomes true.
    void translate(bool all, std::atomic<bool>& stop, std::atomic<int>& done, std::atomic<int>& total, const LogFn& log,
                   EngineConfig engine = {});

    // Machine-translate just the still-untranslated entries among `indices` - e.g. the GUI's currently
    // filtered/searched rows, so a few prominent menu lines ("Start", "Settings", ...) can be test-translated
    // without running translate() over the whole game.
    void translate_rows(const std::vector<int>& indices, std::atomic<bool>& stop, std::atomic<int>& done,
                        std::atomic<int>& total, const LogFn& log, EngineConfig engine = {});

    void inject(const LogFn& log);
    void restore(const LogFn& log);
    fs::path player_log() const;
    void check_log(const LogFn& log) const;

    int translated_count() const;

    // ---- review tools shared by the Windows GUI and the web GUI (all lock `mu` themselves)
    std::string export_csv() const;  // UTF-8 BOM + "id,key,en,vi"
    // Sets vi by matching `id`; saves when anything changed. False if no id/vi columns.
    bool import_csv(const std::string& csv, int& changed, int& skipped);
    // Find/replace inside translations only (rows: restrict to these indices; empty = all).
    // Returns rows touched; `occurrences` = matches. preview=true changes nothing.
    int replace_vi(const std::string& find, const std::string& repl, bool caseSensitive, bool preview,
                   const std::vector<int>& rows, int& occurrences);
    struct VariantGroup { std::string en; int total; std::vector<std::pair<std::string, int>> variants; };
    // Same source translated more than one way, most frequent first (at most `limit`).
    std::vector<VariantGroup> variant_groups(size_t limit, int& totalGroups) const;
    int unify(const std::string& en, const std::string& vi);
    std::vector<int> tag_error_rows() const;  // tag error or style lost: worth re-translating (translate_rows)  // apply vi to every translated row with this en

    // Unreal only: forces the engine's active culture to "vi" via the user's saved Engine.ini, since the
    // in-game menu doesn't offer "Vietnamese" as a choice. Outside the game's own files, so - unlike
    // inject() - this is never run automatically; the GUI exposes it as its own explicit button.
    bool unreal_force_culture(const LogFn& log);
    bool unreal_culture_forced() const;

private:
    std::vector<fs::path> candidate_files() const;
    void scan_gm(std::vector<TextSource>& found, std::vector<Entry>& entries, const LogFn& log);
    void inject_gm(const LogFn& log);
    void scan_godot(std::vector<TextSource>& found, std::vector<Entry>& entries, const LogFn& log);
    void inject_godot(const LogFn& log);
    void scan_godot_gdc(const struct Pck& orig, const fs::path& origPath, const struct Pck& cur, const fs::path& live,
                        bool hasBak, const std::map<std::string, TextSource>& prev, std::vector<TextSource>& found,
                        std::vector<Entry>& entries, const LogFn& log);
    void scan_renpy(std::vector<TextSource>& found, std::vector<Entry>& entries, const LogFn& log);
    void inject_renpy(const LogFn& log);
    void scan_unity_loc(std::vector<TextSource>& found, std::vector<Entry>& entries, const LogFn& log);
    void inject_unity_loc(const LogFn& log);
    void scan_unity_tr(std::vector<TextSource>& found, std::vector<Entry>& entries, const LogFn& log);
    void inject_unity_tr(const LogFn& log);
    void scan_unity_csv(std::vector<TextSource>& found, std::vector<Entry>& entries, const LogFn& log);
    void inject_unity_csv(const LogFn& log);
    void scan_unity_jsonloc(std::vector<TextSource>& found, std::vector<Entry>& entries, const LogFn& log);
    void inject_unity_jsonloc(const LogFn& log);
    void inject_unity_fonts(const LogFn& log);
    void scan_unreal(std::vector<TextSource>& found, std::vector<Entry>& entries, const LogFn& log);
    void inject_unreal(const LogFn& log);
    void scan_unreal_locres(const UnrealTools& tools,
                            const std::function<void(TextSource, const std::vector<std::pair<std::string, std::string>>&)>& add_source,
                            const LogFn& log);
    void inject_unreal_locres(const LogFn& log);
    void inject_unreal_ltd(const LogFn& log);
    void scan_pz(std::vector<TextSource>& found, std::vector<Entry>& entries, const LogFn& log);
    void inject_pz(const LogFn& log);
    fs::path unity_loc_live() const;
    fs::path unity_tr_live() const;
    std::string rel(const fs::path& p) const;
};
