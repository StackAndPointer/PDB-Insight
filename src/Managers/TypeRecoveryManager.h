#pragma once

#include "PDBViewerGlobals.h"

// Opens a modal dialog that lets the user correct the spelling of the type
// currently shown in the header view. The correction is stored in the shared
// TypeOverrideStore and appended to the configured override profile, so the
// next render and every export use the corrected name.
void RecoverCurrentType(HWND owner);
