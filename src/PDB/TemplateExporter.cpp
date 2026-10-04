#include "TemplateExporter.h"
#include "TypeLayoutModel.h"
#include "PDBExporter.h"
#include <windows.h>
#include <fstream>
#include <sstream>
#include <algorithm>

namespace {
std::wstring ExpandMember(const TypeLayoutMember& member);
std::wstring AccessName(AccessType access);

std::wstring ReadUtf8File(const std::wstring& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input.is_open()) return L"";
    std::string bytes((std::istreambuf_iterator<char>(input)),
                      std::istreambuf_iterator<char>());
    if (bytes.empty()) return L"";
    const int count = MultiByteToWideChar(CP_UTF8, 0, bytes.data(),
        static_cast<int>(bytes.size()), nullptr, 0);
    if (count <= 0) return L"";
    std::wstring text(static_cast<size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(),
        static_cast<int>(bytes.size()), text.data(), count);
    if (text.size() >= 3 && text[0] == 0xFEFF) text.erase(text.begin());
    return text;
}

std::wstring ReplaceAll(std::wstring text, const std::wstring& needle,
                        const std::wstring& replacement) {
    if (needle.empty()) return text;
    size_t pos = 0;
    while ((pos = text.find(needle, pos)) != std::wstring::npos) {
        text.replace(pos, needle.size(), replacement);
        pos += replacement.size();
    }
    return text;
}

std::wstring Number(ULONGLONG value) {
    return std::to_wstring(value);
}

std::wstring Offset(LONG value) {
    return value < 0 ? L"" : std::to_wstring(value);
}

std::wstring AccessName(AccessType access) {
    switch (access) {
    case PDB_ACCESS_PUBLIC: return L"public";
    case PDB_ACCESS_PROTECTED: return L"protected";
    case PDB_ACCESS_PRIVATE: return L"private";
    default: return L"unknown";
    }
}

std::wstring ExtractDirective(const std::wstring& block, const wchar_t* name) {
    // Directive syntax is {{name}}value on a single line.
    const std::wstring needle = std::wstring(L"{{") + name + L"}}";
    const size_t pos = block.find(needle);
    if (pos == std::wstring::npos) return L"";
    const size_t start = pos + needle.size();
    size_t end = block.find(L'\n', start);
    if (end == std::wstring::npos) end = block.size();
    std::wstring value = block.substr(start, end - start);
    while (!value.empty() && (value.front() == L' ' || value.front() == L'\t')) {
        value.erase(value.begin());
    }
    while (!value.empty() && (value.back() == L' ' || value.back() == L'\t' ||
                              value.back() == L'\r')) {
        value.pop_back();
    }
    return value;
}


std::wstring StripDirectiveLines(std::wstring block) {
    for (const wchar_t* name : {L"typeFilter", L"issueFilter", L"sortByName", L"nameStyle"}) {
        const std::wstring needle = std::wstring(L"{{") + name + L"}}";
        size_t pos = 0;
        while ((pos = block.find(needle, pos)) != std::wstring::npos) {
            const size_t lineStart = block.rfind(L'\n', pos);
            const size_t start = lineStart == std::wstring::npos ? 0 : lineStart + 1;
            const size_t lineEnd = block.find(L'\n', pos);
            const size_t end = lineEnd == std::wstring::npos ? block.size() : lineEnd + 1;
            block.erase(start, end - start);
            pos = start;
        }
    }
    return block;
}
std::wstring ExpandMember(const TypeLayoutMember& member) {
    std::wstring line = L"{{member.name}} {{member.type}} "
        L"offset={{member.offset}} size={{member.size}} "
        L"access={{member.access}}";
    line = ReplaceAll(line, L"{{member.name}}", member.name);
    line = ReplaceAll(line, L"{{member.type}}", member.type);
    line = ReplaceAll(line, L"{{member.offset}}", Offset(member.offset));
    line = ReplaceAll(line, L"{{member.size}}", Number(member.size));
    line = ReplaceAll(line, L"{{member.access}}", AccessName(member.access));
    return line;
}


}

bool TemplateExporter::BuildContext(const ModuleInfo& moduleInfo,
                                    bool expandBaseClasses,
                                    TemplateExportContext& context) {
    context = TemplateExportContext{};
    context.moduleName = moduleInfo.name;
    context.pdbFileName = moduleInfo.pdbFileName;
    auto addTypes = [&](const std::vector<ClassInfo>& source,
                        const wchar_t* kind) {
        for (const auto& type : source) {
            const TypeLayoutModel layout = TypeLayoutModel::Build(
                type, &moduleInfo, expandBaseClasses, false);
            TemplateExportType output;
            output.name = type.name;
            output.kind = kind;
            output.grade = TypeLayoutModel::GradeName(layout.grade);
            output.size = type.size;
            output.alignment = layout.alignment;
            output.members = layout.members;
            output.bases = type.baseClasses;
            output.nestedTypes = layout.nestedTypes;
            output.displaySections = layout.displaySections;
            output.virtualFunctions = type.virtualFunctions;
            output.templateInfo = layout.templateInfo;
            for (const auto& issue : layout.issues) {
                output.issues.push_back({issue.code, issue.detail});
            }
            context.types.push_back(std::move(output));
        }
    };
    addTypes(moduleInfo.classes, L"class");
    addTypes(moduleInfo.structs, L"struct");
    addTypes(moduleInfo.unions, L"union");
    return true;
}

bool TemplateExporter::Export(const TemplateExportContext& context,
                              const std::wstring& templateText,
                              const std::wstring& outputPath) {
    if (templateText.empty() || outputPath.empty()) return false;

    std::wstring document = templateText;
    const size_t typesMarker = document.find(L"{{types}}");
    // The block between {{types}} and the end of the template is the
    // per-type body. The marker and that body are replaced by the expansion
    // of every selected type; any text before the marker is kept as a prefix.
    // With a {{types}} marker, text before it is a static prefix and the rest
    // is the repeated per-type block. Without the marker the whole template is
    // the per-type block, which is the natural shape for filtered templates.
    const std::wstring prefix = typesMarker == std::wstring::npos
        ? L"" : document.substr(0, typesMarker);
    const std::wstring typeBlockTemplate = typesMarker == std::wstring::npos
        ? document : document.substr(typesMarker + 9);

    // Optional directive lines, for example:
    //   {{typeFilter}}Golden*
    //   {{issueFilter}}external_type
    //   {{sortByName}}true
    const std::wstring nameFilter = ExtractDirective(typeBlockTemplate, L"typeFilter");
    const std::wstring issueFilter = ExtractDirective(typeBlockTemplate, L"issueFilter");
    const bool sortByName = ExtractDirective(typeBlockTemplate, L"sortByName") == L"true";
    // Optional naming rule: {{nameStyle}}flat renders Outer::Inner as Outer_Inner,
    // while the default keeps the source spelling. This is the hook that lets
    // community templates apply project-specific identifier rules.
    const bool flattenNameStyle =
        ExtractDirective(typeBlockTemplate, L"nameStyle") == L"flat";
    auto applyNameStyle = [flattenNameStyle](std::wstring name) {
        if (!flattenNameStyle) return name;
        std::wstring flattened;
        flattened.reserve(name.size());
        for (wchar_t c : name) {
            flattened.push_back(c == L':' ? L'_' : c);
        }
        return flattened;
    };

    auto globMatch = [](const std::wstring& value, const std::wstring& pattern) {
        if (pattern.empty()) return true;
        size_t v = 0;
        size_t p = 0;
        size_t star = std::wstring::npos;
        size_t mark = 0;
        while (v < value.size()) {
            if (p < pattern.size() &&
                (pattern[p] == L'?' || pattern[p] == value[v])) {
                ++v;
                ++p;
            } else if (p < pattern.size() && pattern[p] == L'*') {
                star = p++;
                mark = v;
            } else if (star != std::wstring::npos) {
                p = star + 1;
                v = ++mark;
            } else {
                return false;
            }
        }
        while (p < pattern.size() && pattern[p] == L'*') ++p;
        return p == pattern.size();
    };
    auto containsIssue = [](const TemplateExportType& type, const std::wstring& code) {
        for (const auto& issue : type.issues) {
            if (issue.code == code) return true;
        }
        return false;
    };

    std::vector<const TemplateExportType*> selected;
    for (const auto& type : context.types) {
        if (!globMatch(type.name, nameFilter)) continue;
        if (!issueFilter.empty() && !containsIssue(type, issueFilter)) continue;
        selected.push_back(&type);
    }
    if (sortByName) {
        std::sort(selected.begin(), selected.end(),
                  [](const TemplateExportType* a, const TemplateExportType* b) {
                      return a->name < b->name;
                  });
    }
    const size_t selectedCount = selected.size();

    std::wostringstream types;
    for (size_t typeIndex = 0; typeIndex < selectedCount; ++typeIndex) {
        const TemplateExportType& type = *selected[typeIndex];
        std::wostringstream nestedTypes;
        for (const auto& nested : type.nestedTypes) {
            std::wstring line = L"{{nested.name}} kind={{nested.kind}} size={{nested.size}}";
            line = ReplaceAll(line, L"{{nested.name}}", nested.name);
            line = ReplaceAll(line, L"{{nested.kind}}",
                              nested.isUnion ? L"union" : (nested.isStruct ? L"struct" : L"class"));
            line = ReplaceAll(line, L"{{nested.size}}", Number(nested.size));
            nestedTypes << line << L"\n";
        }
        std::wostringstream displaySections;
        for (const auto& section : type.displaySections) {
            displaySections << section << L"\n";
        }
        std::wostringstream members;
        for (const auto& member : type.members) {
            members << ExpandMember(member) << L"\n";
        }
        std::wostringstream bases;
        for (const auto& base : type.bases) {
            std::wstring line = L"{{base.name}} offset={{base.offset}} "
                L"access={{base.access}} virtual={{base.virtual}}";
            line = ReplaceAll(line, L"{{base.name}}", base.name);
            line = ReplaceAll(line, L"{{base.offset}}", Offset(base.offset));
            line = ReplaceAll(line, L"{{base.access}}", AccessName(base.access));
            line = ReplaceAll(line, L"{{base.virtual}}",
                              base.inheritanceType == PDB_INHERITANCE_VIRTUAL
                                  ? L"true" : L"false");
            bases << line << L"\n";
        }
        std::wostringstream virtualFunctions;
        for (const auto& function : type.virtualFunctions) {
            std::wstring line = L"{{vtable.index}} {{vtable.name}} "
                L"return={{vtable.returnType}} access={{vtable.access}}";
            line = ReplaceAll(line, L"{{vtable.index}}",
                              std::to_wstring(function.vtableIndex));
            line = ReplaceAll(line, L"{{vtable.name}}", function.name);
            line = ReplaceAll(line, L"{{vtable.returnType}}", function.returnType);
            line = ReplaceAll(line, L"{{vtable.access}}", AccessName(function.access));
            virtualFunctions << line << L"\n";
        }
        std::wostringstream templateArguments;
        for (const auto& argument : type.templateInfo.arguments) {
            templateArguments << argument << L"\n";
        }
        std::wostringstream issues;
        for (const auto& issue : type.issues) {
            std::wstring line = L"{{issue.code}}: {{issue.detail}}";
            line = ReplaceAll(line, L"{{issue.code}}", issue.code);
            line = ReplaceAll(line, L"{{issue.detail}}", issue.detail);
            issues << line << L"\n";
        }

        std::wstring block = StripDirectiveLines(typeBlockTemplate);
        block = ReplaceAll(block, L"{{type.name}}", applyNameStyle(type.name));
        block = ReplaceAll(block, L"{{type.kind}}", type.kind);
        block = ReplaceAll(block, L"{{type.grade}}", type.grade);
        block = ReplaceAll(block, L"{{type.size}}", Number(type.size));
        block = ReplaceAll(block, L"{{type.alignment}}", Number(type.alignment));
        block = ReplaceAll(block, L"{{type.memberCount}}",
                           std::to_wstring(type.members.size()));
        block = ReplaceAll(block, L"{{type.index}}", std::to_wstring(typeIndex));
        block = ReplaceAll(block, L"{{type.baseCount}}",
                           std::to_wstring(type.bases.size()));
        block = ReplaceAll(block, L"{{type.vtableCount}}",
                           std::to_wstring(type.virtualFunctions.size()));
        block = ReplaceAll(block, L"{{type.nestedTypes}}", nestedTypes.str());
        block = ReplaceAll(block, L"{{type.displaySections}}", displaySections.str());
        block = ReplaceAll(block, L"{{type.nestedCount}}",
                           std::to_wstring(type.nestedTypes.size()));
        block = ReplaceAll(block, L"{{type.members}}", members.str());
        block = ReplaceAll(block, L"{{type.bases}}", bases.str());
        block = ReplaceAll(block, L"{{type.vtable}}", virtualFunctions.str());
        block = ReplaceAll(block, L"{{type.template.isInstance}}",
                           type.templateInfo.isInstance ? L"true" : L"false");
        block = ReplaceAll(block, L"{{type.template.baseName}}",
                           type.templateInfo.baseName);
        block = ReplaceAll(block, L"{{type.template.argumentCount}}",
                           std::to_wstring(type.templateInfo.arguments.size()));
        block = ReplaceAll(block, L"{{type.template.arguments}}",
                           templateArguments.str());
        block = ReplaceAll(block, L"{{type.issues}}", issues.str());
        types << block << L"\n";
    }

    std::wstring output = prefix + types.str();
    output = ReplaceAll(output, L"{{module.name}}", context.moduleName);
    output = ReplaceAll(output, L"{{module.pdb}}", context.pdbFileName);
    output = ReplaceAll(output, L"{{module.typeCount}}",
                        std::to_wstring(context.types.size()));
    output = ReplaceAll(output, L"{{module.selectedTypeCount}}",
                        std::to_wstring(selectedCount));
    return PDBExporter::WriteUtf8File(outputPath, output);
}
bool TemplateExporter::ExportFile(const ModuleInfo& moduleInfo,
                                  const std::wstring& templatePath,
                                  const std::wstring& outputPath,
                                  bool expandBaseClasses) {
    const std::wstring templateText = ReadUtf8File(templatePath);
    if (templateText.empty()) return false;
    TemplateExportContext context;
    if (!BuildContext(moduleInfo, expandBaseClasses, context)) return false;
    return Export(context, templateText, outputPath);
}

bool TemplateExporter::ExportDirectory(const ModuleInfo& moduleInfo,
                                       const std::wstring& templatePath,
                                       const std::wstring& outputDirectory,
                                       bool expandBaseClasses) {
    if (outputDirectory.empty()) return false;
    CreateDirectoryW(outputDirectory.c_str(), nullptr);
    TemplateExportContext context;
    if (!BuildContext(moduleInfo, expandBaseClasses, context)) return false;
    const std::wstring templateText = ReadUtf8File(templatePath);
    if (templateText.empty()) return false;
    bool success = true;
    for (const auto& type : context.types) {
        TemplateExportContext single;
        single.moduleName = context.moduleName;
        single.pdbFileName = context.pdbFileName;
        single.types.push_back(type);
        std::wstring safeName = type.name;
        for (wchar_t& c : safeName) {
            if (c == L'\\' || c == L'/' || c == L':' || c == L'*' ||
                c == L'?' || c == L'"' || c == L'<' || c == L'>' ||
                c == L'|') {
                c = L'_';
            }
        }
        const std::wstring outputPath = outputDirectory + L"\\" + safeName + L".txt";
        if (!Export(single, templateText, outputPath)) success = false;
    }
    return success;
}
