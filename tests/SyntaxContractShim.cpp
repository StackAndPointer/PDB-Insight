#include "PDBViewerGlobals.h"
#include "FontManager.h"
#include "LanguageManager.h"
#include "PDBParser.h"
#include <fstream>
#include <map>
#include <string>

ModuleInfo g_moduleInfo;
bool g_pdbLoaded = false;
ConfigManager::ConfigManager() = default;

ConfigManager& ConfigManager::GetInstance() {
    static ConfigManager instance;
    return instance;
}

HFONT FontManager::s_codeFont = nullptr;
HFONT FontManager::s_defaultFont = nullptr;
int FontManager::s_dpi = 96;
std::wstring FontManager::s_uiFontName;
std::wstring FontManager::s_codeFontName;

HFONT FontManager::GetCodeFont() { return nullptr; }
int FontManager::GetDPI() { return 96; }

namespace {
std::string ReadUtf8File(const char* path) {
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) return std::string();
    return std::string((std::istreambuf_iterator<char>(file)),
                       std::istreambuf_iterator<char>());
}

std::wstring Utf8ToWide(const std::string& text) {
    if (text.empty()) return std::wstring();
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                           static_cast<int>(text.size()),
                                           nullptr, 0);
    if (length <= 0) return std::wstring();
    std::wstring result(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(),
                        static_cast<int>(text.size()), result.data(), length);
    return result;
}

std::wstring DecodeJsonString(const std::wstring& value) {
    std::wstring decoded;
    decoded.reserve(value.size());
    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] != L'\\' || i + 1 >= value.size()) {
            decoded.push_back(value[i]);
            continue;
        }
        switch (value[++i]) {
        case L'n': decoded.push_back(L'\n'); break;
        case L'r': decoded.push_back(L'\r'); break;
        case L't': decoded.push_back(L'\t'); break;
        case L'"': decoded.push_back(L'"'); break;
        case L'\\': decoded.push_back(L'\\'); break;
        case L'/': decoded.push_back(L'/'); break;
        case L'b': decoded.push_back(L'\b'); break;
        case L'f': decoded.push_back(L'\f'); break;
        default: decoded.push_back(value[i]); break;
        }
    }
    return decoded;
}

// Loads the real i18n catalog so the generator's localized comments render the
// same text the application shows. The syntax contract then fails if a key the
// generator relies on is missing or renamed, which a fallback-only stub would
// hide.
std::map<std::wstring, std::wstring>& Catalog() {
    static std::map<std::wstring, std::wstring> catalog = [] {
        std::map<std::wstring, std::wstring> strings;
        const std::wstring content = Utf8ToWide(ReadUtf8File("i18n/en-US.json"));
        if (content.empty()) return strings;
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
            strings[key] =
                DecodeJsonString(content.substr(valueStart, pos - valueStart));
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

std::wstring PDBParser::CallingConventionToString(CallingConvention convention) {
    switch (convention) {
    case PDB_CALL_CDECL: return L"__cdecl";
    case PDB_CALL_STDCALL: return L"__stdcall";
    case PDB_CALL_FASTCALL: return L"__fastcall";
    case PDB_CALL_THISCALL: return L"__thiscall";
    case PDB_CALL_VECTORCALL: return L"__vectorcall";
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
