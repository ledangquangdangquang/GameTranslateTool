// Cross-platform font discovery for the Linux build. Resolves a requested family
// name (often a Windows font like "Constantia") to an installed font file that
// covers Vietnamese, so the GDI-based patchers can be reimplemented with stb_truetype.
#pragma once
#ifndef _WIN32
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace fontsys {

// Resolve `family` to a loadable font file + face index inside a .ttc/.otc collection.
// `bold`/`italic` are preferences, not hard requirements. Falls back to a serif or
// sans font with full Vietnamese coverage. Returns false only if no font is found at all.
bool find_font(const std::string& family, bool bold, bool italic, fs::path& outPath, int& outIndex,
               std::string* actualFamily = nullptr);

}  // namespace fontsys
#endif
