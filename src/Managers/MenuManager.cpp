#include "MenuManager.h"
#include "ControlsManager.h"
#include "TreeViewManager.h"
#include "ListViewManager.h"
#include "HeaderViewManager.h"

void ShowOffsetModeMenu(HWND hWnd, int x, int y)
{
    HMENU hMenu = CreatePopupMenu();
    
    UINT flagsHex = MF_STRING;
    UINT flagsDec = MF_STRING;
    UINT flagsBoth = MF_STRING;
    
    if (g_numberMode == NUMBER_HEX) flagsHex |= MF_CHECKED;
    else if (g_numberMode == NUMBER_DEC) flagsDec |= MF_CHECKED;
    else if (g_numberMode == NUMBER_BOTH) flagsBoth |= MF_CHECKED;
    
    AppendMenuW(hMenu, flagsHex, ID_NUMBER_HEX, LANG_STR(L"menu_number_hex").c_str());
    AppendMenuW(hMenu, flagsDec, ID_NUMBER_DEC, LANG_STR(L"menu_number_dec").c_str());
    AppendMenuW(hMenu, flagsBoth, ID_NUMBER_BOTH, LANG_STR(L"menu_number_both").c_str());
    
    POINT pt = { x, y };
    if (x == -1 && y == -1) {
        GetCursorPos(&pt);
    }
    
    TrackPopupMenu(hMenu, TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, 0, hWnd, nullptr);
    DestroyMenu(hMenu);
}

void ShowSearchHistoryMenu(HWND hWnd, int x, int y)
{
    HMENU hMenu = CreatePopupMenu();
    const auto& history = ConfigManager::GetInstance().GetSearchHistory();
    
    if (history.empty()) {
        AppendMenuW(hMenu, MF_GRAYED, 0, LanguageManager::GetInstance().GetString(L"menu_no_history", L"无搜索历史").c_str());
    } else {
        for (size_t i = 0; i < history.size(); ++i) {
            AppendMenuW(hMenu, MF_STRING, ID_SEARCH_HISTORY_FIRST + (UINT)i, history[i].c_str());
        }
        AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(hMenu, MF_STRING, ID_CLEAR_SEARCH_HISTORY, LanguageManager::GetInstance().GetString(L"menu_clear_history", L"清除历史").c_str());
    }
    
    TrackPopupMenu(hMenu, TPM_LEFTALIGN | TPM_TOPALIGN, x, y, 0, hWnd, nullptr);
    DestroyMenu(hMenu);
}

void RebuildMenu(HWND hWnd)
{
    HMENU hMenuBar = GetMenu(hWnd);
    if (hMenuBar) {
        while (GetMenuItemCount(hMenuBar) > 0) {
            DeleteMenu(hMenuBar, 0, MF_BYPOSITION);
        }
    } else {
        hMenuBar = CreateMenu();
        SetMenu(hWnd, hMenuBar);
    }

    HMENU hFileMenu = CreatePopupMenu();
    AppendMenuW(hFileMenu, MF_STRING, ID_MENU_OPEN, LanguageManager::GetInstance().GetString(L"menu_open", L"打开 PDB 文件(&O)...").c_str());
    AppendMenuW(hFileMenu, MF_STRING, ID_MENU_OPEN_DLL, LanguageManager::GetInstance().GetString(L"menu_open_dll", L"打开 DLL/EXE 文件(&D)...").c_str());
    AppendMenuW(hFileMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hFileMenu, MF_STRING, ID_MENU_EXPORT_CSV, LanguageManager::GetInstance().GetString(L"menu_export_csv", L"导出全部为 CSV(&C)...").c_str());
    AppendMenuW(hFileMenu, MF_STRING, ID_MENU_EXPORT_FUNCTIONS_CSV, LanguageManager::GetInstance().GetString(L"menu_export_functions_csv", L"导出函数为 CSV(&F)...").c_str());
    AppendMenuW(hFileMenu, MF_STRING, ID_MENU_EXPORT_CLASSES_CSV, LanguageManager::GetInstance().GetString(L"menu_export_classes_csv", L"导出类为 CSV(&L)...").c_str());
    AppendMenuW(hFileMenu, MF_STRING, ID_MENU_EXPORT_XML, LanguageManager::GetInstance().GetString(L"menu_export_xml", L"导出为 XML(&X)...").c_str());
    AppendMenuW(hFileMenu, MF_STRING, ID_MENU_EXPORT_JSON, LanguageManager::GetInstance().GetString(L"menu_export_json", L"导出为 JSON(&J)...").c_str());
    AppendMenuW(hFileMenu, MF_STRING, ID_MENU_EXPORT_ABI_DIFF, LanguageManager::GetInstance().GetString(L"menu_export_abi_diff", L"导出 ABI 差异 JSON(&D)...").c_str());
    AppendMenuW(hFileMenu, MF_STRING, ID_MENU_EXPORT_IDL, LanguageManager::GetInstance().GetString(L"menu_export_idl", L"导出为 IDL(&I)...").c_str());
    AppendMenuW(hFileMenu, MF_STRING, ID_MENU_EXPORT_RUST, LanguageManager::GetInstance().GetString(L"menu_export_rust", L"导出为 Rust(&R)...").c_str());
    AppendMenuW(hFileMenu, MF_STRING, ID_MENU_EXPORT_CSHARP, LanguageManager::GetInstance().GetString(L"menu_export_csharp", L"导出为 C#(&S)...").c_str());
    AppendMenuW(hFileMenu, MF_STRING, ID_MENU_EXPORT_TEMPLATE, LanguageManager::GetInstance().GetString(L"menu_export_template", L"导出模板(&T)...").c_str());
    AppendMenuW(hFileMenu, MF_SEPARATOR, 0, nullptr);
    auto headers = [&](const wchar_t* title, UINT single, UINT combined, UINT batch) {
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, single, LANG_STR(L"menu_export_header").c_str());
        AppendMenuW(menu, MF_STRING, combined, LANG_STR(L"menu_export_full_header").c_str());
        AppendMenuW(menu, MF_STRING, batch, LANG_STR(L"menu_export_all_headers").c_str());
        AppendMenuW(hFileMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(menu), LANG_STR(title).c_str());
    };
    headers(L"menu_cpp_direct", ID_MENU_EXPORT_HEADER, ID_MENU_EXPORT_FULL_HEADER, ID_MENU_EXPORT_ALL_HEADERS);
    AppendMenuW(hFileMenu, MF_STRING, ID_MENU_LAYOUT_FULL_HEADER, LANG_STR(L"menu_cpp_layout").c_str());
    headers(L"menu_c_headers", ID_MENU_C_HEADER, ID_MENU_C_FULL_HEADER, ID_MENU_C_ALL_HEADERS);
    AppendMenuW(hFileMenu, MF_STRING, ID_MENU_EXPORT_ENUMS_H, LanguageManager::GetInstance().GetString(L"menu_export_enums_h", L"导出所有类到 Enums.h(&E)...").c_str());
    AppendMenuW(hFileMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hFileMenu, MF_STRING, ID_MENU_CLOSE, LanguageManager::GetInstance().GetString(L"menu_close", L"关闭文件(&C)").c_str());
    AppendMenuW(hFileMenu, MF_STRING, ID_MENU_EXIT, LanguageManager::GetInstance().GetString(L"menu_exit", L"退出(&E)").c_str());
    InsertMenuW(hMenuBar, 0, MF_BYPOSITION | MF_POPUP, (UINT_PTR)hFileMenu, LanguageManager::GetInstance().GetString(L"menu_file", L"文件(&F)").c_str());
    
    HMENU hViewMenu = CreatePopupMenu();
    AppendMenuW(hViewMenu, MF_STRING | (g_expandBaseClasses ? MF_CHECKED : 0), ID_EXPAND_BASE_CLASSES, LanguageManager::GetInstance().GetString(L"menu_expand_base_classes", L"展开基类成员(&E)").c_str());
    AppendMenuW(hViewMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hViewMenu, MF_STRING | (g_numberMode == NUMBER_HEX ? MF_CHECKED : 0), ID_NUMBER_HEX, LanguageManager::GetInstance().GetString(L"menu_number_hex", L"数值 - 十六进制(Hex)").c_str());
    AppendMenuW(hViewMenu, MF_STRING | (g_numberMode == NUMBER_DEC ? MF_CHECKED : 0), ID_NUMBER_DEC, LanguageManager::GetInstance().GetString(L"menu_number_dec", L"数值 - 十进制(Dec)").c_str());
    AppendMenuW(hViewMenu, MF_STRING | (g_numberMode == NUMBER_BOTH ? MF_CHECKED : 0), ID_NUMBER_BOTH, LanguageManager::GetInstance().GetString(L"menu_number_both", L"数值 - 两者都显示").c_str());
    InsertMenuW(hMenuBar, 1, MF_BYPOSITION | MF_POPUP, (UINT_PTR)hViewMenu, LanguageManager::GetInstance().GetString(L"menu_view", L"显示(&V)").c_str());
    
    HMENU hLangMenu = CreatePopupMenu();
    AppendMenuW(hLangMenu, MF_STRING | (g_currentLanguage == L"zh-CN" ? MF_CHECKED : 0), ID_LANGUAGE_ZH_CN, LanguageManager::GetInstance().GetString(L"menu_lang_zh_cn", L"中文(简体)(&C)").c_str());
    AppendMenuW(hLangMenu, MF_STRING | (g_currentLanguage == L"en-US" ? MF_CHECKED : 0), ID_LANGUAGE_EN_US, LanguageManager::GetInstance().GetString(L"menu_lang_en_us", L"English(&E)").c_str());
    InsertMenuW(hMenuBar, 2, MF_BYPOSITION | MF_POPUP, (UINT_PTR)hLangMenu, LanguageManager::GetInstance().GetString(L"menu_language", L"语言(&L)").c_str());
    
    HMENU hToolsMenu = CreatePopupMenu();
    AppendMenuW(hToolsMenu, MF_STRING, ID_MENU_SETTINGS, LanguageManager::GetInstance().GetString(L"menu_settings", L"导出头文件设置(&S)...").c_str());
    AppendMenuW(hToolsMenu, MF_STRING, ID_BUTTON_RECOVER_TYPE, LanguageManager::GetInstance().GetString(L"button_recover_type", L"修正类型...").c_str());
    AppendMenuW(hToolsMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hToolsMenu, MF_STRING, ID_ASSOCIATE_PDB, LanguageManager::GetInstance().GetString(L"menu_associate_pdb", L"关联 PDB 文件(&A)").c_str());
    AppendMenuW(hToolsMenu, MF_STRING, ID_UNASSOCIATE_PDB, LanguageManager::GetInstance().GetString(L"menu_unassociate_pdb", L"取消关联 PDB 文件(&U)").c_str());
    InsertMenuW(hMenuBar, 3, MF_BYPOSITION | MF_POPUP, (UINT_PTR)hToolsMenu, LanguageManager::GetInstance().GetString(L"menu_tools", L"工具(&T)").c_str());
    
    DrawMenuBar(hWnd);
}

void RefreshLanguage(HWND hWnd)
{
    RebuildMenu(hWnd);
    
    SetWindowTextW(hButtonSearch, LanguageManager::GetInstance().GetString(L"button_search", L"搜索").c_str());
    SetWindowTextW(hButtonSearchHistory, L"▼");
    if (hButtonCopyHeader) SetWindowTextW(hButtonCopyHeader, LANG_STR(L"menu_copy").c_str());
    if (hButtonRecoverType) SetWindowTextW(hButtonRecoverType, LANG_STR(L"button_recover_type").c_str());
    if (hButtonExportPreview) SetWindowTextW(hButtonExportPreview, LANG_STR(L"button_export_preview").c_str());
    SetWindowTextW(hButtonCancelTask, LANG_STR(L"button_cancel_task").c_str());
    SendMessageW(hEditSearch, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(LANG_STR(L"search_placeholder").c_str()));
    UpdateControlTooltips();
    
    wcscpy_s(g_szTabText1, LanguageManager::GetInstance().GetString(L"tab_details", L"详细信息").c_str());
    wcscpy_s(g_szTabText2, LanguageManager::GetInstance().GetString(L"tab_header", L"头文件视图").c_str());
    
    TCITEM tci;
    tci.mask = TCIF_TEXT;
    tci.pszText = g_szTabText1;
    TabCtrl_SetItem(hTabCtrl, 0, &tci);
    tci.pszText = g_szTabText2;
    TabCtrl_SetItem(hTabCtrl, 1, &tci);
    LayoutMainWindow(hWnd);
    
    UpdateStatusBar(LanguageManager::GetInstance().GetString(L"status_ready", L"就绪 - 请打开一个 PDB 文件"));
    
    if (g_pdbLoaded) {
        PopulateTreeView();
    }
    
    int currentTab = TabCtrl_GetCurSel(hTabCtrl);
    HTREEITEM hSelected = TreeView_GetSelection(hTreeView);
    if (hSelected && g_pdbLoaded) {
        PopulateListView(hSelected);
        ShowHeaderView(hSelected);
        TabCtrl_SetCurSel(hTabCtrl, currentTab);
        UpdateTabViews();
    }
}

void AutoAssociatePDBFiles()
{
    WCHAR modulePath[MAX_PATH];
    GetModuleFileNameW(hInst, modulePath, MAX_PATH);

    HKEY hKey;
    LONG result;

    // 关联 .pdb 文件
    result = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\.pdb", 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr);
    if (result == ERROR_SUCCESS) {
        std::wstring value = L"PDB Insight.PDBFile";
        RegSetValueExW(hKey, nullptr, 0, REG_SZ, (const BYTE*)value.c_str(), (DWORD)(value.length() + 1) * sizeof(WCHAR));
        RegCloseKey(hKey);
    }

    result = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\PDB Insight.PDBFile", 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr);
    if (result == ERROR_SUCCESS) {
        std::wstring value = L"PDB Debug File";
        RegSetValueExW(hKey, nullptr, 0, REG_SZ, (const BYTE*)value.c_str(), (DWORD)(value.length() + 1) * sizeof(WCHAR));
        RegCloseKey(hKey);
    }

    result = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\PDB Insight.PDBFile\\shell\\open\\command", 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr);
    if (result == ERROR_SUCCESS) {
        std::wstring command = std::wstring(L"\"") + modulePath + L"\" \"%1\"";
        RegSetValueExW(hKey, nullptr, 0, REG_SZ, (const BYTE*)command.c_str(), (DWORD)(command.length() + 1) * sizeof(WCHAR));
        RegCloseKey(hKey);
    }



    // 为 PDB 文件添加图标关联
    result = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\PDB Insight.PDBFile\\DefaultIcon", 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr);
    if (result == ERROR_SUCCESS) {
        std::wstring iconPath = std::wstring(L"\"") + modulePath + L"\", 0";
        RegSetValueExW(hKey, nullptr, 0, REG_SZ, (const BYTE*)iconPath.c_str(), (DWORD)(iconPath.length() + 1) * sizeof(WCHAR));
        RegCloseKey(hKey);
    }

    // 通知系统文件关联已更改
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

void AssociatePDBFiles(HWND hWnd)
{
    AutoAssociatePDBFiles();
    MessageBoxW(hWnd, LANG_STR(L"status_associate_success").c_str(), LANG_STR(L"msg_info").c_str(), MB_OK | MB_ICONINFORMATION);
}

void UnassociatePDBFiles(HWND hWnd)
{
    HKEY hKey;
    LONG result;

    // 取消 .pdb 文件关联
    result = RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\.pdb", 0, KEY_READ | KEY_WRITE, &hKey);
    if (result == ERROR_SUCCESS) {
        WCHAR currentValue[MAX_PATH];
        DWORD valueSize = sizeof(currentValue);
        result = RegQueryValueExW(hKey, nullptr, nullptr, nullptr, (LPBYTE)currentValue, &valueSize);
        if (result == ERROR_SUCCESS && wcscmp(currentValue, L"PDB Insight.PDBFile") == 0) {
            RegDeleteValueW(hKey, nullptr);
        }
        RegCloseKey(hKey);
    }

    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\PDB Insight.PDBFile");

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    MessageBoxW(hWnd, LANG_STR(L"status_unassociate_success").c_str(), LANG_STR(L"msg_info").c_str(), MB_OK | MB_ICONINFORMATION);
}
