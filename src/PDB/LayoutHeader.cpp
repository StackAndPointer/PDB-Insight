#include "LayoutHeader.h"
#include "PDBHeaderGenerator.h"
#include "TypeOverrideStore.h"
#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace {
using Text = std::wstring;
using Size = ULONGLONG;

Text Comment(Text text) {
    for (auto& c : text) if (c < 32 || c == L'\\') c = L' ';
    return text;
}

Text Identifier(const Text& spelling) {
    Text result;
    for (auto c : spelling) {
        if ((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
            (c >= L'0' && c <= L'9')) result += c;
        else if (!result.empty() && result.back() != L'_') result += L'_';
        if (result.size() >= 96) break;
    }
    while (!result.empty() && result.back() == L'_') result.pop_back();
    if (result.empty()) return L"unnamed";
    static const Text reserved =
        L" alignas alignof and and_eq asm auto bitand bitor bool break case catch char char8_t "
        L"char16_t char32_t class compl concept const consteval constexpr constinit const_cast "
        L"continue co_await co_return co_yield decltype default delete do double dynamic_cast "
        L"else enum explicit export extern false float for friend goto if inline int long mutable "
        L"namespace new noexcept not not_eq nullptr operator or or_eq private protected public "
        L"register reinterpret_cast requires return short signed sizeof static static_assert "
        L"static_cast struct switch template this thread_local throw true try typedef typeid "
        L"typename union unsigned using virtual void volatile wchar_t while xor xor_eq "
        L"std offsetof NULL EOF ptr32 ptr64 pdb_layout interface near far small min max ";
    if (iswdigit(result.front()) || reserved.find(L" " + result + L" ") != Text::npos)
        result = L"pdb_" + result;
    return result;
}

Text Unique(const Text& name, std::set<Text>& used) {
    Text id = name;
    for (size_t i = 2; !used.insert(id).second; ++i)
        id = name + L"_" + std::to_wstring(i);
    return id;
}

Text Integer(Size size, bool sign) {
    if (size != 1 && size != 2 && size != 4 && size != 8) return {};
    return Text(sign ? L"std::int" : L"std::uint") + std::to_wstring(size * 8) + L"_t";
}

struct Field {
    Size offset;
    Size size;
    Text name;
    Text declaration;
    Size alignment = 1;
    DWORD bit = 0;
    DWORD width = 0;
};

Size RoundUp(Size offset, Size alignment) {
    return (offset + alignment - 1) / alignment * alignment;
}

// Write the declarations and checks incrementally. The assertions go at the
// end of the header so they don't get in the way when browsing definitions.
class Output {
    Text target, temp, appendix;
    std::ofstream body, checks;
    static bool Flush(std::wostringstream& source, std::ofstream& file) {
        auto s = source.str();
        source.str(L"");
        if (s.empty()) return true;
        int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                    nullptr, 0, nullptr, nullptr);
        if (n <= 0) return false;
        std::string bytes(n, '\0');
        if (!WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                 bytes.data(), n, nullptr, nullptr)) return false;
        return file.write(bytes.data(), n).good();
    }
public:
    explicit Output(const Text& path) : target(path),
        temp(path + L".tmp-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
             std::to_wstring(GetCurrentThreadId())), appendix(temp + L".checks"),
        body(temp, std::ios::binary), checks(appendix, std::ios::binary) {}
    ~Output() {
        if (body.is_open()) body.close();
        if (checks.is_open()) checks.close();
        DeleteFileW(appendix.c_str());
        DeleteFileW(temp.c_str());
    }
    bool Append(std::wostringstream& text, std::wostringstream& tests) {
        return body && checks && Flush(text, body) && Flush(tests, checks);
    }
    bool Commit() {
        checks.close();
        if (!checks) return false;
        std::ifstream tests(appendix, std::ios::binary);
        if (!tests) return false;
        body << "\n// Layout checks\n";
        if (tests.peek() != EOF) body << tests.rdbuf();
        body << "} // namespace pdb_layout\n#pragma pack(pop)\n";
        body.close();
        return body && MoveFileExW(temp.c_str(), target.c_str(),
                                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
};

class Writer {
    std::vector<const ClassInfo*> rows;
    std::map<Text, const ClassInfo*> definitions;
    std::map<const ClassInfo*, Text> ids;
    std::map<const ClassInfo*, Size> alignments;
    std::map<Text, std::pair<Text, Size>> enums;
    std::set<Text> typeNames;
    std::set<const ClassInfo*> active, emitted;
    std::wostringstream out, checks;

    // Emit by-value dependencies before owners. A pointer dependency only
    // needs its forward declaration; never walk a cycle through a pointer.
    Text FieldType(const TypeRef& type, Size size, Text& suffix, Size& alignment) {
        if (type.kind == TypeRefKind::Array && type.child && type.arrayCount &&
            size % type.arrayCount == 0) {
            suffix += L"[" + std::to_wstring(type.arrayCount) + L"]";
            return FieldType(*type.child, size / type.arrayCount, suffix, alignment);
        }
        alignment = size;
        if ((type.kind == TypeRefKind::Pointer || type.kind == TypeRefKind::Reference) &&
            (size == 4 || size == 8)) {
            Text target = L"void";
            if (type.child && type.child->kind == TypeRefKind::Named) {
                const auto found = definitions.find(type.child->name);
                if (found != definitions.end()) target = ids.at(found->second);
                else if (type.child->name == L"int" || type.child->name == L"float" ||
                         type.child->name == L"double" || type.child->name == L"char" ||
                         type.child->name == L"unsigned char") target = type.child->name;
                if (type.child->isConst) target = L"const " + target;
            }
            return (size == 4 ? L"ptr32<" : L"ptr64<") + target + L">";
        }
        if (type.kind != TypeRefKind::Named) return {};
        const auto& name = type.name;
        if (name == L"float" && size == 4) return L"float";
        if (name == L"double" && size == 8) return L"double";
        if (name == L"char" && size == 1) return L"char";
        if (name == L"bool" && size == 1) return L"bool";
        if ((name == L"int" || name == L"unsigned int") && size == 4) return name;
        if ((name == L"short" || name == L"unsigned short") && size == 2) return name;
        if ((name == L"signed char" || name == L"unsigned char") && size == 1) return name;
        if (name == L"int" || name == L"short" || name == L"long" ||
            name == L"long long" || name == L"signed char" || name == L"__int64")
            return Integer(size, true);
        if (name.find(L"unsigned ") == 0 || name == L"wchar_t") return Integer(size, false);
        const auto e = enums.find(name);
        if (e != enums.end() && e->second.second == size) return e->second.first;
        auto found = definitions.find(name);
        if (found != definitions.end() && found->second->size == size &&
            !active.count(found->second) && active.size() < 64) {
            Emit(*found->second);
            alignment = alignments.at(found->second);
            return ids.at(found->second);
        }
        return {};
    }

    void Members(const ClassInfo& owner, const Text& id, Size origin, Size total, std::vector<Field>& fields,
                 std::set<Text>& used, std::wostringstream& notes) {
        for (const auto& m : owner.members) {
            if (m.isStatic) continue;
            const Size offset = origin + m.offset;
            if (m.offset < 0 || offset >= total || m.typeSize > total - offset) {
                notes << L"    // missing or inconsistent extent: " << Comment(m.name) << L"\n";
                continue;
            }
            if (m.anonymousType && m.name.empty() && !m.anonymousType->members.empty()) {
                Members(*m.anonymousType, id, offset, total, fields, used, notes);
                continue;
            }
            if (!m.typeSize) {
                notes << L"    // unknown size: " << Comment(m.name) << L"\n";
                continue;
            }
            Text name = Unique(Identifier(m.name), used);
            Text suffix;
            Size alignment = m.typeSize;
            const bool bitfield = m.isBitfield && m.bitSize && m.bitSize <= 64 &&
                m.bitPosition + m.bitSize <= m.typeSize * 8 && !Integer(m.typeSize, false).empty();
            Text spelling;
            if (bitfield) {
                spelling = Integer(m.typeSize, m.type == L"int" || m.type == L"short" ||
                    m.type == L"long" || m.type == L"long long");
            } else if (m.anonymousType && m.anonymousType->size == m.typeSize) {
                spelling = Unique(Identifier(id + L"_" + name), typeNames);
                alignment = EmitBody(*m.anonymousType, spelling);
            } else {
                spelling = FieldType(m.typeRef, m.typeSize, suffix, alignment);
            }
            Text decl;
            if (spelling.empty()) {
                alignment = 1;
                decl = L"std::byte " + name + L"[" + std::to_wstring(m.typeSize) +
                    L"]; // opaque: " + Comment(m.type);
            } else {
                decl = spelling + L" " + name + suffix;
                if (bitfield) decl += L" : " + std::to_wstring(m.bitSize);
                decl += L";";
                if (spelling.find(L"<void>") != Text::npos || m.name != name)
                    decl += L" // " + Comment(m.type + L" " + m.name);
            }
            if (m.offsetReconstructed) decl += L" // inferred offset";
            fields.push_back({offset, m.typeSize, name, decl, alignment,
                              m.bitPosition, bitfield ? m.bitSize : 0});
        }
    }

    void Emit(const ClassInfo& row) {
        if (!row.size || emitted.count(&row)) return;
        active.insert(&row);
        RecordView view(row);
        alignments[&row] = EmitBody(view.get(), ids.at(&row));
        active.erase(&row);
        emitted.insert(&row);
    }

    Size EmitBody(const ClassInfo& type, const Text& id) {
        std::vector<Field> fields;
        std::set<Text> used{id};
        std::wostringstream notes;
        for (const auto& base : type.baseClasses) {
            auto found = definitions.find(base.name);
            if (found == definitions.end() || !found->second->size || base.offset < 0 ||
                base.inheritanceType == PDB_INHERITANCE_VIRTUAL ||
                Size(base.offset) + found->second->size > type.size ||
                active.count(found->second) || active.size() >= 64) {
                notes << L"    // base not placed: " << Comment(base.name) << L"\n";
                continue;
            }
            Emit(*found->second);
            Text name = Unique(L"base_" + Identifier(base.name), used);
            fields.push_back({Size(base.offset), found->second->size, name,
                L"pdb_layout::" + ids.at(found->second) + L" " + name + L";", alignments.at(found->second)});
        }
        Members(type, id, 0, type.size, fields, used, notes);
        std::stable_sort(fields.begin(), fields.end(), [](const Field& a, const Field& b) {
            return a.offset < b.offset;
        });
        // Use normal alignment unless a real field offset or the final size
        // rules it out. Explicit gaps are only for bytes not supplied by C++.
        Size pack = 8, alignment = 1;
        for (const auto& f : fields) {
            while (pack > 1 && (f.offset % (std::min)(pack, f.alignment) ||
                                type.size % (std::min)(pack, f.alignment))) pack /= 2;
            alignment = (std::max)(alignment, f.alignment);
        }
        alignment = (std::min)(pack, alignment);
        out << L"\n";
        if (!type.name.empty() && type.name != id) out << L"// " << Comment(type.name) << L"\n";
        if (pack < 8) out << L"#pragma pack(push, " << pack << L")\n";
        out << (type.isUnion ? L"union " : L"struct ") << id << L" {\n" << notes.str();
        Size cursor = 0;
        auto pad = [&](Size start, Size offset, Size align, const Text& indent) {
            if (offset > RoundUp(start, align))
                out << indent << L"std::byte " << Unique(L"reserved_" + std::to_wstring(start), used)
                    << L"[" << offset - start << L"];\n";
        };
        // DIA can flatten an entire anonymous struct inside a union. Partition
        // each connected overlap into non-overlapping sequences, e.g.
        // [0,8), [0,4), [4,8) -> union { double d; struct { int x,y; }; }.
        bool unionBody = false;
        Size extent = 0;
        if (type.isUnion) {
            for (const auto& f : fields) {
                if (f.offset && f.offset >= extent) unionBody = true;
                extent = (std::max)(extent, f.offset + f.size);
            }
        }
        if (unionBody) out << L"    struct {\n";
        const Text indent = unionBody ? L"        " : L"    ";
        for (size_t i = 0; i < fields.size();) {
            const Size offset = fields[i].offset;
            Size end = offset + fields[i].size;
            Size groupAlign = 1;
            std::vector<std::vector<const Field*>> lanes;
            while (i < fields.size() && fields[i].offset < end) {
                const auto& f = fields[i++];
                end = (std::max)(end, f.offset + f.size);
                groupAlign = (std::max)(groupAlign, (std::min)(pack, f.alignment));
                auto lane = std::find_if(lanes.rbegin(), lanes.rend(), [&](const auto& seq) {
                    const auto& prev = *seq.back();
                    if (prev.width && f.width && f.offset == prev.offset && f.size == prev.size)
                        return f.bit >= prev.bit + prev.width;
                    return prev.offset + prev.size <= f.offset;
                });
                if (lane == lanes.rend()) lanes.push_back({&f});
                else lane->push_back(&f);
            }
            pad(cursor, offset, groupAlign, indent);
            const bool overlay = (!type.isUnion || unionBody) && lanes.size() > 1;
            if (overlay) out << indent << L"union {\n";
            const Text inner = overlay ? indent + L"    " : indent;
            for (const auto& lane : lanes) {
                const bool sequence = (overlay || (type.isUnion && !unionBody)) &&
                    (lane.size() > 1 || lane.front()->offset != offset ||
                     (lane.front()->width && lane.front()->bit));
                if (sequence) out << inner << L"struct {\n";
                const Text prefix = sequence ? inner + L"    " : inner;
                Size pos = offset;
                DWORD bitCursor = 0;
                for (const auto* field : lane) {
                    if (field->offset >= pos) {
                        pad(pos, field->offset, (std::min)(pack, field->alignment), prefix);
                        bitCursor = 0;
                    }
                    if (field->width && field->bit > bitCursor)
                        out << prefix << Integer(field->size, false) << L" : " << field->bit - bitCursor << L";\n";
                    bitCursor = field->bit + field->width;
                    out << prefix << field->declaration << L"\n";
                    pos = field->offset + field->size;
                    if (!field->width)
                        checks << L"static_assert(offsetof(" << id << L", " << field->name
                               << L") == " << field->offset << L");\n";
                }
                if (sequence) out << inner << L"};\n";
            }
            if (overlay) out << indent << L"};\n";
            cursor = RoundUp(end, groupAlign);
        }
        if (type.isUnion && !unionBody && cursor < type.size) cursor = 0;
        if (cursor || type.size > 1) pad(cursor, type.size, alignment, indent);
        if (unionBody) out << L"    };\n";
        out << L"};\n";
        if (pack < 8) out << L"#pragma pack(pop)\n";
        checks << L"static_assert(sizeof(" << id << L") == " << type.size << L");\n";
        return alignment;
    }
public:
    explicit Writer(const ModuleInfo& module) {
        out << L"// C++17 storage layouts, not callable interfaces.\n#pragma once\n"
            << L"#include <cstddef>\n#include <cstdint>\n#include <type_traits>\n\n"
            << L"#pragma pack(push, 8)\nnamespace pdb_layout {\n"
            << L"template<class T> using ptr32 = std::conditional_t<sizeof(void*) == 4, T*, std::uint32_t>;\n"
            << L"template<class T> using ptr64 = std::conditional_t<sizeof(void*) == 8, T*, std::uint64_t>;\n\n";
        for (auto group : {&module.classes, &module.structs, &module.unions}) {
            for (const auto& type : *group) {
                rows.push_back(&type);
                const auto name = TypeOverrideStore::GetInstance().ResolveName(type.name);
                ids[&type] = Unique(Identifier(name), typeNames);
                out << (type.isUnion ? L"union " : L"struct ") << ids.at(&type)
                    << (type.size ? L";\n" : L"; // unknown size\n");
                auto& best = definitions[type.name];
                if (!best || (!best->size && type.size)) best = &type;
            }
        }
        for (const auto& e : module.enums) {
            const auto id = Unique(Identifier(e.name), typeNames);
            const auto& base = e.underlyingType;
            const Size width = base.find(L"char") != Text::npos ? 1 :
                base.find(L"short") != Text::npos ? 2 :
                base.find(L"64") != Text::npos || base.find(L"long long") != Text::npos ? 8 : 4;
            const Text storage = Integer(width, base.find(L"unsigned") == Text::npos);
            enums.emplace(e.name, std::make_pair(id, width));
            out << L"\nenum class " << id << L" : " << storage << L" {\n";
            std::set<Text> names;
            for (const auto& v : e.values) {
                out << L"    " << Unique(Identifier(v.name), names) << L" = static_cast<"
                    << storage << L">(0x" << std::hex << Size(v.value) << std::dec << L"ULL),\n";
            }
            out << L"};\n";
        }
    }

    bool WriteFile(const Text& path) {
        Output output(path);
        for (const auto* row : rows) {
            Emit(*row);
            if (out.tellp() >= std::streamoff(65536) && !output.Append(out, checks)) return false;
        }
        return output.Append(out, checks) && output.Commit();
    }
};
}

bool LayoutHeader::Write(const ModuleInfo& module, const std::wstring& path) {
    return Writer(module).WriteFile(path);
}
