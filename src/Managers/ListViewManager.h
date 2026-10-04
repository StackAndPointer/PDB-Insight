#pragma once

#include "PDBViewerGlobals.h"

void PopulateListView(HTREEITEM hItem);
void HandleListViewGetDispInfo(NMLVDISPINFOW* info);
void AddListViewColumn(int index, const std::wstring& text, int width);
void ResizeListViewColumns();
// Stops the background grade-prefetch worker. Must be called before the list
// control is destroyed so the worker cannot touch a dead HWND.
void ShutdownListViewManager();
