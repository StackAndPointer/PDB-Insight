#include "TypeRecoveryManager.h"
#include "DPIManager.h"
#include "FontManager.h"
#include "ListViewManager.h"

#include "HeaderViewManager.h"
#include "SettingsManager.h"
#include "TypeOverrideStore.h"

namespace {
constexpr int IDC_EDIT_RECOVERY_RENAMED = 1;
constexpr int IDC_EDIT_RECOVERY_DECLARATION = 2;
constexpr int IDC_EDIT_RECOVERY_ORIGINAL = 3;
constexpr int IDC_BUTTON_RECOVERY_SAVE = 4;
constexpr int IDC_BUTTON_RECOVERY_CANCEL = 5;
constexpr WCHAR kRecoveryClass[] = L"PDBViewerTypeRecoveryWindow";

struct RecoveryDialogState {
    HWND originalEdit = nullptr;
    HWND renamedEdit = nullptr;
    HWND declarationEdit = nullptr;
    std::wstring originalName;
    bool saved = false;
};

std::wstring ReadEditText(HWND edit) {
    const int length = GetWindowTextLengthW(edit);
    std::wstring value(static_cast<size_t>(length) + 1, L'\0');
    GetWindowTextW(edit, value.data(), length + 1);
    value.resize(static_cast<size_t>(length));
    while (!value.empty() && iswspace(value.back())) value.pop_back();
    return value;
}

LRESULT CALLBACK RecoveryWndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    RecoveryDialogState* state = reinterpret_cast<RecoveryDialogState*>(
        GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        CREATESTRUCTW* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        state = reinterpret_cast<RecoveryDialogState*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    }
    if (!state) return DefWindowProcW(window, message, wParam, lParam);

    switch (message) {
    case WM_COMMAND:
        if (LOWORD(wParam) == IDC_BUTTON_RECOVERY_SAVE || LOWORD(wParam) == IDOK) {
            const std::wstring renamed = ReadEditText(state->renamedEdit);
            const std::wstring declaration = ReadEditText(state->declarationEdit);
            if (renamed.empty() && declaration.empty()) {
                MessageBoxW(window, LANG_STR(L"msg_recovery_empty").c_str(),
                    LANG_STR(L"msg_error").c_str(), MB_OK | MB_ICONERROR);
                return 0;
            }
            // Empty original name means "rename the type currently selected in
            // the header view". Keeping the field editable lets the user copy
            // the correction to a different PDB spelling when needed.
            const std::wstring original = ReadEditText(state->originalEdit);
            if (original.empty()) {
                MessageBoxW(window, LANG_STR(L"msg_recovery_no_type").c_str(),
                    LANG_STR(L"msg_error").c_str(), MB_OK | MB_ICONERROR);
                return 0;
            }
            TypeOverrideStore::GetInstance().SetOverride(original, renamed, declaration);
            SettingsManager::GetInstance().PersistOverrideProfile();
            state->saved = true;
            DestroyWindow(window);
            return 0;
        }
        if (LOWORD(wParam) == IDC_BUTTON_RECOVERY_CANCEL || LOWORD(wParam) == IDCANCEL) {
            DestroyWindow(window);
            return 0;
        }
        break;
    case WM_CLOSE:
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        // This is a nested modal window, not the application window. Posting
        // WM_QUIT here terminates the main message loop after the dialog closes
        // and caused later clicks to access torn-down UI state.
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}
}  // namespace

void RecoverCurrentType(HWND owner) {
    if (g_headerViewTypeName.empty()) {
        MessageBoxW(owner, LANG_STR(L"msg_recovery_no_type").c_str(),
            LANG_STR(L"msg_info").c_str(), MB_OK | MB_ICONINFORMATION);
        return;
    }

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = RecoveryWndProc;
    windowClass.hInstance = hInst;
    windowClass.hCursor = LoadCursor(nullptr, IDC_ARROW);
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    windowClass.lpszClassName = kRecoveryClass;
    RegisterClassExW(&windowClass);

    RecoveryDialogState state;
    state.originalName = g_headerViewTypeName;
    const TypeOverride existing = TypeOverrideStore::GetInstance().Resolve(state.originalName);

    RECT parentRect{};
    GetWindowRect(owner, &parentRect);
    const int width = DPIManager::ScaleX(560);
    const int height = DPIManager::ScaleY(300);
    HWND window = CreateWindowExW(WS_EX_DLGMODALFRAME, kRecoveryClass,
        LANG_STR(L"dlg_recover_type").c_str(),
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        parentRect.left + DPIManager::ScaleX(80), parentRect.top + DPIManager::ScaleY(80),
        width, height, owner, nullptr, hInst, &state);
    if (!window) return;

    const int margin = DPIManager::ScaleX(12);
    const int labelWidth = DPIManager::ScaleX(140);
    const int editWidth = width - margin * 2 - labelWidth - DPIManager::ScaleX(16);
    auto createLabel = [&](const wchar_t* key, const wchar_t* fallback, int y) {
        CreateWindowExW(0, L"STATIC", LANG_STR(key).c_str(),
            WS_CHILD | WS_VISIBLE | SS_LEFT, margin, y, labelWidth, DPIManager::ScaleY(20),
            window, nullptr, hInst, nullptr);
    };
    auto createEdit = [&](int id, const std::wstring& text, int y, int editHeight,
                          DWORD extraStyle, HWND* out) {
        *out = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", text.c_str(),
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | extraStyle,
            margin + labelWidth, y, editWidth, editHeight, window,
            reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), hInst, nullptr);
    };

    int y = margin;
    createLabel(L"recover_original", L"Original name:", y);
    createEdit(IDC_EDIT_RECOVERY_ORIGINAL, state.originalName, y, DPIManager::ScaleY(22),
               ES_READONLY, &state.originalEdit);
    y += DPIManager::ScaleY(30);

    createLabel(L"recover_renamed", L"Corrected name:", y);
    createEdit(IDC_EDIT_RECOVERY_RENAMED, existing.renamed, y, DPIManager::ScaleY(22),
               0, &state.renamedEdit);
    y += DPIManager::ScaleY(34);

    createLabel(L"recover_declaration", L"Replacement declaration:", y);
    HWND declarationLabel = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", existing.declaration.c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL,
        margin + labelWidth, y, editWidth, DPIManager::ScaleY(110), window,
        reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_EDIT_RECOVERY_DECLARATION)), hInst, nullptr);
    state.declarationEdit = declarationLabel;
    y += DPIManager::ScaleY(120);

    const int buttonWidth = DPIManager::ScaleX(88);
    const int buttonHeight = DPIManager::ScaleY(28);
    HWND saveButton = CreateWindowExW(0, L"BUTTON", LANG_STR(L"button_save").c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
        width - margin - buttonWidth, y, buttonWidth, buttonHeight, window,
        reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BUTTON_RECOVERY_SAVE)), hInst, nullptr);
    HWND cancelButton = CreateWindowExW(0, L"BUTTON", LANG_STR(L"button_cancel").c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        width - margin - buttonWidth * 2 - DPIManager::ScaleX(8), y, buttonWidth, buttonHeight,
        window, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_BUTTON_RECOVERY_CANCEL)), hInst, nullptr);
    (void)saveButton;
    (void)cancelButton;

    HFONT font = FontManager::GetDefaultFont();
    HWND controls[] = {
        state.originalEdit, state.renamedEdit, state.declarationEdit, saveButton, cancelButton
    };
    for (HWND control : controls) SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    SetFocus(state.renamedEdit);
    SendMessageW(state.renamedEdit, EM_SETSEL, 0, -1);

    MSG msg;
    while (IsWindow(window) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(window, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (state.saved) {
        // Re-render the header view so the corrected spelling is visible
        // immediately, and refresh the details tab from the same model.
        HTREEITEM selected = TreeView_GetSelection(hTreeView);
        if (selected) {
            ShowHeaderView(selected);
            PopulateListView(selected);
        }
    }
}
