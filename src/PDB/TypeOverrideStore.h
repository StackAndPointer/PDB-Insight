#pragma once

#include <string>
#include <unordered_map>
#include <vector>

// User-supplied type-recovery corrections. The store maps a PDB type spelling
// to a corrected spelling, and optionally to a full replacement declaration for
// types DIA cannot reconstruct on its own. It is the data model behind the
// type-recovery workbench: the GUI or CLI can record a rename, and every
// header and structured export resolves names through this store.
struct TypeOverride {
    std::wstring renamed;
    std::wstring declaration;
};

class TypeOverrideStore {
public:
    static TypeOverrideStore& GetInstance();

    void Clear();
    void SetOverride(const std::wstring& originalName, const std::wstring& renamed,
                     const std::wstring& declaration = L"");
    bool HasOverride(const std::wstring& originalName) const;
    std::wstring ResolveName(const std::wstring& originalName) const;
    TypeOverride Resolve(const std::wstring& originalName) const;
    size_t Size() const { return m_overrides.size(); }
    std::vector<std::pair<std::wstring, TypeOverride>> Entries() const;

    bool Load(const std::wstring& filePath);
    bool Save(const std::wstring& filePath) const;
    bool ApplyRenameSpec(const std::wstring& spec);
    bool ApplyDeclarationSpec(const std::wstring& spec);

private:
    TypeOverrideStore() = default;

    std::unordered_map<std::wstring, TypeOverride> m_overrides;
};
