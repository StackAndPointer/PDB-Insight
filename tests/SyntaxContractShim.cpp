#include "PDBViewerGlobals.h"
#include "FontManager.h"
#include "LanguageManager.h"
#include "PDBParser.h"
#include <fstream>
#include <map>

ModuleInfo g_moduleInfo;
bool g_pdbLoaded = false;

HFONT FontManager::s_codeFont = nullptr;
HFONT FontManager::s_defaultFont = nullptr;
int FontManager::s_dpi = 96;
std::wstring FontManager::s_uiFontName;
std::wstring FontManager::s_codeFontName;

HFONT FontManager::GetCodeFont() { return nullptr; }
int FontManager::GetDPI() { return 96; }

namespace {
// Loads the real i18n catalog so the generator's localized comments render the
// same text the application shows. The syntax contract then fails if a key the
// generator relies on is missing or renamed, which a fallback-only stub would
// hide.
std::map<std::wstring, std::wstring>& Catalog() {
    static std::map<std::wstring, std::wstring> catalog = [] {
        std::map<std::wstring, std::wstring> strings;
        std::wifstream file("i18n/en-US.json");
        if (!file.is_open()) return strings;
        std::wstring content((std::istreambuf_iterator<wchar_t>(file)),
                             std::istreambuf_iterator<wchar_t>());
        size_t pos = 0;
        while (pos < content.size()) {
            pos = content.find(L'"', pos);
            if (pos == std::wstring::npos) break;
            const size_t keyStart = pos + 1;
            pos = content.find(L'"', keyStart);
            if (pos == std::wstring::npos) break;
            const std::wstring key = content.substr(keyStart, pos - keyStart);
            pos = content.find(L':', pos);
            if (pos == std::wstring::npos) break;
            pos = content.find(L'"', pos);
            if (pos == std::wstring::npos) break;
            const size_t valueStart = pos + 1;
            pos = content.find(L'"', valueStart);
            if (pos == std::wstring::npos) break;
            strings[key] = content.substr(valueStart, pos - valueStart);
            ++pos;
        }
        return strings;
    }();
    return catalog;
}
}  // namespace

LanguageManager& LanguageManager::GetInstance() {
    static LanguageManager instance;
    return instance;
}

std::wstring LanguageManager::GetString(const std::wstring& key, const std::wstring& defaultValue) {
    const auto it = Catalog().find(key);
    return it != Catalog().end() ? it->second : defaultValue;
}

std::wstring PDBParser::AccessTypeToString(AccessType access) {
    switch (access) {
    case PDB_ACCESS_PUBLIC: return L"public";
    case PDB_ACCESS_PROTECTED: return L"protected";
    case PDB_ACCESS_PRIVATE: return L"private";
    default: return L"";
    }
}

// Minimal signature builder: the function header-view document emits the
// parser's signature text, so the contract build needs the symbol. Returning a
// deterministic C-like signature keeps the view tests independent of the DIA
// decorator.
std::wstring PDBParser::GenerateFunctionSignature(const FunctionInfo& funcInfo) {
    std::wstring signature = funcInfo.returnType.empty() ? L"void"
                                                         : funcInfo.returnType;
    signature += L" " + funcInfo.name + L"(";
    for (size_t i = 0; i < funcInfo.parameters.size(); ++i) {
        if (i > 0) signature += L", ";
        signature += funcInfo.parameters[i].type;
        if (!funcInfo.parameters[i].name.empty()) {
            signature += L" " + funcInfo.parameters[i].name;
        }
    }
    signature += L")";
    return signature;
}
