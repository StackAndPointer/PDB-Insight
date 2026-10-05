#include "SyntaxToken.h"

#include <algorithm>
#include <unordered_set>

namespace Syntax {
namespace {

constexpr int kLexicalPriority = 10;
constexpr int kSemanticPriority = 100;

struct Token {
    size_t begin = 0;
    size_t end = 0;
    SyntaxKind kind = SyntaxKind::Identifier;
    int priority = kLexicalPriority;
};

bool IsIdentStart(wchar_t c) {
    return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || c == L'_';
}

bool IsIdentChar(wchar_t c) {
    return IsIdentStart(c) || (c >= L'0' && c <= L'9');
}

bool IsDigit(wchar_t c) {
    return c >= L'0' && c <= L'9';
}

bool IsHexDigit(wchar_t c) {
    return IsDigit(c) || (c >= L'a' && c <= L'f') ||
           (c >= L'A' && c <= L'F');
}

bool IsBinaryDigit(wchar_t c) {
    return c == L'0' || c == L'1';
}

bool IsNumericSuffixChar(wchar_t c) {
    switch (c) {
    case L'u': case L'U':
    case L'l': case L'L':
    case L'f': case L'F':
    case L'z': case L'Z':
        return true;
    default:
        return false;
    }
}

bool IsPunctuation(wchar_t c) {
    switch (c) {
    case L'{': case L'}': case L'[': case L']': case L'(': case L')':
    case L';': case L',': case L'.': case L':': case L'?':
    case L'+': case L'-': case L'*': case L'/': case L'%':
    case L'&': case L'|': case L'^': case L'~': case L'!': case L'=':
    case L'<': case L'>':
        return true;
    default:
        return false;
    }
}

size_t ConsumeDigits(const std::wstring& text, size_t pos,
                     bool (*predicate)(wchar_t)) {
    while (pos < text.size() && predicate(text[pos])) ++pos;
    return pos;
}

size_t ConsumeNumericSuffix(const std::wstring& text, size_t pos) {
    while (pos < text.size() && IsNumericSuffixChar(text[pos])) ++pos;
    return pos;
}

size_t ConsumeExponent(const std::wstring& text, size_t pos) {
    if (pos >= text.size() || (text[pos] != L'e' && text[pos] != L'E')) {
        return pos;
    }
    ++pos;
    if (pos < text.size() && (text[pos] == L'+' || text[pos] == L'-')) ++pos;
    if (pos >= text.size() || !IsDigit(text[pos])) return pos;
    return ConsumeDigits(text, pos, IsDigit);
}

bool IsNumericLiteralBoundary(const std::wstring& text, size_t pos) {
    return pos >= text.size() || (!IsIdentChar(text[pos]) && text[pos] != L'.');
}

size_t SkipWhitespace(const std::wstring& text, size_t pos) {
    while (pos < text.size() && (text[pos] == L' ' || text[pos] == L'\t' ||
                                 text[pos] == L'\r' || text[pos] == L'\n')) {
        ++pos;
    }
    return pos;
}

bool IsQualifiedSeparator(const std::wstring& text, size_t pos) {
    return pos + 1 < text.size() && text[pos] == L':' && text[pos + 1] == L':';
}

struct Identifier {
    size_t begin = 0;
    size_t end = 0;
    std::wstring text;
};

class Lexer {
public:
    explicit Lexer(const std::wstring& sourceText) : m_text(sourceText) {}

    std::vector<Token> Run() {
        std::vector<Token> tokens;
        while (m_pos < m_text.size()) {
            const size_t begin = m_pos;
            const wchar_t c = m_text[m_pos];

            if (c == L'/' && m_pos + 1 < m_text.size() &&
                m_text[m_pos + 1] == L'/') {
                m_pos += 2;
                while (m_pos < m_text.size() && m_text[m_pos] != L'\r' &&
                       m_text[m_pos] != L'\n') {
                    ++m_pos;
                }
                Add(tokens, begin, m_pos, SyntaxKind::Comment);
                continue;
            }
            if (c == L'/' && m_pos + 1 < m_text.size() &&
                m_text[m_pos + 1] == L'*') {
                m_pos += 2;
                while (m_pos + 1 < m_text.size() &&
                       !(m_text[m_pos] == L'*' && m_text[m_pos + 1] == L'/')) {
                    ++m_pos;
                }
                m_pos = (std::min)(m_pos + 2, m_text.size());
                Add(tokens, begin, m_pos, SyntaxKind::Comment);
                continue;
            }
            if (c == L'"' || c == L'\'') {
                ScanQuoted(tokens, begin, c);
                continue;
            }
            if (IsDigit(c) ||
                (c == L'.' && m_pos + 1 < m_text.size() &&
                 IsDigit(m_text[m_pos + 1]))) {
                const size_t end = ScanNumber();
                if (end > m_pos && IsNumericLiteralBoundary(m_text, end)) {
                    Add(tokens, begin, end, SyntaxKind::Literal);
                    m_pos = end;
                    continue;
                }
            }
            if (IsIdentStart(c)) {
                const size_t end = ScanIdentifier();
                Add(tokens, begin, end, SyntaxKind::Identifier);
                m_pos = end;
                continue;
            }
            if (IsPunctuation(c)) {
                Add(tokens, begin, begin + 1, SyntaxKind::Punctuation);
            }
            ++m_pos;
        }
        return tokens;
    }

private:
    void Add(std::vector<Token>& tokens, size_t begin, size_t end,
             SyntaxKind kind, int priority = kLexicalPriority) {
        if (begin >= end || end > m_text.size()) return;
        tokens.push_back({ begin, end, kind, priority });
    }

    void ScanQuoted(std::vector<Token>& tokens, size_t begin, wchar_t quote) {
        size_t end = m_pos + 1;
        while (end < m_text.size()) {
            if (m_text[end] == L'\\' && end + 1 < m_text.size()) {
                end += 2;
            } else if (m_text[end++] == quote) {
                break;
            }
        }
        Add(tokens, begin, end, SyntaxKind::Literal);
        m_pos = end;
    }

    size_t ScanIdentifier() const {
        size_t end = m_pos + 1;
        while (end < m_text.size() && IsIdentChar(m_text[end])) ++end;
        return end;
    }

    size_t ScanNumber() const {
        size_t end = m_pos;
        if (m_text[end] == L'.') {
            end = ConsumeDigits(m_text, end + 1, IsDigit);
        } else if (end + 1 < m_text.size() && m_text[end] == L'0' &&
                   (m_text[end + 1] == L'x' || m_text[end + 1] == L'X')) {
            const size_t digits = end + 2;
            end = ConsumeDigits(m_text, digits, IsHexDigit);
            if (end == digits) return digits;
            return ConsumeNumericSuffix(m_text, end);
        } else if (end + 1 < m_text.size() && m_text[end] == L'0' &&
                   (m_text[end + 1] == L'b' || m_text[end + 1] == L'B')) {
            const size_t digits = end + 2;
            end = ConsumeDigits(m_text, digits, IsBinaryDigit);
            if (end == digits) return digits;
            return ConsumeNumericSuffix(m_text, end);
        } else {
            end = ConsumeDigits(m_text, end, IsDigit);
        }
        if (end < m_text.size() && m_text[end] == L'.') {
            end = ConsumeDigits(m_text, end + 1, IsDigit);
        }
        end = ConsumeExponent(m_text, end);
        return ConsumeNumericSuffix(m_text, end);
    }

    const std::wstring& m_text;
    size_t m_pos = 0;
};

std::vector<Identifier> CollectIdentifiers(
    const std::wstring& sourceText, const std::vector<Token>& tokens) {
    std::vector<Identifier> identifiers;
    for (const auto& token : tokens) {
        if (token.kind != SyntaxKind::Identifier) continue;
        identifiers.push_back({
            token.begin,
            token.end,
            sourceText.substr(token.begin, token.end - token.begin)
        });
    }
    return identifiers;
}

bool IsFunctionCandidate(const std::wstring& sourceText,
                         const std::vector<Identifier>& identifiers,
                         size_t index,
                         const std::unordered_set<std::wstring>& keywords,
                         const std::unordered_set<std::wstring>& functions) {
    const auto& identifier = identifiers[index];
    if (identifier.text.empty() ||
        keywords.find(identifier.text) != keywords.end()) {
        return false;
    }
    if (functions.find(identifier.text) != functions.end()) return true;
    const size_t after = SkipWhitespace(sourceText, identifier.end);
    return after < sourceText.size() && sourceText[after] == L'(';
}

std::vector<SyntaxKind> ClassifyIdentifiers(
    const std::wstring& sourceText,
    const std::vector<Identifier>& identifiers,
    const std::unordered_set<std::wstring>& keywords,
    const std::unordered_set<std::wstring>& types,
    const std::unordered_set<std::wstring>& functions) {
    std::vector<SyntaxKind> kinds(identifiers.size(), SyntaxKind::Identifier);
    for (size_t i = 0; i < identifiers.size(); ++i) {
        if (keywords.find(identifiers[i].text) != keywords.end()) {
            kinds[i] = SyntaxKind::Keyword;
        } else if (functions.find(identifiers[i].text) != functions.end() &&
                   types.find(identifiers[i].text) == types.end()) {
            kinds[i] = SyntaxKind::Function;
        } else if (types.find(identifiers[i].text) != types.end()) {
            kinds[i] = SyntaxKind::Type;
        }
    }

    for (size_t i = 0; i + 1 < identifiers.size(); ++i) {
        if (identifiers[i].end + 2 != identifiers[i + 1].begin ||
            !IsQualifiedSeparator(sourceText, identifiers[i].end)) {
            continue;
        }
        size_t chainEnd = i;
        while (chainEnd + 1 < identifiers.size() &&
               identifiers[chainEnd].end + 2 == identifiers[chainEnd + 1].begin &&
               IsQualifiedSeparator(sourceText, identifiers[chainEnd].end)) {
            ++chainEnd;
        }
        if (kinds[chainEnd] == SyntaxKind::Type) {
            for (size_t j = i; j < chainEnd; ++j) {
                if (kinds[j] == SyntaxKind::Identifier) {
                    kinds[j] = SyntaxKind::QualifiedIdentifier;
                }
            }
            i = chainEnd;
            continue;
        }
        for (size_t j = i; j <= chainEnd; ++j) {
            if (kinds[j] == SyntaxKind::Identifier) {
                kinds[j] = SyntaxKind::QualifiedIdentifier;
            }
        }
        i = chainEnd;
    }

    for (size_t i = 0; i < identifiers.size(); ++i) {
        const bool candidate = kinds[i] == SyntaxKind::Identifier ||
            kinds[i] == SyntaxKind::QualifiedIdentifier;
        if (candidate && IsFunctionCandidate(sourceText, identifiers, i,
                                             keywords, functions)) {
            kinds[i] = SyntaxKind::Function;
        }
    }
    return kinds;
}

void AddNamedTokens(std::vector<Token>& tokens, const std::wstring& sourceText,
                    const std::vector<std::wstring>& names,
                    SyntaxKind kind) {
    for (const auto& name : names) {
        if (name.empty()) continue;
        size_t from = 0;
        while (from < sourceText.size()) {
            const size_t pos = sourceText.find(name, from);
            if (pos == std::wstring::npos) break;
            const size_t end = pos + name.size();
            const bool left = pos == 0 || !IsIdentChar(sourceText[pos - 1]);
            const bool right = end >= sourceText.size() ||
                !IsIdentChar(sourceText[end]);
            if (left && right) {
                tokens.push_back({ pos, end, kind, kSemanticPriority });
            }
            from = (std::max)(end, pos + 1);
        }
    }
}

std::vector<SyntaxSpan> ResolveTokens(const std::vector<Token>& tokens,
                                      size_t textSize) {
    std::vector<Token> ordered = tokens;
    std::sort(ordered.begin(), ordered.end(),
              [](const Token& lhs, const Token& rhs) {
                  if (lhs.begin != rhs.begin) return lhs.begin < rhs.begin;
                  if (lhs.priority != rhs.priority) {
                      return lhs.priority > rhs.priority;
                  }
                  return lhs.end > rhs.end;
              });

    std::vector<size_t> boundaries;
    boundaries.reserve(ordered.size() * 2 + 2);
    boundaries.push_back(0);
    boundaries.push_back(textSize);
    for (const auto& token : ordered) {
        if (token.begin >= token.end || token.end > textSize) continue;
        boundaries.push_back(token.begin);
        boundaries.push_back(token.end);
    }
    std::sort(boundaries.begin(), boundaries.end());
    boundaries.erase(std::unique(boundaries.begin(), boundaries.end()),
                     boundaries.end());

    std::vector<SyntaxSpan> spans;
    for (size_t i = 0; i + 1 < boundaries.size(); ++i) {
        const size_t begin = boundaries[i];
        const size_t end = boundaries[i + 1];
        if (begin >= end) continue;
        const Token* winner = nullptr;
        for (const auto& token : ordered) {
            if (token.begin > begin) break;
            if (!(token.begin <= begin && end <= token.end)) continue;
            if (!winner || token.priority > winner->priority) winner = &token;
        }
        if (winner) spans.push_back({ begin, end, winner->kind });
    }
    return spans;
}

}  // namespace

std::vector<SyntaxSpan> Lex(const std::wstring& sourceText) {
    if (sourceText.empty()) return {};
    const auto tokens = Lexer(sourceText).Run();
    return ResolveTokens(tokens, sourceText.size());
}

std::vector<SyntaxSpan> Analyze(
    const std::wstring& sourceText,
    const std::vector<std::wstring>& knownTypeNames,
    const std::vector<std::wstring>& knownFunctionNames) {
    if (sourceText.empty()) return {};

    static const std::unordered_set<std::wstring> keywords = {
        L"class", L"struct", L"union", L"public", L"protected", L"private",
        L"const", L"static", L"virtual", L"inline", L"explicit",
        L"if", L"else", L"for", L"while", L"do", L"switch", L"case", L"default",
        L"break", L"continue", L"return", L"true", L"false", L"NULL", L"nullptr",
        L"typedef", L"enum", L"template", L"typename", L"namespace", L"using",
        L"new", L"delete", L"this", L"friend", L"operator", L"sizeof", L"typeid",
        L"__cdecl", L"__stdcall", L"__fastcall", L"__vectorcall", L"__thiscall"
    };

    static const std::unordered_set<std::wstring> basicTypes = {
        L"void", L"int", L"char", L"bool", L"float", L"double", L"long", L"short",
        L"unsigned", L"signed", L"wchar_t", L"char16_t", L"char32_t",
        L"int8_t", L"int16_t", L"int32_t", L"int64_t", L"uint8_t", L"uint16_t",
        L"uint32_t", L"uint64_t", L"size_t", L"ptrdiff_t", L"intptr_t", L"uintptr_t",
        L"DWORD", L"WORD", L"BYTE", L"LONG", L"ULONG", L"BOOL", L"HRESULT",
        L"LPVOID", L"LPCVOID", L"LPSTR", L"LPCSTR", L"LPWSTR", L"LPCWSTR",
        L"HANDLE", L"HWND", L"HINSTANCE", L"HMODULE", L"HDWP", L"HRGN"
    };

    std::unordered_set<std::wstring> types = basicTypes;
    for (const auto& name : knownTypeNames) {
        if (name.empty()) continue;
        types.insert(name);
        const size_t templatePos = name.find(L'<');
        if (templatePos != std::wstring::npos && templatePos > 0) {
            types.insert(name.substr(0, templatePos));
        }
        const size_t scopePos = name.rfind(L"::");
        if (scopePos != std::wstring::npos) {
            types.insert(name.substr(scopePos + 2));
        }
    }

    std::unordered_set<std::wstring> functions;
    for (const auto& name : knownFunctionNames) {
        if (name.empty()) continue;
        functions.insert(name);
        const size_t scopePos = name.rfind(L"::");
        if (scopePos != std::wstring::npos) {
            functions.insert(name.substr(scopePos + 2));
        }
        const size_t parenPos = name.find(L'(');
        if (parenPos != std::wstring::npos) {
            functions.insert(name.substr(0, parenPos));
        }
    }

    std::vector<Token> tokens = Lexer(sourceText).Run();
    const std::vector<Identifier> identifiers =
        CollectIdentifiers(sourceText, tokens);
    const std::vector<SyntaxKind> kinds =
        ClassifyIdentifiers(sourceText, identifiers, keywords, types, functions);
    for (size_t i = 0; i < identifiers.size(); ++i) {
        if (kinds[i] == SyntaxKind::Identifier) continue;
        size_t end = identifiers[i].end;
        if ((kinds[i] == SyntaxKind::Type || kinds[i] == SyntaxKind::Keyword) &&
            end < sourceText.size() && sourceText[end] == L'<') {
            size_t templateEnd = end + 1;
            int depth = 1;
            while (templateEnd < sourceText.size() && depth > 0) {
                if (sourceText[templateEnd] == L'<') ++depth;
                else if (sourceText[templateEnd] == L'>') --depth;
                ++templateEnd;
            }
            if (depth == 0) end = templateEnd;
        }
        tokens.push_back({ identifiers[i].begin, end, kinds[i],
                           kLexicalPriority + 1 });
    }
    AddNamedTokens(tokens, sourceText, knownTypeNames, SyntaxKind::Type);
    AddNamedTokens(tokens, sourceText, knownFunctionNames, SyntaxKind::Function);
    return ResolveTokens(tokens, sourceText.size());
}

}  // namespace Syntax
