// UnityTL web GUI: a tiny local HTTP server that drives the same Project engine as
// the CLI, with a browser front-end instead of Dear ImGui + DirectX 11. Cross-platform
// (Winsock on Windows, POSIX sockets elsewhere).
//   unitytl-web [port]      (default 8750; opens http://127.0.0.1:8750)
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef SOCKET sock_t;
#define CLOSESOCK closesocket
#define SOCK_SEND_FLAGS 0
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
typedef int sock_t;
#define CLOSESOCK ::close
#define SOCK_SEND_FLAGS MSG_NOSIGNAL
extern char** environ;
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#include "csv.h"
#include "downloader.h"
#include "json.h"
#include "platform.h"
#include "probe.h"
#include "project.h"

// ------------------------------------------------------------------ embedded front-end
extern const char* kIndexHtml;  // defined at the bottom

// ------------------------------------------------------------------ app state
struct WebApp {
    Project proj;
    bool opened = false;
    std::string path;

    std::thread job;
    std::atomic<bool> busy{false}, stop{false};
    std::atomic<int> done{0}, total{0};
    std::string jobName;

    std::mutex logMu;
    std::vector<std::string> logLines;

    // engine: 0 Google, 1 local model
    int engine = 0;
    std::string serverExe, modelPath;
    int port = 8080;
#ifdef _WIN32
    PROCESS_INFORMATION serverProc{};
#else
    pid_t serverPid = 0;
#endif
    std::atomic<bool> serverReady{false}, quitting{false};
    std::thread poller;

    // download
    DlPlan plan;
    std::atomic<bool> planReady{false};
    std::atomic<uint64_t> dlDone{0}, dlTotal{0};
    std::mutex pendingMu;
    std::string pendingServer, pendingModel;

    fs::path appDir;

    bool context = true;  // local engine: feed recent lines as context
    EngineConfig engine_config() const {
        EngineConfig c;
        c.kind = engine == 1 ? EngineConfig::Local : EngineConfig::Google;
        c.port = port;
        c.context = context;
        return c;
    }

    void log(const std::string& s) {
        std::lock_guard<std::mutex> lk(logMu);
        logLines.push_back(s);
        if (logLines.size() > 5000) logLines.erase(logLines.begin(), logLines.begin() + 2000);
    }
    LogFn logger() { return [this](const std::string& s) { log(s); }; }

    void run(const std::string& name, std::function<void()> fn) {
        if (busy) return;
        if (job.joinable()) job.join();
        busy = true;
        stop = false;
        done = 0;
        total = 0;
        jobName = name;
        job = std::thread([this, fn] {
            try {
                fn();
            } catch (const std::exception& e) {
                log(std::string("LOI: ") + e.what());
            }
            busy = false;
        });
    }

    // ---- local model discovery / settings
    void find_local_model() {
        fs::path base = appDir;
        std::error_code ec;
        for (int up = 0; up < 4 && (serverExe.empty() || modelPath.empty()); up++, base = base.parent_path()) {
            fs::path llm = base / "llm";
            for (const char* nm : {"llama-server", "llama-server.exe"}) {
                if (!serverExe.empty()) break;
                if (fs::exists(llm / "llama.cpp" / nm, ec)) serverExe = pathstr(llm / "llama.cpp" / nm);
                else if (fs::exists(llm / "llama.cpp" / "build" / "bin" / nm, ec))
                    serverExe = pathstr(llm / "llama.cpp" / "build" / "bin" / nm);
            }
            if (modelPath.empty() && fs::exists(llm / "models", ec))
                for (auto& f : fs::directory_iterator(llm / "models", ec))
                    if (f.path().extension() == ".gguf") { modelPath = pathstr(f.path()); break; }
        }
    }
    fs::path download_root() const {
        fs::path base = appDir;
        std::error_code ec;
        for (int up = 0; up < 4; up++, base = base.parent_path())
            if (fs::is_directory(base / "llm", ec)) return base / "llm";
        return appDir / "llm";
    }
    bool local_model_missing() const {
        std::error_code ec;
        return serverExe.empty() || modelPath.empty() || !fs::exists(u8path(serverExe), ec) ||
               !fs::exists(u8path(modelPath), ec);
    }

    void save_settings() {
        Json j = Json::object();
        j["lastGame"] = Json(path);
        j["engine"] = Json(engine);
        j["serverExe"] = Json(serverExe);
        j["model"] = Json(modelPath);
        j["port"] = Json(port);
        j["context"] = Json(context);
        try { write_file(appDir / "unitytl_settings.json", j.dump(1)); } catch (...) {}
    }
    void load_settings() {
        try {
            Json j = Json::parse(read_text(appDir / "unitytl_settings.json"));
            path = j.get_str("lastGame");
            serverExe = j.get_str("serverExe");
            modelPath = j.get_str("model");
            if (auto e = j.find("engine")) engine = (int)e->int64();
            if (auto p = j.find("port")) port = (int)p->int64();
            if (auto c = j.find("context")) context = c->boolean();
        } catch (...) {}
        find_local_model();
    }

    // ---- llama-server process
#ifdef _WIN32
    bool server_running() const {
        if (!serverProc.hProcess) return false;
        DWORD code = 0;
        return GetExitCodeProcess(serverProc.hProcess, &code) && code == STILL_ACTIVE;
    }
    void start_server() {
        if (server_running()) return;
        std::wstring cmd = L"\"" + u8path(serverExe).wstring() + L"\" -m \"" + u8path(modelPath).wstring() +
                           L"\" -ngl 99 -c 4096 --host 127.0.0.1 --port " + std::to_wstring(port);
        STARTUPINFOW si{sizeof si};
        std::wstring dir = u8path(serverExe).parent_path().wstring();
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                            dir.c_str(), &si, &pi)) {
            log("Khong bat duoc llama-server: kiem tra duong dan va file model .gguf.");
            return;
        }
        CloseHandle(pi.hThread);
        pi.hThread = nullptr;
        serverProc = pi;
        log("Dang bat model local (GPU)... doi den bao chuyen sang 'dang chay'.");
    }
    void stop_server() {
        if (serverProc.hProcess) {
            TerminateProcess(serverProc.hProcess, 0);
            CloseHandle(serverProc.hProcess);
            serverProc = {};
            log("Da tat model local.");
        }
#else
    bool server_running() const { return serverPid > 0 && kill(serverPid, 0) == 0; }
    void start_server() {
        if (server_running()) return;
        std::string se = serverExe, mp = modelPath, ps = std::to_string(port);
        std::vector<std::string> a = {se, "-m", mp, "-ngl", "99", "-c", "4096", "--host", "127.0.0.1", "--port", ps};
        std::vector<char*> argv;
        for (auto& s : a) argv.push_back(const_cast<char*>(s.c_str()));
        argv.push_back(nullptr);
        posix_spawn_file_actions_t fa;
        posix_spawn_file_actions_init(&fa);
        fs::path dir = u8path(serverExe).parent_path();
        std::string dirS = pathstr(dir);
        posix_spawn_file_actions_addchdir_np(&fa, dirS.c_str());
        pid_t pid = 0;
        int rc = posix_spawnp(&pid, se.c_str(), &fa, nullptr, argv.data(), environ);
        posix_spawn_file_actions_destroy(&fa);
        if (rc != 0) {
            log("Khong bat duoc llama-server: kiem tra duong dan va file model .gguf.");
            return;
        }
        serverPid = pid;
        log("Dang bat model local (GPU)... doi den bao chuyen sang 'dang chay'.");
    }
    void stop_server() {
        if (serverPid > 0) {
            kill(serverPid, SIGTERM);
            int st;
            waitpid(serverPid, &st, 0);
            serverPid = 0;
            log("Da tat model local.");
        }
#endif
    }

    void check_download() {
        fs::path root = download_root();
        planReady = false;
        run("Kiem tra", [this, root] {
            log("Dang kiem tra card do hoa va thong tin model (Hugging Face, GitHub)...");
            plan = make_plan(root);
            planReady = true;
        });
    }
    void start_download() {
        dlDone = 0;
        dlTotal = plan.total();
        run("Tai", [this] {
            fs::path srv, mdl;
            if (run_plan(plan, stop, dlDone, dlTotal, logger(), srv, mdl)) {
                std::lock_guard<std::mutex> lk(pendingMu);
                pendingServer = pathstr(srv);
                pendingModel = pathstr(mdl);
            }
        });
    }
    void apply_pending() {
        std::lock_guard<std::mutex> lk(pendingMu);
        if (!pendingServer.empty()) { serverExe = pendingServer; pendingServer.clear(); }
        if (!pendingModel.empty()) { modelPath = pendingModel; pendingModel.clear(); }
    }

    void open_game(const std::string& p) {
        if (busy) return;
        std::string err;
        if (!proj.open(u8path(p), err)) { opened = false; log(err); return; }
        opened = true;
        path = p;
        save_settings();
        log("Mo game: " + proj.name() + " (" + pathstr(proj.dataDir) + ")");
        if (proj.sources.empty())
            run("Quet", [this] { proj.scan(logger()); });
        else
            log("Da nap tien do cu: " + std::to_string(proj.translated_count()) + "/" +
                std::to_string(proj.entries.size()) + " dong da dich.");
    }
};

static bool tag_error(const Entry& e) { return !e.vi.empty() && !translation_ok(e.en, e.vi); }

// ------------------------------------------------------------------ QA heuristics
static size_t cp_len(const std::string& s) {  // UTF-8 code points
    size_t n = 0;
    for (unsigned char c : s) if ((c & 0xC0) != 0x80) n++;
    return n;
}
static std::string trim_lower(std::string s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    s = s.substr(a, b - a + 1);
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
// Translation is just a copy of the English (not actually translated).
static bool qa_copy(const Entry& e) { return !e.vi.empty() && trim_lower(e.vi) == trim_lower(e.en); }
// Translation length is suspiciously off vs source (UI overflow / dropped text).
static bool qa_length(const Entry& e) {
    if (e.vi.empty() || e.en.empty()) return false;
    size_t a = cp_len(e.en), b = cp_len(e.vi);
    if (a < 4) return false;
    if (b > a * 11 / 5 + 12) return true;      // >2.2x+12: likely UI overflow
    return a >= 16 && b * 5 < a * 2;           // <0.4x of a long sentence: content dropped
}
// Mark entries where the same English string got more than one distinct translation.
static std::vector<char> inconsistent_mask(const std::vector<Entry>& es) {
    std::unordered_map<std::string, std::string> first;
    std::unordered_map<std::string, char> bad;
    for (auto& e : es) {
        if (e.vi.empty()) continue;
        auto it = first.find(e.en);
        if (it == first.end()) first.emplace(e.en, e.vi);
        else if (it->second != e.vi) bad[e.en] = 1;
    }
    std::vector<char> mask(es.size(), 0);
    for (size_t i = 0; i < es.size(); i++)
        if (!es[i].vi.empty() && bad.count(es[i].en)) mask[i] = 1;
    return mask;
}

static int64_t jint(const Json& o, const char* k, int64_t def) {
    const Json* p = o.find(k);
    return p && p->is_number() ? p->int64() : def;
}

static std::string ascii_lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// Count occurrences of `from` in `s` (case-insensitive compares lowercased ASCII).
static int count_occurrences(const std::string& s, const std::string& from, bool caseSensitive) {
    if (from.empty()) return 0;
    const std::string hay = caseSensitive ? s : ascii_lower(s);
    const std::string ndl = caseSensitive ? from : ascii_lower(from);
    int n = 0;
    for (size_t pos = 0; (pos = hay.find(ndl, pos)) != std::string::npos; pos += ndl.size()) n++;
    return n;
}

// Replace every occurrence of `from` with `to` in `s`; returns how many were replaced.
static int replace_all(std::string& s, const std::string& from, const std::string& to, bool caseSensitive) {
    if (from.empty()) return 0;
    int n = 0;
    if (caseSensitive) {
        for (size_t pos = 0; (pos = s.find(from, pos)) != std::string::npos; pos += to.size()) {
            s.replace(pos, from.size(), to);
            n++;
        }
    } else {
        std::string out;
        std::string low = ascii_lower(s), flow = ascii_lower(from);
        size_t i = 0;
        while (i < s.size()) {
            if (low.compare(i, flow.size(), flow) == 0) {
                out += to;
                i += flow.size();
                n++;
            } else {
                out.push_back(s[i++]);
            }
        }
        s = std::move(out);
    }
    return n;
}

// ------------------------------------------------------------------ JSON state
static Json state_json(WebApp& a) {
    a.apply_pending();
    Json j = Json::object();
    j["busy"] = Json(a.busy.load());
    j["jobName"] = Json(a.jobName);
    j["done"] = Json(a.done.load());
    j["total"] = Json(a.total.load());
    j["opened"] = Json(a.opened);
    j["path"] = Json(a.path);
    j["engine"] = Json(a.engine);
    j["port"] = Json(a.port);
    j["context"] = Json(a.context);
    j["serverExe"] = Json(a.serverExe);
    j["model"] = Json(a.modelPath);
    j["serverRunning"] = Json(a.server_running());
    j["serverReady"] = Json(a.serverReady.load());
    j["modelMissing"] = Json(a.local_model_missing());

    if (a.opened) {
        j["name"] = Json(a.proj.name());
        j["gm"] = Json(a.proj.gm);
        j["godot"] = Json(a.proj.godot);
        j["renpy"] = Json(a.proj.renpy);
        j["unreal"] = Json(a.proj.unreal);
        j["gmFont"] = Json(a.proj.gmFont);
        j["gmPixelFont"] = Json(a.proj.gmPixelFont);
        j["gmFold3"] = Json(a.proj.gmFold3);
        {
            // Compute counts inline: translated_count() locks proj.mu, which we already hold
            // (std::mutex is not recursive), so calling it here would self-deadlock.
            std::lock_guard<std::mutex> lk(a.proj.mu);
            int tr = 0;
            for (auto& e : a.proj.entries) tr += !e.vi.empty();
            j["entryCount"] = Json((int)a.proj.entries.size());
            j["translated"] = Json(tr);
        }
        if (a.proj.unreal) j["cultureForced"] = Json(a.proj.unreal_culture_forced());
        Json srcs = Json::array();
        for (size_t i = 0; i < a.proj.sources.size(); i++) {
            TextSource& s = a.proj.sources[i];
            Json o = Json::object();
            o["i"] = Json((int)i);
            o["label"] = Json(s.label());
            o["kind"] = Json(s.kind);
            o["enabled"] = Json(s.enabled);
            o["count"] = Json(s.count);
            Json opts = Json::array();
            for (auto& x : s.options) opts.push(Json(x));
            o["options"] = opts;
            o["chosen"] = Json(s.chosen.empty() ? std::string() : s.chosen[0]);
            o["hasLang"] = Json((s.kind == "i2" || s.kind == "json") && s.options.size() > 1);
            srcs.push(o);
        }
        j["sources"] = srcs;
    }

    // download plan
    if (a.planReady) {
        Json p = Json::object();
        p["note"] = Json(a.plan.note);
        p["error"] = Json(a.plan.error);
        p["total"] = Json((int64_t)a.plan.total());
        p["dlDone"] = Json((int64_t)a.dlDone.load());
        p["dlTotal"] = Json((int64_t)a.dlTotal.load());
        Json items = Json::array();
        for (auto& it : a.plan.items) {
            Json o = Json::object();
            o["file"] = Json(it.file);
            o["size"] = Json((int64_t)it.size);
            items.push(o);
        }
        p["items"] = items;
        j["plan"] = p;
    }
    return j;
}

static Json entries_json(WebApp& a, int filter, const std::string& search, int offset, int limit) {
    Json j = Json::object();
    Json rows = Json::array();
    int matched = 0;
    std::lock_guard<std::mutex> lk(a.proj.mu);
    std::vector<char> inc;
    if (filter == 6) inc = inconsistent_mask(a.proj.entries);
    for (int i = 0; i < (int)a.proj.entries.size(); i++) {
        const Entry& e = a.proj.entries[i];
        if (filter == 1 && !e.vi.empty()) continue;
        if (filter == 2 && e.vi.empty()) continue;
        if (filter == 3 && !tag_error(e)) continue;
        if (filter == 4 && !qa_copy(e)) continue;
        if (filter == 5 && !qa_length(e)) continue;
        if (filter == 6 && !(i < (int)inc.size() && inc[i])) continue;
        if (!search.empty() && e.en.find(search) == std::string::npos && e.vi.find(search) == std::string::npos &&
            e.key.find(search) == std::string::npos)
            continue;
        if (matched >= offset && (int)rows.size() < limit) {
            Json o = Json::object();
            o["i"] = Json(i);
            o["key"] = Json(e.key);
            o["en"] = Json(e.en);
            o["vi"] = Json(e.vi);
            o["err"] = Json(tag_error(e));
            rows.push(o);
        }
        matched++;
    }
    j["total"] = Json(matched);
    j["rows"] = rows;
    return j;
}

// ------------------------------------------------------------------ HTTP server
struct Req {
    std::string method, path, body;
    std::string query;  // raw query string after '?'
};

static std::string url_decode(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int hi = s[i + 1], lo = s[i + 2];
            auto hx = [](int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) - 'a' + 10; };
            o.push_back((char)(hx(hi) * 16 + hx(lo)));
            i += 2;
        } else if (s[i] == '+') {
            o.push_back(' ');
        } else {
            o.push_back(s[i]);
        }
    }
    return o;
}

static std::string query_param(const std::string& q, const std::string& key) {
    size_t p = 0;
    while (p < q.size()) {
        size_t amp = q.find('&', p);
        std::string pair = q.substr(p, amp == std::string::npos ? std::string::npos : amp - p);
        size_t eq = pair.find('=');
        if (eq != std::string::npos && pair.substr(0, eq) == key) return url_decode(pair.substr(eq + 1));
        if (amp == std::string::npos) break;
        p = amp + 1;
    }
    return "";
}

static void send_response(sock_t fd, int code, const std::string& ctype, const std::string& body) {
    std::string h = "HTTP/1.1 " + std::to_string(code) + " OK\r\nContent-Type: " + ctype +
                    "\r\nContent-Length: " + std::to_string(body.size()) +
                    "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n";
    std::string out = h + body;
    for (size_t sent = 0; sent < out.size();) {
        int n = send(fd, out.data() + sent, (int)(out.size() - sent), SOCK_SEND_FLAGS);
        if (n <= 0) break;
        sent += (size_t)n;
    }
}

static void send_json(sock_t fd, const Json& j) { send_response(fd, 200, "application/json; charset=utf-8", j.dump()); }

static bool read_request(sock_t fd, Req& req) {
    std::string buf;
    char tmp[8192];
    size_t headerEnd = std::string::npos;
    while (headerEnd == std::string::npos) {
        int n = recv(fd, tmp, (int)sizeof tmp, 0);
        if (n <= 0) return false;
        buf.append(tmp, (size_t)n);
        headerEnd = buf.find("\r\n\r\n");
        if (buf.size() > 1 << 20 && headerEnd == std::string::npos) return false;
    }
    std::string head = buf.substr(0, headerEnd);
    size_t sp1 = head.find(' '), sp2 = head.find(' ', sp1 + 1);
    if (sp1 == std::string::npos || sp2 == std::string::npos) return false;
    req.method = head.substr(0, sp1);
    std::string target = head.substr(sp1 + 1, sp2 - sp1 - 1);
    size_t qm = target.find('?');
    req.path = qm == std::string::npos ? target : target.substr(0, qm);
    req.query = qm == std::string::npos ? "" : target.substr(qm + 1);

    size_t clPos = head.find("Content-Length:");
    if (clPos == std::string::npos) clPos = head.find("content-length:");
    size_t contentLen = 0;
    if (clPos != std::string::npos) contentLen = (size_t)strtoul(head.c_str() + clPos + 15, nullptr, 10);
    std::string body = buf.substr(headerEnd + 4);
    while (body.size() < contentLen) {
        int n = recv(fd, tmp, (int)sizeof tmp, 0);
        if (n <= 0) break;
        body.append(tmp, (size_t)n);
    }
    req.body = body;
    return true;
}

static WebApp g_app;

static void handle(sock_t fd, const Req& req) {
    WebApp& a = g_app;
    const std::string& p = req.path;
    Json in;
    if (!req.body.empty()) {
        try { in = Json::parse(req.body); } catch (...) {}
    }

    if (req.method == "GET" && (p == "/" || p == "/index.html")) {
        send_response(fd, 200, "text/html; charset=utf-8", kIndexHtml);
        return;
    }
    if (req.method == "GET" && p == "/api/export.csv") {
        std::string out = "\xEF\xBB\xBF";  // UTF-8 BOM so Excel shows Vietnamese correctly
        out += "id,key,en,vi\r\n";
        if (a.opened) {
            std::lock_guard<std::mutex> lk(a.proj.mu);
            for (auto& e : a.proj.entries)
                out += csv_encode(e.id) + "," + csv_encode(e.key) + "," + csv_encode(e.en) + "," +
                       csv_encode(e.vi) + "\r\n";
        }
        send_response(fd, 200, "text/csv; charset=utf-8", out);
        return;
    }
    if (p == "/api/import") {
        std::string csv = in.get_str("csv");
        int changed = 0, skipped = 0;
        bool ok = false;
        if (a.opened && !csv.empty()) {
            auto rows = csv_parse(csv, ',');
            int idCol = csv_find_column(rows, "id");
            int viCol = csv_find_column(rows, "vi");
            if (!rows.empty() && idCol >= 0 && viCol >= 0) {
                ok = true;
                std::lock_guard<std::mutex> lk(a.proj.mu);
                std::unordered_map<std::string, int> byId;
                for (int i = 0; i < (int)a.proj.entries.size(); i++) byId[a.proj.entries[i].id] = i;
                for (size_t r = 1; r < rows.size(); r++) {
                    int need = std::max(idCol, viCol);
                    if ((int)rows[r].size() <= need) { skipped++; continue; }
                    auto it = byId.find(rows[r][idCol].value);
                    if (it == byId.end()) { skipped++; continue; }
                    if (a.proj.entries[it->second].vi != rows[r][viCol].value) {
                        a.proj.entries[it->second].vi = rows[r][viCol].value;
                        changed++;
                    }
                }
            }
        }
        if (changed) a.proj.save();
        if (ok) a.log("Nhap CSV: cap nhat " + std::to_string(changed) + " dong, bo qua " + std::to_string(skipped));
        Json j = Json::object();
        j["ok"] = Json(ok);
        j["changed"] = Json(changed);
        j["skipped"] = Json(skipped);
        send_json(fd, j);
        return;
    }
    if (p == "/api/state") { send_json(fd, state_json(a)); return; }
    if (p == "/api/entries") {
        int filter = atoi(query_param(req.query, "filter").c_str());
        std::string search = query_param(req.query, "search");
        int offset = atoi(query_param(req.query, "offset").c_str());
        int limit = atoi(query_param(req.query, "limit").c_str());
        if (limit <= 0 || limit > 1000) limit = 200;
        send_json(fd, entries_json(a, filter, search, offset, limit));
        return;
    }
    if (p == "/api/consistency") {
        Json j = Json::object();
        Json groups = Json::array();
        int totalGroups = 0;
        if (a.opened) {
            std::lock_guard<std::mutex> lk(a.proj.mu);
            std::unordered_map<std::string, std::unordered_map<std::string, int>> m;
            std::unordered_map<std::string, int> total;
            for (auto& e : a.proj.entries) {
                if (e.vi.empty()) continue;
                m[e.en][e.vi]++;
                total[e.en]++;
            }
            struct G { const std::string* en; int total; const std::unordered_map<std::string, int>* v; };
            std::vector<G> gs;
            for (auto& kv : m)
                if (kv.second.size() > 1) gs.push_back({&kv.first, total[kv.first], &kv.second});
            std::sort(gs.begin(), gs.end(), [](const G& x, const G& y) { return x.total > y.total; });
            totalGroups = (int)gs.size();
            for (auto& g : gs) {
                if ((int)groups.size() >= 300) break;
                Json o = Json::object();
                o["en"] = Json(*g.en);
                o["total"] = Json(g.total);
                std::vector<std::pair<std::string, int>> vs(g.v->begin(), g.v->end());
                std::sort(vs.begin(), vs.end(), [](auto& x, auto& y) { return x.second > y.second; });
                Json va = Json::array();
                for (auto& pr : vs) {
                    Json vo = Json::object();
                    vo["vi"] = Json(pr.first);
                    vo["count"] = Json(pr.second);
                    va.push(vo);
                }
                o["variants"] = va;
                groups.push(o);
            }
        }
        j["totalGroups"] = Json(totalGroups);
        j["groups"] = groups;
        send_json(fd, j);
        return;
    }
    if (p == "/api/consistency-apply") {
        std::string en = in.get_str("en"), vi = in.get_str("vi");
        int changed = 0;
        if (a.opened && !vi.empty()) {
            std::lock_guard<std::mutex> lk(a.proj.mu);
            for (auto& e : a.proj.entries)
                if (e.en == en && !e.vi.empty() && e.vi != vi) { e.vi = vi; changed++; }
        }
        if (changed) {
            a.proj.save();
            a.log("Dong nhat: \"" + en.substr(0, 40) + "\" -> \"" + vi.substr(0, 40) + "\" (" +
                  std::to_string(changed) + " dong)");
        }
        Json j = Json::object();
        j["ok"] = Json(true);
        j["changed"] = Json(changed);
        send_json(fd, j);
        return;
    }
    if (p == "/api/qa") {
        Json j = Json::object();
        int translated = 0, untranslated = 0, tag = 0, copy = 0, length = 0, inconsistent = 0;
        if (a.opened) {
            std::lock_guard<std::mutex> lk(a.proj.mu);
            std::vector<char> inc = inconsistent_mask(a.proj.entries);
            for (size_t i = 0; i < a.proj.entries.size(); i++) {
                const Entry& e = a.proj.entries[i];
                if (e.vi.empty()) { untranslated++; continue; }
                translated++;
                if (tag_error(e)) tag++;
                if (qa_copy(e)) copy++;
                if (qa_length(e)) length++;
                if (i < inc.size() && inc[i]) inconsistent++;
            }
        }
        j["translated"] = Json(translated);
        j["untranslated"] = Json(untranslated);
        j["tag"] = Json(tag);
        j["copy"] = Json(copy);
        j["length"] = Json(length);
        j["inconsistent"] = Json(inconsistent);
        send_json(fd, j);
        return;
    }
    if (p == "/api/log") {
        int since = atoi(query_param(req.query, "since").c_str());
        Json j = Json::object();
        Json arr = Json::array();
        std::lock_guard<std::mutex> lk(a.logMu);
        int total = (int)a.logLines.size();
        if (since < 0 || since > total) since = total;
        for (int i = since; i < total; i++) arr.push(Json(a.logLines[i]));
        j["next"] = Json(total);
        j["lines"] = arr;
        send_json(fd, j);
        return;
    }
    if (p == "/api/open") { a.open_game(in.get_str("path")); send_json(fd, state_json(a)); return; }
    if (p == "/api/scan") {
        if (a.opened) a.run("Quet", [&a] { a.proj.scan(a.logger()); });
        send_json(fd, state_json(a));
        return;
    }
    if (p == "/api/probe") {
        if (a.opened) a.run("Probe", [&a] { probe_dir(a.proj.root, 30, a.logger()); });
        send_json(fd, state_json(a));
        return;
    }
    if (p == "/api/translate") {
        std::string mode = in.get_str("mode");
        if (a.opened && !a.busy) {
            if (mode == "all") {
                a.run("Dich", [&a] {
                    a.proj.reload_glossary();
                    a.proj.translate(true, a.stop, a.done, a.total, a.logger(), a.engine_config());
                });
            } else if (mode == "rows") {
                std::vector<int> rows;
                if (auto r = in.find("rows"))
                    for (auto& v : r->items()) rows.push_back((int)v.int64());
                a.run("Dich", [&a, rows] {
                    a.proj.reload_glossary();
                    a.proj.translate_rows(rows, a.stop, a.done, a.total, a.logger(), a.engine_config());
                });
            } else {
                a.run("Dich", [&a] {
                    a.proj.reload_glossary();
                    a.proj.translate(false, a.stop, a.done, a.total, a.logger(), a.engine_config());
                });
            }
        }
        send_json(fd, state_json(a));
        return;
    }
    if (p == "/api/inject") {
        if (a.opened) a.run("Ghi", [&a] { a.proj.save(); a.proj.inject(a.logger()); });
        send_json(fd, state_json(a));
        return;
    }
    if (p == "/api/restore") {
        if (a.opened) a.run("Khoi phuc", [&a] { a.proj.restore(a.logger()); });
        send_json(fd, state_json(a));
        return;
    }
    if (p == "/api/gamelog") {
        if (a.opened) a.proj.check_log(a.logger());
        send_json(fd, state_json(a));
        return;
    }
    if (p == "/api/unreal-culture") {
        if (a.opened && a.proj.unreal) a.run("Culture=vi", [&a] { a.proj.unreal_force_culture(a.logger()); });
        send_json(fd, state_json(a));
        return;
    }
    if (p == "/api/replace") {
        std::string find = in.get_str("find");
        std::string repl = in.get_str("replace");
        bool cs = in.find("caseSensitive") ? in.at("caseSensitive").boolean() : true;
        bool preview = in.find("preview") ? in.at("preview").boolean() : false;
        // optional: restrict to a set of row indices (the currently filtered rows)
        std::vector<int> only;
        if (auto r = in.find("rows"))
            for (auto& v : r->items()) only.push_back((int)v.int64());
        Json j = Json::object();
        if (find.empty() || !a.opened) {
            j["ok"] = Json(false);
            j["changed"] = Json(0);
            j["occurrences"] = Json(0);
            send_json(fd, j);
            return;
        }
        int changed = 0, occ = 0;
        {
            std::lock_guard<std::mutex> lk(a.proj.mu);
            auto wanted = [&](int idx) {
                if (only.empty()) return true;
                for (int x : only) if (x == idx) return true;
                return false;
            };
            for (int i = 0; i < (int)a.proj.entries.size(); i++) {
                if (!wanted(i)) continue;
                std::string& t = a.proj.entries[i].vi;  // only the translation is edited
                if (t.empty()) continue;
                int c = count_occurrences(t, find, cs);
                if (!c) continue;
                occ += c;
                if (!preview) {
                    replace_all(t, find, repl, cs);
                    changed++;
                } else {
                    changed++;
                }
            }
        }
        if (!preview && occ) {
            a.proj.save();
            a.log("Thay the: \"" + find + "\" -> \"" + repl + "\" (" + std::to_string(occ) + " cho, " +
                  std::to_string(changed) + " dong)");
        }
        j["ok"] = Json(true);
        j["changed"] = Json(changed);
        j["occurrences"] = Json(occ);
        j["preview"] = Json(preview);
        send_json(fd, j);
        return;
    }
    if (p == "/api/entry") {
        int i = (int)jint(in, "i", -1);
        std::string vi = in.get_str("vi");
        bool ok = false;
        {
            std::lock_guard<std::mutex> lk(a.proj.mu);
            if (i >= 0 && i < (int)a.proj.entries.size()) { a.proj.entries[i].vi = vi; ok = true; }
        }
        if (ok) a.proj.save();
        Json j = Json::object();
        j["ok"] = Json(ok);
        send_json(fd, j);
        return;
    }
    if (p == "/api/sources") {
        if (a.opened && in.find("sources")) {
            for (auto& s : in.at("sources").items()) {
                int i = (int)jint(s, "i", -1);
                if (i < 0 || i >= (int)a.proj.sources.size()) continue;
                if (auto e = s.find("enabled")) a.proj.sources[i].enabled = e->boolean();
                std::string ch = s.get_str("chosen");
                if (!ch.empty()) a.proj.sources[i].chosen = {ch};
            }
            a.proj.save();
        }
        send_json(fd, state_json(a));
        return;
    }
    if (p == "/api/gmfont") {
        if (a.opened && a.proj.gm) {
            if (auto f = in.find("gmFont")) a.proj.gmFont = f->str();
            if (auto f = in.find("gmPixelFont")) a.proj.gmPixelFont = f->str();
            if (auto f = in.find("gmFold3")) a.proj.gmFold3 = f->boolean();
            a.proj.save();
        }
        send_json(fd, state_json(a));
        return;
    }
    if (p == "/api/engine") {
        if (auto e = in.find("engine")) a.engine = (int)e->int64();
        if (auto pt = in.find("port")) a.port = (int)pt->int64();
        if (auto c = in.find("context")) a.context = c->boolean();
        if (auto s = in.find("serverExe")) a.serverExe = s->str();
        if (auto m = in.find("model")) a.modelPath = m->str();
        a.save_settings();
        send_json(fd, state_json(a));
        return;
    }
    if (p == "/api/model-check") { a.check_download(); send_json(fd, state_json(a)); return; }
    if (p == "/api/model-download") {
        if (a.planReady && a.plan.error.empty()) a.start_download();
        send_json(fd, state_json(a));
        return;
    }
    if (p == "/api/server-start") { a.save_settings(); a.start_server(); send_json(fd, state_json(a)); return; }
    if (p == "/api/server-stop") { a.stop_server(); send_json(fd, state_json(a)); return; }
    if (p == "/api/stop") { a.stop = true; send_json(fd, state_json(a)); return; }
    if (p == "/api/glossary") {
        if (req.method == "POST") {
            if (a.opened) { try { write_file(a.proj.glossary_file(), in.get_str("text")); } catch (...) {} }
            Json j = Json::object(); j["ok"] = Json(true); send_json(fd, j);
        } else {
            Json j = Json::object();
            std::string text;
            if (a.opened) { try { text = read_text(a.proj.glossary_file()); } catch (...) {} }
            j["text"] = Json(text);
            send_json(fd, j);
        }
        return;
    }

    send_response(fd, 404, "text/plain", "not found");
}

int main(int argc, char** argv) {
    std::setlocale(LC_CTYPE, "");
    int httpPort = argc > 1 ? atoi(argv[1]) : 8750;

#ifdef _WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    wchar_t exeW[MAX_PATH];
    DWORD wn = GetModuleFileNameW(nullptr, exeW, MAX_PATH);
    g_app.appDir = wn > 0 ? fs::path(exeW).parent_path() : fs::current_path();
#else
    char exe[4096];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    g_app.appDir = n > 0 ? (exe[n] = 0, fs::path(exe).parent_path()) : fs::current_path();
#endif
    g_app.load_settings();

    // background poller: is the local llama-server answering /health?
    g_app.poller = std::thread([] {
        while (!g_app.quitting) {
            g_app.serverReady = local_server_ready(g_app.port);
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        }
    });

#ifndef _WIN32
    signal(SIGPIPE, SIG_IGN);
#endif
    sock_t srv = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, (const char*)&one, sizeof one);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons((uint16_t)httpPort);
    if (bind(srv, (sockaddr*)&addr, sizeof addr) != 0) {
        fprintf(stderr, "Khong mo duoc cong %d (co the dang ban?)\n", httpPort);
        return 1;
    }
    listen(srv, 16);
    printf("UnityTL web GUI: http://127.0.0.1:%d  (Ctrl+C de thoat)\n", httpPort);
    fflush(stdout);

    for (;;) {
        sock_t fd = accept(srv, nullptr, nullptr);
#ifdef _WIN32
        if (fd == INVALID_SOCKET) continue;
#else
        if (fd < 0) continue;
#endif
        std::thread([fd] {
            Req req;
            if (read_request(fd, req)) handle(fd, req);
            CLOSESOCK(fd);
        }).detach();
    }
    return 0;
}
