#include "project.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <set>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "bundle.h"
#include "catalog.h"
#include "csv.h"
#include "gamemaker.h"
#include "godot.h"
#include "renpy.h"
#include "json.h"
#include "ttf.h"
#include "unity_font.h"
#include "unreal.h"
#include "zomboid.h"

namespace {

const char* kSkipWords[] = {"mesh", "texture", "image", "sprite", "audio", "sound", "music", "shader", "anim",
                            "material", "vfx", "prefab", "scene", "monoscripts", "unitybuiltin", "video"};
const uintmax_t kMaxFile = 300ull * 1024 * 1024;

std::string lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

fs::path bak_of(const fs::path& p) {
    fs::path b = p;
    b += ".bak";
    return b;
}

bool ends_with(const std::string& s, const std::string& suf) {
    return s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0;
}

// StreamingAssets/Localization/<lang>/*.csv: one "key;text" pair per line, no quoting (the game's own
// text never contains a literal ';'; pre-wrapped multi-line text uses a literal "\n", not a real line
// break). Every language folder mirrors the same files/keys/order as the English one.
const char* kUnityLocMarker = "_unitytl_marker.txt";

// StreamingAssets/Translations/<Language>/*.json (ShoSakyu): same idea, different game's own convention
// - capitalised language names, one flat {guid: text} JSON object per "scene" file instead of a CSV.
const char* kUnityTrMarker = "_unitytl_marker.txt";

std::string strip_bom_json(const std::string& s) {
    return s.size() >= 3 && (uint8_t)s[0] == 0xEF && (uint8_t)s[1] == 0xBB && (uint8_t)s[2] == 0xBF ? s.substr(3) : s;
}

// StreamingAssets/Localization/<Language>.csv (Escape from Duckov): some "value" cells spell every
// space as a literal "\ " (seen only on longer entries, not short UI labels) - unescaped before
// translating, re-escaped on write only when that row's English cell used it too.
std::string unescape_bslash_space(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\\' && i + 1 < s.size() && s[i + 1] == ' ') {
            out += ' ';
            i++;
        } else out += s[i];
    }
    return out;
}
std::string escape_bslash_space(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == ' ') out += "\\ ";
        else out += c;
    }
    return out;
}

struct LocLine {
    std::string key, text;
};

std::vector<LocLine> loc_csv_read(const std::string& content) {
    std::vector<LocLine> out;
    size_t i = 0, n = content.size();
    while (i < n) {
        size_t eol = content.find('\n', i);
        size_t end = eol == std::string::npos ? n : eol;
        std::string line = content.substr(i, end - i);
        i = eol == std::string::npos ? n : eol + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        size_t sep = line.find(';');
        if (sep == std::string::npos) continue;
        out.push_back({line.substr(0, sep), line.substr(sep + 1)});
    }
    return out;
}

std::string loc_csv_write(const std::vector<LocLine>& lines) {
    std::string out;
    for (auto& l : lines) {
        out += l.key;
        out += ';';
        out += l.text;
        out += "\r\n";
    }
    return out;
}

// One loaded file: a plain SerializedFile or a bundle with one or more SerializedFile nodes.
struct Container {
    bool isBundle = false;
    Bundle bundle;
    std::vector<std::pair<std::string, SerializedFile>> files;  // node name ("" for .assets)

    static Container load(const fs::path& p) {
        Container c;
        Bytes data = read_file(p);
        if (Bundle::is_bundle(data)) {
            c.isBundle = true;
            c.bundle = Bundle::load(data);
            for (auto& n : c.bundle.nodes)
                if (n.is_serialized() && SerializedFile::looks_like(n.data))
                    c.files.emplace_back(n.path, SerializedFile::load(n.data));
        } else if (SerializedFile::looks_like(data)) {
            c.files.emplace_back("", SerializedFile::load(std::move(data)));
        }
        return c;
    }
    SerializedFile* get(const std::string& node) {
        for (auto& f : files)
            if (f.first == node) return &f.second;
        return nullptr;
    }
    Bytes save() {
        if (!isBundle) return files.at(0).second.save();
        for (auto& f : files) {
            if (!f.second.modified()) continue;
            for (auto& n : bundle.nodes)
                if (n.path == f.first) n.data = f.second.save();
        }
        return bundle.save();
    }
};

std::string source_key(const TextSource& s) { return s.file + "|" + s.node + "|" + std::to_string(s.pathId); }

Json source_to_json(const TextSource& s) {
    Json j = Json::object();
    j["file"] = Json(s.file);
    j["node"] = Json(s.node);
    j["pathId"] = Json((int64_t)s.pathId);
    j["kind"] = Json(s.kind);
    j["asset"] = Json(s.asset);
    Json o = Json::array(), c = Json::array();
    for (auto& x : s.options) o.push(Json(x));
    for (auto& x : s.chosen) c.push(Json(x));
    j["options"] = o;
    j["chosen"] = c;
    j["variant"] = Json(s.variant);
    j["count"] = Json(s.count);
    j["enabled"] = Json(s.enabled);
    return j;
}

TextSource source_from_json(const Json& j) {
    TextSource s;
    s.file = j.get_str("file");
    s.node = j.get_str("node");
    s.pathId = j.at("pathId").int64();
    s.kind = j.get_str("kind");
    s.asset = j.get_str("asset");
    for (auto& x : j.at("options").items()) s.options.push_back(x.str());
    for (auto& x : j.at("chosen").items()) s.chosen.push_back(x.str());
    s.variant = (int)j.at("variant").int64();
    s.count = (int)j.at("count").int64();
    if (auto e = j.find("enabled")) s.enabled = e->boolean();
    return s;
}

}  // namespace

// ------------------------------------------------------------------ locate / open
bool Project::locate(const fs::path& any, fs::path& root, fs::path& dataDir) {
    std::error_code ec;
    fs::path start = fs::is_directory(any, ec) ? any : any.parent_path();
    auto isData = [&](const fs::path& d) {
        std::string n = pathstr(d.filename());
        return n.size() > 5 && n.substr(n.size() - 5) == "_Data" &&
               (fs::exists(d / "globalgamemanagers", ec) || fs::exists(d / "data.unity3d", ec));
    };
    if (isData(start)) {
        dataDir = start;
        root = start.parent_path();
        return true;
    }
    // search the folder and up to 3 levels below it (e.g. Rubinite/Rubinite/game/Rubinite_Data)
    std::vector<std::pair<fs::path, int>> stack{{start, 0}};
    while (!stack.empty()) {
        auto [dir, depth] = stack.back();
        stack.pop_back();
        for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
            if (!it->is_directory(ec)) continue;
            if (isData(it->path())) {
                dataDir = it->path();
                root = dir;
                return true;
            }
            if (depth < 3) stack.push_back({it->path(), depth + 1});
        }
    }
    return false;
}

// GameMaker: the folder (or one up to 3 levels below) holding data.win
static bool locate_gm(const fs::path& any, fs::path& root) {
    std::error_code ec;
    fs::path start = fs::is_directory(any, ec) ? any : any.parent_path();
    std::vector<std::pair<fs::path, int>> stack{{start, 0}};
    while (!stack.empty()) {
        auto [dir, depth] = stack.back();
        stack.pop_back();
        if (gm_is_game_dir(dir)) {
            root = dir;
            return true;
        }
        if (depth < 3)
            for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
                if (it->is_directory(ec)) stack.push_back({it->path(), depth + 1});
    }
    return false;
}

// Godot: the folder (or one up to 3 levels below) holding <name>.pck
static bool locate_godot(const fs::path& any, fs::path& root, fs::path& pck) {
    std::error_code ec;
    fs::path start = fs::is_directory(any, ec) ? any : any.parent_path();
    std::vector<std::pair<fs::path, int>> stack{{start, 0}};
    while (!stack.empty()) {
        auto [dir, depth] = stack.back();
        stack.pop_back();
        if (godot_find_pck(dir, pck)) {
            root = dir;
            return true;
        }
        if (depth < 3)
            for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
                if (it->is_directory(ec)) stack.push_back({it->path(), depth + 1});
    }
    return false;
}

// Project Zomboid (Build 42+): English text is media/lua/shared/Translate/EN/*.json, flat {"key": "text"}.
static fs::path pz_en_dir(const fs::path& root) { return root / "media" / "lua" / "shared" / "Translate" / "EN"; }

// the folder (or one up to 3 levels below) holding media/lua/shared/Translate/EN
static bool locate_pz(const fs::path& any, fs::path& root) {
    std::error_code ec;
    fs::path start = fs::is_directory(any, ec) ? any : any.parent_path();
    std::vector<std::pair<fs::path, int>> stack{{start, 0}};
    while (!stack.empty()) {
        auto [dir, depth] = stack.back();
        stack.pop_back();
        if (fs::is_directory(pz_en_dir(dir), ec)) {
            root = dir;
            return true;
        }
        if (depth < 3)
            for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
                if (it->is_directory(ec)) stack.push_back({it->path(), depth + 1});
    }
    return false;
}

bool Project::open(const fs::path& any_, std::string& err) {
    gm = false;
    godot = false;
    renpy = false;
    unreal = false;
    pz = false;
    // Always absolute: CreateProcessW's lpCurrentDirectory (used to run the game's own Ren'Py for
    // template generation) must be fully qualified per its own docs - a relative one silently breaks
    // the child process's view of its own argv paths instead of erroring.
    std::error_code absEc;
    fs::path any = fs::absolute(any_, absEc);
    if (absEc) any = any_;
    fs::path pck;
    if (!locate(any, root, dataDir)) {
        if (locate_gm(any, root)) gm = true;
        else if (locate_godot(any, root, pck)) godot = true;
        else if (renpy_find(any, root, renpyName)) renpy = true;
        else if (locate_unreal(any, root, unrealPak)) unreal = true;
        else if (locate_pz(any, root)) pz = true;
        else {
            err = "Khong tim thay game Unity (thu muc <Ten>_Data), GameMaker (data.win), Godot (.pck), Ren'Py "
                  "(renpy/ + game/), Unreal (Content/Paks/*.pak) hay Project Zomboid (media/lua/shared/Translate) trong: " +
                  pathstr(any);
            return false;
        }
        dataDir = root;
    }
    company.clear();
    product.clear();
    if (gm) product = pathstr(root.filename());
    if (pz) product = "Project Zomboid";
    if (godot) product = pathstr(pck.stem());
    if (renpy) product = renpyName;
    if (unreal) {
        unrealProjectName = pathstr(unrealPak.parent_path().parent_path().parent_path().filename());
        product = unrealProjectName;
    }
    std::error_code ec;
    if (fs::exists(dataDir / "app.info", ec)) {
        std::string info = read_text(dataDir / "app.info");
        size_t nl = info.find('\n');
        company = info.substr(0, nl);
        if (nl != std::string::npos) product = info.substr(nl + 1);
        while (!product.empty() && (product.back() == '\r' || product.back() == '\n')) product.pop_back();
    }
    reload_glossary();
    sources.clear();
    entries.clear();
    catalogSizes.clear();
    load();
    return true;
}

void Project::reload_glossary() { glossary = Glossary::load_or_default(pathstr(glossary_file())); }

std::string Project::rel(const fs::path& p) const { return pathstr(fs::relative(p, dataDir)); }

fs::path Project::unity_loc_live() const { return dataDir / "StreamingAssets" / "Localization" / "vietnamese"; }

fs::path Project::unity_tr_live() const { return dataDir / "StreamingAssets" / "Translations" / "Vietnamese"; }

std::vector<fs::path> Project::candidate_files() const {
    std::vector<fs::path> out;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(dataDir, ec))
        if (e.is_regular_file() && (e.path().extension() == ".assets" || e.path().filename() == "data.unity3d"))
            out.push_back(e.path());

    fs::path sa = dataDir / "StreamingAssets";
    Bytes catalog;
    if (fs::exists(sa / "aa" / "catalog.bin", ec)) {
        fs::path cb = sa / "aa" / "catalog.bin";
        catalog = read_file(fs::exists(bak_of(cb), ec) ? bak_of(cb) : cb);
    }
    if (fs::exists(sa, ec)) {
        for (auto it = fs::recursive_directory_iterator(sa, ec); !ec && it != fs::recursive_directory_iterator();
             it.increment(ec)) {
            if (!it->is_regular_file(ec) || it->path().extension() != ".bundle") continue;
            std::string name = pathstr(it->path().filename());
            std::string ln = lower(name);
            if (ln.find("localization-string-tables") == std::string::npos &&
                std::any_of(std::begin(kSkipWords), std::end(kSkipWords),
                            [&](const char* w) { return ln.find(w) != std::string::npos; }))
                continue;
            // only bundles the game actually loads (a broken patch can leave stray ones behind)
            if (!catalog.empty() && std::search(catalog.begin(), catalog.end(), name.begin(), name.end()) == catalog.end())
                continue;
            out.push_back(it->path());
        }
    }
    out.erase(std::remove_if(out.begin(), out.end(), [&](const fs::path& p) { return fs::file_size(p, ec) > kMaxFile; }),
              out.end());
    return out;
}

// ------------------------------------------------------------------ scan
void Project::scan(const LogFn& log) {
    std::map<std::string, TextSource> prevSources;
    for (auto& s : sources) prevSources[source_key(s)] = s;
    std::unordered_map<std::string, std::string> prevVi, prevByEn;
    for (auto& e : entries)
        if (!e.vi.empty()) {
            prevVi[e.id] = e.vi;
            prevByEn.emplace(e.en, e.vi);
        }

    std::vector<TextSource> found;
    std::vector<Entry> newEntries;
    if (gm || godot || renpy || unreal || pz) {
        if (gm) scan_gm(found, newEntries, log);
        else if (godot) scan_godot(found, newEntries, log);
        else if (renpy) scan_renpy(found, newEntries, log);
        else if (pz) scan_pz(found, newEntries, log);
        else scan_unreal(found, newEntries, log);
        for (auto& e : newEntries) {
            auto pv = prevVi.find(e.id);
            if (pv != prevVi.end()) e.vi = pv->second;
        }
    }
    if (!gm && !godot && !renpy && !unreal && !pz) {
        scan_unity_loc(found, newEntries, log);
        scan_unity_tr(found, newEntries, log);
        scan_unity_csv(found, newEntries, log);
        scan_unity_jsonloc(found, newEntries, log);
    }
    auto files = (gm || godot || renpy || unreal || pz) ? std::vector<fs::path>{} : candidate_files();
    for (size_t i = 0; i < files.size(); i++) {
        const fs::path& live = files[i];
        log("[" + std::to_string(i + 1) + "/" + std::to_string(files.size()) + "] " + rel(live));
        std::error_code ec;
        bool hasBak = fs::exists(bak_of(live), ec);
        try {
            Container orig = Container::load(hasBak ? bak_of(live) : live);
            std::vector<TextSource> here;
            for (auto& f : orig.files) detect_sources(f.second, rel(live), f.first, here);
            here.erase(std::remove_if(here.begin(), here.end(), [](const TextSource& s) { return s.count == 0; }),
                       here.end());
            if (here.empty()) continue;
            Container cur;
            if (hasBak) cur = Container::load(live);
            for (auto& s : here) {
                auto prev = prevSources.find(source_key(s));
                if (prev != prevSources.end()) {
                    s.enabled = prev->second.enabled;
                    if (!prev->second.chosen.empty()) s.chosen = prev->second.chosen;
                }
                int idx = (int)found.size();
                found.push_back(s);
                if (!s.enabled) {
                    log("    - " + s.label() + " (tat - bat trong danh sach nguon neu can)");
                    continue;
                }
                TextMap en = read_source(*orig.get(s.node), s);
                std::unordered_map<std::string, std::string> liveText;
                if (hasBak)
                    if (SerializedFile* sf = cur.get(s.node))
                        try {
                            for (auto& kv : read_source(*sf, s)) liveText[kv.first] = kv.second;
                        } catch (const std::exception&) {
                        }
                for (auto& [key, text] : en) {
                    Entry e;
                    e.id = source_key(s) + "|" + key;
                    e.src = idx;
                    e.key = key;
                    e.en = text;
                    auto pv = prevVi.find(e.id);
                    if (pv != prevVi.end()) e.vi = pv->second;
                    else {
                        auto lv = liveText.find(key);
                        if (lv != liveText.end() && lv->second != text) e.vi = lv->second;  // already translated in game
                    }
                    newEntries.push_back(std::move(e));
                }
                log("    + " + s.label() + " - " + std::to_string(en.size()) + " dong");
            }
        } catch (const std::exception& ex) {
            log("    ! bo qua: " + std::string(ex.what()));
        }
    }
    // same English line in several sources: share an existing translation. A line whose id changed
    // (a regenerated Ren'Py template moves a string to another tl file) keeps its old translation too.
    std::unordered_map<std::string, std::string> known;
    for (auto& e : newEntries)
        if (!e.vi.empty()) known.emplace(e.en, e.vi);
    for (auto& kv : prevByEn) known.emplace(kv);
    for (auto& e : newEntries)
        if (e.vi.empty()) {
            auto k = known.find(e.en);
            if (k != known.end()) e.vi = k->second;
        }
    {
        std::lock_guard<std::mutex> lk(mu);
        sources = std::move(found);
        entries = std::move(newEntries);
    }
    save();
    log("Quet xong: " + std::to_string(sources.size()) + " nguon, " + std::to_string(entries.size()) + " dong, da dich " +
        std::to_string(translated_count()) + ".");
    if (sources.empty())
        log(gm      ? "Khong tim thay file .ini / .json / .csv co muc tieng Anh canh data.win."
            : godot ? "Khong tim thay file .json tieng Anh (vd. localization/eng/*.json) trong file .pck."
            : renpy ? "Ren'Py khong sinh duoc file dich (xem log o tren)."
            : unreal ? "Khong tim thay .locres tieng Anh nao trong pak (hoac repak/UnrealLocres bi thieu trong tools/)."
            : pz     ? "Khong tim thay file .json nao trong media/lua/shared/Translate/EN (ban Build 41 dung .txt, chua ho tro)."
                    : "Khong tim thay dinh dang chu nao duoc ho tro (I2 / Unity Localization / JSON / Dialogue System).");
}

// GameMaker text files next to data.win, all with an English section/column:
//   .ini  [english] key=value          (Crypt Custodian, Well Dweller)
//   .json {"eng": {"key": "text"}}     (Fields of Mistria localization.json)
//   .csv  key,English,French,...       (Starvester)
static bool gm_is_json(const std::string& file) { return lower(pathstr(u8path(file).extension())) == ".json"; }
static bool gm_is_csv(const std::string& file) { return lower(pathstr(u8path(file).extension())) == ".csv"; }
static std::vector<std::string> gm_sections(const std::string& file, const std::string& text) {
    return gm_is_json(file) ? gm_json_sections(text) : gm_is_csv(file) ? gm_csv_sections(text) : gm_ini_sections(text);
}
static TextMap gm_read(const std::string& file, const std::string& text, const std::string& section) {
    return gm_is_json(file) ? gm_json_read(text, section)
         : gm_is_csv(file)  ? gm_csv_read(text, section)
                            : gm_ini_read(text, section);
}

void Project::scan_gm(std::vector<TextSource>& found, std::vector<Entry>& out, const LogFn& log) {
    std::map<std::string, TextSource> prev;
    for (auto& s : sources) prev[source_key(s)] = s;
    std::error_code ec;
    std::vector<fs::path> files;
    for (auto& e : fs::directory_iterator(root, ec)) {
        if (!e.is_regular_file()) continue;
        std::string ext = lower(pathstr(e.path().extension()));
        if (ext == ".ini") files.push_back(e.path());
        else if (ext == ".json") {
            // only localization tables: an English section right at the start (skips big data .json files)
            std::ifstream f(e.path(), std::ios::binary);
            char buf[64] = {};
            f.read(buf, sizeof buf);
            std::string h = lower(std::string(buf, (size_t)f.gcount()));
            if (h.find("\"eng\"") != std::string::npos || h.find("\"english\"") != std::string::npos ||
                h.find("\"en\"") != std::string::npos)
                files.push_back(e.path());
        } else if (ext == ".csv") {
            // only localization tables: an English column in the header row (skips unrelated data .csv files)
            std::ifstream f(e.path(), std::ios::binary);
            char buf[256] = {};
            f.read(buf, sizeof buf);
            std::string h = lower(std::string(buf, (size_t)f.gcount()));
            if (h.find("english") != std::string::npos || h.find(",eng,") != std::string::npos)
                files.push_back(e.path());
        }
    }
    std::sort(files.begin(), files.end());
    for (auto& live : files) {
        bool hasBak = fs::exists(bak_of(live), ec);
        std::string orig = read_text(hasBak ? bak_of(live) : live);
        std::string file = rel(live);
        auto secs = gm_sections(file, orig);
        auto en = std::find_if(secs.begin(), secs.end(), [](const std::string& x) {
            std::string l = lower(x);
            return l == "english" || l == "eng" || l == "en";
        });
        if (en == secs.end()) continue;
        TextSource s;
        s.file = file;
        s.kind = gm_is_json(file) ? "gmjson" : gm_is_csv(file) ? "gmcsv" : "gmini";
        s.asset = *en;
        s.options = secs;
        s.chosen = {*en};
        // leftovers like "translations - Copy.ini" are not read by the game
        s.enabled = lower(s.file).find("copy") == std::string::npos;
        auto p = prev.find(source_key(s));
        if (p != prev.end()) {
            s.enabled = p->second.enabled;
            if (!p->second.chosen.empty()) s.chosen = p->second.chosen;
        }
        TextMap text = gm_read(file, orig, s.chosen[0]);
        s.count = (int)text.size();
        int idx = (int)found.size();
        found.push_back(s);
        if (!s.enabled) {
            log("    - " + s.label() + " (tat - bat trong danh sach nguon neu can)");
            continue;
        }
        std::unordered_map<std::string, std::string> liveText;
        if (hasBak)
            for (auto& kv : gm_read(file, read_text(live), s.chosen[0])) liveText[kv.first] = kv.second;
        for (auto& [key, t] : text) {
            Entry e;
            e.id = source_key(s) + "|" + key;
            e.src = idx;
            e.key = key;
            e.en = t;
            auto lv = liveText.find(key);
            if (lv != liveText.end() && lv->second != t) e.vi = lv->second;  // already translated in game
            out.push_back(std::move(e));
        }
        log("    + " + s.label() + " - " + std::to_string(text.size()) + " dong");
    }
    if (!found.empty()) return;
    // no text file: the text is compiled into the code (STRG chunk of data.win)
    fs::path win = root / "data.win";
    try {
        log("  doc chu trong code cua data.win ...");
        Bytes d = read_file(fs::exists(bak_of(win), ec) ? bak_of(win) : win);
        auto text = gm_strg_english(gm_strg_read(d));
        if (text.empty()) return;
        TextSource s;
        s.file = "data.win";
        s.kind = "gmstrg";
        s.asset = "English";
        s.options = s.chosen = {"English"};
        s.count = (int)text.size();
        auto p = prev.find(source_key(s));
        if (p != prev.end()) s.enabled = p->second.enabled;
        int idx = (int)found.size();
        found.push_back(s);
        if (!s.enabled) {
            log("    - " + s.label() + " (tat - bat trong danh sach nguon neu can)");
            return;
        }
        for (auto& [id, t] : text) {
            Entry e;
            e.key = std::to_string(id);
            e.id = source_key(s) + "|" + e.key;
            e.src = idx;
            e.en = t;
            out.push_back(std::move(e));
        }
        log("    + " + s.label() + " - " + std::to_string(text.size()) + " dong");
    } catch (const std::exception& ex) {
        log("    ! data.win: " + std::string(ex.what()));
    }
}

// Project Zomboid: one source per EN/*.json (language.json only holds the language's name). The EN files
// themselves are rewritten (from .bak), so the game shows Vietnamese with its language left on English.
void Project::scan_pz(std::vector<TextSource>& found, std::vector<Entry>& out, const LogFn& log) {
    std::map<std::string, TextSource> prev;
    for (auto& s : sources) prev[source_key(s)] = s;
    std::error_code ec;
    std::vector<fs::path> files;
    for (auto it = fs::directory_iterator(pz_en_dir(root), ec); !ec && it != fs::directory_iterator(); it.increment(ec))
        if (it->is_regular_file(ec) && lower(pathstr(it->path().extension())) == ".json" &&
            lower(pathstr(it->path().filename())) != "language.json")
            files.push_back(it->path());
    std::sort(files.begin(), files.end());
    for (auto& live : files) {
        bool hasBak = fs::exists(bak_of(live), ec);
        TextMap text = json_flat_read(read_text(hasBak ? bak_of(live) : live));
        if (text.empty()) continue;
        TextSource s;
        s.file = rel(live);
        s.kind = "pzjson";
        s.asset = pathstr(live.stem());
        s.count = (int)text.size();
        s.enabled = s.asset != "SurvivorNames";  // thousands of people's names: nothing to translate
        auto p = prev.find(source_key(s));
        if (p != prev.end()) s.enabled = p->second.enabled;
        int idx = (int)found.size();
        found.push_back(s);
        if (!s.enabled) {
            log("    - " + s.label() + " (tat - bat trong danh sach nguon neu can)");
            continue;
        }
        std::unordered_map<std::string, std::string> liveText;
        if (hasBak)
            for (auto& kv : json_flat_read(read_text(live))) liveText[kv.first] = kv.second;
        for (auto& [key, t] : text) {
            Entry e;
            e.id = source_key(s) + "|" + key;
            e.src = idx;
            e.key = key;
            e.en = t;
            auto lv = liveText.find(key);
            if (lv != liveText.end() && lv->second != t) e.vi = lv->second;  // already translated in game
            out.push_back(std::move(e));
        }
        log("    + " + s.label() + " - " + std::to_string(text.size()) + " dong");
    }
}

// The game runs its text through Java's String.format: a lone '%' ("25% off") throws and the line is lost,
// so the English writes "%%". A translation's lone '%' (not "%%", not an argument "%1") gets doubled.
static std::string pz_escape_percent(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        out += s[i];
        if (s[i] != '%') continue;
        if (i + 1 < s.size() && s[i + 1] == '%') out += s[++i];
        else if (i + 1 >= s.size() || !std::isdigit((unsigned char)s[i + 1])) out += '%';
    }
    return out;
}

void Project::inject_pz(const LogFn& log) {
    std::error_code ec;
    bool wide = false;
    for (size_t i = 0; i < sources.size(); i++) {
        const TextSource& s = sources[i];
        if (!s.enabled || s.kind != "pzjson") continue;
        std::map<std::string, std::string> tr;
        {
            std::lock_guard<std::mutex> lk(mu);
            for (auto& e : entries)
                if (e.src == (int)i && !e.vi.empty()) tr[e.key] = pz_escape_percent(e.vi);
        }
        for (auto& kv : tr)
            for (char32_t c : utf8_to_u32(kv.second)) wide |= c >= 0xC0;
        fs::path live = root / u8path(s.file);
        try {
            if (!fs::exists(bak_of(live), ec)) fs::copy_file(live, bak_of(live));
            int n = 0;
            write_file(live, json_flat_apply(read_text(bak_of(live)), tr, n));
            log("  " + s.label() + ": ghi " + std::to_string(n) + " dong");
        } catch (const std::exception& ex) {
            log("  ! LOI khi ghi " + s.file + ": " + ex.what());
        }
    }
    // the bitmap fonts have no U+1EA0-U+1EF9 (ạ ả ấ ... ỹ): composed from their own glyphs (zomboid.cpp)
    if (wide) pz_patch_fonts(root / "media" / "fonts", log);
    save();
    log("Ghi vao game xong (de len file EN). De ngon ngu game la English roi mo game de kiem tra.");
}

// Godot: English .json files inside <name>.pck - a .json with an English folder or file name on its
// path (Slay the Spire 2: localization/eng/cards.json, flat {"KEY": "text"}).
static bool godot_english_json(const std::string& path) {
    fs::path p = u8path(path);
    if (lower(pathstr(p.extension())) != ".json" || path.rfind(".godot/", 0) == 0) return false;
    if (is_english(pathstr(p.stem()))) return true;
    for (auto& part : p.parent_path())
        if (is_english(pathstr(part))) return true;
    return false;
}

// No JSON: text tables in compiled scripts, one per language (RIPE.ME: scripts/data/it_text.gdc =
// `const TEXT = {"English": "Italiano", ...}`, looked up by the English text). Vietnamese takes the place
// of one language, and its name in the game's language list (a string constant of another script) becomes
// "Tiếng Việt". Picked in this order: languages the game has no special case for (RIPE.ME upper-cases
// Turkish i -> İ and German ß -> SS, and uses a CJK font for ja/ko/zh).
static const std::pair<const char*, const char*> kGdcLangs[] = {
    {"it", "Italiano"}, {"pl", "Polski"}, {"es", "Español"}, {"fr", "Français"},
    {"cs", "Čeština"},  {"hu", "Magyar"}, {"pt", "Português"}, {"nl", "Nederlands"}};
static const char* kGdcVietnamese = "Tiếng Việt";

// "scripts/data/it_text.gdc" -> "it" when it is the language of one of kGdcLangs
static std::string gdc_table_lang(const std::string& path) {
    fs::path p = u8path(path);
    if (p.extension() != ".gdc") return "";
    std::string stem = lower(pathstr(p.stem()));
    for (auto& [code, name] : kGdcLangs) {
        std::string c = code;
        if (stem == c || stem.rfind(c + "_", 0) == 0 || stem.rfind(c + "-", 0) == 0) return c;
    }
    return "";
}

static const char* gdc_lang_name(const std::string& code) {
    for (auto& [c, name] : kGdcLangs)
        if (code == c) return name;
    return "";
}

void Project::scan_godot(std::vector<TextSource>& found, std::vector<Entry>& out, const LogFn& log) {
    std::map<std::string, TextSource> prev;
    for (auto& s : sources) prev[source_key(s)] = s;
    fs::path live;
    if (!godot_find_pck(root, live)) return;
    std::error_code ec;
    bool hasBak = fs::exists(bak_of(live), ec);
    fs::path origPath = hasBak ? bak_of(live) : live;
    Pck orig = Pck::load(origPath);
    Pck cur;
    if (hasBak) cur = Pck::load(live);
    std::string file = rel(live);
    log(file + ": Godot " + std::to_string(orig.major) + "." + std::to_string(orig.minor) + "." +
        std::to_string(orig.patch) + ", " + std::to_string(orig.files.size()) + " file" +
        (orig.embedded ? " (.pck nam trong .exe)" : ""));
    size_t firstSource = found.size();
    for (auto& pf : orig.files) {
        if ((pf.flags & 3) || !godot_english_json(pf.path)) continue;  // encrypted / removed
        Bytes b = orig.read(origPath, pf);
        TextMap text = json_flat_read(std::string(b.begin(), b.end()));
        if (text.empty()) continue;
        fs::path pp = u8path(pf.path);
        TextSource s;
        s.file = file;
        s.node = pf.path;
        s.kind = "godotjson";
        s.asset = pathstr(pp.parent_path().filename()) + "/" + pathstr(pp.filename());
        s.count = (int)text.size();
        auto p = prev.find(source_key(s));
        if (p != prev.end()) s.enabled = p->second.enabled;
        int idx = (int)found.size();
        found.push_back(s);
        if (!s.enabled) {
            log("    - " + s.label() + " (tat - bat trong danh sach nguon neu can)");
            continue;
        }
        std::unordered_map<std::string, std::string> liveText;
        if (const PckFile* lf = hasBak ? cur.find(pf.path) : nullptr) {
            Bytes lb = cur.read(live, *lf);
            for (auto& kv : json_flat_read(std::string(lb.begin(), lb.end()))) liveText[kv.first] = kv.second;
        }
        for (auto& [key, t] : text) {
            Entry e;
            e.id = source_key(s) + "|" + key;
            e.src = idx;
            e.key = key;
            e.en = t;
            auto lv = liveText.find(key);
            if (lv != liveText.end() && lv->second != t) e.vi = lv->second;  // already translated in game
            out.push_back(std::move(e));
        }
        log("    + " + s.label() + " - " + std::to_string(text.size()) + " dong");
    }
    if (found.size() == firstSource) scan_godot_gdc(orig, origPath, cur, live, hasBak, prev, found, out, log);
}

void Project::scan_godot_gdc(const Pck& orig, const fs::path& origPath, const Pck& cur, const fs::path& live,
                             bool hasBak, const std::map<std::string, TextSource>& prev,
                             std::vector<TextSource>& found, std::vector<Entry>& out, const LogFn& log) {
    const PckFile* table = nullptr;
    GdcPairs pairs;
    for (auto& [code, name] : kGdcLangs) {
        for (auto& pf : orig.files) {
            if ((pf.flags & 3) || gdc_table_lang(pf.path) != code) continue;
            if (gdc_string_pairs(orig.read(origPath, pf), pairs) && pairs.size() >= 20) {
                table = &pf;
                break;
            }
        }
        if (table) break;
    }
    if (!table) return;
    std::string code = gdc_table_lang(table->path);
    TextSource s;
    s.file = rel(live);
    s.node = table->path;
    s.kind = "godotgdc";
    s.asset = table->path + " (thay " + gdc_lang_name(code) + ")";
    s.count = (int)pairs.size();
    auto p = prev.find(source_key(s));
    if (p != prev.end()) s.enabled = p->second.enabled;
    int idx = (int)found.size();
    found.push_back(s);
    if (!s.enabled) {
        log("    - " + s.label() + " (tat - bat trong danh sach nguon neu can)");
        return;
    }
    std::unordered_map<std::string, std::string> liveText;
    if (const PckFile* lf = hasBak ? cur.find(table->path) : nullptr) {
        GdcPairs lp;
        if (gdc_string_pairs(cur.read(live, *lf), lp))
            for (auto& kv : lp) liveText[kv.first] = kv.second;
    }
    std::set<std::string> seen;
    for (auto& [key, foreign] : pairs) {
        if (!seen.insert(key).second) continue;
        Entry e;
        e.id = source_key(s) + "|" + key;
        e.src = idx;
        e.key = key;
        e.en = key;  // the table is looked up by the English text itself
        auto lv = liveText.find(key);
        if (lv != liveText.end() && lv->second != foreign) e.vi = lv->second;  // already translated in game
        out.push_back(std::move(e));
    }
    log("    + " + s.label() + " - " + std::to_string(seen.size()) + " dong. Trong game chon ngon ngu '" +
        gdc_lang_name(code) + "' (sau khi ghi se doi ten thanh '" + kGdcVietnamese + "').");
}

// Ren'Py: the English template (one tl .rpy per script file, every say line and string still in English)
// is generated once by the game's own engine and kept in _unitytl_renpy/<lang>/ - the ".bak" of this
// mode. game/tl/<lang>/ is what inject writes; a line that differs there is an existing translation.
void Project::scan_renpy(std::vector<TextSource>& found, std::vector<Entry>& out, const LogFn& log) {
    std::map<std::string, TextSource> prev;
    for (auto& s : sources) prev[source_key(s)] = s;
    std::error_code ec;
    fs::path tpl = renpy_template();
    if (!fs::is_directory(tpl, ec) || fs::is_empty(tpl, ec)) {
        log("Ren'Py: sinh file dich '" + renpyLang + "' bang engine cua game (lan dau, mat khoang 1 phut) ...");
        if (!renpy_generate(root, renpyName, renpyLang, tpl, log)) return;
    }
    std::vector<fs::path> files;  // scripts in subfolders get tl files in the same subfolders
    for (auto& e : fs::recursive_directory_iterator(tpl, ec))
        if (e.is_regular_file() && e.path().extension() == ".rpy") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    fs::path liveDir = root / "game" / "tl" / u8path(renpyLang);
    for (auto& f : files) {
        std::string fn = pathstr(f.lexically_relative(tpl));
        std::replace(fn.begin(), fn.end(), '\\', '/');
        auto lines = renpy_tl_read(read_text(f));
        if (lines.empty()) continue;
        TextSource s;
        s.file = "game/tl/" + renpyLang;
        s.node = fn;
        s.kind = "renpytl";
        s.asset = fn;
        s.count = (int)lines.size();
        auto p = prev.find(source_key(s));
        if (p != prev.end()) s.enabled = p->second.enabled;
        int idx = (int)found.size();
        found.push_back(s);
        if (!s.enabled) {
            log("    - " + s.label() + " (tat - bat trong danh sach nguon neu can)");
            continue;
        }
        std::unordered_map<std::string, std::string> liveText;
        if (fs::exists(liveDir / u8path(fn), ec))
            for (auto& l : renpy_tl_read(read_text(liveDir / u8path(fn)))) liveText[l.key] = l.text;
        for (auto& l : lines) {
            Entry e;
            e.id = source_key(s) + "|" + l.key;
            e.src = idx;
            e.key = l.key;
            e.en = l.text;
            auto lv = liveText.find(l.key);
            if (lv != liveText.end() && lv->second != l.text) e.vi = lv->second;  // already translated in game
            out.push_back(std::move(e));
        }
        log("    + " + s.label() + " - " + std::to_string(lines.size()) + " dong");
    }
}

// Unity games that keep their text as loose StreamingAssets/Localization/<lang>/*.csv files instead of
// (or alongside) Addressables bundles - e.g. a custom in-house localization system (Magic Academy's
// "Cores.Localization") rather than I2 / Unity Localization / Dialogue System. "english" is the
// template; there is no original "vietnamese" folder to keep a .bak of, so inject_unity_loc generates
// one fresh each time (same idea as Ren'Py's generated tl/ folder) and a line that differs from the
// template in the live folder is an existing translation.
void Project::scan_unity_loc(std::vector<TextSource>& found, std::vector<Entry>& out, const LogFn& log) {
    std::error_code ec;
    fs::path locDir = dataDir / "StreamingAssets" / "Localization";
    if (!fs::is_directory(locDir, ec)) return;
    fs::path tpl;
    for (auto& e : fs::directory_iterator(locDir, ec)) {
        if (ec) break;
        if (e.is_directory(ec) && is_english(pathstr(e.path().filename()))) { tpl = e.path(); break; }
    }
    if (tpl.empty()) return;
    std::map<std::string, TextSource> prev;
    for (auto& s : sources) prev[source_key(s)] = s;
    std::vector<fs::path> files;
    for (auto& e : fs::directory_iterator(tpl, ec))
        if (!ec && e.is_regular_file(ec) && lower(pathstr(e.path().extension())) == ".csv") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    fs::path live = unity_loc_live();
    for (auto& f : files) {
        auto lines = loc_csv_read(read_text(f));
        if (lines.empty()) continue;
        TextSource s;
        s.file = rel(f);
        s.kind = "unityloc";
        s.asset = pathstr(f.filename());
        s.count = (int)lines.size();
        auto p = prev.find(source_key(s));
        if (p != prev.end()) s.enabled = p->second.enabled;
        int idx = (int)found.size();
        found.push_back(s);
        if (!s.enabled) {
            log("    - " + s.label() + " (tat - bat trong danh sach nguon neu can)");
            continue;
        }
        std::unordered_map<std::string, std::string> liveText;
        fs::path lf = live / f.filename();
        if (fs::exists(lf, ec))
            for (auto& l : loc_csv_read(read_text(lf))) liveText[l.key] = l.text;
        for (auto& l : lines) {
            Entry e;
            e.id = source_key(s) + "|" + l.key;
            e.src = idx;
            e.key = l.key;
            e.en = l.text;
            auto lv = liveText.find(l.key);
            if (lv != liveText.end() && lv->second != l.text) e.vi = lv->second;  // already translated in game
            out.push_back(std::move(e));
        }
        log("    + " + s.label() + " - " + std::to_string(lines.size()) + " dong");
    }
}

void Project::inject_unity_loc(const LogFn& log) {
    bool any = false;
    for (auto& s : sources) if (s.kind == "unityloc") any = true;
    if (!any) return;
    std::map<int, std::map<std::string, std::string>> tr;
    {
        std::lock_guard<std::mutex> lk(mu);
        for (auto& e : entries)
            if (e.src >= 0 && !e.vi.empty() && (size_t)e.src < sources.size() && sources[e.src].kind == "unityloc")
                tr[e.src][e.key] = e.vi;
    }
    std::error_code ec;
    fs::path live = unity_loc_live();
    fs::create_directories(live, ec);
    int totalLines = 0, totalTr = 0;
    for (size_t i = 0; i < sources.size(); i++) {
        const TextSource& s = sources[i];
        if (s.kind != "unityloc") continue;
        try {
            auto lines = loc_csv_read(read_text(dataDir / u8path(s.file)));
            int n = 0;
            if (s.enabled) {
                auto& t = tr[(int)i];
                for (auto& l : lines) {
                    auto it = t.find(l.key);
                    if (it != t.end()) { l.text = it->second; n++; }
                }
            }
            write_file(live / u8path(s.asset), loc_csv_write(lines));  // disabled: template text, so ids still exist
            totalLines += (int)lines.size();
            totalTr += n;
            log("  " + s.label() + ": ghi " + std::to_string(n) + " dong");
        } catch (const std::exception& ex) {
            log("  ! LOI khi ghi " + s.file + ": " + ex.what());
        }
    }
    write_file(live / "meta.txt", "{\"_visibleName\":\"Ti\xe1\xba\xbfng Vi\xe1\xbb\x87t\",\"_author\":\"\"}");
    write_file(live / kUnityLocMarker,
               "unitytl: thu muc nay duoc sinh tu template 'english' - 'Khoi phuc file goc' se xoa\n");
    log("Da ghi " + std::to_string(totalTr) + "/" + std::to_string(totalLines) + " dong vao " + rel(live));
}

void Project::scan_unity_tr(std::vector<TextSource>& found, std::vector<Entry>& out, const LogFn& log) {
    std::error_code ec;
    fs::path trDir = dataDir / "StreamingAssets" / "Translations";
    if (!fs::is_directory(trDir, ec)) return;
    fs::path tpl;
    for (auto& e : fs::directory_iterator(trDir, ec)) {
        if (ec) break;
        if (e.is_directory(ec) && is_english(pathstr(e.path().filename()))) { tpl = e.path(); break; }
    }
    if (tpl.empty()) return;
    std::map<std::string, TextSource> prev;
    for (auto& s : sources) prev[source_key(s)] = s;
    std::vector<fs::path> files;
    for (auto& e : fs::directory_iterator(tpl, ec))
        if (!ec && e.is_regular_file(ec) && lower(pathstr(e.path().extension())) == ".json") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    fs::path live = unity_tr_live();
    for (auto& f : files) {
        Json j;
        try {
            j = Json::parse(strip_bom_json(read_text(f)));
        } catch (const std::exception& ex) {
            log("    ! " + pathstr(f.filename()) + ": " + ex.what());
            continue;
        }
        if (!j.is_object() || j.members().empty()) continue;
        TextSource s;
        s.file = rel(f);
        s.kind = "unitytr";
        s.asset = pathstr(f.filename());
        s.count = (int)j.members().size();
        auto p = prev.find(source_key(s));
        if (p != prev.end()) s.enabled = p->second.enabled;
        int idx = (int)found.size();
        found.push_back(s);
        if (!s.enabled) {
            log("    - " + s.label() + " (tat - bat trong danh sach nguon neu can)");
            continue;
        }
        std::unordered_map<std::string, std::string> liveText;
        fs::path lf = live / f.filename();
        if (fs::exists(lf, ec)) {
            try {
                Json lj = Json::parse(strip_bom_json(read_text(lf)));
                if (lj.is_object())
                    for (auto& kv : lj.members())
                        if (kv.second.is_string()) liveText[kv.first] = kv.second.str();
            } catch (const std::exception&) {
            }
        }
        for (auto& kv : j.members()) {
            if (!kv.second.is_string()) continue;
            Entry e;
            e.id = source_key(s) + "|" + kv.first;
            e.src = idx;
            e.key = kv.first;
            e.en = kv.second.str();
            auto lv = liveText.find(kv.first);
            if (lv != liveText.end() && lv->second != e.en) e.vi = lv->second;  // already translated in game
            out.push_back(std::move(e));
        }
        log("    + " + s.label() + " - " + std::to_string(j.members().size()) + " dong");
    }
}

void Project::inject_unity_tr(const LogFn& log) {
    bool any = false;
    for (auto& s : sources) if (s.kind == "unitytr") any = true;
    if (!any) return;
    std::map<int, std::map<std::string, std::string>> tr;
    {
        std::lock_guard<std::mutex> lk(mu);
        for (auto& e : entries)
            if (e.src >= 0 && !e.vi.empty() && (size_t)e.src < sources.size() && sources[e.src].kind == "unitytr")
                tr[e.src][e.key] = e.vi;
    }
    std::error_code ec;
    fs::path live = unity_tr_live();
    fs::create_directories(live, ec);
    int totalLines = 0, totalTr = 0;
    for (size_t i = 0; i < sources.size(); i++) {
        const TextSource& s = sources[i];
        if (s.kind != "unitytr") continue;
        try {
            Json j = Json::parse(strip_bom_json(read_text(dataDir / u8path(s.file))));
            int n = 0;
            if (s.enabled && j.is_object()) {
                auto& t = tr[(int)i];
                for (auto& kv : j.members()) {
                    if (!kv.second.is_string()) continue;
                    auto it = t.find(kv.first);
                    if (it != t.end()) {
                        kv.second = Json(it->second);
                        n++;
                    }
                }
            }
            write_file(live / u8path(s.asset), j.dump(2));  // disabled: template text, so ids still exist
            totalLines += (int)j.members().size();
            totalTr += n;
            log("  " + s.label() + ": ghi " + std::to_string(n) + " dong");
        } catch (const std::exception& ex) {
            log("  ! LOI khi ghi " + s.file + ": " + ex.what());
        }
    }
    fs::path langFile = dataDir / "StreamingAssets" / "Translations" / "languages.json";
    if (fs::exists(langFile, ec)) {
        try {
            if (!fs::exists(bak_of(langFile), ec)) fs::copy_file(langFile, bak_of(langFile));
            Json lj = Json::parse(strip_bom_json(read_text(bak_of(langFile))));
            auto langs = lj.find("languages");
            bool has = false;
            if (langs && langs->is_array())
                for (auto& it : langs->items())
                    if (it.is_string() && it.str() == "Vietnamese") has = true;
            if (langs && langs->is_array() && !has) {
                langs->push(Json("Vietnamese"));
                write_file(langFile, lj.dump(2));
                log("  languages.json: them \"Vietnamese\"");
            }
        } catch (const std::exception& ex) {
            log("  ! languages.json: " + std::string(ex.what()));
        }
    }
    write_file(live / kUnityTrMarker,
               "unitytl: thu muc nay duoc sinh tu template 'English' - 'Khoi phuc file goc' se xoa\n");
    log("Da ghi " + std::to_string(totalTr) + "/" + std::to_string(totalLines) + " dong vao " + rel(live));
}

void Project::scan_unity_csv(std::vector<TextSource>& found, std::vector<Entry>& out, const LogFn& log) {
    std::error_code ec;
    fs::path locDir = dataDir / "StreamingAssets" / "Localization";
    if (!fs::is_directory(locDir, ec)) return;
    fs::path tpl;
    for (auto& e : fs::directory_iterator(locDir, ec)) {
        if (ec) break;
        if (!e.is_regular_file(ec) || lower(pathstr(e.path().extension())) != ".csv") continue;
        if (is_english(pathstr(e.path().stem()))) { tpl = e.path(); break; }
    }
    if (tpl.empty()) return;
    std::map<std::string, TextSource> prev;
    for (auto& s : sources) prev[source_key(s)] = s;
    std::string text = read_text(tpl);
    auto rows = csv_parse(text.substr(csv_bom(text)), ',');
    if (rows.size() < 2) return;
    int keyCol = csv_find_column(rows, "key");
    int valCol = csv_find_column(rows, "value");
    if (keyCol < 0 || valCol < 0) return;
    TextSource s;
    s.file = rel(tpl);
    s.kind = "unitycsv";
    s.asset = pathstr(tpl.filename());
    s.count = (int)rows.size() - 1;
    auto p = prev.find(source_key(s));
    if (p != prev.end()) s.enabled = p->second.enabled;
    int idx = (int)found.size();
    found.push_back(s);
    if (!s.enabled) {
        log("    - " + s.label() + " (tat - bat trong danh sach nguon neu can)");
        return;
    }
    fs::path live = tpl.parent_path() / "Vietnamese.csv";
    std::unordered_map<std::string, std::string> liveText;
    if (fs::exists(live, ec)) {
        std::string lt = read_text(live);
        auto lrows = csv_parse(lt.substr(csv_bom(lt)), ',');
        int lk = csv_find_column(lrows, "key"), lv = csv_find_column(lrows, "value");
        if (lk >= 0 && lv >= 0)
            for (size_t r = 1; r < lrows.size(); r++)
                if ((size_t)lk < lrows[r].size() && (size_t)lv < lrows[r].size())
                    liveText[lrows[r][lk].value] = lrows[r][lv].value;
    }
    int n = 0;
    for (size_t r = 1; r < rows.size(); r++) {
        if ((size_t)keyCol >= rows[r].size() || (size_t)valCol >= rows[r].size()) continue;
        const std::string& key = rows[r][keyCol].value;
        const std::string& rawVal = rows[r][valCol].value;
        if (key.empty() || rawVal.empty()) continue;
        Entry e;
        e.id = source_key(s) + "|" + key;
        e.src = idx;
        e.key = key;
        e.en = unescape_bslash_space(rawVal);
        auto lv = liveText.find(key);
        if (lv != liveText.end()) {
            std::string liveVal = unescape_bslash_space(lv->second);
            if (liveVal != e.en) e.vi = liveVal;  // already translated in game
        }
        out.push_back(std::move(e));
        n++;
    }
    log("    + " + s.label() + " - " + std::to_string(n) + " dong");
}

void Project::inject_unity_csv(const LogFn& log) {
    bool any = false;
    for (auto& s : sources) if (s.kind == "unitycsv") any = true;
    if (!any) return;
    std::map<int, std::map<std::string, std::string>> tr;
    {
        std::lock_guard<std::mutex> lk(mu);
        for (auto& e : entries)
            if (e.src >= 0 && !e.vi.empty() && (size_t)e.src < sources.size() && sources[e.src].kind == "unitycsv")
                tr[e.src][e.key] = e.vi;
    }
    int totalLines = 0, totalTr = 0;
    fs::path liveOut;
    for (size_t i = 0; i < sources.size(); i++) {
        const TextSource& s = sources[i];
        if (s.kind != "unitycsv") continue;
        try {
            std::string text = read_text(dataDir / u8path(s.file));
            size_t bomLen = csv_bom(text);
            std::string body = text.substr(bomLen);
            auto rows = csv_parse(body, ',');
            int keyCol = csv_find_column(rows, "key");
            int valCol = csv_find_column(rows, "value");
            if (keyCol < 0 || valCol < 0) throw ParseError("khong thay cot key/value");
            std::string out = text.substr(0, bomLen);
            size_t prev = 0;
            int n = 0;
            if (s.enabled) {
                auto& t = tr[(int)i];
                for (size_t r = 1; r < rows.size(); r++) {
                    if ((size_t)keyCol >= rows[r].size() || (size_t)valCol >= rows[r].size()) continue;
                    auto it = t.find(rows[r][keyCol].value);
                    if (it == t.end() || it->second.empty()) continue;
                    const CsvField& f = rows[r][valCol];
                    bool escaped = f.value.find("\\ ") != std::string::npos;
                    std::string newVal = escaped ? escape_bslash_space(it->second) : it->second;
                    if (f.value == newVal) continue;
                    out += body.substr(prev, f.start - prev);
                    out += csv_encode(newVal, ',');
                    prev = f.end;
                    n++;
                }
            }
            out += body.substr(prev);  // disabled: template text, so ids still exist
            liveOut = (dataDir / u8path(s.file)).parent_path() / "Vietnamese.csv";
            write_file(liveOut, out);
            totalLines += (int)rows.size() - 1;
            totalTr += n;
            log("  " + s.label() + ": ghi " + std::to_string(n) + " dong");
        } catch (const std::exception& ex) {
            log("  ! LOI khi ghi " + s.file + ": " + ex.what());
        }
    }
    if (!liveOut.empty()) log("Da ghi " + std::to_string(totalTr) + "/" + std::to_string(totalLines) + " dong vao " + rel(liveOut));
}

// StreamingAssets/Localization/<Category>/EN_US.json (Orion Blue): one JSON per category per language,
// either an array of records ({"itemID":1,"itemName":"..."}) or a flat {key: text} object. The language
// list is hard-coded in the game, so there is no slot to add Vietnamese: the English file itself is
// overwritten, rebuilt from its .bak each time like the .assets files. Key = "<index>.<field>" or the
// object key; only string values are text (IDs are numbers).
static void json_loc_strings(Json& j, const std::function<void(const std::string&, Json&)>& fn) {
    if (j.is_object()) {
        for (auto& kv : j.members())
            if (kv.second.is_string()) fn(kv.first, kv.second);
    } else if (j.is_array()) {
        auto& items = j.items();
        for (size_t i = 0; i < items.size(); i++)
            if (items[i].is_object())
                for (auto& kv : items[i].members())
                    if (kv.second.is_string()) fn(std::to_string(i) + "." + kv.first, kv.second);
    }
}

void Project::scan_unity_jsonloc(std::vector<TextSource>& found, std::vector<Entry>& out, const LogFn& log) {
    std::error_code ec;
    fs::path locDir = dataDir / "StreamingAssets" / "Localization";
    if (!fs::is_directory(locDir, ec)) return;
    std::vector<fs::path> files;
    for (auto& d : fs::directory_iterator(locDir, ec)) {
        if (ec || !d.is_directory(ec)) continue;
        for (auto& e : fs::directory_iterator(d.path(), ec))
            if (!ec && e.is_regular_file(ec) && lower(pathstr(e.path().extension())) == ".json" &&
                is_english(pathstr(e.path().stem())))
                files.push_back(e.path());
    }
    std::sort(files.begin(), files.end());
    std::map<std::string, TextSource> prev;
    for (auto& s : sources) prev[source_key(s)] = s;
    for (auto& f : files) {
        bool hasBak = fs::exists(bak_of(f), ec);
        Json orig, cur;
        try {
            orig = Json::parse(strip_bom_json(read_text(hasBak ? bak_of(f) : f)));
            if (hasBak) cur = Json::parse(strip_bom_json(read_text(f)));
        } catch (const std::exception& ex) {
            log("    ! " + rel(f) + ": " + ex.what());
            continue;
        }
        std::unordered_map<std::string, std::string> liveText;
        json_loc_strings(cur, [&](const std::string& k, Json& v) { liveText[k] = v.str(); });
        TextSource s;
        s.file = rel(f);
        s.kind = "unityjsonloc";
        s.asset = pathstr(f.parent_path().filename());
        auto p = prev.find(source_key(s));
        if (p != prev.end()) s.enabled = p->second.enabled;
        std::vector<Entry> es;
        json_loc_strings(orig, [&](const std::string& k, Json& v) {
            if (v.str().empty()) return;
            Entry e;
            e.id = source_key(s) + "|" + k;
            e.src = (int)found.size();
            e.key = k;
            e.en = v.str();
            auto lv = liveText.find(k);
            if (lv != liveText.end() && lv->second != e.en) e.vi = lv->second;  // already translated in game
            es.push_back(std::move(e));
        });
        if (es.empty()) continue;
        s.count = (int)es.size();
        found.push_back(s);
        if (!s.enabled) {
            log("    - " + s.label() + " (tat - bat trong danh sach nguon neu can)");
            continue;
        }
        for (auto& e : es) out.push_back(std::move(e));
        log("    + " + s.label() + " - " + std::to_string(s.count) + " dong");
    }
}

void Project::inject_unity_jsonloc(const LogFn& log) {
    std::map<int, std::map<std::string, std::string>> tr;
    {
        std::lock_guard<std::mutex> lk(mu);
        for (auto& e : entries)
            if (e.src >= 0 && !e.vi.empty() && (size_t)e.src < sources.size() && sources[e.src].kind == "unityjsonloc")
                tr[e.src][e.key] = e.vi;
    }
    for (size_t i = 0; i < sources.size(); i++) {
        const TextSource& s = sources[i];
        if (s.kind != "unityjsonloc" || !s.enabled) continue;
        fs::path live = dataDir / u8path(s.file);
        try {
            std::error_code ec;
            if (!fs::exists(bak_of(live), ec)) fs::copy_file(live, bak_of(live));
            Json j = Json::parse(strip_bom_json(read_text(bak_of(live))));
            auto& t = tr[(int)i];
            int n = 0;
            json_loc_strings(j, [&](const std::string& k, Json& v) {
                auto it = t.find(k);
                if (it != t.end()) { v = Json(it->second); n++; }
            });
            write_file(live, j.dump(2));
            log("  " + s.label() + ": ghi " + std::to_string(n) + " dong");
        } catch (const std::exception& ex) {
            log("  ! LOI khi ghi " + s.file + ": " + ex.what());
        }
    }
}

// ------------------------------------------------------------------ Unreal Engine (unreal.cpp)
// Finds every localization target's source-culture .locres inside the game's own (never touched) pak -
// repak + UnrealLocres do the actual pak/locres reading. One TextSource per target. No "live" file to
// diff against, like unityloc/unitytr/unitycsv above: the translation state lives entirely in
// entries[].vi, and inject_unreal always regenerates the vi .locres fresh from the source CSV + that
// state rather than comparing against anything on disk (there's nothing to compare against - the
// original pak never gets a "vi" culture, only our own small supplementary pak does).
void Project::scan_unreal(std::vector<TextSource>& found, std::vector<Entry>& out, const LogFn& log) {
    UnrealTools tools = find_unreal_tools();
    std::map<std::string, TextSource> prev;
    for (auto& s : sources) prev[source_key(s)] = s;
    auto add_source = [&](TextSource s, const std::vector<std::pair<std::string, std::string>>& rows) {
        auto p = prev.find(source_key(s));
        if (p != prev.end()) s.enabled = p->second.enabled;
        int idx = (int)found.size();
        found.push_back(s);
        if (!s.enabled) {
            log("    - " + s.label() + " (tat - bat trong danh sach nguon neu can)");
            return;
        }
        for (auto& [key, en] : rows) {
            Entry e;
            e.id = source_key(s) + "|" + key;
            e.src = idx;
            e.key = key;
            e.en = en;
            out.push_back(std::move(e));
        }
        log("    + " + s.label() + " - " + std::to_string(rows.size()) + " dong");
    };
    scan_unreal_locres(tools, add_source, log);

    // IoStore text assets (see kUnrealTextMod in unreal.h).
    if (tools.retoc.empty()) {
        log("(Khong thay retoc.exe trong tools/ - bo qua chu trong .utoc/.ucas)");
        return;
    }
    fs::path zenSrc = unreal_scratch() / "zen_src", legacy = unreal_scratch() / "zen_legacy";
    if (!unreal_link_original_containers(unrealPak.parent_path(), zenSrc, log)) return;  // no IoStore
    log("retoc to-legacy *LocalizeTextData* ...");
    // shortcut: only the LocalizeSystem plugin's asset naming is searched; extracting all assets takes
    // minutes and >1 GB. Add other name filters when another IoStore game needs them.
    if (!unreal_zen_to_legacy(tools, zenSrc, "LocalizeTextData", legacy, log)) return;
    std::error_code ec;
    std::vector<fs::path> files;
    for (auto it = fs::recursive_directory_iterator(legacy, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (it->is_regular_file() && it->path().extension() == ".uexp") files.push_back(it->path());
    std::sort(files.begin(), files.end());
    for (auto& f : files) {
        LocalizeTextData d;
        if (!ltd_parse(read_file(f), d)) continue;
        int en = -1;
        for (size_t i = 0; i < d.langs.size() && en < 0; i++)
            if (is_english(d.langs[i])) en = (int)i;
        if (en < 0) continue;
        TextSource s;
        s.file = pathstr(fs::relative(f, legacy, ec).generic_string());
        s.kind = "unrealltd";
        s.asset = pathstr(f.stem());
        s.options = d.langs;
        s.chosen = {d.langs[en]};
        std::vector<std::pair<std::string, std::string>> rows;
        for (auto& [key, texts] : d.rows)
            if ((size_t)en < texts.size() && !texts[en].empty()) rows.push_back({key, texts[en]});
        s.count = (int)rows.size();
        add_source(s, rows);
    }
}

void Project::scan_unreal_locres(const UnrealTools& tools,
                                 const std::function<void(TextSource, const std::vector<std::pair<std::string, std::string>>&)>& add_source,
                                 const LogFn& log) {
    if (!tools.ok()) {
        log("Khong thay repak.exe / UnrealLocres.exe trong thu muc tools/ canh unitytl.");
        return;
    }
    log("repak list " + pathstr(unrealPak.filename()) + " ...");
    auto list = unreal_pak_list(tools, unrealPak, log);
    if (list.empty()) return;
    auto targets = unreal_find_targets(list);
    if (targets.empty()) {
        log("Khong thay .locres nao trong pak.");
        return;
    }
    fs::path extractDir = unreal_scratch() / "extract";
    for (auto& t : targets) {
        log("  " + t.name + " (" + t.sourceCulture + ") ...");
        auto rows = unreal_export_csv(tools, unrealPak, t.locresPak, extractDir, log);
        if (rows.empty()) continue;
        TextSource s;
        s.file = t.locresPak;
        s.kind = "unreallocres";
        s.asset = t.name;
        s.chosen = {t.sourceCulture};
        s.count = (int)rows.size();
        std::vector<std::pair<std::string, std::string>> kv;
        for (auto& r : rows) kv.push_back({r.key, r.source});
        add_source(s, kv);
    }
}

void Project::inject_unreal(const LogFn& log) {
    bool locres = false, ltd = false;
    for (auto& s : sources) {
        locres |= s.kind == "unreallocres" && s.enabled;
        ltd |= s.kind == "unrealltd" && s.enabled;
    }
    if (!locres && !ltd) log("Khong co nguon Unreal nao de ghi (chua quet, hoac tat ca da bi tat).");
    if (locres) inject_unreal_locres(log);
    if (ltd) inject_unreal_ltd(log);
}

// Rebuilds every enabled LocalizeTextData asset from freshly extracted originals (never from our own mod)
// with the translated text in its English column, then packs them all into kUnrealTextMod.
void Project::inject_unreal_ltd(const LogFn& log) {
    UnrealTools tools = find_unreal_tools();
    if (tools.retoc.empty()) {
        log("  ! Khong thay retoc.exe trong tools/ - khong ghi duoc chu trong .utoc.");
        return;
    }
    std::string version = unreal_engine_version(unrealPak.parent_path().parent_path().parent_path());
    if (version.empty()) {
        log("  ! Khong doc duoc phien ban Unreal tu file *-Shipping.exe.");
        return;
    }
    fs::path zenSrc = unreal_scratch() / "zen_src", legacy = unreal_scratch() / "zen_legacy";
    fs::path input = unreal_scratch() / "zen_build";
    std::error_code ec;
    fs::remove_all(input, ec);
    if (!unreal_link_original_containers(unrealPak.parent_path(), zenSrc, log) ||
        !unreal_zen_to_legacy(tools, zenSrc, "LocalizeTextData", legacy, log))
        return;

    int files = 0;
    for (size_t i = 0; i < sources.size(); i++) {
        const TextSource& s = sources[i];
        if (s.kind != "unrealltd" || !s.enabled || s.chosen.empty()) continue;
        std::map<std::string, std::string> tr;
        {
            std::lock_guard<std::mutex> lk(mu);
            for (auto& e : entries)
                if (e.src == (int)i && !e.vi.empty()) tr[e.key] = e.vi;
        }
        fs::path uexp = legacy / u8path(s.file), uasset = uexp;
        uasset.replace_extension(".uasset");
        try {
            Bytes b = read_file(uexp);
            LocalizeTextData d;
            if (!ltd_parse(b, d)) {
                log("  ! " + s.file + ": khong dung dinh dang LocalizeTextData - bo qua");
                continue;
            }
            auto col = std::find(d.langs.begin(), d.langs.end(), s.chosen[0]);
            if (col == d.langs.end()) {
                log("  ! " + s.file + ": khong con cot " + s.chosen[0]);
                continue;
            }
            size_t c = (size_t)(col - d.langs.begin());
            int n = 0;
            for (auto& [key, texts] : d.rows) {
                auto it = tr.find(key);
                if (it == tr.end() || c >= texts.size()) continue;
                texts[c] = it->second;
                n++;
            }
            if (n == 0) continue;
            Bytes nb = ltd_build(d);
            Bytes a = read_file(uasset);
            if (!ltd_fix_header(a, b.size(), nb.size())) {
                log("  ! " + s.file + ": khong sua duoc header .uasset - bo qua");
                continue;
            }
            fs::path out = input / u8path(s.file);
            fs::create_directories(out.parent_path(), ec);
            write_file(out, nb);
            fs::path outA = out;
            write_file(outA.replace_extension(".uasset"), a);
            files++;
            log("  " + s.label() + ": ghi " + std::to_string(n) + "/" + std::to_string(d.rows.size()) + " dong");
        } catch (const std::exception& ex) {
            log("  ! LOI khi ghi " + s.file + ": " + ex.what());
        }
    }

    fs::path paks = unrealPak.parent_path();
    for (const char* ext : {".utoc", ".ucas", ".pak"}) {
        fs::path p = paks / (std::string(kUnrealTextMod) + ext);
        if (fs::exists(p, ec) && !fs::remove(p, ec)) {
            log("  ! khong xoa duoc " + pathstr(p) + " (game dang mo?) - dong game roi 'GHI VAO GAME' lai.");
            return;
        }
    }
    if (files == 0) {
        log("  Chua co dong LocalizeTextData nao da dich - khong tao " + std::string(kUnrealTextMod) + ".");
        return;
    }
    if (unreal_legacy_to_zen(tools, input, paks / (std::string(kUnrealTextMod) + ".utoc"), version, log))
        log("Da ghi " + std::string(kUnrealTextMod) + ".utoc/.ucas/.pak (" + version + ", " + std::to_string(files) +
            " file). Mo game, chon ngon ngu English.");
}

void Project::inject_unreal_locres(const LogFn& log) {
    UnrealTools tools = find_unreal_tools();
    if (!tools.ok()) {
        log("Khong thay repak.exe / UnrealLocres.exe trong thu muc tools/ canh unitytl.");
        return;
    }
    fs::path extractDir = unreal_scratch() / "extract";
    fs::path buildDir = unreal_scratch() / "build";
    std::error_code ec;
    fs::remove_all(buildDir, ec);
    fs::path inputDir = buildDir / "input";
    std::set<std::string> locmetaDone;

    for (size_t i = 0; i < sources.size(); i++) {
        TextSource& s = sources[i];
        if (s.kind != "unreallocres" || !s.enabled) continue;
        std::string target = s.asset;
        std::string srcCulture = s.chosen.empty() ? "en" : s.chosen[0];
        std::string suffix = "/" + srcCulture + "/" + target + ".locres";
        if (!ends_with(s.file, suffix)) {
            log("  ! duong dan khong dung dang mong doi: " + s.file);
            continue;
        }
        std::string prefixWithTarget = s.file.substr(0, s.file.size() - suffix.size());

        auto enRows = unreal_export_csv(tools, unrealPak, s.file, extractDir, log);  // always fresh
        if (enRows.empty()) {
            log("  ! khong doc lai duoc " + s.file);
            continue;
        }
        std::map<std::string, std::string> tr;
        {
            std::lock_guard<std::mutex> lk(mu);
            for (auto& e : entries)
                if (e.src == (int)i && !e.vi.empty()) tr[e.key] = e.vi;
        }
        std::vector<UnrealRow> rows;
        rows.reserve(enRows.size());
        int nTr = 0;
        for (auto& r : enRows) {
            UnrealRow row = r;
            auto it = tr.find(r.key);
            if (it != tr.end()) {
                row.target = it->second;
                nTr++;
            }
            rows.push_back(std::move(row));
        }

        fs::path localSrc = extractDir / u8path(s.file);
        fs::path outLocres = buildDir / "out" / u8path(target) / "Game_vi.locres";
        if (!unreal_import_csv(tools, localSrc, rows, outLocres, log)) continue;
        fs::path dest = inputDir / u8path(prefixWithTarget + "/vi/" + target + ".locres");
        fs::create_directories(dest.parent_path(), ec);
        write_file(dest, read_file(outLocres));
        log("  " + s.label() + ": ghi " + std::to_string(nTr) + "/" + std::to_string(rows.size()) + " dong");

        if (!locmetaDone.count(prefixWithTarget)) {
            locmetaDone.insert(prefixWithTarget);
            std::string locmetaRel = prefixWithTarget + "/" + target + ".locmeta";
            if (unreal_unpack_file(tools, unrealPak, locmetaRel, extractDir, log)) {
                try {
                    Bytes patched = unreal_patch_locmeta(read_file(extractDir / u8path(locmetaRel)));
                    fs::path locmetaDest = inputDir / u8path(locmetaRel);
                    fs::create_directories(locmetaDest.parent_path(), ec);
                    write_file(locmetaDest, patched);
                } catch (const std::exception& ex) {
                    log("  ! khong doc duoc " + locmetaRel + ": " + ex.what());
                }
            }
        }
    }

    // Vietnamese glyphs for every loose .ufont the pak holds (patched once, reused by every target).
    auto list = unreal_pak_list(tools, unrealPak, log);
    fs::path fontOut = inputDir;
    unreal_patch_fonts(tools, unrealPak, list, extractDir, fontOut, log);

    fs::path outPak = unrealPak.parent_path() / "zzz_vi_P.pak";
    std::error_code ec2;
    if (fs::exists(outPak, ec2)) {
        fs::remove(outPak, ec2);
        if (ec2) {
            log("  ! khong xoa duoc " + pathstr(outPak) + " (game dang mo?) - dong game roi 'GHI VAO GAME' lai.");
            return;
        }
    }
    if (!fs::exists(inputDir, ec)) {
        log("  Khong co gi de dong goi.");
        return;
    }
    if (unreal_pack(tools, inputDir, outPak, log))
        log("Da ghi " + pathstr(outPak) + ". Bam 'Ep Culture=vi' (o ben duoi) truoc khi mo game lan dau.");
    else
        log("  ! repak pack that bai.");
}

bool Project::unreal_force_culture(const LogFn& log) { return ::unreal_force_culture(unrealProjectName, log); }
bool Project::unreal_culture_forced() const { return ::unreal_culture_forced(unrealProjectName); }

// ------------------------------------------------------------------ persistence
void Project::save() const {
    Json j = Json::object();
    j["app"] = Json("unitytl");
    j["version"] = Json(1);
    Json src = Json::array();
    Json ents = Json::array();
    Json sizes = Json::object();
    {
        std::lock_guard<std::mutex> lk(mu);
        for (auto& s : sources) src.push(source_to_json(s));
        for (auto& e : entries) {
            Json x = Json::object();
            x["id"] = Json(e.id);
            x["en"] = Json(e.en);
            x["vi"] = Json(e.vi);
            ents.push(std::move(x));
        }
        for (auto& kv : catalogSizes) sizes[kv.first] = Json((int64_t)kv.second);
    }
    j["sources"] = src;
    j["catalogSizes"] = sizes;
    if (gm) {
        j["gmFont"] = Json(gmFont);
        j["gmPixelFont"] = Json(gmPixelFont);
        j["gmFold3"] = Json(gmFold3);
    }
    j["entries"] = ents;
    write_file(work_file(), j.dump(1));
}

void Project::load() {
    std::error_code ec;
    if (!fs::exists(work_file(), ec)) return;
    Json j = Json::parse(read_text(work_file()));
    std::lock_guard<std::mutex> lk(mu);
    sources.clear();
    entries.clear();
    std::map<std::string, int> idx;
    for (auto& s : j.at("sources").items()) {
        sources.push_back(source_from_json(s));
        idx[source_key(sources.back())] = (int)sources.size() - 1;
    }
    if (auto f = j.find("gmFont")) gmFont = f->str();
    if (auto f = j.find("gmPixelFont")) gmPixelFont = f->str();
    if (auto f = j.find("gmFold3")) gmFold3 = f->boolean();
    if (auto cs = j.find("catalogSizes"))
        for (auto& kv : cs->members()) catalogSizes[kv.first] = (uint64_t)kv.second.int64();
    for (auto& x : j.at("entries").items()) {
        Entry e;
        e.id = x.get_str("id");
        e.en = x.get_str("en");
        e.vi = x.get_str("vi");
        size_t p = e.id.rfind('|');
        // id = file|node|pathId|key ; key itself may contain '|' so match the source prefix instead
        for (auto& [k, i] : idx)
            if (e.id.compare(0, k.size() + 1, k + "|") == 0) {
                e.src = i;
                e.key = e.id.substr(k.size() + 1);
                break;
            }
        (void)p;
        entries.push_back(std::move(e));
    }
}

int Project::translated_count() const {
    std::lock_guard<std::mutex> lk(mu);
    int n = 0;
    for (auto& e : entries) n += !e.vi.empty();
    return n;
}

// ------------------------------------------------------------------ translate
// Local engine without context mode: lines don't depend on each other, so kLocalWorkers requests run at
// once. llama-server is started with the same number of slots (-np), which batches them on the GPU -
// several times the throughput of one-at-a-time for almost no extra latency per line. Context mode
// stays sequential (each line needs the previous translations). A server started outside the app with
// one slot still works, the requests just queue.
// Claude Code runs the same number of `claude -p` processes, each with a batch of lines.
const int kLocalWorkers = 4;
// a claude process takes seconds to start and answer: many lines per call, small enough for one reply
const size_t kClaudeLines = 40, kClaudeBytes = 8000;

// Each distinct source line is translated once and copied to every entry with that text.
static int translate_parallel(Project& p, const std::vector<size_t>& todo,
                              const std::unordered_map<std::string, std::string>& cache, std::atomic<bool>& stop,
                              std::atomic<int>& done, const LogFn& log, const EngineConfig& engine) {
    std::vector<std::string> uniq;
    std::unordered_map<std::string, std::vector<size_t>> who;
    {
        std::lock_guard<std::mutex> lk(p.mu);
        for (size_t i : todo) {
            const std::string& en = p.entries[i].en;
            auto c = cache.find(en);
            if (c != cache.end()) {
                p.entries[i].vi = c->second == en ? "" : c->second;
                done++;
                continue;
            }
            auto& v = who[en];
            if (v.empty()) uniq.push_back(en);
            v.push_back(i);
        }
    }
    log("Dich song song " + std::to_string(kLocalWorkers) + " luong (" + std::to_string(uniq.size()) +
        " cau khac nhau).");
    std::atomic<size_t> next{0};
    std::atomic<int> failed{0};
    std::mutex saveMu;
    auto lastSave = std::chrono::steady_clock::now();
    auto finish = [&](const std::string& en, const std::optional<std::string>& vi, const std::string& error) {
        const std::vector<size_t>& idx = who.find(en)->second;  // read-only after setup
        if (!vi) {
            failed++;
            log("  ! khong dich duoc (" + error + "): " + en.substr(0, 60));
        } else {
            std::lock_guard<std::mutex> lk(p.mu);
            for (size_t i : idx) p.entries[i].vi = *vi == en ? "" : *vi;
        }
        done += (int)idx.size();
        std::unique_lock<std::mutex> sl(saveMu, std::try_to_lock);
        if (sl && std::chrono::steady_clock::now() - lastSave > std::chrono::seconds(10)) {
            p.save();
            lastSave = std::chrono::steady_clock::now();
        }
    };
    std::mutex batchMu;
    auto next_batch = [&] {
        std::lock_guard<std::mutex> lk(batchMu);
        std::vector<std::string> b;
        for (size_t bytes = 0; next < uniq.size() && b.size() < kClaudeLines; next++) {
            bytes += uniq[next].size();
            if (!b.empty() && bytes > kClaudeBytes) break;
            b.push_back(uniq[next]);
        }
        return b;
    };
    auto claude_worker = [&] {
        for (std::vector<std::string> batch; !stop && !(batch = next_batch()).empty();) {
            std::vector<std::string> miss;
            auto run = [&](const std::vector<std::string>& lines, bool last) {
                auto vi = claude_translate(lines, p.glossary, p.name(), stop);
                for (size_t i = 0; i < lines.size(); i++) {
                    if (!vi[i].empty()) finish(lines[i], vi[i], "");
                    else if (stop) continue;  // killed half-way, not a failure
                    else if (last) finish(lines[i], std::nullopt, "Claude bo sot dong hoac lam mat tag/bien {0}");
                    else miss.push_back(lines[i]);
                }
            };
            run(batch, false);
            // once more in small groups, so one bad line can't take the whole batch down
            for (size_t i = 0; i < miss.size() && !stop; i += 10)
                run({miss.begin() + i, miss.begin() + std::min(i + 10, miss.size())}, true);
        }
    };
    auto worker = [&] {
        try {
            if (engine.kind == EngineConfig::Claude) return claude_worker();
            Translator tr(p.glossary, engine);
            for (size_t k; !stop && (k = next++) < uniq.size();) {
                std::optional<std::string> vi = tr.translate(uniq[k]);
                finish(uniq[k], vi, tr.last_error());
            }
        } catch (const std::exception& e) {
            if (!stop.exchange(true)) log(std::string("LOI luong dich: ") + e.what());  // once, not per worker
        }
    };
    std::vector<std::thread> ts;
    for (int w = 0; w < kLocalWorkers; w++) ts.emplace_back(worker);
    for (auto& t : ts) t.join();
    return failed;
}

void Project::translate(bool all, std::atomic<bool>& stop, std::atomic<int>& done, std::atomic<int>& total,
                        const LogFn& log, EngineConfig engine) {
    if (engine.kind == EngineConfig::Local && !local_server_ready(engine.port)) {
        log("Model local chua chay (khong ket noi duoc 127.0.0.1:" + std::to_string(engine.port) +
            "). Bat model truoc roi dich lai.");
        return;
    }
    Translator tr(glossary, engine);
    std::vector<size_t> todo;
    std::unordered_map<std::string, std::string> cache;
    {
        std::lock_guard<std::mutex> lk(mu);
        for (size_t i = 0; i < entries.size(); i++) {
            bool srcOn = entries[i].src < 0 || sources[entries[i].src].enabled;
            if (!srcOn) continue;
            if (all || entries[i].vi.empty()) todo.push_back(i);
            else cache.emplace(entries[i].en, entries[i].vi);
        }
    }
    total = (int)todo.size();
    done = 0;
    int failed = 0;
    auto lastSave = std::chrono::steady_clock::now();
    // rolling window of recent (source, translation) pairs for context mode (local engine)
    bool useCtx = engine.kind == EngineConfig::Local && engine.context;
    std::vector<std::pair<std::string, std::string>> ctx;
    if (engine.kind == EngineConfig::Claude || (engine.kind == EngineConfig::Local && !useCtx))
        failed = translate_parallel(*this, todo, cache, stop, done, log, engine);
    else
    for (size_t i : todo) {
        if (stop) break;
        std::string en;
        {
            std::lock_guard<std::mutex> lk(mu);
            en = entries[i].en;
        }
        std::optional<std::string> vi;
        auto c = cache.find(en);
        if (c != cache.end()) vi = c->second;
        else {
            if (useCtx) tr.set_context(ctx);
            vi = tr.translate(en);
            if (engine.kind == EngineConfig::Google)  // be gentle with the free endpoint
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
            if (vi) cache[en] = *vi;
        }
        if (useCtx && vi && !vi->empty() && *vi != en) {  // keep the last 3 real lines as context
            ctx.emplace_back(en, *vi);
            if (ctx.size() > 3) ctx.erase(ctx.begin());
        }
        if (!vi) {
            failed++;
            log("  ! khong dich duoc (" + tr.last_error() + "): " + en.substr(0, 60));
        } else {
            std::lock_guard<std::mutex> lk(mu);
            entries[i].vi = *vi == en ? "" : *vi;
        }
        done++;
        if (std::chrono::steady_clock::now() - lastSave > std::chrono::seconds(10)) {
            save();
            lastSave = std::chrono::steady_clock::now();
        }
    }
    save();
    log(std::string(stop ? "Da dung. " : "Dich xong. ") + std::to_string(done) + "/" + std::to_string(total.load()) +
        " dong, loi " + std::to_string(failed) + ".");
}

void Project::translate_rows(const std::vector<int>& indices, std::atomic<bool>& stop, std::atomic<int>& done,
                             std::atomic<int>& total, const LogFn& log, EngineConfig engine) {
    if (engine.kind == EngineConfig::Local && !local_server_ready(engine.port)) {
        log("Model local chua chay (khong ket noi duoc 127.0.0.1:" + std::to_string(engine.port) +
            "). Bat model truoc roi dich lai.");
        return;
    }
    Translator tr(glossary, engine);
    std::vector<size_t> todo;
    std::unordered_map<std::string, std::string> cache;
    {
        std::lock_guard<std::mutex> lk(mu);
        std::unordered_set<int> wanted(indices.begin(), indices.end());
        for (size_t i = 0; i < entries.size(); i++) {
            bool srcOn = entries[i].src < 0 || sources[entries[i].src].enabled;
            // a translation that lost/broke tags is re-translated like an empty one ("Dịch lại các dòng
            // lỗi tag" button / "Lỗi tag" filter + "Dịch các dòng đang lọc")
            bool redo = entries[i].vi.empty() || !translation_ok(entries[i].en, entries[i].vi);
            if (wanted.count((int)i) && srcOn && redo) todo.push_back(i);
            else if (!redo) cache.emplace(entries[i].en, entries[i].vi);
        }
    }
    total = (int)todo.size();
    done = 0;
    int failed = 0;
    if (engine.kind == EngineConfig::Claude || (engine.kind == EngineConfig::Local && !engine.context))
        failed = translate_parallel(*this, todo, cache, stop, done, log, engine);
    else
    for (size_t i : todo) {
        if (stop) break;
        std::string en;
        {
            std::lock_guard<std::mutex> lk(mu);
            en = entries[i].en;
        }
        std::optional<std::string> vi;
        auto c = cache.find(en);
        if (c != cache.end()) vi = c->second;
        else {
            vi = tr.translate(en);
            if (engine.kind == EngineConfig::Google)  // be gentle with the free endpoint
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
            if (vi) cache[en] = *vi;
        }
        if (!vi) {
            failed++;
            log("  ! khong dich duoc (" + tr.last_error() + "): " + en.substr(0, 60));
        } else {
            std::lock_guard<std::mutex> lk(mu);
            entries[i].vi = *vi == en ? "" : *vi;
        }
        done++;
    }
    // rows still without their {i}..{/i} (re-translation failed too, old text kept): empty pairs at the end
    int filled = 0;
    {
        std::lock_guard<std::mutex> lk(mu);
        for (size_t i : todo) {
            std::string v = append_lost_style(entries[i].en, entries[i].vi);
            if (v != entries[i].vi) { entries[i].vi = v; filled++; }
        }
    }
    if (filled) log("Them tag rong vao cuoi " + std::to_string(filled) + " dong khong cuu duoc in nghieng.");
    save();
    log(std::string(stop ? "Da dung. " : "Dich xong. ") + std::to_string(done) + "/" + std::to_string(total.load()) +
        " dong, loi " + std::to_string(failed) + ".");
}

// ------------------------------------------------------------------ inject / restore
void Project::inject(const LogFn& log) {
    if (gm) return inject_gm(log);
    if (godot) return inject_godot(log);
    if (renpy) return inject_renpy(log);
    if (unreal) return inject_unreal(log);
    if (pz) return inject_pz(log);
    inject_unity_loc(log);
    inject_unity_tr(log);
    inject_unity_csv(log);
    inject_unity_jsonloc(log);
    std::map<std::string, std::vector<int>> byFile;
    std::map<std::string, std::map<std::string, std::string>> trBySource;
    {
        std::lock_guard<std::mutex> lk(mu);
        for (size_t i = 0; i < sources.size(); i++)
            if (sources[i].enabled && sources[i].kind != "unityloc" && sources[i].kind != "unitytr" &&
                sources[i].kind != "unitycsv" && sources[i].kind != "unityjsonloc")
                byFile[sources[i].file].push_back((int)i);
        for (auto& e : entries)
            if (e.src >= 0 && !e.vi.empty()) trBySource[source_key(sources[e.src])][e.key] = e.vi;
    }
    std::error_code ec;
    fs::path catalog = dataDir / "StreamingAssets" / "aa" / "catalog.bin";
    fs::path catalogJson = dataDir / "StreamingAssets" / "aa" / "catalog.json";
    bool useCatalogJson = !fs::exists(catalog, ec) && fs::exists(catalogJson, ec);
    for (auto& [file, idxs] : byFile) {
        fs::path live = dataDir / u8path(file);
        try {
            if (!fs::exists(bak_of(live), ec)) fs::copy_file(live, bak_of(live));
            Container c = Container::load(bak_of(live));
            for (int i : idxs) {
                const TextSource& s = sources[i];
                SerializedFile* sf = c.get(s.node);
                if (!sf) throw ParseError("khong thay " + s.node);
                int n = apply_source(*sf, s, trBySource[source_key(s)]);
                log("  " + s.label() + ": ghi " + std::to_string(n) + " dong");
            }
            Bytes out = c.save();
            uint64_t prevLive = fs::file_size(live, ec);
            write_file(live, out);
            if (c.isBundle && file.find("aa") != std::string::npos && (fs::exists(catalog, ec) || useCatalogJson)) {
                std::vector<uint64_t> sizes;
                if (catalogSizes.count(file)) sizes.push_back(catalogSizes[file]);
                sizes.push_back(prevLive);
                sizes.push_back(fs::file_size(bak_of(live), ec));
                const char* label = useCatalogJson ? "catalog.json" : "catalog.bin";
                CatalogPatch r = useCatalogJson ? patch_catalog_json(catalogJson, sizes, out.size())
                                                 : patch_catalog(catalog, pathstr(live.filename()), sizes, out.size());
                if (r.ok) {
                    catalogSizes[file] = out.size();
                    log(std::string("  ") + label + ": tat kiem tra CRC cho " + pathstr(live.filename()));
                } else
                    log(std::string("  ! ") + label + ": " + r.error + " -> game co the bao loi CRC / man hinh den");
            }
        } catch (const std::exception& ex) {
            log("  ! LOI khi ghi " + file + ": " + ex.what() + " (file game khong bi thay doi)");
        }
    }
    inject_unity_fonts(log);
    save();
    log("Ghi vao game xong. Mo game de kiem tra; neu loi bam 'Xem Player.log'.");
}

// Static TMP SDF fonts missing Vietnamese letters (unity_font.cpp): only worth the (large, uncompressed-
// bundle) cost when some translated line is actually about to show Vietnamese text. Runs over every
// candidate bundle/.assets file, same list the text scan uses; files a font asset isn't found in are
// left completely untouched (no decompress-recompress bloat).
void Project::inject_unity_fonts(const LogFn& log) {
    bool wide = false;
    {
        std::lock_guard<std::mutex> lk(mu);
        for (auto& e : entries) {
            if (e.vi.empty()) continue;
            if (std::any_of(e.vi.begin(), e.vi.end(), [](char c) { return (unsigned char)c >= 0x80; })) {
                wide = true;
                break;
            }
        }
    }
    if (!wide) return;
    std::error_code ec;
    fs::path catalog = dataDir / "StreamingAssets" / "aa" / "catalog.bin";
    fs::path catalogJson = dataDir / "StreamingAssets" / "aa" / "catalog.json";
    bool useCatalogJson = !fs::exists(catalog, ec) && fs::exists(catalogJson, ec);
    int totalFonts = 0;
    for (auto& live : candidate_files()) {
        try {
            if (!fs::exists(bak_of(live), ec)) fs::copy_file(live, bak_of(live));
            Container c = Container::load(live);
            bool changed = false;
            for (auto& [node, sf] : c.files) {
                int n = tmp_patch_vietnamese(sf, c.bundle, log) + unity_ttf_patch_vietnamese(sf, log);
                if (n > 0) {
                    changed = true;
                    totalFonts += n;
                }
            }
            if (!changed) continue;
            Bytes out = c.save();
            uint64_t prevLive = fs::file_size(live, ec);
            write_file(live, out);
            std::string relFile = rel(live);
            if (c.isBundle && relFile.find("aa") != std::string::npos && (fs::exists(catalog, ec) || useCatalogJson)) {
                std::vector<uint64_t> sizes;
                if (catalogSizes.count(relFile)) sizes.push_back(catalogSizes[relFile]);
                sizes.push_back(prevLive);
                sizes.push_back(fs::file_size(bak_of(live), ec));
                const char* label = useCatalogJson ? "catalog.json" : "catalog.bin";
                CatalogPatch r = useCatalogJson ? patch_catalog_json(catalogJson, sizes, out.size())
                                                 : patch_catalog(catalog, pathstr(live.filename()), sizes, out.size());
                if (r.ok) {
                    catalogSizes[relFile] = out.size();
                    log(std::string("  ") + label + ": tat kiem tra CRC cho " + pathstr(live.filename()));
                } else
                    log(std::string("  ! ") + label + ": " + r.error + " -> game co the bao loi CRC / man hinh den");
            }
        } catch (const std::exception& ex) {
            log("  ! LOI font trong " + rel(live) + ": " + ex.what());
        }
    }
    if (totalFonts > 0) log("Da them chu tieng Viet vao " + std::to_string(totalFonts) + " font.");
}

void Project::inject_gm(const LogFn& log) {
    std::u32string used;
    std::error_code ec;
    bool hasStrg = false;
    std::map<uint32_t, std::string> strg;
    for (size_t i = 0; i < sources.size(); i++) {
        const TextSource& s = sources[i];
        if (!s.enabled || (s.kind != "gmini" && s.kind != "gmjson" && s.kind != "gmcsv" && s.kind != "gmstrg")) continue;
        std::map<std::string, std::string> tr;
        {
            std::lock_guard<std::mutex> lk(mu);
            for (auto& e : entries)
                if (e.src == (int)i && !e.vi.empty()) {
                    tr[e.key] = gmFold3 ? gm_fold_3byte(e.vi) : e.vi;
                    used += utf8_to_u32(tr[e.key]);
                }
        }
        if (s.kind == "gmstrg") {  // written below with the fonts, in the same data.win
            hasStrg = true;
            for (auto& kv : tr) strg[(uint32_t)std::stoul(kv.first)] = kv.second;
            continue;
        }
        fs::path live = root / u8path(s.file);
        try {
            if (!fs::exists(bak_of(live), ec)) fs::copy_file(live, bak_of(live));
            int n = 0;
            std::string orig = read_text(bak_of(live));
            std::string out = s.kind == "gmjson" ? gm_json_apply(orig, s.chosen.at(0), tr, n)
                             : s.kind == "gmcsv"  ? gm_csv_apply(orig, s.chosen.at(0), tr, n)
                                                 : gm_ini_apply(orig, s.chosen.at(0), tr, n);
            write_file(live, out);
            log("  " + s.label() + ": ghi " + std::to_string(n) + " dong");
            // Fields of Mistria: checksums.json records each data file's byte size ("localization": 4126486)
            fs::path sums = root / "checksums.json";
            std::string stem = pathstr(live.stem());
            if (fs::exists(sums, ec)) {
                if (!fs::exists(bak_of(sums), ec)) fs::copy_file(sums, bak_of(sums));
                std::string t = read_text(bak_of(sums));
                std::string old = "\"" + stem + "\": " + std::to_string(orig.size());
                size_t at = t.find(old);
                if (at != std::string::npos) {
                    t.replace(at, old.size(), "\"" + stem + "\": " + std::to_string(out.size()));
                    write_file(sums, t);
                    log("  checksums.json: " + stem + " = " + std::to_string(out.size()) + " byte");
                }
            }
        } catch (const std::exception& ex) {
            log("  ! LOI khi ghi " + s.file + ": " + ex.what());
        }
    }
    // fonts: only when the text uses letters beyond ASCII
    bool wide = std::any_of(used.begin(), used.end(), [](char32_t c) { return c > 0x7E; });
    fs::path win = root / "data.win";
    if (wide || hasStrg) {
        try {
            if (!fs::exists(bak_of(win), ec)) {
                log("  sao luu data.win -> data.win.bak ...");
                fs::copy_file(win, bak_of(win));
            }
            Bytes d = read_file(bak_of(win));
            bool changed = hasStrg;
            if (hasStrg)
                log("  data.win (chu trong code): ghi " + std::to_string(gm_strg_apply(d, strg)) + " dong");
            if (wide) {
                log("  ve font co dau tieng Viet (" + gmFont + ") vao data.win ...");
                if (gm_patch_fonts(d, used, gmFont, gmPixelFont, log, gmFold3)) {
                    changed = true;
                    log("  data.win: da thay font.");
                } else {
                    log("  data.win: font cua game da du chu, khong can thay.");
                }
            }
            if (changed) write_file(win, d);
        } catch (const std::exception& ex) {
            log("  ! LOI khi va font data.win: " + std::string(ex.what()) + " (data.win khong bi thay doi)");
        }
    }
    save();
    log("Ghi vao game xong. Mo game de kiem tra; neu game khong mo duoc bam 'Khoi phuc file goc'.");
}

// Fonts of the pack (imported .fontdata) whose TrueType file lacks Vietnamese letters get them added as
// composite glyphs (ttf.h). Slay the Spire 2: Kreon (body text) has none of U+1EA0-U+1EF9.
static void inject_godot_fonts(const Pck& pck, const fs::path& file, std::map<std::string, Bytes>& replace,
                               const LogFn& log) {
    for (auto& pf : pck.files) {
        if ((pf.flags & 3) || pf.path.size() < 9 || pf.path.compare(pf.path.size() - 9, 9, ".fontdata") != 0) continue;
        if (pf.size > 32ull * 1024 * 1024) continue;  // CJK fonts (+ their glyph cache): never Latin text fonts
        std::string name = pathstr(u8path(pf.path).filename());
        name = name.substr(0, name.rfind('-'));
        try {
            Bytes res = pck.read(file, pf), ttf;
            fontdata_ttf(res, ttf);
            int miss = ttf_missing_vietnamese(ttf);
            if (miss <= 0) continue;
            log("  font " + name + ": thieu " + std::to_string(miss) + " chu tieng Viet");
            if (ttf_add_vietnamese(ttf, log)) replace[pf.path] = fontdata_with_ttf(res, ttf);
        } catch (const std::exception& ex) {
            log("  ! font " + name + ": " + ex.what() + " (giu nguyen)");
        }
    }
}

// The replaced language's name in the game's language list -> "Tiếng Việt" (every other compiled script
// holding exactly that string; RIPE.ME: scripts/loc.gdc NAMES).
static void rename_gdc_language(const Pck& pck, const fs::path& file, const std::string& table,
                                std::map<std::string, Bytes>& replace, const LogFn& log) {
    std::string name = gdc_lang_name(gdc_table_lang(table));
    if (name.empty()) return;
    int hits = 0;
    for (auto& pf : pck.files) {
        if ((pf.flags & 3) || pf.path == table || u8path(pf.path).extension() != ".gdc") continue;
        try {
            int n = 0;
            Bytes g = gdc_rewrite(pck.read(file, pf), {}, {{name, kGdcVietnamese}}, n);
            if (!n) continue;
            replace[pf.path] = std::move(g);
            hits++;
            log("  " + pf.path + ": doi ten ngon ngu '" + name + "' -> '" + kGdcVietnamese + "'");
        } catch (const std::exception&) {
            // a script this reader doesn't handle (other constant types): it can't hold the name list
        }
    }
    if (!hits) log("  (khong thay ten '" + name + "' trong danh sach ngon ngu: trong game van chon '" + name + "')");
}

void Project::inject_godot(const LogFn& log) {
    std::map<std::string, std::vector<int>> byFile;
    std::map<int, std::map<std::string, std::string>> trBySource;
    {
        std::lock_guard<std::mutex> lk(mu);
        for (size_t i = 0; i < sources.size(); i++)
            if (sources[i].enabled && (sources[i].kind == "godotjson" || sources[i].kind == "godotgdc")) byFile[sources[i].file].push_back((int)i);
        for (auto& e : entries)
            if (e.src >= 0 && !e.vi.empty()) trBySource[e.src][e.key] = e.vi;
    }
    std::error_code ec;
    for (auto& [file, idxs] : byFile) {
        fs::path live = root / u8path(file);
        try {
            if (!fs::exists(bak_of(live), ec)) {
                log("  sao luu " + file + " -> " + file + ".bak ...");
                fs::copy_file(live, bak_of(live));
            }
            Pck pck = Pck::load(bak_of(live));
            std::map<std::string, Bytes> replace;
            for (int i : idxs) {
                const TextSource& s = sources[i];
                const PckFile* pf = pck.find(s.node);
                if (!pf) throw ParseError("khong thay " + s.node + " trong " + file + ".bak");
                Bytes b = pck.read(bak_of(live), *pf);
                int n = 0;
                if (s.kind == "godotgdc") {
                    Bytes g = gdc_rewrite(b, trBySource[i], {}, n);
                    if (n) replace[s.node] = std::move(g);
                    log("  " + s.label() + ": ghi " + std::to_string(n) + " dong");
                    if (n) rename_gdc_language(pck, bak_of(live), s.node, replace, log);
                    continue;
                }
                std::string text = json_flat_apply(std::string(b.begin(), b.end()), trBySource[i], n);
                if (n) replace[s.node] = Bytes(text.begin(), text.end());
                log("  " + s.label() + ": ghi " + std::to_string(n) + " dong");
            }
            bool wide = false;
            for (int i : idxs)
                for (auto& [k, v] : trBySource[i])
                    wide = wide || std::any_of(v.begin(), v.end(), [](char c) { return (unsigned char)c >= 0x80; });
            if (wide) inject_godot_fonts(pck, bak_of(live), replace, log);
            log("  ghi " + file + " (chep tu .bak, thay " + std::to_string(replace.size()) + " file) ...");
            pck_write(bak_of(live), pck, replace, live);
        } catch (const std::exception& ex) {
            log("  ! LOI khi ghi " + file + ": " + ex.what() + " (file game khong bi thay doi)");
        }
    }
    save();
    log("Ghi vao game xong. Mo game de kiem tra; neu loi bam 'Xem log game'.");
}

// Ren'Py: game/tl/<lang>/ is rebuilt from the template on every inject (nothing of the game is changed).
// Fonts lacking Vietnamese get a patched copy at tl/<lang>/<same path>: Ren'Py looks there first for any
// file while that language is active.
// The file selecting the language sits in game/, not in tl/<lang>/: with config.defer_tl_scripts (Between
// Humanity) Ren'Py loads tl/<lang>/ only once that language is chosen, so a selector in there never ran.
static const char* kRenpyMarker = "zz_unitytl_language.rpy";
static void remove_rpy(const fs::path& p) {
    std::error_code ec;
    fs::remove(p, ec);
    fs::remove(fs::path(p).replace_extension(".rpyc"), ec);
}

void Project::inject_renpy(const LogFn& log) {
    std::map<int, std::map<std::string, std::string>> tr;
    bool wide = false;
    {
        std::lock_guard<std::mutex> lk(mu);
        for (auto& e : entries)
            if (e.src >= 0 && !e.vi.empty()) {
                tr[e.src][e.key] = e.vi;
                wide = wide || std::any_of(e.vi.begin(), e.vi.end(), [](char c) { return (unsigned char)c >= 0x80; });
            }
    }
    std::error_code ec;
    fs::path tpl = renpy_template(), live = root / "game" / "tl" / u8path(renpyLang);
    fs::create_directories(live, ec);
    for (size_t i = 0; i < sources.size(); i++) {
        const TextSource& s = sources[i];
        if (s.kind != "renpytl") continue;
        try {
            std::string text = read_text(tpl / u8path(s.node));
            int n = 0;
            if (s.enabled) text = renpy_tl_apply(text, tr[(int)i], n);
            fs::create_directories((live / u8path(s.node)).parent_path(), ec);
            write_file(live / u8path(s.node), text);  // disabled: the English template, so the ids still exist
            log("  " + s.label() + ": ghi " + std::to_string(n) + " dong");
        } catch (const std::exception& ex) {
            log("  ! LOI khi ghi " + s.node + ": " + ex.what());
        }
    }
    remove_rpy(live / kRenpyMarker);  // where older unitytl builds put it
    write_file(root / "game" / kRenpyMarker,
               "# unitytl: dung ban dich game/tl/" + renpyLang + " moi khi mo game ('Khoi phuc file goc' xoa ca hai)\n"
               "define config.language = \"" + renpyLang + "\"\n");
    if (wide) {
        // loose fonts under game/ and fonts packed in .rpa archives
        std::vector<std::pair<std::string, Bytes>> fonts;
        fs::path game = root / "game";
        std::error_code walk;
        for (auto it = fs::recursive_directory_iterator(game, walk); !walk && it != fs::recursive_directory_iterator();
             it.increment(walk)) {
            std::string r = pathstr(it->path().lexically_relative(game));
            std::replace(r.begin(), r.end(), '\\', '/');
            if (it->is_directory(ec)) {
                if (r == "tl" || r == "cache" || r == "saves") it.disable_recursion_pending();
                continue;
            }
            std::string ext = lower(pathstr(it->path().extension()));
            if (ext == ".ttf" || ext == ".otf") fonts.push_back({r, read_file(it->path())});
            if (ext == ".rpa") try {
                    for (auto& e : rpa_index(it->path())) {
                        std::string le = lower(e.name);
                        if (le.size() > 4 && (le.compare(le.size() - 4, 4, ".ttf") == 0 ||
                                              le.compare(le.size() - 4, 4, ".otf") == 0))
                            fonts.push_back({e.name, rpa_read(it->path(), e)});
                    }
                } catch (const std::exception& ex) {
                    log("  ! " + r + ": " + ex.what());
                }
        }
        for (auto& [name, ttf] : fonts) {
            int miss = ttf_missing_vietnamese(ttf);
            if (miss <= 0) continue;
            log("  font " + name + ": thieu " + std::to_string(miss) + " chu tieng Viet");
            try {
                if (ttf_add_vietnamese(ttf, log)) {
                    fs::path dst = live / u8path(name);
                    fs::create_directories(dst.parent_path(), ec);
                    write_file(dst, ttf);
                }
            } catch (const std::exception& ex) {
                log("  ! font " + name + ": " + ex.what() + " (giu nguyen)");
            }
        }
    }
    save();
    log("Ghi vao game xong (game/tl/" + renpyLang + "). Mo game de kiem tra; neu loi bam 'Xem log game'.");
}

void Project::restore(const LogFn& log) {
    std::error_code ec;
    int n = 0;
    if (unreal) {
        // Never touches the original pak at all - "restore" is just deleting our own supplementary one.
        std::vector<fs::path> ours{unrealPak.parent_path() / "zzz_vi_P.pak"};
        for (const char* ext : {".utoc", ".ucas", ".pak"})
            ours.push_back(unrealPak.parent_path() / (std::string(kUnrealTextMod) + ext));
        for (auto& p : ours) {
            if (!fs::exists(p, ec)) continue;
            fs::remove(p, ec);
            log(ec ? "  ! khong xoa duoc " + pathstr(p) + ": " + ec.message() : "Da xoa " + pathstr(p));
            n++;
        }
        log(n ? "Ban dich van con trong _unitytl.json. File pak/utoc goc khong bi dong vao."
              : "Chua co file dich nao trong " + pathstr(unrealPak.parent_path()) + " de xoa.");
        return;
    }
    if (renpy) {
        fs::path live = root / "game" / "tl" / u8path(renpyLang), marker = root / "game" / kRenpyMarker;
        if (!fs::exists(marker, ec) && !fs::exists(live / kRenpyMarker, ec)) {
            log("Khong co ban dich cua unitytl trong " + pathstr(live) + " - khong xoa gi.");
            return;
        }
        remove_rpy(marker);
        fs::remove_all(live, ec);
        log(ec ? "  ! khong xoa duoc " + pathstr(live) + ": " + ec.message()
               : "Da xoa game/tl/" + renpyLang + ": game ve lai tieng Anh. Ban dich van con trong _unitytl.json.");
        return;
    }
    if (pz) n += pz_restore_fonts(root / "media" / "fonts", log);
    std::vector<fs::path> files;
    for (auto& s : sources) files.push_back(dataDir / u8path(s.file));
    files.push_back(gm ? root / "data.win" : dataDir / "StreamingAssets" / "aa" / "catalog.bin");
    if (gm) files.push_back(root / "checksums.json");
    files.push_back(dataDir / "StreamingAssets" / "Translations" / "languages.json");
    std::sort(files.begin(), files.end());
    files.erase(std::unique(files.begin(), files.end()), files.end());
    for (auto& f : files) {
        if (!fs::exists(bak_of(f), ec)) continue;
        fs::copy_file(bak_of(f), f, fs::copy_options::overwrite_existing, ec);
        if (ec) log("  ! khong khoi phuc duoc " + rel(f) + ": " + ec.message());
        else { n++; log("  khoi phuc " + rel(f)); }
    }
    fs::path locLive = unity_loc_live();
    if (fs::exists(locLive / kUnityLocMarker, ec)) {
        fs::remove_all(locLive, ec);
        log(ec ? "  ! khong xoa duoc " + rel(locLive) + ": " + ec.message()
               : "  da xoa " + rel(locLive) + " (ban dich van con trong _unitytl.json)");
    }
    fs::path trLive = unity_tr_live();
    if (fs::exists(trLive / kUnityTrMarker, ec)) {
        fs::remove_all(trLive, ec);
        log(ec ? "  ! khong xoa duoc " + rel(trLive) + ": " + ec.message()
               : "  da xoa " + rel(trLive) + " (ban dich van con trong _unitytl.json)");
    }
    for (auto& s : sources)
        if (s.kind == "unitycsv") {
            fs::path csvLive = (dataDir / u8path(s.file)).parent_path() / "Vietnamese.csv";
            if (fs::exists(csvLive, ec)) {
                fs::remove(csvLive, ec);
                log(ec ? "  ! khong xoa duoc " + rel(csvLive) + ": " + ec.message()
                       : "  da xoa " + rel(csvLive) + " (ban dich van con trong _unitytl.json)");
            }
            break;
        }
    catalogSizes.clear();
    save();
    log("Da khoi phuc " + std::to_string(n) + " file goc. Ban dich van con trong _unitytl.json.");
}

// ------------------------------------------------------------------ Player.log
fs::path Project::player_log() const {
    if (unreal) return unreal_log_path(unrealProjectName);
    if (pz) {  // ~/Zomboid/console.txt
        const char* h = getenv("USERPROFILE");
        if (!h) h = getenv("HOME");
        return h ? u8path(h) / "Zomboid" / "console.txt" : fs::path();
    }
    if (renpy) {  // traceback.txt (script error, written next to log.txt) says more than log.txt
        std::error_code ec;
        return fs::exists(root / "traceback.txt", ec) ? root / "traceback.txt" : root / "log.txt";
    }
    if (godot) {  // user:// is %APPDATA%/<custom dir> or %APPDATA%/Godot/app_userdata/<project name>
        const char* ad = getenv("APPDATA");
        if (!ad || product.empty()) return {};
        std::error_code ec;
        fs::path custom = u8path(ad) / u8path(product) / "logs" / "godot.log";
        fs::path def = u8path(ad) / "Godot" / "app_userdata" / u8path(product) / "logs" / "godot.log";
        return fs::exists(custom, ec) || !fs::exists(def, ec) ? custom : def;
    }
    const char* up = getenv("USERPROFILE");
    if (!up || company.empty() || product.empty()) return {};
    return u8path(up) / "AppData" / "LocalLow" / u8path(company) / u8path(product) / "Player.log";
}

void Project::check_log(const LogFn& log) const {
    if (gm) {
        log("Game GameMaker khong ghi Player.log. Neu game khong mo duoc, bam 'Khoi phuc file goc'.");
        return;
    }
    fs::path p = player_log();
    std::error_code ec;
    if (p.empty() || !fs::exists(p, ec)) {
        log("Khong thay log game (" + pathstr(p) + "). Hay chay game 1 lan.");
        return;
    }
    std::string text = read_text(p);
    std::vector<const char*> keys = {"CRC Mismatch", "is corrupted", "Failed to read data for the AssetBundle",
                                     "Exception", "Crash!!!"};
    if (godot) keys = {"ERROR", "Exception", "Loading locale"};
    if (pz) keys = {"ERROR", "Exception"};
    if (renpy) keys = {"Error", "error", "Exception", "File \"game/", "Traceback"};
    if (unreal) keys = {"Error:", "Fatal error", "Assertion failed", "LogLinker: Warning"};
    int shown = 0, errors = 0;
    size_t st = 0;
    while (st < text.size() && shown < 15) {
        size_t e = text.find('\n', st);
        if (e == std::string::npos) e = text.size();
        std::string line = text.substr(st, e - st);
        st = e + 1;
        // Godot lists leaked RIDs/shaders at every exit: not caused by the translation
        if (godot && (line.find("leaked") != std::string::npos || line.find("never freed") != std::string::npos))
            continue;
        for (const char* k : keys)
            if (line.find(k) != std::string::npos) {
                log("  " + line.substr(0, 220));
                shown++;
                errors += std::string(k) != "Loading locale";
                break;
            }
    }
    log(errors ? "Log game co loi o tren (" + pathstr(p) + ")."
               : "Log game: khong thay loi (" + pathstr(p) + ").");
}

// ------------------------------------------------------------------ review tools (GUI + web)
static size_t cp_len(const std::string& s) {  // UTF-8 code points
    size_t n = 0;
    for (unsigned char c : s) if ((c & 0xC0) != 0x80) n++;
    return n;
}
static std::string ascii_lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
static std::string trim_lower(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : ascii_lower(s.substr(a, b - a + 1));
}

bool qa_tag_error(const Entry& e) {
    return !e.vi.empty() && !translation_ok(e.en, e.vi) && !style_lost_only(e.en, e.vi);
}
bool qa_style_lost(const Entry& e) { return !e.vi.empty() && style_lost_only(e.en, e.vi); }
bool qa_copy(const Entry& e) { return !e.vi.empty() && trim_lower(e.vi) == trim_lower(e.en); }
bool qa_length(const Entry& e) {
    if (e.vi.empty() || e.en.empty()) return false;
    size_t a = cp_len(e.en), b = cp_len(e.vi);
    if (a < 4) return false;
    if (b > a * 11 / 5 + 12) return true;  // >2.2x+12: likely UI overflow
    return a >= 16 && b * 5 < a * 2;       // <0.4x of a long sentence: content dropped
}
std::vector<char> qa_inconsistent_mask(const std::vector<Entry>& es) {
    std::unordered_map<std::string, const std::string*> first;
    std::unordered_set<std::string> bad;
    for (auto& e : es) {
        if (e.vi.empty()) continue;
        auto it = first.emplace(e.en, &e.vi).first;
        if (*it->second != e.vi) bad.insert(e.en);
    }
    std::vector<char> mask(es.size(), 0);
    for (size_t i = 0; i < es.size(); i++)
        if (!es[i].vi.empty() && bad.count(es[i].en)) mask[i] = 1;
    return mask;
}
bool qa_match(const Entry& e, int filter, const std::string& search, bool inconsistent) {
    if (filter == 1 && !e.vi.empty()) return false;
    if (filter == 2 && e.vi.empty()) return false;
    if (filter == 3 && !qa_tag_error(e)) return false;
    if (filter == 4 && !qa_copy(e)) return false;
    if (filter == 5 && !qa_length(e)) return false;
    if (filter == 6 && !inconsistent) return false;
    if (filter == 7 && !qa_style_lost(e)) return false;
    return search.empty() || e.en.find(search) != std::string::npos || e.vi.find(search) != std::string::npos ||
           e.key.find(search) != std::string::npos;
}

std::string Project::export_csv() const {
    std::string out = "\xEF\xBB\xBF";  // UTF-8 BOM so Excel shows Vietnamese correctly
    out += "id,key,en,vi\r\n";
    std::lock_guard<std::mutex> lk(mu);
    for (auto& e : entries)
        out += csv_encode(e.id) + "," + csv_encode(e.key) + "," + csv_encode(e.en) + "," + csv_encode(e.vi) + "\r\n";
    return out;
}

bool Project::import_csv(const std::string& csv, int& changed, int& skipped) {
    changed = skipped = 0;
    auto rows = csv_parse(csv.substr(csv_bom(csv)), ',');
    int idCol = csv_find_column(rows, "id"), viCol = csv_find_column(rows, "vi");
    if (rows.empty() || idCol < 0 || viCol < 0) return false;
    {
        std::lock_guard<std::mutex> lk(mu);
        std::unordered_map<std::string, int> byId;
        for (int i = 0; i < (int)entries.size(); i++) byId[entries[i].id] = i;
        for (size_t r = 1; r < rows.size(); r++) {
            if ((int)rows[r].size() <= std::max(idCol, viCol)) { skipped++; continue; }
            auto it = byId.find(rows[r][idCol].value);
            if (it == byId.end()) { skipped++; continue; }
            if (entries[it->second].vi != rows[r][viCol].value) {
                entries[it->second].vi = rows[r][viCol].value;
                changed++;
            }
        }
    }
    if (changed) save();
    return true;
}

static int count_occurrences(const std::string& s, const std::string& from, bool cs) {
    const std::string hay = cs ? s : ascii_lower(s), ndl = cs ? from : ascii_lower(from);
    int n = 0;
    for (size_t pos = 0; (pos = hay.find(ndl, pos)) != std::string::npos; pos += ndl.size()) n++;
    return n;
}
static void replace_all(std::string& s, const std::string& from, const std::string& to, bool cs) {
    if (cs) {
        for (size_t pos = 0; (pos = s.find(from, pos)) != std::string::npos; pos += to.size()) s.replace(pos, from.size(), to);
        return;
    }
    std::string out, low = ascii_lower(s), flow = ascii_lower(from);
    for (size_t i = 0; i < s.size();) {
        if (low.compare(i, flow.size(), flow) == 0) { out += to; i += flow.size(); }
        else out.push_back(s[i++]);
    }
    s = std::move(out);
}

int Project::replace_vi(const std::string& find, const std::string& repl, bool cs, bool preview,
                        const std::vector<int>& rows, int& occurrences) {
    occurrences = 0;
    if (find.empty()) return 0;
    int changed = 0;
    {
        std::lock_guard<std::mutex> lk(mu);
        std::unordered_set<int> only(rows.begin(), rows.end());
        for (int i = 0; i < (int)entries.size(); i++) {
            if (!only.empty() && !only.count(i)) continue;
            std::string& t = entries[i].vi;  // only the translation is edited
            if (t.empty()) continue;
            int c = count_occurrences(t, find, cs);
            if (!c) continue;
            occurrences += c;
            changed++;
            if (!preview) replace_all(t, find, repl, cs);
        }
    }
    if (!preview && occurrences) save();
    return changed;
}

std::vector<Project::VariantGroup> Project::variant_groups(size_t limit, int& totalGroups) const {
    std::vector<VariantGroup> gs;
    {
        std::lock_guard<std::mutex> lk(mu);
        std::unordered_map<std::string, std::unordered_map<std::string, int>> m;
        for (auto& e : entries)
            if (!e.vi.empty()) m[e.en][e.vi]++;
        for (auto& kv : m) {
            if (kv.second.size() < 2) continue;
            VariantGroup g{kv.first, 0, {kv.second.begin(), kv.second.end()}};
            for (auto& v : g.variants) g.total += v.second;
            std::sort(g.variants.begin(), g.variants.end(), [](auto& x, auto& y) { return x.second > y.second; });
            gs.push_back(std::move(g));
        }
    }
    std::sort(gs.begin(), gs.end(), [](const VariantGroup& x, const VariantGroup& y) { return x.total > y.total; });
    totalGroups = (int)gs.size();
    if (gs.size() > limit) gs.resize(limit);
    return gs;
}

std::vector<int> Project::tag_error_rows() const {
    std::vector<int> rows;
    std::lock_guard<std::mutex> lk(mu);
    for (int i = 0; i < (int)entries.size(); i++)
        if (!entries[i].vi.empty() && !translation_ok(entries[i].en, entries[i].vi)) rows.push_back(i);
    return rows;
}

int Project::unify(const std::string& en, const std::string& vi) {
    if (vi.empty()) return 0;
    int changed = 0;
    {
        std::lock_guard<std::mutex> lk(mu);
        for (auto& e : entries)
            if (e.en == en && !e.vi.empty() && e.vi != vi) { e.vi = vi; changed++; }
    }
    if (changed) save();
    return changed;
}
