#pragma once

#include "PDBData.h"
#include "TypeLayoutModel.h"
#include <string>
#include <vector>

// One row of the details table: a localized property name and its value.
// The details view renders these directly; keeping the row builder free of
// Win32 lets the layout contract be tested headlessly against the same
// TypeLayoutModel the header and JSON exporters consume.
struct LayoutDetailRow {
    std::wstring name;
    std::wstring value;
};

// Localized, comma-separated description of a layout's reconstruction issues.
std::wstring DescribeLayoutIssues(const TypeLayoutModel& layout);

// Render one member as a declaration line plus an optional offset/bit range.
std::wstring DescribeMemberDeclarationRow(const TypeLayoutMember& member,
                                          NumberDisplayMode numberMode,
                                          std::wstring* offsetText);

// Build the complete details table for a class/struct/union from the shared
// structured layout.
std::vector<LayoutDetailRow> BuildClassDetailRows(
    const ClassInfo& type, const TypeLayoutModel& layout,
    NumberDisplayMode numberMode, bool expandBaseClasses, bool inventoryOnly);

// Build the complete details table for an enum from the shared enum layout
// model so the GUI, header banner, and JSON export report the same grade and
// issue list.
std::vector<LayoutDetailRow> BuildEnumDetailRows(
    const EnumInfo& type, const EnumLayoutModel& layout,
    NumberDisplayMode numberMode);
