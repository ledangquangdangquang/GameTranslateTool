// Machine translation (Google, one string per request - batching misaligns lines) with
// protection of tags, placeholders, line breaks, names and glossary terms.
#pragma once
#include <atomic>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

struct Glossary {
    std::vector<std::string> keep;              // never translated (character names...)
    std::map<std::string, std::string> terms;    // fixed translation inside sentences
    std::map<std::string, std::string> whole;    // exact full-line translations (Yes -> Co)

    static Glossary load_or_default(const std::string& pathUtf8);
    void save(const std::string& pathUtf8) const;
};

// Which engine does the actual translation of one protected segment.
struct EngineConfig {
    enum Kind { Google, Local, Claude } kind = Google;
    int port = 8080;  // Local: llama-server (OpenAI-compatible) on 127.0.0.1:port
    bool context = false;  // Local only: feed recent lines as prior chat turns for coherent dialogue
};

class Translator {
public:
    Translator(const Glossary& g, EngineConfig engine = {}, std::string from = "en", std::string to = "vi");
    // nullopt = network failure or the engine mangled a protected token (keep the line untranslated)
    std::optional<std::string> translate(const std::string& text);
    std::string last_error() const;  // why the last translate() returned nullopt
    // Recent (source, translation) pairs fed as prior chat turns (local engine, context mode).
    void set_context(std::vector<std::pair<std::string, std::string>> ctx) { context_ = std::move(ctx); }

private:
    std::optional<std::string> segment(const std::string& seg);
    std::optional<std::string> translate_line(const std::string& text);  // tags left in the line: whole, then pieces
    std::optional<std::string> engine(const std::string& text, double temperature = 0.7);
    std::string translate_branches(const std::string& placeholder);  // SmartFormat {X:plural:card|cards}
    // Put dropped style pairs ({i}..{/i}) back into a translation made without them; "" when not all fit.
    std::string restore_style(const std::string& src, const std::string& tr);
    // Last try for a line whose {i}..{/i} the model keeps dropping: pin each stressed phrase's translation
    // with Hy-MT2's terminology prompt so the model uses (and usually marks) that exact word.
    std::optional<std::string> translate_pinned(const std::string& text);
    std::map<std::string, std::string> branchCache_;
    Glossary g_;
    EngineConfig eng_;
    bool netFail_ = false;
    std::string from_, to_;
    std::vector<std::pair<std::string, std::string>> terms_;  // longest first
    std::vector<std::pair<std::string, std::string>> context_;  // prior dialogue lines (local, context mode)
    std::vector<std::pair<std::string, std::string>> pinned_;  // (en, vi) reference terms for the next engine() calls
};

std::optional<std::string> google_translate(const std::string& text, const std::string& from, const std::string& to);
// Hy-MT style prompt through llama-server /v1/chat/completions on localhost.
std::optional<std::string> local_translate(const std::string& text, const std::string& to, int port,
                                           double temperature = 0.7,
                                           const std::vector<std::pair<std::string, std::string>>& context = {},
                                           const std::vector<std::pair<std::string, std::string>>& terms = {});
bool local_server_ready(int port);  // GET /health == 200

// One headless `claude -p` call (the installed Claude Code and its sign-in, no API key) for a batch of lines.
// Same size as `lines`; "" = that line was not translated (missing, or it lost a tag). Everything not finished
// is "" when `stop` is set. Throws runtime_error when Claude Code itself fails: not installed, signed out,
// usage limit - pointless to go on with other batches.
std::vector<std::string> claude_translate(const std::vector<std::string>& lines, const Glossary& g,
                                          const std::string& game, std::atomic<bool>& stop);
// The checked translations in the stdout of `claude -p --output-format json`; throws like claude_translate.
std::vector<std::string> parse_claude_reply(const std::string& reply, const std::vector<std::string>& lines);

struct HttpResult {
    unsigned status = 0;  // 0 = connection failed
    std::string body;
};
HttpResult http_request(const wchar_t* method, const wchar_t* host, int port, bool https, const std::wstring& path,
                        const std::string& contentType, const std::string& body, int timeoutMs = 30000);

// Tags/placeholders that must survive translation: <...>, {0}, Scribble [c_red], SmartFormat
// {Cards:plural:card|cards} (whole expression; only its branch text may change)
std::vector<std::string> find_tags(const std::string& s);
bool same_tags(const std::string& a, const std::string& b);
// same_tags, plus no stray bracket characters ({Sát thương}, [3]) and no CJK/Hangul/Thai/Cyrillic
// word the source doesn't have; what a translation must pass to be kept
bool translation_ok(const std::string& src, const std::string& out);
// Fails translation_ok only because paired style tags ({i}..{/i}, <b>..</b>) or pauses were dropped whole:
// the line still shows (without italics) - cosmetic, unlike a lost {0}/[name] or a broken tag.
bool style_lost_only(const std::string& src, const std::string& out);
// When style_lost_only: the source's pairs appended empty at the end ("... vàng.{i}{/i}") so every tag
// is there; otherwise `out` unchanged.
std::string append_lost_style(const std::string& src, const std::string& out);
