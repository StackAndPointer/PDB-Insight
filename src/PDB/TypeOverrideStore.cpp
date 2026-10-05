#include "TypeOverrideStore.h"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace {
std::wstring Trim(const std::wstring& value) {
    const size_t begin = value.find_first_not_of(L" \t\r\n");
    if (begin == std::wstring::npos) return L"";
    const size_t end = value.find_last_not_of(L" \t\r\n");
    return value.substr(begin, end - begin + 1);
}
}

TypeOverrideStore& TypeOverrideStore::GetInstance() {
    static TypeOverrideStore store;
    return store;
}

void TypeOverrideStore::Clear() {
    m_overrides.clear();
}

void TypeOverrideStore::SetOverride(const std::wstring& originalName,
                                    const std::wstring& renamed,
                                    const std::wstring& declaration) {
    if (originalName.empty()) return;
    TypeOverride entry;
    entry.renamed = Trim(renamed);
    entry.declaration = Trim(declaration);
    if (entry.renamed.empty() && entry.declaration.empty()) {
        m_overrides.erase(originalName);
        return;
    }
    m_overrides[originalName] = std::move(entry);
}

bool TypeOverrideStore::HasOverride(const std::wstring& originalName) const {
    return m_overrides.find(originalName) != m_overrides.end();
}

std::wstring TypeOverrideStore::ResolveName(const std::wstring& originalName) const {
    const auto it = m_overrides.find(originalName);
    if (it == m_overrides.end() || it->second.renamed.empty()) return originalName;
    return it->second.renamed;
}

TypeOverride TypeOverrideStore::Resolve(const std::wstring& originalName) const {
    const auto it = m_overrides.find(originalName);
    if (it == m_overrides.end()) return TypeOverride{};
    return it->second;
}

std::vector<std::pair<std::wstring, TypeOverride>> TypeOverrideStore::Entries() const {
    std::vector<std::pair<std::wstring, TypeOverride>> entries(m_overrides.begin(),
                                                               m_overrides.end());
    std::sort(entries.begin(), entries.end(),
              [](const auto& lhs, const auto& rhs) { return lhs.first < rhs.first; });
    return entries;
}

bool TypeOverrideStore::Load(const std::wstring& filePath) {
    std::wifstream in(filePath);
    if (!in.is_open()) return false;
    std::unordered_map<std::wstring, TypeOverride> loaded;
    std::wstring line;
    while (std::getline(in, line)) {
        const std::wstring trimmed = Trim(line);
        if (trimmed.empty() || trimmed.rfind(L"//", 0) == 0) continue;
        const size_t separator = trimmed.find(L'=');
        if (separator == std::wstring::npos) continue;
        const std::wstring original = Trim(trimmed.substr(0, separator));
        const std::wstring renamed = Trim(trimmed.substr(separator + 1));
        if (original.empty() || renamed.empty()) continue;
        TypeOverride entry;
        entry.renamed = renamed;
        loaded[original] = std::move(entry);
    }
    m_overrides = std::move(loaded);
    return true;
}

bool TypeOverrideStore::Save(const std::wstring& filePath) const {
    std::wofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    out << L"// PDB Insight type overrides: Original=Renamed\r\n";
    for (const auto& entry : Entries()) {
        if (entry.second.renamed.empty()) continue;
        out << entry.first << L"=" << entry.second.renamed << L"\r\n";
    }
    return true;
}

bool TypeOverrideStore::ApplyRenameSpec(const std::wstring& spec) {
    const size_t separator = spec.find(L'=');
    if (separator == std::wstring::npos) return false;
    const std::wstring original = Trim(spec.substr(0, separator));
    const std::wstring renamed = Trim(spec.substr(separator + 1));
    if (original.empty() || renamed.empty()) return false;
    TypeOverride existing = Resolve(original);
    SetOverride(original, renamed, existing.declaration);
    return true;
}

bool TypeOverrideStore::ApplyDeclarationSpec(const std::wstring& spec) {
    const size_t separator = spec.find(L'=');
    if (separator == std::wstring::npos) return false;
    const std::wstring original = Trim(spec.substr(0, separator));
    const std::wstring declaration = Trim(spec.substr(separator + 1));
    if (original.empty() || declaration.empty()) return false;
    TypeOverride existing = Resolve(original);
    SetOverride(original, existing.renamed, declaration);
    return true;
}
