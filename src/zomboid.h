// Project Zomboid bitmap fonts: AngelCode BMFont text .fnt + PNG pages (media/fonts and media/fonts/EN/<scale>).
// The Latin fonts have ư ơ ă đ and the combining marks, but none of U+1EA0-U+1EF9 (ạ ả ấ ... ỹ).
#pragma once
#include <functional>
#include <string>

#include "bytes.h"

// Adds the missing Vietnamese letters to every unicode bitmap font in fontsDir (top level) and fontsDir/EN/**,
// each composed from the font's own glyphs: the base letter plus its combining mark (or the accent cut
// from à/á/ã, the dot from '.'). They go on new pages "<font>_<page id>.png" - the game's own naming -
// so the existing pages are never touched; the .fnt is rebuilt from its .bak. Returns fonts changed.
int pz_patch_fonts(const fs::path& fontsDir, const std::function<void(const std::string&)>& log);

// Puts every .fnt back from its .bak and deletes the pages pz_patch_fonts added. Returns fonts restored.
int pz_restore_fonts(const fs::path& fontsDir, const std::function<void(const std::string&)>& log);
