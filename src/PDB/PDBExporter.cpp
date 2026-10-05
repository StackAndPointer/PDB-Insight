#include "PDBExporter.h"
#include "PDBParser.h"
#include "PDBHeaderGenerator.h"
#include "TypeLayoutModel.h"
#include "LanguageManager.h"
#include <fstream>
#include <sstream>
#include <iomanip>
#include <ctime>
#include <algorithm>
#include <functional>
#include <set>

const ClassInfo* PDBExporter::FindClassInfo(const std::wstring& className, const ModuleInfo* moduleInfo) {
    if (!moduleInfo) return nullptr;
    
    for (const auto& cls : moduleInfo->classes) {
        if (cls.name == className) return &cls;
    }
    for (const auto& str : moduleInfo->structs) {
        if (str.name == className) return &str;
    }
    for (const auto& uni : moduleInfo->unions) {
        if (uni.name == className) return &uni;
    }
    return nullptr;
}

namespace {
void AppendLayoutMemberForObjectExport(std::wostringstream& out,
                                       const TypeLayoutMember& member,
                                       int indent,
                                       const ExportSettings& settings) {
    const std::wstring pad(static_cast<size_t>(indent) * 4, L' ');
    if (member.anonymousLayout && settings.expandAnonymousAggregates) {
        const ClassInfo& aggregate = *member.anonymousLayout;
        out << pad << (aggregate.isUnion ? L"union" : L"struct") << L"\r\n";
        out << pad << L"{\r\n";
        for (const auto& child : aggregate.members) {
            TypeLayoutMember childLayout;
            childLayout.name = child.name;
            childLayout.type = child.type;
            childLayout.typeRef = child.typeRef;
            childLayout.offset = child.offset;
            childLayout.offsetKnown = !child.isStatic && child.offset >= 0;
            childLayout.size = child.typeSize;
            childLayout.sizeKnown = child.typeSizeKnown;
            childLayout.access = child.access;
            childLayout.isStatic = child.isStatic;
            childLayout.isBitfield = child.isBitfield;
            childLayout.bitSize = child.bitSize;
            childLayout.anonymousLayout = child.anonymousType;
            AppendLayoutMemberForObjectExport(out, childLayout, indent + 1, settings);
        }
        out << pad << L"};\r\n";
        return;
    }
    if (member.anonymousLayout) {
        out << pad << LanguageManager::GetInstance().GetString(
            L"comment_anonymous_aggregate_disabled",
            L"// Anonymous struct/union member (expansion disabled)") << L"\r\n";
        return;
    }
    out << pad
        << PDBHeaderGenerator::RenderDeclaration(member.typeRef, member.name, true)
        << L";";
    if (member.offsetKnown) out << L" // offset " << member.offset;
    out << L"\r\n";
}
}  // namespace

bool PDBExporter::ExportToCSV(const ModuleInfo& moduleInfo, const std::wstring& filePath, bool expandBaseClasses, const std::wstring& language) {
    std::wofstream file(filePath);
    if (!file.is_open()) {
        return false;
    }

    bool isChinese = (language == L"zh-CN");
    
    file << (isChinese ? L"=== Functions ===\n" : L"=== Functions ===\n");
    file << (isChinese ? L"Name,Undecorated Name,Return Type,Calling Convention,RVA,Virtual Address,Size,Is Static,Is Virtual,Class Name\n" : L"Name,Undecorated Name,Return Type,Calling Convention,RVA,Virtual Address,Size,Is Static,Is Virtual,Class Name\n");
    for (const auto& func : moduleInfo.functions) {
        std::wstring paramsStr;
        for (size_t i = 0; i < func.parameters.size(); ++i) {
            if (i > 0) paramsStr += L"; ";
            paramsStr += func.parameters[i].type + L" " + func.parameters[i].name;
        }
        
        file << EscapeCSV(func.name) << L","
             << EscapeCSV(func.undecoratedName) << L","
             << EscapeCSV(func.returnType) << L","
             << EscapeCSV(PDBParser::CallingConventionToString(func.callingConvention)) << L","
             << std::hex << std::showbase << func.rva << L","
             << std::hex << std::showbase << func.virtualAddress << L","
             << func.size << L","
             << (func.isStatic ? L"true" : L"false") << L","
             << (func.isVirtual ? L"true" : L"false") << L","
             << EscapeCSV(func.className) << L"\n";
    }

    file << (isChinese ? L"\n=== Classes ===\n" : L"\n=== Classes ===\n");
    file << (isChinese ? L"Name,Grade,Issues,Size,Alignment,Base Classes,Member Count,Virtual Function Count\n" : L"Name,Grade,Issues,Size,Alignment,Base Classes,Member Count,Virtual Function Count\n");
    for (const auto& cls : moduleInfo.classes) {
        std::wstring baseClassesStr;
        for (size_t i = 0; i < cls.baseClasses.size(); ++i) {
            if (i > 0) baseClassesStr += L"; ";
            baseClassesStr += cls.baseClasses[i].name;
        }

        const TypeLayoutModel layout = TypeLayoutModel::Build(
            cls, &moduleInfo, expandBaseClasses, false);
        std::wstring issueCodes;
        for (const auto& issue : layout.issues) {
            if (!issueCodes.empty()) issueCodes += L"; ";
            issueCodes += issue.code;
        }

        file << EscapeCSV(cls.name) << L","
             << EscapeCSV(TypeLayoutModel::GradeName(layout.grade)) << L","
             << EscapeCSV(issueCodes) << L","
             << cls.size << L"," 
             << cls.alignment << L"," 
             << EscapeCSV(baseClassesStr) << L"," 
             << cls.members.size() << L"," 
             << cls.virtualFunctions.size() << L"\n";
    }

    file << (isChinese ? L"\n=== Virtual Functions ===\n" : L"\n=== Virtual Functions ===\n");
    file << (isChinese ? L"Class Name,Function Name,Return Type,Parameters,RVA,Virtual Address,VTable Index\n" : L"Class Name,Function Name,Return Type,Parameters,RVA,Virtual Address,VTable Index\n");
    for (const auto& cls : moduleInfo.classes) {
        for (const auto& vfunc : cls.virtualFunctions) {
            std::wstring paramsStr;
            for (size_t i = 0; i < vfunc.parameters.size(); ++i) {
                if (i > 0) paramsStr += L"; ";
                paramsStr += vfunc.parameters[i].type + L" " + vfunc.parameters[i].name;
            }
            
            file << EscapeCSV(cls.name) << L"," 
                 << EscapeCSV(vfunc.name) << L"," 
                 << EscapeCSV(vfunc.returnType) << L"," 
                 << EscapeCSV(paramsStr) << L"," 
                 << std::hex << std::showbase << vfunc.rva << L"," 
                 << std::hex << std::showbase << vfunc.virtualAddress << L"," 
                 << vfunc.vtableIndex << L"\n";
        }
    }

    file << (isChinese ? L"\n=== Global Variables ===\n" : L"\n=== Global Variables ===\n");
    file << (isChinese ? L"Name,Type,RVA,Virtual Address,Size\n" : L"Name,Type,RVA,Virtual Address,Size\n");
    for (const auto& var : moduleInfo.globalVariables) {
        file << EscapeCSV(var.name) << L","
             << EscapeCSV(var.type) << L","
             << std::hex << std::showbase << var.rva << L","
             << std::hex << std::showbase << var.virtualAddress << L","
             << var.size << L"\n";
    }

    return true;
}

bool PDBExporter::ExportFunctionsToCSV(const std::vector<FunctionInfo>& functions, const std::wstring& filePath, const std::wstring& language) {
    std::wofstream file(filePath);
    if (!file.is_open()) {
        return false;
    }

    bool isChinese = (language == L"zh-CN");

    file << (isChinese ? L"Name,Undecorated Name,Return Type,Calling Convention,Parameters,RVA,Virtual Address,Size,Is Static,Is Virtual,Class Name\n" : L"Name,Undecorated Name,Return Type,Calling Convention,Parameters,RVA,Virtual Address,Size,Is Static,Is Virtual,Class Name\n");
    for (const auto& func : functions) {
        std::wstring paramsStr;
        for (size_t i = 0; i < func.parameters.size(); ++i) {
            if (i > 0) paramsStr += L"; ";
            paramsStr += func.parameters[i].type + L" " + func.parameters[i].name;
        }

        file << EscapeCSV(func.name) << L","
             << EscapeCSV(func.undecoratedName) << L","
             << EscapeCSV(func.returnType) << L","
             << EscapeCSV(PDBParser::CallingConventionToString(func.callingConvention)) << L","
             << EscapeCSV(paramsStr) << L","
             << std::hex << std::showbase << func.rva << L","
             << std::hex << std::showbase << func.virtualAddress << L","
             << func.size << L","
             << (func.isStatic ? L"true" : L"false") << L","
             << (func.isVirtual ? L"true" : L"false") << L","
             << EscapeCSV(func.className) << L"\n";
    }

    return true;
}

bool PDBExporter::ExportClassesToCSV(const std::vector<ClassInfo>& classes, const std::wstring& filePath, bool expandBaseClasses, const std::wstring& language, const ModuleInfo* moduleInfo) {
    std::wostringstream file;

    UNREFERENCED_PARAMETER(language);
    file << L"Class Name,Grade,Issues,Member Name,Member Type,Member Kind,Size,Offset,Access,Bit Position,Bit Size,Is Static,Is Anonymous,Union Group,Is Union Member,Is Base Class,Base Name\n";
    for (const auto& cls : classes) {
        const TypeLayoutModel layout = TypeLayoutModel::Build(
            cls, moduleInfo, expandBaseClasses, false);
        std::wstring issueCodes;
        for (const auto& issue : layout.issues) {
            if (!issueCodes.empty()) issueCodes += L"; ";
            issueCodes += issue.code;
            if (!issue.detail.empty()) issueCodes += L":" + issue.detail;
        }
        for (const auto& member : layout.members) {
            const std::wstring memberName = member.fromBaseClass
                ? member.baseClassName + L"::" + member.name
                : member.name;
            file << EscapeCSV(cls.name) << L","
                 << EscapeCSV(TypeLayoutModel::GradeName(layout.grade)) << L","
                 << EscapeCSV(issueCodes) << L","
                 << EscapeCSV(memberName) << L","
                 << EscapeCSV(PDBHeaderGenerator::RenderDeclaration(member.typeRef, L"", true)) << L","
                 << EscapeCSV(MemberKindName(member.kind)) << L","
                 << (member.sizeKnown ? std::to_wstring(member.size) : L"") << L","
                 << (member.offsetKnown ? std::to_wstring(member.offset) : L"") << L","
                 << EscapeCSV(PDBParser::AccessTypeToString(member.access)) << L","
                 << member.bitPosition << L","
                 << member.bitSize << L","
                 << (member.isStatic ? L"true" : L"false") << L","
                 << (member.isAnonymous ? L"true" : L"false") << L","
                 << member.unionGroup << L","
                 << (member.isUnionMember ? L"true" : L"false") << L","
                 << (member.fromBaseClass ? L"true" : L"false") << L","
                 << EscapeCSV(member.baseClassName) << L"\n";
        }
    }

    return WriteUtf8File(filePath, file.str());
}

bool PDBExporter::ExportGlobalVariablesToCSV(const std::vector<GlobalVariableInfo>& variables, const std::wstring& filePath, const std::wstring& language) {
    std::wofstream file(filePath);
    if (!file.is_open()) {
        return false;
    }

    bool isChinese = (language == L"zh-CN");

    file << (isChinese ? L"Name,Type,RVA,Virtual Address,Size\n" : L"Name,Type,RVA,Virtual Address,Size\n");
    for (const auto& var : variables) {
        file << EscapeCSV(var.name) << L","
             << EscapeCSV(var.type) << L","
             << std::hex << std::showbase << var.rva << L","
             << std::hex << std::showbase << var.virtualAddress << L","
             << var.size << L"\n";
    }

    return true;
}

bool PDBExporter::ExportToXML(const ModuleInfo& moduleInfo, const std::wstring& filePath, bool expandBaseClasses) {
    std::wostringstream file;

    file << L"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    file << L"<PdbInfo comment=\"\">\n";

    file << L"  <Module name=\"" << EscapeXML(moduleInfo.name) << L"\" comment=\"\">\n";

    file << L"    <Functions comment=\"\">\n";
    for (const auto& func : moduleInfo.functions) {
        std::wstringstream ssRVA, ssVA, ssSize;
        ssRVA << std::hex << std::showbase << func.rva;
        ssVA << std::hex << std::showbase << func.virtualAddress;
        ssSize << func.size;

        file << L"      <Function name=\"" << EscapeXML(func.name) 
             << L"\" undecoratedName=\"" << EscapeXML(func.undecoratedName)
             << L"\" returnType=\"" << EscapeXML(func.returnType)
             << L"\" callingConvention=\"" << EscapeXML(PDBParser::CallingConventionToString(func.callingConvention))
             << L"\" rva=\"" << ssRVA.str()
             << L"\" virtualAddress=\"" << ssVA.str()
             << L"\" size=\"" << ssSize.str()
             << L"\" isStatic=\"" << (func.isStatic ? L"true" : L"false")
             << L"\" isVirtual=\"" << (func.isVirtual ? L"true" : L"false")
             << L"\" className=\"" << EscapeXML(func.className)
             << L"\" comment=\"\">\n";

        file << L"        <Parameters comment=\"\">\n";
        for (const auto& param : func.parameters) {
            file << L"          <Parameter name=\"" << EscapeXML(param.name)
                 << L"\" type=\"" << EscapeXML(param.type)
                 << L"\" comment=\"\"/>\n";
        }
        file << L"        </Parameters>\n";
        file << L"      </Function>\n";
    }
    file << L"    </Functions>\n";

    file << L"    <Classes comment=\"\">\n";
    for (const auto& cls : moduleInfo.classes) {
        std::wstringstream ssSize, ssAlign;
        ssSize << cls.size;
        ssAlign << cls.alignment;

        file << L"      <Class name=\"" << EscapeXML(cls.name)
             << L"\" size=\"" << ssSize.str()
             << L"\" alignment=\"" << ssAlign.str()
             << L"\" grade=\"" << TypeLayoutModel::GradeName(
                    TypeLayoutModel::Build(cls, &moduleInfo, expandBaseClasses, false).grade)
             << L"\" comment=\"\">\n";

        file << L"        <BaseClasses comment=\"\">\n";
        for (const auto& base : cls.baseClasses) {
            std::wstring inheritanceType = (base.inheritanceType == PDB_INHERITANCE_VIRTUAL) ? L"virtual" : L"normal";
            file << L"          <BaseClass name=\"" << EscapeXML(base.name)
                 << L"\" inheritanceType=\"" << inheritanceType
                 << L"\" offset=\"" << (base.inheritanceType == PDB_INHERITANCE_VIRTUAL
                     ? -1 : PDBHeaderGenerator::ResolveOffset(base.offset))
                 << L"\" access=\"" << EscapeXML(PDBParser::AccessTypeToString(base.access))
                 << L"\" comment=\"\"/>\n";
        }
        file << L"        </BaseClasses>\n";

        file << L"        <Members comment=\"\">\n";
        const TypeLayoutModel classLayout = TypeLayoutModel::Build(
            cls, &moduleInfo, expandBaseClasses, false);
        for (const auto& member : classLayout.members) {
            const std::wstring memberName = member.fromBaseClass
                ? member.baseClassName + L"::" + member.name
                : member.name;
            file << L"          <Member name=\"" << EscapeXML(memberName)
                 << L"\" type=\"" << EscapeXML(
                        PDBHeaderGenerator::RenderDeclaration(member.typeRef, L"", true))
                 << L"\" offset=\"" << (member.offsetKnown ? std::to_wstring(member.offset) : L"")
                 << L"\" size=\"" << (member.sizeKnown ? std::to_wstring(member.size) : L"")
                 << L"\" access=\"" << EscapeXML(PDBParser::AccessTypeToString(member.access))
                 << L"\" memberKind=\"" << MemberKindName(member.kind)
                 << L"\" bitPosition=\"" << member.bitPosition
                 << L"\" bitSize=\"" << member.bitSize
                 << L"\" isStatic=\"" << (member.isStatic ? L"true" : L"false")
                 << L"\" isBaseClass=\"" << (member.fromBaseClass ? L"true" : L"false")
                 << L"\" isAnonymous=\"" << (member.isAnonymous ? L"true" : L"false")
                 << L"\" unionGroup=\"" << member.unionGroup
                 << L"\" isUnionMember=\"" << (member.isUnionMember ? L"true" : L"false")
                 << L"\" baseName=\"" << EscapeXML(member.baseClassName)
                 << L"\" comment=\"\"/>\n";
        }

        file << L"        </Members>\n";
        if (!classLayout.issues.empty()) {
            file << L"        <Issues comment=\"\">\n";
            for (const auto& issue : classLayout.issues) {
                file << L"          <Issue code=\"" << EscapeXML(issue.code)
                     << L"\" detail=\"" << EscapeXML(issue.detail) << L"\" comment=\"\"/>\n";
            }
            file << L"        </Issues>\n";
        }
        if (!cls.virtualFunctions.empty()) {
            file << L"        <VirtualFunctions comment=\"\">\n";
            for (const auto& vfunc : cls.virtualFunctions) {
                std::wstringstream ssRVA, ssVA, ssIndex;
                ssRVA << std::hex << std::showbase << vfunc.rva;
                ssVA << std::hex << std::showbase << vfunc.virtualAddress;
                ssIndex << vfunc.vtableIndex;

                file << L"          <VirtualFunction name=\"" << EscapeXML(vfunc.name)
                     << L"\" returnType=\"" << EscapeXML(vfunc.returnType)
                     << L"\" rva=\"" << ssRVA.str()
                     << L"\" virtualAddress=\"" << ssVA.str()
                     << L"\" vtableIndex=\"" << ssIndex.str()
                     << L"\" comment=\"\">\n";

                file << L"            <Parameters comment=\"\">\n";
                for (const auto& param : vfunc.parameters) {
                    file << L"              <Parameter name=\"" << EscapeXML(param.name)
                         << L"\" type=\"" << EscapeXML(param.type)
                         << L"\" comment=\"\"/>\n";
                }
                file << L"            </Parameters>\n";
                file << L"          </VirtualFunction>\n";
            }
            file << L"        </VirtualFunctions>\n";
        }

        file << L"      </Class>\n";
    }
    file << L"    </Classes>\n";

    file << L"    <Structs comment=\"\">\n";
    for (const auto& str : moduleInfo.structs) {
        std::wstringstream ssSize, ssAlign;
        ssSize << str.size;
        ssAlign << str.alignment;

        file << L"      <Struct name=\"" << EscapeXML(str.name)
             << L"\" size=\"" << ssSize.str()
             << L"\" alignment=\"" << ssAlign.str()
             << L"\" grade=\"" << TypeLayoutModel::GradeName(
                    TypeLayoutModel::Build(str, &moduleInfo, expandBaseClasses, false).grade)
             << L"\" comment=\"\">\n";

        file << L"        <Members comment=\"\">\n";
        const TypeLayoutModel structLayout = TypeLayoutModel::Build(
            str, &moduleInfo, expandBaseClasses, false);
        for (const auto& member : structLayout.members) {
            const std::wstring memberName = member.fromBaseClass
                ? member.baseClassName + L"::" + member.name
                : member.name;
            file << L"          <Member name=\"" << EscapeXML(memberName)
                 << L"\" type=\"" << EscapeXML(
                        PDBHeaderGenerator::RenderDeclaration(member.typeRef, L"", true))
                 << L"\" offset=\"" << (member.offsetKnown ? std::to_wstring(member.offset) : L"")
                 << L"\" access=\"" << EscapeXML(PDBParser::AccessTypeToString(member.access))
                 << L"\" memberKind=\"" << MemberKindName(member.kind)
                 << L"\" bitPosition=\"" << member.bitPosition
                 << L"\" bitSize=\"" << member.bitSize
                 << L"\" isStatic=\"" << (member.isStatic ? L"true" : L"false")
                 << L"\" isBaseClass=\"" << (member.fromBaseClass ? L"true" : L"false")
                 << L"\" baseName=\"" << EscapeXML(member.baseClassName)
                 << L"\" comment=\"\"/>\n";
        }
        file << L"        </Members>\n";
        if (!structLayout.issues.empty()) {
            file << L"        <Issues comment=\"\">\n";
            for (const auto& issue : structLayout.issues) {
                file << L"          <Issue code=\"" << EscapeXML(issue.code)
                     << L"\" detail=\"" << EscapeXML(issue.detail) << L"\" comment=\"\"/>\n";
            }
            file << L"        </Issues>\n";
        }
        file << L"      </Struct>\n";
    }
    file << L"    </Structs>\n";

    file << L"    <Enums comment=\"\">\n";
    for (const auto& enm : moduleInfo.enums) {
        const EnumLayoutModel enumLayout = TypeLayoutModel::BuildEnum(enm);
        file << L"      <Enum name=\"" << EscapeXML(enm.name)
             << L"\" underlyingType=\"" << EscapeXML(enm.underlyingType)
             << L"\" grade=\"" << TypeLayoutModel::GradeName(enumLayout.grade)
             << L"\" valueCount=\"" << enm.values.size()
             << L"\" comment=\"\">\n";
        file << L"        <Values comment=\"\">\n";
        for (const auto& value : enm.values) {
            file << L"          <Value name=\"" << EscapeXML(value.name)
                 << L"\" value=\"" << value.value << L"\" comment=\"\"/>\n";
        }
        file << L"        </Values>\n";
        if (!enumLayout.issues.empty()) {
            file << L"        <Issues comment=\"\">\n";
            for (const auto& issue : enumLayout.issues) {
                file << L"          <Issue code=\"" << EscapeXML(issue.code)
                     << L"\" detail=\"" << EscapeXML(issue.detail)
                     << L"\" comment=\"\"/>\n";
            }
            file << L"        </Issues>\n";
        }
        file << L"      </Enum>\n";
    }
    file << L"    </Enums>\n";

    file << L"    <GlobalVariables comment=\"\">\n";
    for (const auto& var : moduleInfo.globalVariables) {
        std::wstringstream ssRVA, ssVA, ssSize;
        ssRVA << std::hex << std::showbase << var.rva;
        ssVA << std::hex << std::showbase << var.virtualAddress;
        ssSize << var.size;

        file << L"      <Variable name=\"" << EscapeXML(var.name)
             << L"\" type=\"" << EscapeXML(var.type)
             << L"\" rva=\"" << ssRVA.str()
             << L"\" virtualAddress=\"" << ssVA.str()
             << L"\" size=\"" << ssSize.str()
             << L"\" comment=\"\"/>\n";
    }
    file << L"    </GlobalVariables>\n";

    file << L"  </Module>\n";
    file << L"</PdbInfo>\n";

    return WriteUtf8File(filePath, file.str());
}

bool PDBExporter::ExportToJson(const ModuleInfo& moduleInfo, const std::wstring& filePath, bool expandBaseClasses) {
    std::function<void(std::wostringstream&, const std::vector<ClassInfo>&)> writeNestedTypes;
    writeNestedTypes = [&](std::wostringstream& out, const std::vector<ClassInfo>& nestedTypes) {
        out << L"[";
        for (size_t i = 0; i < nestedTypes.size(); ++i) {
            if (i > 0) out << L", ";
            const ClassInfo& nested = nestedTypes[i];
            const TypeLayoutModel nestedLayout = TypeLayoutModel::Build(
                nested, nullptr, false, false);
            out << L"{ \"name\": \"" << EscapeJson(nested.name)
                << L"\", \"kind\": \""
                << (nested.isUnion ? L"union" : (nested.isStruct ? L"struct" : L"class"))
                << L"\", \"size\": " << nested.size
                << L", \"grade\": \"" << TypeLayoutModel::GradeName(nestedLayout.grade)
                << L"\", \"nestedTypes\": ";
            writeNestedTypes(out, nested.nestedTypes);
            out << L" }";
        }
        out << L"]";
    };

    std::wostringstream json;
    json << L"{\n";
    json << L"  \"schema\": \"pdb-insight.layout/4\",\n";
    json << L"  \"schemaVersion\": 4,\n";
    json << L"  \"schemaFields\": {\n";
    json << L"    \"member\": [\"name\", \"type\", \"memberKind\", \"offset\", \"size\", \"access\", \"isBase\", \"baseName\", \"isAnonymous\", \"unionGroup\", \"isUnionMember\", \"isStatic\", \"bitPosition\", \"bitSize\"],\n";
    json << L"    \"base\": [\"name\", \"offset\", \"access\", \"virtual\"],\n";
    json << L"    \"templateInstance\": [\"isInstance\", \"baseName\", \"arguments\"],\n";
    json << L"    \"virtualFunction\": [\"name\", \"returnType\", \"vtableIndex\", \"rva\", \"virtualAddress\", \"access\", \"pure\"],\n";
    json << L"    \"compileability\": [\"blocksCompile\", \"requiresExternalDeclarations\"],\n";
    json << L"    \"nestedType\": [\"name\", \"kind\", \"size\", \"grade\", \"nestedTypes\"],\n";
    json << L"    \"displaySection\": [\"base-classes\", \"nested-types\", \"virtual-functions\", \"members\"]\n";
    json << L"  },\n";
    json << L"  \"module\": \"" << EscapeJson(moduleInfo.name) << L"\",\n";
    // "types" is the ordered array that preserves duplicate UDT records.
    // "typesByName" is a strict JSON object so languages with a
    // single-entry-per-key map can build a type dictionary directly.
    json << L"  \"types\": [\n";

    bool firstType = true;
    std::wostringstream typesByName;
    std::set<std::wstring> emittedNames;
    auto exportTypes = [&](const std::vector<ClassInfo>& types, const wchar_t* kind) {
        for (const auto& type : types) {
            if (!firstType) json << L",\n";
            firstType = false;
            const TypeLayoutModel layout = TypeLayoutModel::Build(
                type, &moduleInfo, expandBaseClasses, false);
            json << L"    {\n";
            json << L"      \"name\": \"" << EscapeJson(type.name) << L"\",\n";
            json << L"      \"kind\": \"" << kind << L"\",\n";
            json << L"      \"size\": " << type.size << L",\n";
            json << L"      \"alignment\": " << type.alignment << L",\n";
            json << L"      \"grade\": \"" << TypeLayoutModel::GradeName(layout.grade) << L"\",\n";
            bool blocksCompile = false;
            bool requiresExternalDeclarations = false;
            for (const auto& issue : layout.issues) {
                if (issue.blocksCompile) blocksCompile = true;
                if (issue.requiresExternalDeclaration) {
                    requiresExternalDeclarations = true;
                }
            }
            json << L"      \"compileability\": { \"blocksCompile\": "
                 << (blocksCompile ? L"true" : L"false")
                 << L", \"requiresExternalDeclarations\": "
                 << (requiresExternalDeclarations ? L"true" : L"false")
                 << L" },\n";
            json << L"      \"nestedTypes\": ";
            writeNestedTypes(json, layout.nestedTypes);
            json << L",\n";
            json << L"      \"displaySections\": [";
            for (size_t i = 0; i < layout.displaySections.size(); ++i) {
                if (i > 0) json << L", ";
                json << L"\"" << EscapeJson(layout.displaySections[i]) << L"\"";
            }
            json << L"],\n";
            json << L"      \"templateInstance\": { \"isInstance\": "
                 << (layout.templateInfo.isInstance ? L"true" : L"false")
                 << L", \"baseName\": \"" << EscapeJson(layout.templateInfo.baseName)
                 << L"\", \"arguments\": [";
            for (size_t i = 0; i < layout.templateInfo.arguments.size(); ++i) {
                if (i > 0) json << L", ";
                json << L"\"" << EscapeJson(layout.templateInfo.arguments[i]) << L"\"";
            }
            json << L"] },\n";
            json << L"      \"bases\": [";
            for (size_t i = 0; i < type.baseClasses.size(); ++i) {
                if (i > 0) json << L", ";
                const auto& base = type.baseClasses[i];
                json << L"{ \"name\": \"" << EscapeJson(base.name)
                     << L"\", \"offset\": " << base.offset
                     << L", \"access\": \"" << PDBParser::AccessTypeToString(base.access)
                     << L"\", \"virtual\": " << (base.inheritanceType == PDB_INHERITANCE_VIRTUAL ? L"true" : L"false")
                     << L" }";
            }
            json << L"],\n";
            json << L"      \"members\": [";
            for (size_t i = 0; i < layout.members.size(); ++i) {
                if (i > 0) json << L", ";
                const auto& member = layout.members[i];
                json << L"{ \"name\": \"" << EscapeJson(member.name)
                     << L"\", \"type\": \"" << EscapeJson(
                            PDBHeaderGenerator::RenderDeclaration(member.typeRef, L"", true))
                     << L"\", \"memberKind\": \"" << MemberKindName(member.kind)
                     << L"\", \"offset\": ";
                if (member.offsetKnown) json << member.offset; else json << L"null";
                json << L", \"size\": ";
                if (member.sizeKnown) json << member.size; else json << L"null";
                json << L", \"access\": \"" << PDBParser::AccessTypeToString(member.access)
                     << L"\", \"isBase\": " << (member.fromBaseClass ? L"true" : L"false")
                     << L", \"baseName\": \"" << EscapeJson(member.baseClassName) << L"\""
                     << L", \"isAnonymous\": " << (member.isAnonymous ? L"true" : L"false")
                     << L", \"unionGroup\": " << member.unionGroup
                     << L", \"isUnionMember\": " << (member.isUnionMember ? L"true" : L"false")
                     << L", \"isStatic\": " << (member.isStatic ? L"true" : L"false")
                     << L", \"bitPosition\": " << member.bitPosition
                     << L", \"bitSize\": " << member.bitSize << L" }";
            }
            json << L"],\n";
            json << L"      \"issues\": [";
            for (size_t i = 0; i < layout.issues.size(); ++i) {
                if (i > 0) json << L", ";
                const auto& issue = layout.issues[i];
                json << L"{ \"code\": \"" << EscapeJson(issue.code)
                     << L"\", \"detail\": \"" << EscapeJson(issue.detail) << L"\" }";
            }
            json << L"],\n";
            json << L"      \"virtualFunctions\": [";
            for (size_t i = 0; i < type.virtualFunctions.size(); ++i) {
                if (i > 0) json << L", ";
                const auto& function = type.virtualFunctions[i];
                json << L"{ \"name\": \"" << EscapeJson(function.name)
                     << L"\", \"returnType\": \"" << EscapeJson(function.returnType)
                     << L"\", \"vtableIndex\": " << function.vtableIndex
                     << L", \"access\": \"" << PDBParser::AccessTypeToString(function.access)
                     << L"\", \"isPure\": " << (function.isPure ? L"true" : L"false") << L" }";
            }
            json << L"]\n";
            json << L"    }";

            if (emittedNames.insert(type.name).second) {
                if (emittedNames.size() > 1) typesByName << L",\n";
                typesByName << L"    \"" << EscapeJson(type.name) << L"\": {\n";
                typesByName << L"      \"kind\": \"" << kind << L"\",\n";
                typesByName << L"      \"size\": " << type.size << L",\n";
                typesByName << L"      \"alignment\": " << type.alignment << L",\n";
                typesByName << L"      \"grade\": \"" << TypeLayoutModel::GradeName(layout.grade) << L"\",\n";
                bool blocksCompile = false;
                bool requiresExternalDeclarations = false;
                for (const auto& issue : layout.issues) {
                    if (issue.blocksCompile) blocksCompile = true;
                    if (issue.requiresExternalDeclaration) {
                        requiresExternalDeclarations = true;
                    }
                }
                typesByName << L"      \"compileability\": { \"blocksCompile\": "
                            << (blocksCompile ? L"true" : L"false")
                            << L", \"requiresExternalDeclarations\": "
                            << (requiresExternalDeclarations ? L"true" : L"false")
                            << L" },\n";
                typesByName << L"      \"nestedTypes\": ";
                writeNestedTypes(typesByName, layout.nestedTypes);
                typesByName << L",\n";
                typesByName << L"      \"displaySections\": [";
                for (size_t i = 0; i < layout.displaySections.size(); ++i) {
                    if (i > 0) typesByName << L", ";
                    typesByName << L"\"" << EscapeJson(layout.displaySections[i]) << L"\"";
                }
                typesByName << L"],\n";
                typesByName << L"      \"templateInstance\": { \"isInstance\": "
                            << (layout.templateInfo.isInstance ? L"true" : L"false")
                            << L", \"baseName\": \"" << EscapeJson(layout.templateInfo.baseName)
                            << L"\", \"arguments\": [";
                for (size_t i = 0; i < layout.templateInfo.arguments.size(); ++i) {
                    if (i > 0) typesByName << L", ";
                    typesByName << L"\"" << EscapeJson(layout.templateInfo.arguments[i]) << L"\"";
                }
                typesByName << L"] },\n";
                typesByName << L"      \"bases\": [";
                for (size_t i = 0; i < type.baseClasses.size(); ++i) {
                    if (i > 0) typesByName << L", ";
                    const auto& base = type.baseClasses[i];
                    typesByName << L"{ \"name\": \"" << EscapeJson(base.name)
                                << L"\", \"offset\": " << base.offset
                                << L", \"access\": \"" << PDBParser::AccessTypeToString(base.access)
                                << L"\", \"virtual\": " << (base.inheritanceType == PDB_INHERITANCE_VIRTUAL ? L"true" : L"false")
                                << L" }";
                }
                typesByName << L"],\n";
                typesByName << L"      \"members\": [";
                for (size_t i = 0; i < layout.members.size(); ++i) {
                    if (i > 0) typesByName << L", ";
                    const auto& member = layout.members[i];
                    typesByName << L"{ \"name\": \"" << EscapeJson(member.name)
                                << L"\", \"type\": \"" << EscapeJson(
                                       PDBHeaderGenerator::RenderDeclaration(member.typeRef, L"", true))
                                << L"\", \"memberKind\": \"" << MemberKindName(member.kind)
                                << L"\", \"offset\": ";
                    if (member.offsetKnown) typesByName << member.offset; else typesByName << L"null";
                    typesByName << L", \"size\": ";
                    if (member.sizeKnown) typesByName << member.size; else typesByName << L"null";
                    typesByName << L", \"access\": \"" << PDBParser::AccessTypeToString(member.access)
                                << L"\", \"isBase\": " << (member.fromBaseClass ? L"true" : L"false")
                                << L", \"baseName\": \"" << EscapeJson(member.baseClassName) << L"\""
                                << L", \"isAnonymous\": " << (member.isAnonymous ? L"true" : L"false")
                                << L", \"unionGroup\": " << member.unionGroup
                                << L", \"isUnionMember\": " << (member.isUnionMember ? L"true" : L"false")
                                << L", \"isStatic\": " << (member.isStatic ? L"true" : L"false")
                                << L", \"bitPosition\": " << member.bitPosition
                                << L", \"bitSize\": " << member.bitSize << L" }";
                }
                typesByName << L"],\n";
                typesByName << L"      \"issues\": [";
                for (size_t i = 0; i < layout.issues.size(); ++i) {
                    if (i > 0) typesByName << L", ";
                    const auto& issue = layout.issues[i];
                    typesByName << L"{ \"code\": \"" << EscapeJson(issue.code)
                                << L"\", \"detail\": \"" << EscapeJson(issue.detail) << L"\" }";
                }
                typesByName << L"],\n";
                typesByName << L"      \"virtualFunctions\": [";
                for (size_t i = 0; i < type.virtualFunctions.size(); ++i) {
                    if (i > 0) typesByName << L", ";
                    const auto& function = type.virtualFunctions[i];
                    typesByName << L"{ \"name\": \"" << EscapeJson(function.name)
                                << L"\", \"returnType\": \"" << EscapeJson(function.returnType)
                                << L"\", \"vtableIndex\": " << function.vtableIndex
                                << L", \"access\": \"" << PDBParser::AccessTypeToString(function.access)
                                << L"\", \"isPure\": " << (function.isPure ? L"true" : L"false") << L" }";
                }
                typesByName << L"]\n";
                typesByName << L"    }";
            }
        }
    };
    exportTypes(moduleInfo.classes, L"class");
    exportTypes(moduleInfo.structs, L"struct");
    exportTypes(moduleInfo.unions, L"union");
    json << L"\n  ],\n";
    json << L"  \"typesByName\": {\n";
    json << typesByName.str();
    json << L"\n  },\n";
    json << L"  \"enums\": [\n";
    for (size_t i = 0; i < moduleInfo.enums.size(); ++i) {
        if (i > 0) json << L",\n";
        const auto& enm = moduleInfo.enums[i];
        const EnumLayoutModel enumLayout = TypeLayoutModel::BuildEnum(enm);
        json << L"    {\n";
        json << L"      \"name\": \"" << EscapeJson(enm.name) << L"\",\n";
        json << L"      \"underlyingType\": \"" << EscapeJson(enm.underlyingType) << L"\",\n";
        json << L"      \"grade\": \"" << TypeLayoutModel::GradeName(enumLayout.grade) << L"\",\n";
        json << L"      \"values\": [";
        for (size_t j = 0; j < enm.values.size(); ++j) {
            if (j > 0) json << L", ";
            json << L"{ \"name\": \"" << EscapeJson(enm.values[j].name)
                 << L"\", \"value\": " << enm.values[j].value << L" }";
        }
        json << L"],\n";
        json << L"      \"issues\": [";
        for (size_t j = 0; j < enumLayout.issues.size(); ++j) {
            if (j > 0) json << L", ";
            json << L"{ \"code\": \"" << EscapeJson(enumLayout.issues[j].code)
                 << L"\", \"detail\": \"" << EscapeJson(enumLayout.issues[j].detail) << L"\" }";
        }
        json << L"]\n";
        json << L"    }";
    }
    json << L"\n  ]\n";
    json << L"}\n";
    return WriteUtf8File(filePath, json.str());
}

bool PDBExporter::ExportToIdl(const ModuleInfo& moduleInfo, const std::wstring& filePath, bool expandBaseClasses) {
    std::wostringstream out;
    auto& lang = LanguageManager::GetInstance();
    out << lang.GetString(L"comment_export_idl_header",
                          L"// Generated by PDB Insight. Layout-only IDL/cpp-like stub.") << L"\r\n";
    std::set<std::wstring> emitted;
    auto exportTypes = [&](const std::vector<ClassInfo>& types, const wchar_t* keyword) {
        for (const auto& type : types) {
            const std::wstring identifier = SanitizeIdentifier(type.name);
            if (!emitted.insert(identifier).second) continue;
            const TypeLayoutModel layout = TypeLayoutModel::Build(type, &moduleInfo, expandBaseClasses, false);
            out << lang.GetString(L"comment_export_grade_prefix", L"// grade: ")
                << TypeLayoutModel::GradeName(layout.grade) << L"\r\n";
            out << L"// layout: size=" << type.size
                << L" members=" << layout.members.size() << L"\r\n";
            out << keyword << L" " << identifier << L"\r\n{\r\n";
            ExportSettings idlSettings;
            for (const auto& member : layout.members) {
                if (member.isStatic) continue;
                AppendLayoutMemberForObjectExport(out, member, 1, idlSettings);
            }
            out << L"};\r\n\r\n";
        }
    };
    exportTypes(moduleInfo.classes, L"class");
    exportTypes(moduleInfo.structs, L"struct");
    exportTypes(moduleInfo.unions, L"union");
    return WriteUtf8File(filePath, out.str());
}

bool PDBExporter::ExportToRust(const ModuleInfo& moduleInfo, const std::wstring& filePath, bool expandBaseClasses) {
    std::wostringstream out;
    auto& lang = LanguageManager::GetInstance();
    out << lang.GetString(L"comment_export_rust_header",
                          L"// Generated by PDB Insight. Best-effort #[repr(C)] layout export.") << L"\r\n\r\n";
    std::set<std::wstring> emitted;
    auto exportTypes = [&](const std::vector<ClassInfo>& types) {
        for (const auto& type : types) {
            const std::wstring identifier = SanitizeIdentifier(type.name);
            if (!emitted.insert(identifier).second) continue;
            const TypeLayoutModel layout = TypeLayoutModel::Build(type, &moduleInfo, expandBaseClasses, false);
            out << lang.GetString(L"comment_export_grade_prefix", L"// grade: ")
                << TypeLayoutModel::GradeName(layout.grade) << L"\r\n";
            out << L"// layout: size=" << type.size
                << L" members=" << layout.members.size() << L"\r\n";
            out << L"#[repr(C)]\r\n";
            out << L"pub struct " << identifier << L" {\r\n";
            bool inUnionGroup = false;
            for (const auto& member : layout.members) {
                if (member.isStatic) continue;
                if (member.isUnionMember && !inUnionGroup) {
                    out << L"    " << lang.GetString(
                        L"comment_export_rust_union_overlap",
                        L"// Flattened anonymous union: the following fields overlap at the same offset.") << L"\r\n";
                    out << L"    " << lang.GetString(
                        L"comment_export_rust_union_limitation",
                        L"// Rust #[repr(C)] cannot express this; use a union or raw byte access.") << L"\r\n";
                    inUnionGroup = true;
                } else if (!member.isUnionMember && inUnionGroup) {
                    inUnionGroup = false;
                }
                if (member.anonymousLayout) {
                    out << L"    " << lang.GetString(
                        L"comment_anonymous_aggregate_disabled",
                        L"// Anonymous struct/union member (expansion disabled)") << L"\r\n";
                    continue;
                }
                out << L"    pub " << SanitizeIdentifier(member.name) << L": "
                    << MapTypeForRust(PDBHeaderGenerator::RenderDeclaration(
                           member.typeRef, L"", true)) << L",\r\n";
            }
            out << L"}\r\n\r\n";
        }
    };
    exportTypes(moduleInfo.classes);
    exportTypes(moduleInfo.structs);
    return WriteUtf8File(filePath, out.str());
}

bool PDBExporter::ExportToCSharp(const ModuleInfo& moduleInfo, const std::wstring& filePath, bool expandBaseClasses) {
    std::wostringstream out;
    auto& lang = LanguageManager::GetInstance();
    out << lang.GetString(L"comment_export_csharp_header",
                          L"// Generated by PDB Insight. Best-effort StructLayout export.") << L"\r\n";
    out << L"using System.Runtime.InteropServices;\r\n\r\n";
    std::set<std::wstring> emitted;
    auto exportTypes = [&](const std::vector<ClassInfo>& types) {
        for (const auto& type : types) {
            const std::wstring identifier = SanitizeIdentifier(type.name);
            if (!emitted.insert(identifier).second) continue;
            const TypeLayoutModel layout = TypeLayoutModel::Build(type, &moduleInfo, expandBaseClasses, false);
            out << lang.GetString(L"comment_export_grade_prefix", L"// grade: ")
                << TypeLayoutModel::GradeName(layout.grade) << L"\r\n";
            out << L"// layout: size=" << type.size
                << L" members=" << layout.members.size() << L"\r\n";
            out << L"[StructLayout(LayoutKind.Explicit, Size = " << type.size << L")]\r\n";
            out << L"public struct " << identifier << L"\r\n{\r\n";
            for (const auto& member : layout.members) {
                if (member.isStatic || !member.offsetKnown) continue;
                if (member.isUnionMember) {
                    out << L"    " << lang.GetString(
                        L"comment_export_csharp_union_overlap",
                        L"// Flattened anonymous union member; explicit overlap is preserved by FieldOffset.") << L"\r\n";
                }
                if (member.anonymousLayout) {
                    out << L"    " << lang.GetString(
                        L"comment_anonymous_aggregate_disabled",
                        L"// Anonymous struct/union member (expansion disabled)") << L"\r\n";
                    continue;
                }
                out << L"    [FieldOffset(" << member.offset << L")] public "
                    << MapTypeForCSharp(PDBHeaderGenerator::RenderDeclaration(
                           member.typeRef, L"", true)) << L" "
                    << SanitizeIdentifier(member.name) << L";\r\n";
            }
            out << L"}\r\n\r\n";
        }
    };
    exportTypes(moduleInfo.classes);
    exportTypes(moduleInfo.structs);
    return WriteUtf8File(filePath, out.str());
}

bool PDBExporter::WriteUtf8File(const std::wstring& filePath, const std::wstring& content) {
    const int required = WideCharToMultiByte(CP_UTF8, 0, content.c_str(),
                                             static_cast<int>(content.size()),
                                             nullptr, 0, nullptr, nullptr);
    if (required <= 0) return content.empty();
    std::string bytes(static_cast<size_t>(required), '\0');
    WideCharToMultiByte(CP_UTF8, 0, content.c_str(),
                        static_cast<int>(content.size()), bytes.data(), required,
                        nullptr, nullptr);
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return out.good();
}

std::wstring PDBExporter::SanitizeIdentifier(const std::wstring& name) {
    std::wstring result;
    result.reserve(name.size());
    for (wchar_t c : name) {
        if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
            (c >= L'0' && c <= L'9') || c == L'_') {
            result += c;
        } else {
            result += L'_';
        }
    }
    if (result.empty()) result = L"Anonymous";
    if (result[0] >= L'0' && result[0] <= L'9') result.insert(result.begin(), L'_');
    return result;
}

std::wstring PDBExporter::MapTypeForRust(const std::wstring& type) {
    std::wstring result;
    for (wchar_t c : type) result += (c == L':') ? L'_' : c;

    auto trim = [](std::wstring value) {
        const size_t first = value.find_first_not_of(L" \t");
        if (first == std::wstring::npos) return std::wstring();
        const size_t last = value.find_last_not_of(L" \t");
        return value.substr(first, last - first + 1);
    };

    bool isConst = false;
    bool isPointer = false;
    const size_t prefix = result.find_first_not_of(L" \t");
    if (prefix != std::wstring::npos && result.compare(prefix, 5, L"const") == 0 &&
        (prefix + 5 == result.size() || result[prefix + 5] == L' ' || result[prefix + 5] == L'\t')) {
        result.erase(prefix, 5);
        result = trim(result);
        isConst = true;
    }
    while (!result.empty() && result.back() == L'*') {
        result.pop_back();
        result = trim(result);
        isPointer = true;
    }

    struct Mapping { const wchar_t* cpp; const wchar_t* rust; };
    static const Mapping mappings[] = {
        { L"void", L"()" }, { L"bool", L"bool" }, { L"char", L"i8" },
        { L"unsigned char", L"u8" }, { L"short", L"i16" },
        { L"unsigned short", L"u16" }, { L"int", L"i32" },
        { L"unsigned int", L"u32" }, { L"long", L"i32" },
        { L"unsigned long", L"u32" }, { L"long long", L"i64" },
        { L"unsigned long long", L"u64" }, { L"float", L"f32" },
        { L"double", L"f64" }, { L"wchar_t", L"u16" }
    };
    std::wstring mapped = result;
    for (const auto& mapping : mappings) {
        if (result == mapping.cpp) {
            mapped = mapping.rust;
            break;
        }
    }
    if (isPointer) {
        mapped = L"*mut " + mapped;
    }
    if (isConst) {
        mapped = L"const " + mapped;
    }
    return mapped;
}

std::wstring PDBExporter::MapTypeForCSharp(const std::wstring& type) {
    auto trim = [](std::wstring value) {
        const size_t first = value.find_first_not_of(L" \t");
        if (first == std::wstring::npos) return std::wstring();
        const size_t last = value.find_last_not_of(L" \t");
        return value.substr(first, last - first + 1);
    };

    std::wstring result = trim(type);
    const size_t prefix = result.find_first_not_of(L" \t");
    if (prefix != std::wstring::npos && result.compare(prefix, 5, L"const") == 0 &&
        (prefix + 5 == result.size() || result[prefix + 5] == L' ' || result[prefix + 5] == L'\t')) {
        result.erase(prefix, 5);
        result = trim(result);
    }

    struct Mapping { const wchar_t* cpp; const wchar_t* cs; };
    static const Mapping mappings[] = {
        { L"void", L"void" }, { L"bool", L"bool" }, { L"char", L"sbyte" },
        { L"unsigned char", L"byte" }, { L"short", L"short" },
        { L"unsigned short", L"ushort" }, { L"int", L"int" },
        { L"unsigned int", L"uint" }, { L"long", L"int" },
        { L"unsigned long", L"uint" }, { L"long long", L"long" },
        { L"unsigned long long", L"ulong" }, { L"float", L"float" },
        { L"double", L"double" }, { L"wchar_t", L"char" }
    };
    for (const auto& mapping : mappings) {
        if (result == mapping.cpp) return mapping.cs;
    }
    if (result.find(L'*') != std::wstring::npos) {
        const size_t star = result.find(L'*');
        const std::wstring base = trim(result.substr(0, star));
        return MapTypeForCSharp(base) + L"*";
    }
    return result;
}

std::wstring PDBExporter::EscapeJson(const std::wstring& str) {
    std::wstring result;
    for (wchar_t c : str) {
        switch (c) {
        case L'"': result += L"\\\""; break;
        case L'\\': result += L"\\\\"; break;
        case L'\n': result += L"\\n"; break;
        case L'\r': result += L"\\r"; break;
        case L'\t': result += L"\\t"; break;
        default:
            if (c < 0x20) {
                wchar_t buffer[8]{};
                swprintf_s(buffer, L"\\u%04x", static_cast<unsigned>(c));
                result += buffer;
            } else {
                result += c;
            }
            break;
        }
    }
    return result;
}
std::wstring PDBExporter::EscapeCSV(const std::wstring& str) {
    std::wstring result = str;
    bool needsQuotes = false;

    if (result.find(L',') != std::wstring::npos ||
        result.find(L'"') != std::wstring::npos ||
        result.find(L'\n') != std::wstring::npos) {
        needsQuotes = true;
    }

    size_t pos = 0;
    while ((pos = result.find(L'"', pos)) != std::wstring::npos) {
        result.insert(pos, L"\"");
        pos += 2;
    }

    if (needsQuotes) {
        result = L"\"" + result + L"\"";
    }

    return result;
}

std::wstring PDBExporter::EscapeXML(const std::wstring& str) {
    std::wstring result;
    for (wchar_t c : str) {
        switch (c) {
            case L'<': result += L"&lt;"; break;
            case L'>': result += L"&gt;"; break;
            case L'&': result += L"&amp;"; break;
            case L'"': result += L"&quot;"; break;
            case L'\'': result += L"&apos;"; break;
            default: result += c; break;
        }
    }
    return result;
}

std::wstring PDBExporter::GetCurrentDateTime() {
    time_t now = time(nullptr);
    struct tm tm_now;
    localtime_s(&tm_now, &now);

    std::wstringstream ss;
    ss << std::put_time(&tm_now, L"%Y-%m-%d %H:%M:%S");
    return ss.str();
}
