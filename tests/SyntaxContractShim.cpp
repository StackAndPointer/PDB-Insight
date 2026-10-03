#include "PDBViewerGlobals.h"
#include "FontManager.h"

ModuleInfo g_moduleInfo;
bool g_pdbLoaded = false;

HFONT FontManager::s_codeFont = nullptr;
HFONT FontManager::s_defaultFont = nullptr;
int FontManager::s_dpi = 96;
std::wstring FontManager::s_uiFontName;
std::wstring FontManager::s_codeFontName;

HFONT FontManager::GetCodeFont() { return nullptr; }
int FontManager::GetDPI() { return 96; }
