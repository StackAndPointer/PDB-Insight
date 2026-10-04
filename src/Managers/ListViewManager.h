#pragma once

#include "PDBViewerGlobals.h"

void PopulateListView(HTREEITEM hItem);
void HandleListViewGetDispInfo(NMLVDISPINFOW* info);
void AddListViewColumn(int index, const std::wstring& text, int width);
void ResizeListViewColumns();
// Posts the materialized record for an inventory-only type back to the UI
// thread. Kept in the public header so MainWindow's message loop can route it.
constexpr UINT WM_APP_TYPE_MATERIALIZED = WM_APP + 43;
// Stops the background grade-prefetch worker. Must be called before the list
// control is destroyed so the worker cannot touch a dead HWND.
void ShutdownListViewManager();
// Handles WM_APP_TYPE_MATERIALIZED on the UI thread.
void HandleTypeMaterializedMessage(UINT message, WPARAM wParam, LPARAM lParam);
