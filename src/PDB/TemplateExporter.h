#pragma once

#include "PDBData.h"
#include "TypeLayoutModel.h"
#include <string>
#include <vector>

struct TemplateExportIssue {
    std::wstring code;
    std::wstring detail;
};

struct TemplateExportType {
    std::wstring name;
    std::wstring kind;
    std::wstring grade;
    ULONGLONG size = 0;
    ULONGLONG alignment = 0;
    std::vector<TypeLayoutMember> members;
    std::vector<BaseClassInfo> bases;
    std::vector<ClassInfo> nestedTypes;
    std::vector<std::wstring> displaySections;
    std::vector<VirtualFunctionInfo> virtualFunctions;
    std::vector<TemplateExportIssue> issues;
    TemplateInstanceInfo templateInfo;
};

struct TemplateExportContext {
    std::wstring moduleName;
    std::wstring pdbFileName;
    std::vector<TemplateExportType> types;
};

class TemplateExporter {
public:
    static bool BuildContext(const ModuleInfo& moduleInfo,
                             bool expandBaseClasses,
                             TemplateExportContext& context);
    static bool Export(const TemplateExportContext& context,
                       const std::wstring& templateText,
                       const std::wstring& outputPath);
    static bool ExportFile(const ModuleInfo& moduleInfo,
                           const std::wstring& templatePath,
                           const std::wstring& outputPath,
                           bool expandBaseClasses);
    static bool ExportDirectory(const ModuleInfo& moduleInfo,
                                const std::wstring& templatePath,
                                const std::wstring& outputDirectory,
                                bool expandBaseClasses);
};
