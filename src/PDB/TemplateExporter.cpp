#include "TemplateExporter.h"
#include "TypeLayoutModel.h"
#include "PDBExporter.h"
#include <windows.h>
#include <fstream>
#include <sstream>

namespace {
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
            output.members = layout.members;
            output.bases = type.baseClasses;
            output.virtualFunctions = type.virtualFunctions;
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
    std::wostringstream output;
    std::wstring document = ReplaceAll(templateText, L"{{module.name}}", context.moduleName);
    document = ReplaceAll(document, L"{{module.pdb}}", context.pdbFileName);

    std::wostringstream types;
    const size_t typesMarker = document.find(L"{{types}}");
    const std::wstring typeBlockTemplate = typesMarker == std::wstring::npos
        ? std::wstring() : document.substr(typesMarker + 9);
    for (const auto& type : context.types) {
        std::wstring typeText = ReplaceAll(templateText, L"{{type.name}}", type.name);
        typeText = ReplaceAll(typeText, L"{{type.kind}}", type.kind);
        typeText = ReplaceAll(typeText, L"{{type.grade}}", type.grade);
        typeText = ReplaceAll(typeText, L"{{type.size}}", Number(type.size));
        typeText = ReplaceAll(typeText, L"{{type.memberCount}}",
                              std::to_wstring(type.members.size()));

        std::wostringstream members;
        for (const auto& member : type.members) {
            std::wstring memberLine = L"{{member.name}} {{member.type}} "
                L"offset={{member.offset}} size={{member.size}} "
                L"access={{member.access}}";
            memberLine = ReplaceAll(memberLine, L"{{member.name}}", member.name);
            memberLine = ReplaceAll(memberLine, L"{{member.type}}", member.type);
            memberLine = ReplaceAll(memberLine, L"{{member.offset}}", Offset(member.offset));
            memberLine = ReplaceAll(memberLine, L"{{member.size}}", Number(member.size));
            memberLine = ReplaceAll(memberLine, L"{{member.access}}", AccessName(member.access));
            members << memberLine << L"\n";
        }
        typeText = ReplaceAll(typeText, L"{{type.members}}", members.str());
        std::wstring block = typeText;
        if (typesMarker != std::wstring::npos) {
            block = typeBlockTemplate;
        }
        block = ReplaceAll(block, L"{{type.name}}", type.name);
        block = ReplaceAll(block, L"{{type.kind}}", type.kind);
        block = ReplaceAll(block, L"{{type.grade}}", type.grade);
        block = ReplaceAll(block, L"{{type.size}}", Number(type.size));
        block = ReplaceAll(block, L"{{type.memberCount}}",
                           std::to_wstring(type.members.size()));
        block = ReplaceAll(block, L"{{type.members}}", members.str());
        types << block << L"\n";
    }
    if (typesMarker != std::wstring::npos) {
        document.replace(typesMarker, 9, types.str());
    }
    output << document;
    return PDBExporter::WriteUtf8File(outputPath, output.str());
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
