#include "ControlsManager.h"
#include "TypeRecoveryManager.h"
#include "TreeViewManager.h"
#include "ListViewManager.h"
#include "HeaderViewManager.h"
#include "ExportManager.h"
#include "SearchManager.h"
#include "FontManager.h"
#include "DPIManager.h"
#include <memory>
#include <set>
#include <uxtheme.h>

#pragma comment(lib, "uxtheme.lib")

namespace {
WCHAR g_searchTooltip[128] = L"";
WCHAR g_clearTooltip[128] = L"";
WCHAR g_historyTooltip[128] = L"";

constexpr int kGap = 6;
constexpr int kTopHeight = 36;
constexpr int kSplitterWidth = 6;

LRESULT CALLBACK TabNotifyProc(HWND tab, UINT message, WPARAM wParam, LPARAM lParam,
                               UINT_PTR, DWORD_PTR) {
    // The virtual list is parented to the tab, not the main window.
    if (message == WM_NOTIFY && reinterpret_cast<NMHDR*>(lParam)->hwndFrom == hListView)
        return SendMessageW(GetParent(tab), message, wParam, lParam);
    return DefSubclassProc(tab, message, wParam, lParam);
}

int SplitterWidth() {
    return max(DPIManager::ScaleX(kSplitterWidth), DPIManager::ScaleX(4));
}

int SplitterMinimum() {
    return DPIManager::ScaleX(180);
}

int SplitterMaximum(HWND hWnd) {
    RECT rect{};
    GetClientRect(hWnd, &rect);
    return max(SplitterMinimum(), rect.right - DPIManager::ScaleX(320));
}

void ClampSplitter(HWND hWnd) {
    g_splitterPos = max(SplitterMinimum(), min(g_splitterPos, SplitterMaximum(hWnd)));
}

void MoveSplitter(HWND hWnd, int delta) {
    g_splitterPos += delta;
    ClampSplitter(hWnd);
    LayoutMainWindow(GetParent(hWnd));
}

void CopySelectedListCell() {
    int item = ListView_GetNextItem(hListView, -1, LVNI_SELECTED);
    if (item < 0) return;

    WCHAR buffer[4096] = L"";
    LVITEMW lvi{};
    lvi.iItem = item;
    lvi.iSubItem = g_lastClickedSubItem;
    lvi.mask = LVIF_TEXT;
    lvi.pszText = buffer;
    lvi.cchTextMax = _countof(buffer);
    ListView_GetItem(hListView, &lvi);

    std::wstring selectedText = buffer;
    if (!OpenClipboard(g_hMainWindow)) return;
    EmptyClipboard();
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, (selectedText.size() + 1) * sizeof(WCHAR));
    if (memory) {
        auto data = static_cast<WCHAR*>(GlobalLock(memory));
        if (data) {
            wcscpy_s(data, selectedText.size() + 1, selectedText.c_str());
            GlobalUnlock(memory);
            SetClipboardData(CF_UNICODETEXT, memory);
        } else {
            GlobalFree(memory);
        }
    }
    CloseClipboard();
}

void SearchSelectedListCell() {
    int item = ListView_GetNextItem(hListView, -1, LVNI_SELECTED);
    if (item < 0) {
        SetFocus(hEditSearch);
        return;
    }

    WCHAR buffer[4096] = L"";
    LVITEMW lvi{};
    lvi.iItem = item;
    lvi.iSubItem = g_lastClickedSubItem;
    lvi.mask = LVIF_TEXT;
    lvi.pszText = buffer;
    lvi.cchTextMax = _countof(buffer);
    ListView_GetItem(hListView, &lvi);
    SetWindowTextW(hEditSearch, buffer);
    SearchItems(buffer);
}

bool SearchRichEditSelection(HWND hRichEdit) {
    if (!hRichEdit || !hEditSearch) return false;

    CHARRANGE selection{};
    SendMessageW(hRichEdit, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&selection));
    if (selection.cpMin == selection.cpMax) return false;

    const std::wstring text = ReadRichEditText(hRichEdit);
    const LONG begin = max(0L, min(selection.cpMin, static_cast<LONG>(text.size())));
    const LONG end = max(begin, min(selection.cpMax, static_cast<LONG>(text.size())));
    if (begin == end) return false;

    const std::wstring selected = text.substr(
        static_cast<size_t>(begin), static_cast<size_t>(end - begin));
    if (selected.empty()) return false;

    SetWindowTextW(hEditSearch, selected.c_str());
    SetFocus(hEditSearch);
    SendMessageW(hEditSearch, EM_SETSEL, 0, -1);
    SearchItems(selected);
    return true;
}

void AddTooltip(HWND tool, const WCHAR* text, UINT id) {
    TOOLINFOW info{};
    info.cbSize = sizeof(info);
    info.hwnd = tool;
    info.uId = id;
    info.uFlags = TTF_SUBCLASS | TTF_IDISHWND;
    info.lpszText = const_cast<WCHAR*>(text);
    GetClientRect(tool, &info.rect);
    SendMessageW(hTooltip, TTM_ADDTOOL, 0, reinterpret_cast<LPARAM>(&info));
}

void UpdateTooltipText(HWND tool, UINT id, WCHAR* buffer, size_t capacity, const std::wstring& text) {
    if (!buffer || capacity == 0) return;
    wcsncpy_s(buffer, capacity, text.c_str(), _TRUNCATE);
    TOOLINFOW info{};
    info.cbSize = sizeof(info);
    info.hwnd = tool;
    info.uId = id;
    info.uFlags = TTF_SUBCLASS | TTF_IDISHWND;
    info.lpszText = buffer;
    GetClientRect(tool, &info.rect);
    SendMessageW(hTooltip, TTM_UPDATETIPTEXT, 0, reinterpret_cast<LPARAM>(&info));
}

int UiTextHeight() {
    HDC dc = GetDC(g_hMainWindow);
    if (!dc) return DPIManager::ScaleY(18);
    HFONT oldFont = reinterpret_cast<HFONT>(SelectObject(dc, FontManager::GetDefaultFont()));
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    if (oldFont) SelectObject(dc, oldFont);
    ReleaseDC(g_hMainWindow, dc);
    return metrics.tmHeight;
}

int ButtonTextWidth(HWND button) {
    if (!button) return 0;
    const int length = GetWindowTextLengthW(button);
    if (length <= 0) return 0;
    std::wstring text(static_cast<size_t>(length) + 1, L'\0');
    GetWindowTextW(button, &text[0], length + 1);
    text.resize(static_cast<size_t>(length));
    HDC dc = GetDC(button);
    if (!dc) return 0;
    HFONT oldFont = reinterpret_cast<HFONT>(SelectObject(dc,
        reinterpret_cast<HFONT>(SendMessageW(button, WM_GETFONT, 0, 0))));
    SIZE size{};
    GetTextExtentPoint32W(dc, text.c_str(), length, &size);
    if (oldFont) SelectObject(dc, oldFont);
    ReleaseDC(button, dc);
    return size.cx + DPIManager::ScaleX(24);
}
}

LRESULT CALLBACK ClearButtonProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    LRESULT result = CallWindowProcW(g_pOldClearButtonProc, hWnd, message, wParam, lParam);
    if (message == BM_CLICK || message == WM_LBUTTONUP ||
        message == WM_LBUTTONDOWN ||
        (message == WM_KEYUP && (wParam == VK_SPACE || wParam == VK_RETURN))) {
        HWND edit = GetDlgItem(GetParent(hWnd), ID_EDIT_SEARCH);
        if (edit) SetWindowTextW(edit, L"");
        ClearSearchBox();
    }
    return result;
}

LRESULT CALLBACK SplitterProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_SETCURSOR:
        SetCursor(LoadCursor(nullptr, IDC_SIZEWE));
        return TRUE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(hWnd, &paint);
        RECT client{};
        GetClientRect(hWnd, &client);
        FillRect(dc, &client, GetSysColorBrush(COLOR_3DFACE));
        if (GetFocus() == hWnd) {
            DrawFocusRect(dc, &client);
        }
        EndPaint(hWnd, &paint);
        return 0;
    }
    case WM_SETFOCUS:
        InvalidateRect(hWnd, nullptr, TRUE);
        return 0;
    case WM_LBUTTONDOWN:
        g_splitterDragging = true;
        SetFocus(hWnd);
        SetCapture(hWnd);
        return 0;
    case WM_LBUTTONUP:
        if (g_splitterDragging) {
            g_splitterDragging = false;
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        g_splitterDragging = false;
        return 0;
    case WM_MOUSEMOVE:
        if (g_splitterDragging) {
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ClientToScreen(hWnd, &pt);
            ScreenToClient(GetParent(hWnd), &pt);
            g_splitterPos = pt.x - SplitterWidth() / 2;
            ClampSplitter(GetParent(hWnd));
            LayoutMainWindow(GetParent(hWnd));
        }
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_KEYDOWN:
        if (wParam == VK_LEFT) {
            MoveSplitter(hWnd, -DPIManager::ScaleX(16));
            return 0;
        }
        if (wParam == VK_RIGHT) {
            MoveSplitter(hWnd, DPIManager::ScaleX(16));
            return 0;
        }
        if (wParam == VK_HOME) {
            g_splitterPos = SplitterMinimum();
            LayoutMainWindow(GetParent(hWnd));
            return 0;
        }
        if (wParam == VK_END) {
            g_splitterPos = SplitterMaximum(GetParent(hWnd));
            LayoutMainWindow(GetParent(hWnd));
            return 0;
        }
        break;
    case WM_LBUTTONDBLCLK:
        RECT rect{};
        GetClientRect(GetParent(hWnd), &rect);
        g_splitterPos = rect.right / 3;
        LayoutMainWindow(GetParent(hWnd));
        return 0;
    }
    return CallWindowProcW(g_pOldSplitterProc, hWnd, message, wParam, lParam);
}

LRESULT CALLBACK TreeViewProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_VSCROLL || message == WM_MOUSEWHEEL ||
        message == WM_KEYDOWN || message == WM_LBUTTONUP) {
        LRESULT result = CallWindowProcW(g_pOldTreeViewProc, hWnd, message, wParam, lParam);
        AutoLoadMoreSearchResults();
        AutoExtendTreeCategory();
        return result;
    }
    return CallWindowProcW(g_pOldTreeViewProc, hWnd, message, wParam, lParam);
}

LRESULT CALLBACK ListViewProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_KEYDOWN && GetKeyState(VK_CONTROL) < 0) {
        if (wParam == 'C') {
            CopySelectedListCell();
            return 0;
        }
        if (wParam == 'F') {
            SearchSelectedListCell();
            return 0;
        }
    }
    if (message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN) {
        LVHITTESTINFO hit{};
        hit.pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ListView_SubItemHitTest(hListView, &hit);
        g_lastClickedSubItem = hit.iSubItem >= 0 ? hit.iSubItem : 0;
    }
    if (message == WM_CONTEXTMENU) {
        ShowListViewContextMenu(GetParent(hWnd), GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        return 0;
    }
    return CallWindowProcW(g_pOldListViewProc, hWnd, message, wParam, lParam);
}

LRESULT CALLBACK RichEditProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    // RichEdit already owns mouse selection, capture, auto-scroll, and word
    // selection. Reimplementing that state here broke drag selection and made
    // the control look as though it no longer supported text selection. Let
    // the native control process these messages; only intercept keyboard
    // shortcuts and the context menu below.
    if (message == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000) != 0) {
        if (wParam == 'C') {
            SendMessageW(hWnd, WM_COPY, 0, 0);
            return 0;
        }
        if (wParam == 'F') {
            SearchRichEditSelection(hWnd);
            return 0;
        }
    }
    if (message == WM_RBUTTONDOWN) {
        POINT screenPoint{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ClientToScreen(hWnd, &screenPoint);
        ShowRichEditContextMenu(GetParent(hWnd), screenPoint.x, screenPoint.y);
        return 0;
    }
    if (message == WM_CONTEXTMENU) {
        ShowRichEditContextMenu(GetParent(hWnd), GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        return 0;
    }
    return CallWindowProcW(g_pOldRichEditProc, hWnd, message, wParam, lParam);
}

void ShowRichEditContextMenu(HWND hWnd, int x, int y) {
    if (!hRichEdit) return;
    CHARRANGE selection{};
    SendMessageW(hRichEdit, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&selection));
    bool hasSelection = selection.cpMin != selection.cpMax;

    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, hasSelection ? MF_ENABLED : MF_GRAYED, 1001, LANG_STR(L"menu_copy").c_str());
    AppendMenuW(menu, hasSelection ? MF_ENABLED : MF_GRAYED, 1003, LANG_STR(L"menu_search").c_str());

    POINT pt{x, y};
    if (x == -1 && y == -1) GetCursorPos(&pt);
    int command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, hWnd, nullptr);
    DestroyMenu(menu);

    if (command == 1001) {
        SendMessageW(hRichEdit, WM_COPY, 0, 0);
    } else if (command == 1003 && hasSelection) {
        SearchRichEditSelection(hRichEdit);
    }
}

void ShowListViewContextMenu(HWND hWnd, int x, int y) {
    if (!hListView || ListView_GetNextItem(hListView, -1, LVNI_SELECTED) < 0) return;

    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_ENABLED, 2001, LANG_STR(L"menu_copy").c_str());
    AppendMenuW(menu, MF_ENABLED, 2002, LANG_STR(L"menu_search").c_str());

    POINT pt{x, y};
    if (x == -1 && y == -1) GetCursorPos(&pt);
    int command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, hWnd, nullptr);
    DestroyMenu(menu);

    if (command == 2001) CopySelectedListCell();
    if (command == 2002) SearchSelectedListCell();
}

void CreateControls(HWND hWnd) {
    g_hMainWindow = hWnd;

    hTooltip = CreateWindowExW(0, TOOLTIPS_CLASSW, nullptr,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, hWnd, nullptr, hInst, nullptr);

    hEditSearch = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_WANTRETURN,
        0, 0, 0, 0, hWnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(ID_EDIT_SEARCH)), hInst, nullptr);
    g_pOldEditProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(hEditSearch, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(SearchEditProc)));

    hButtonClearSearch = CreateWindowExW(0, L"BUTTON", L"×",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 0, 0, hWnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(ID_BUTTON_CLEAR_SEARCH)), hInst, nullptr);
    g_pOldClearButtonProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
        hButtonClearSearch, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(ClearButtonProc)));

    hButtonSearch = CreateWindowExW(0, L"BUTTON", LANG_STR(L"button_search").c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
        0, 0, 0, 0, hWnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(ID_BUTTON_SEARCH)), hInst, nullptr);

    hButtonSearchHistory = CreateWindowExW(0, L"BUTTON", L"▼",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 0, 0, hWnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(ID_BUTTON_SEARCH_HISTORY)), hInst, nullptr);

    hProgressTask = CreateWindowExW(0, PROGRESS_CLASSW, nullptr,
        WS_CHILD | PBS_SMOOTH,
        0, 0, 0, 0, hWnd, nullptr, hInst, nullptr);
    SendMessageW(hProgressTask, PBM_SETRANGE32, 0, 100);

    hButtonCancelTask = CreateWindowExW(0, L"BUTTON", LANG_STR(L"button_cancel_task").c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 0, 0, hWnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(ID_BUTTON_CANCEL_TASK)), hInst, nullptr);

    hTreeView = CreateWindowExW(WS_EX_CLIENTEDGE, WC_TREEVIEWW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | TVS_HASLINES | TVS_HASBUTTONS | TVS_LINESATROOT | WS_VSCROLL,
        0, 0, 0, 0, hWnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(ID_TREEVIEW)), hInst, nullptr);
    g_pOldTreeViewProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(hTreeView, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(TreeViewProc)));

    hSplitter = CreateWindowExW(0, L"STATIC", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | SS_NOTIFY,
        0, 0, 0, 0, hWnd, nullptr, hInst, nullptr);
    g_pOldSplitterProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(hSplitter, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(SplitterProc)));

    hTabCtrl = CreateWindowExW(0, WC_TABCONTROLW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS,
        0, 0, 0, 0, hWnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(ID_TABCTRL)), hInst, nullptr);

    wcscpy_s(g_szTabText1, LANG_STR(L"tab_details").c_str());
    wcscpy_s(g_szTabText2, LANG_STR(L"tab_header").c_str());
    TCITEM item{};
    item.mask = TCIF_TEXT;
    item.pszText = g_szTabText1;
    TabCtrl_InsertItem(hTabCtrl, 0, &item);
    item.pszText = g_szTabText2;
    TabCtrl_InsertItem(hTabCtrl, 1, &item);
    SetWindowSubclass(hTabCtrl, TabNotifyProc, 1, 0);

    hListView = CreateWindowExW(0, WC_LISTVIEWW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL |
        LVS_SHOWSELALWAYS | LVS_OWNERDATA | WS_VSCROLL | WS_HSCROLL,
        0, 0, 0, 0, hTabCtrl, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(ID_LISTVIEW)), hInst, nullptr);
    g_pOldListViewProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(hListView, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(ListViewProc)));

    // Prefer the RichEdit 4.1 window class. RichEdit 2.0 (RICHEDIT_CLASSW)
    // silently stops honouring EM_SETCHARFORMAT after ~32K of text, which left
    // large header-view documents only half syntax-highlighted.
    hRichEdit = CreateWindowExW(WS_EX_CLIENTEDGE, MSFTEDIT_CLASS, L"",
        WS_CHILD | WS_TABSTOP | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_NOHIDESEL,
        0, 0, 0, 0, hTabCtrl, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(ID_RICHEDIT)), hInst, nullptr);
    if (!hRichEdit) {
        hRichEdit = CreateWindowExW(WS_EX_CLIENTEDGE, RICHEDIT_CLASSW, L"",
            WS_CHILD | WS_TABSTOP | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_NOHIDESEL,
            0, 0, 0, 0, hTabCtrl, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(ID_RICHEDIT)), hInst, nullptr);
    }
    if (hRichEdit) {
        // RichEdit defaults can truncate large generated headers before the
        // renderer sees them, making all later syntax offsets appear wrong.
        SendMessageW(hRichEdit, EM_EXLIMITTEXT, 0, static_cast<LPARAM>(0x7FFFFFFE));
    }
    g_pOldRichEditProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(hRichEdit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(RichEditProc)));
    ShowWindow(hRichEdit, SW_HIDE);
    hButtonCopyHeader = CreateWindowExW(0, L"BUTTON", LANG_STR(L"menu_copy").c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, hWnd,
        reinterpret_cast<HMENU>(static_cast<UINT_PTR>(ID_BUTTON_COPY_HEADER)), hInst, nullptr);
    ShowWindow(hButtonCopyHeader, SW_HIDE);
    hButtonRecoverType = CreateWindowExW(0, L"BUTTON", LANG_STR(L"button_recover_type").c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, hWnd,
        reinterpret_cast<HMENU>(static_cast<UINT_PTR>(ID_BUTTON_RECOVER_TYPE)), hInst, nullptr);
    ShowWindow(hButtonRecoverType, SW_HIDE);
    hButtonExportPreview = CreateWindowExW(0, L"BUTTON", LANG_STR(L"button_export_preview").c_str(),
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, hWnd,
        reinterpret_cast<HMENU>(static_cast<UINT_PTR>(ID_BUTTON_EXPORT_PREVIEW)), hInst, nullptr);
    ShowWindow(hButtonExportPreview, SW_HIDE);

    ListView_SetExtendedListViewStyle(hListView, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
    TreeView_SetIndent(hTreeView, DPIManager::ScaleX(18));
    TreeView_SetItemHeight(hTreeView, max(DPIManager::ScaleY(22), UiTextHeight() + DPIManager::ScaleY(4)));
    TreeView_SetExtendedStyle(hTreeView, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    SetWindowTheme(hTreeView, L"Explorer", nullptr);
    SetWindowTheme(hListView, L"Explorer", nullptr);
    SetWindowTheme(hTabCtrl, L"Explorer", nullptr);

    hStatusBar = CreateWindowExW(0, STATUSCLASSNAMEW, L"",
        WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
        0, 0, 0, 0, hWnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(ID_STATUSBAR)), hInst, nullptr);

    ApplyApplicationFonts();
    FontManager::ApplyHeaderViewFont(hRichEdit);
    UpdateControlTooltips();
    AddTooltip(hEditSearch, g_searchTooltip, ID_EDIT_SEARCH);
    AddTooltip(hButtonClearSearch, g_clearTooltip, ID_BUTTON_CLEAR_SEARCH);
    AddTooltip(hButtonSearchHistory, g_historyTooltip, ID_BUTTON_SEARCH_HISTORY);
    SendMessageW(hEditSearch, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(LANG_STR(L"search_placeholder").c_str()));
    LayoutMainWindow(hWnd);
    UpdateSearchClearButton();
    UpdateStatusBar(LANG_STR(L"status_ready"));
}

void ApplyApplicationFonts() {
    HFONT uiFont = FontManager::GetDefaultFont();
    HWND controls[] = {
        hEditSearch, hButtonClearSearch, hButtonSearch, hButtonSearchHistory,
        hButtonCopyHeader, hButtonRecoverType, hButtonExportPreview,
        hButtonCancelTask, hTreeView, hTabCtrl, hListView, hStatusBar
    };
    for (HWND control : controls) {
        if (control) SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(uiFont), TRUE);
    }
    FontManager::ApplyHeaderViewFont(hRichEdit);
}

void UpdateControlTooltips() {
    if (!hTooltip) return;
    UpdateTooltipText(hEditSearch, ID_EDIT_SEARCH, g_searchTooltip, _countof(g_searchTooltip), LANG_STR(L"search_tooltip"));
    UpdateTooltipText(hButtonClearSearch, ID_BUTTON_CLEAR_SEARCH, g_clearTooltip, _countof(g_clearTooltip), LANG_STR(L"clear_search"));
    UpdateTooltipText(hButtonSearchHistory, ID_BUTTON_SEARCH_HISTORY, g_historyTooltip, _countof(g_historyTooltip), LANG_STR(L"search_history"));
}

void SetTaskMode(bool active) {
    ShowWindow(hProgressTask, active ? SW_SHOW : SW_HIDE);
    ShowWindow(hButtonCancelTask, active ? SW_SHOW : SW_HIDE);
    ShowWindow(hEditSearch, active ? SW_HIDE : SW_SHOW);
    ShowWindow(hButtonSearch, active ? SW_HIDE : SW_SHOW);
    ShowWindow(hButtonSearchHistory, active ? SW_HIDE : SW_SHOW);
    ShowWindow(hButtonClearSearch, active ? SW_HIDE : SW_SHOW);
    if (active) SendMessageW(hProgressTask, PBM_SETPOS, 0, 0);
    LayoutMainWindow(g_hMainWindow);
    UpdateSearchClearButton();
}

void ClearSearchBox() {
    SendMessageW(hEditSearch, EM_SETSEL, 0, -1);
    SendMessageW(hEditSearch, WM_CLEAR, 0, 0);
    SetWindowTextW(hEditSearch, L"");
    SetDlgItemTextW(g_hMainWindow, ID_EDIT_SEARCH, L"");
    SendMessageW(hEditSearch, EM_SETSEL, 0, 0);
    SearchItems(L"", false);
}

void UpdateSearchClearButton() {
    if (!hButtonClearSearch || !hEditSearch) return;
    const bool taskActive = IsWindowVisible(hProgressTask) != FALSE;
    const bool hasQuery = GetWindowTextLengthW(hEditSearch) > 0;
    ShowWindow(hButtonClearSearch, !taskActive && hasQuery ? SW_SHOW : SW_HIDE);
}

void UpdateStatusBar(const std::wstring& text) {
    if (hStatusBar) SendMessageW(hStatusBar, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(text.c_str()));
}

void LayoutMainWindow(HWND hWnd) {
    if (!hWnd || !hTreeView || !hTabCtrl || !hStatusBar) return;

    RECT rect{};
    GetClientRect(hWnd, &rect);
    SendMessageW(hStatusBar, WM_SIZE, 0, 0);
    RECT statusRect{};
    GetWindowRect(hStatusBar, &statusRect);
    int statusHeight = statusRect.bottom - statusRect.top;
    int margin = DPIManager::ScaleX(10);
    int gap = DPIManager::ScaleX(kGap);
    int controlHeight = max(DPIManager::ScaleY(24), UiTextHeight() + DPIManager::ScaleY(6));
    int topHeight = max(DPIManager::ScaleY(kTopHeight),
        DPIManager::ScaleY(6) + controlHeight + DPIManager::ScaleY(6));
    int contentBottom = max(topHeight, rect.bottom - statusHeight);

    bool taskActive = IsWindowVisible(hProgressTask);
    int clearWidth = DPIManager::ScaleX(32);
    int searchWidth = max(DPIManager::ScaleX(82), ButtonTextWidth(hButtonSearch));
    int historyWidth = DPIManager::ScaleX(34);
    int cancelWidth = max(DPIManager::ScaleX(88), ButtonTextWidth(hButtonCancelTask));
    int y = DPIManager::ScaleY(6);

    if (taskActive) {
        int progressWidth = max(DPIManager::ScaleX(120),
            rect.right - margin * 2 - cancelWidth - gap);
        SetWindowPos(hProgressTask, nullptr, margin, y, progressWidth, controlHeight, SWP_NOZORDER);
        SetWindowPos(hButtonCancelTask, nullptr, margin + progressWidth + gap, y, cancelWidth, controlHeight, SWP_NOZORDER);
    } else {
        // Lay the action buttons out from the right edge so the clear,
        // search, and history controls can never overflow or clip the window
        // at the minimum width; the edit box absorbs whatever space remains.
        int historyX = rect.right - margin - historyWidth;
        int searchX = historyX - gap - searchWidth;
        int clearX = searchX - gap - clearWidth;
        int editWidth = max(DPIManager::ScaleX(80), clearX - gap - margin);
        SetWindowPos(hEditSearch, nullptr, margin, y, editWidth, controlHeight, SWP_NOZORDER);
        SetWindowPos(hButtonClearSearch, nullptr, clearX, y, clearWidth, controlHeight, SWP_NOZORDER);
        SetWindowPos(hButtonSearch, nullptr, searchX, y, searchWidth, controlHeight, SWP_NOZORDER);
        SetWindowPos(hButtonSearchHistory, nullptr, historyX, y, historyWidth, controlHeight, SWP_NOZORDER);
    }

    ClampSplitter(hWnd);
    int contentHeight = contentBottom - topHeight;
    SetWindowPos(hTreeView, nullptr, 0, topHeight, g_splitterPos, contentHeight, SWP_NOZORDER);
    const int splitterWidth = SplitterWidth();
    SetWindowPos(hSplitter, nullptr, g_splitterPos, topHeight, splitterWidth, contentHeight, SWP_NOZORDER);
    SetWindowPos(hTabCtrl, nullptr, g_splitterPos + splitterWidth, topHeight,
        max(0, rect.right - g_splitterPos - splitterWidth), contentHeight, SWP_NOZORDER);

    RECT tabRect{};
    GetClientRect(hTabCtrl, &tabRect);
    TabCtrl_AdjustRect(hTabCtrl, FALSE, &tabRect);
    SetWindowPos(hListView, nullptr, tabRect.left, tabRect.top,
        max(0, tabRect.right - tabRect.left), max(0, tabRect.bottom - tabRect.top), SWP_NOZORDER);
    RECT tabClient{};
    GetClientRect(hTabCtrl, &tabClient);
    POINT tabOrigin{tabClient.left, tabClient.top};
    ClientToScreen(hTabCtrl, &tabOrigin);
    ScreenToClient(hWnd, &tabOrigin);
    const int copyButtonWidth = max(DPIManager::ScaleX(76), ButtonTextWidth(hButtonCopyHeader));
    const int recoverButtonWidth = max(DPIManager::ScaleX(96), ButtonTextWidth(hButtonRecoverType));
    const int previewButtonWidth = max(DPIManager::ScaleX(104), ButtonTextWidth(hButtonExportPreview));
    const int buttonHeight = max(DPIManager::ScaleY(24), UiTextHeight() + DPIManager::ScaleY(4));
    const int buttonGap = DPIManager::ScaleX(6);
    const int rightInset = DPIManager::ScaleX(4);
    RECT label{};
    TabCtrl_GetItemRect(hTabCtrl, 1, &label);
    const int toolbarWidth = copyButtonWidth + recoverButtonWidth + previewButtonWidth + 2 * buttonGap;
    const bool separate = label.right + toolbarWidth + 3 * rightInset > tabClient.right ||
                          buttonHeight > tabRect.top;
    const int buttonY = tabOrigin.y + (separate ? tabRect.top : (tabRect.top - buttonHeight) / 2);
    const int headerTop = tabRect.top + (separate ? buttonHeight + rightInset : 0);
    SetWindowPos(hRichEdit, nullptr, tabRect.left, headerTop, max(0, tabRect.right - tabRect.left),
        max(0, tabRect.bottom - headerTop), SWP_NOZORDER);
    int buttonRight = tabOrigin.x + tabClient.right - rightInset;
    int copyX = max(tabOrigin.x + rightInset, buttonRight - copyButtonWidth);
    int recoverX = max(tabOrigin.x + rightInset, copyX - buttonGap - recoverButtonWidth);
    int previewX = max(tabOrigin.x + rightInset, recoverX - buttonGap - previewButtonWidth);
    SetWindowPos(hButtonExportPreview, HWND_TOP, previewX, buttonY, previewButtonWidth, buttonHeight, SWP_NOACTIVATE);
    SetWindowPos(hButtonCopyHeader, HWND_TOP, copyX, buttonY, copyButtonWidth, buttonHeight, SWP_NOACTIVATE);
    SetWindowPos(hButtonRecoverType, HWND_TOP, recoverX, buttonY, recoverButtonWidth, buttonHeight, SWP_NOACTIVATE);

    ResizeListViewColumns();
    UpdateTabViews(false);
}

void UpdateSplitterPosition(HWND hWnd) {
    LayoutMainWindow(hWnd);
}

void UpdateTabViews(bool refreshContent) {
    if (!hTabCtrl || !hListView || !hRichEdit) return;
    int tabIndex = TabCtrl_GetCurSel(hTabCtrl);
    ShowWindow(hListView, tabIndex == 0 ? SW_SHOW : SW_HIDE);
    ShowWindow(hRichEdit, tabIndex == 0 ? SW_HIDE : SW_SHOW);
    if (hButtonCopyHeader) ShowWindow(hButtonCopyHeader, tabIndex == 0 ? SW_HIDE : SW_SHOW);
    if (hButtonRecoverType) ShowWindow(hButtonRecoverType, tabIndex == 0 ? SW_HIDE : SW_SHOW);
    if (hButtonExportPreview) ShowWindow(hButtonExportPreview, tabIndex == 0 ? SW_HIDE : SW_SHOW);
    if (!refreshContent) return;

    HTREEITEM selected = TreeView_GetSelection(hTreeView);
    if (!selected || !g_pdbLoaded) return;
    if (tabIndex == 0) PopulateListView(selected);
    else ShowHeaderView(selected);
}

void ShowExportPreviewMenu(HWND owner, int x, int y) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, ID_PREVIEW_CSV, LANG_STR(L"preview_csv").c_str());
    AppendMenuW(menu, MF_STRING, ID_PREVIEW_XML, LANG_STR(L"preview_xml").c_str());
    AppendMenuW(menu, MF_STRING, ID_PREVIEW_JSON, LANG_STR(L"preview_json").c_str());
    AppendMenuW(menu, MF_STRING, ID_PREVIEW_IDL, LANG_STR(L"preview_idl").c_str());
    AppendMenuW(menu, MF_STRING, ID_PREVIEW_RUST, LANG_STR(L"preview_rust").c_str());
    AppendMenuW(menu, MF_STRING, ID_PREVIEW_CSHARP, LANG_STR(L"preview_csharp").c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_PREVIEW_HEADER, LANG_STR(L"preview_header").c_str());
    const int command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, x, y, 0, owner, nullptr);
    DestroyMenu(menu);
    if (command >= ID_PREVIEW_CSV && command <= ID_PREVIEW_HEADER) {
        PreviewExport(owner, command);
    }
}

void CopyHeaderText() {
    if (!hRichEdit) return;

    CHARRANGE selection{};
    SendMessageW(hRichEdit, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&selection));
    const bool hadSelection = selection.cpMin != selection.cpMax;
    if (!hadSelection) {
        SendMessageW(hRichEdit, EM_SETSEL, 0, -1);
    }
    SendMessageW(hRichEdit, WM_COPY, 0, 0);
    if (!hadSelection) {
        SendMessageW(hRichEdit, EM_SETSEL, 0, 0);
    }
}

void SearchFocusedContent() {
    HWND focus = GetFocus();
    if (focus == hRichEdit) {
        SearchRichEditSelection(hRichEdit);
        return;
    }
    if (focus == hListView) {
        SearchSelectedListCell();
        return;
    }
    if (focus == hEditSearch) {
        const int length = GetWindowTextLengthW(hEditSearch);
        std::wstring text(static_cast<size_t>(length) + 1, L'\0');
        GetWindowTextW(hEditSearch, &text[0], length + 1);
        text.resize(static_cast<size_t>(length));
        if (!text.empty()) SearchItems(text);
    }
}

void CopyFocusedContent() {
    HWND focus = GetFocus();
    if (focus == hRichEdit || focus == hEditSearch) {
        SendMessageW(focus, WM_COPY, 0, 0);
    } else if (focus == hListView) {
        CopySelectedListCell();
    } else if (focus == hTreeView) {
        HTREEITEM selected = TreeView_GetSelection(hTreeView);
        if (!selected) return;
        WCHAR text[4096] = L"";
        TVITEM item{};
        item.mask = TVIF_TEXT;
        item.hItem = selected;
        item.pszText = text;
        item.cchTextMax = _countof(text);
        if (TreeView_GetItem(hTreeView, &item)) {
            std::wstring value = text;
            if (OpenClipboard(g_hMainWindow)) {
                EmptyClipboard();
                HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, (value.size() + 1) * sizeof(WCHAR));
                if (memory) {
                    auto data = static_cast<WCHAR*>(GlobalLock(memory));
                    if (data) {
                        wcscpy_s(data, value.size() + 1, value.c_str());
                        GlobalUnlock(memory);
                        SetClipboardData(CF_UNICODETEXT, memory);
                    }
                }
                CloseClipboard();
            }
        }
    }
}
