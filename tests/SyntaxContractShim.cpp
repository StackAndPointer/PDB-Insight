#include "PDBViewerGlobals.h"
#include "FontManager.h"
#include "LanguageManager.h"
#include "PDBParser.h"

ModuleInfo g_moduleInfo;
bool g_pdbLoaded = false;

HFONT FontManager::s_codeFont = nullptr;
HFONT FontManager::s_defaultFont = nullptr;
int FontManager::s_dpi = 96;
std::wstring FontManager::s_uiFontName;
std::wstring FontManager::s_codeFontName;

HFONT FontManager::GetCodeFont() { return nullptr; }
int FontManager::GetDPI() { return 96; }

// Minimal language stub: syntax contract tests exercise the generator's
// annotation path, which reads localized comments. Returning the fallback keeps
// the tests independent of resource files and the real language loader.
LanguageManager& LanguageManager::GetInstance() {
    static LanguageManager instance;
    return instance;
}

std::wstring LanguageManager::GetString(const std::wstring&, const std::wstring& defaultValue) {
    return defaultValue;
}

std::wstring PDBParser::AccessTypeToString(AccessType access) {
    switch (access) {
    case PDB_ACCESS_PUBLIC: return L"public";
    case PDB_ACCESS_PROTECTED: return L"protected";
    case PDB_ACCESS_PRIVATE: return L"private";
    default: return L"";
    }
}
