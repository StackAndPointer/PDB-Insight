#pragma once

#include "PDBData.h"

// Standalone C++17 storage layouts, independent of the source-like renderer.
namespace LayoutHeader {
bool Write(const ModuleInfo& module, const std::wstring& path);
}
