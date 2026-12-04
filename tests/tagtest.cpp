// Offline checks of translation_ok rules for style pairs (no model needed).
//   g++ -std=c++17 -Isrc tests/tagtest.cpp src/translate.cpp src/json.cpp src/bytes.cpp -static -lwinhttp -o build/tagtest.exe
#include <cassert>
#include <cstdio>

#include "translate.h"

int main() {
    // the model wrapped the ellipsis instead of the word
    assert(!translation_ok("you should be {i}eaten{/i}…", "bạn nên bị ăn thịt… {i}…{/i}"));
    assert(translation_ok("you should be {i}eaten{/i}", "bạn nên bị {i}ăn thịt{/i}"));
    assert(translation_ok("{i}…{/i} hm", "{i}…{/i} ừm"));  // source had it too
    assert(!translation_ok("I {i}crushed{/i} him", "Tôi đánh bại hắn"));  // tag lost
    // italics dropped whole = cosmetic; a lost value or an emptied link is a real error
    assert(style_lost_only("I {i}crushed{/i} him", "Tôi đánh bại hắn"));
    assert(!style_lost_only("Hi [name], {i}run{/i}", "Chào, chạy"));
    assert(!style_lost_only("in the {a=[url]}documentation{/a}.", "trong tài liệu {a=[url]}{/a}."));
    assert(!style_lost_only("I {i}crushed{/i} him", "Tôi {i}đánh{/i} hắn"));  // ok, not lost
    // unrecoverable italics: empty pairs appended, which passes the check
    assert(append_lost_style("I {i}love{/i} {b}gold{/b}", "Tôi rất thích vàng") == "Tôi rất thích vàng{i}{/i}{b}{/b}");
    assert(translation_ok("I {i}love{/i} {b}gold{/b}", "Tôi rất thích vàng{i}{/i}{b}{/b}"));
    assert(append_lost_style("Hi [name], {i}run{/i}", "Chào, chạy") == "Chào, chạy");  // real error: untouched
    std::puts("tagtest OK");
    return 0;
}
