#include "ListViewManager.h"
#include "DPIManager.h"
#include "FunctionInfoDisplayManager.h"
#include "LanguageManager.h"
#include "PDBParser.h"
#include "PdbLoadService.h"
#include "TreeNodeHelper.h"
#include "TreeViewManager.h"
#include "TypeLayoutModel.h"
#include "LayoutDetailRows.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <list>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>
#include <unordered_set>
namespace {
enum class ListViewContentMode {
    Empty,
    Functions,
    Classes,
    Structs,
    Unions,
    Enums,
    GlobalVariables,
    Details
};

using ListViewRow = LayoutDetailRow;

// Small LRU for the per-row reconstruction grade. The class list is virtualized
// and repaints continuously, so recomputing TypeLayoutModel::Build for every
// visible cell is the dominant UI cost on large PDBs. Grades are keyed by type
// identity plus the base-expansion flag, bounded so memory stays flat.
class ClassGradeCache {
public:
    std::wstring Get(const std::vector<ClassInfo>& classes, size_t index,
                     bool expandBaseClasses) {
        if (index >= classes.size()) return L"";
        const auto& cls = classes[index];
        const std::wstring key = GradeKey(cls, expandBaseClasses);
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_entries.find(key);
        if (it != m_entries.end()) {
            m_order.splice(m_order.begin(), m_order, it->second);
            return it->second->second;
        }
        return L"";
    }

    // Called from a worker thread: computing a layout never touches the UI.
    std::wstring ComputeAndStore(const ClassInfo& cls, bool expandBaseClasses) {
        const std::wstring key = GradeKey(cls, expandBaseClasses);
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            auto it = m_entries.find(key);
            if (it != m_entries.end()) return it->second->second;
        }
        const TypeLayoutModel layout = TypeLayoutModel::Build(
            cls, &g_moduleInfo, expandBaseClasses, false);
        const std::wstring grade = TypeLayoutModel::GradeName(layout.grade);
        std::lock_guard<std::mutex> lock(m_mutex);
        auto existing = m_entries.find(key);
        if (existing != m_entries.end()) return existing->second->second;
        m_order.push_front({key, grade});
        m_entries[key] = m_order.begin();
        if (m_order.size() > kMaxEntries) {
            m_entries.erase(m_order.back().first);
            m_order.pop_back();
        }
        return m_entries[key]->second;
    }

    void Clear() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_entries.clear();
        m_order.clear();
    }

    void Invalidate(const ClassInfo& cls) {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (const bool expand : {false, true}) {
            const std::wstring key = GradeKey(cls, expand);
            auto it = m_entries.find(key);
            if (it == m_entries.end()) continue;
            m_order.erase(it->second);
            m_entries.erase(it);
        }
    }

    bool Contains(const ClassInfo& cls, bool expandBaseClasses) const {
        const std::wstring key = GradeKey(cls, expandBaseClasses);
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_entries.find(key) != m_entries.end();
    }

    static std::wstring GradeKey(const ClassInfo& cls, bool expandBaseClasses) {
        std::wstring key = std::to_wstring(reinterpret_cast<uintptr_t>(&cls)) +
            (expandBaseClasses ? L":base" : L":flat");
        return key;
    }

private:
    static constexpr size_t kMaxEntries = 4096;

    std::list<std::pair<std::wstring, std::wstring>> m_order;
    std::unordered_map<std::wstring,
        std::list<std::pair<std::wstring, std::wstring>>::iterator> m_entries;
    mutable std::mutex m_mutex;
};

ClassGradeCache g_classGradeCache;

// Background prefetch keeps the virtualized class list ahead of the scrollbar.
// A miss returns an empty grade so the cell renders immediately; the worker
// fills the cache and posts a coalesced repaint.
class GradePrefetchQueue {
public:
    void Start() {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_worker.joinable()) return;
        m_stop = false;
        m_worker = std::thread([this]() { Worker(); });
    }

    void Stop() {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stop = true;
            m_queue.clear();
            m_queued.clear();
        }
        m_condition.notify_all();
        if (m_worker.joinable()) m_worker.join();
    }

    void Enqueue(const ClassInfo* type, bool expandBaseClasses) {
        if (!type) return;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_stop || m_queued.size() > 512) return;
            const std::wstring key = GradeKeyFor(*type, expandBaseClasses);
            if (!m_queued.insert(key).second) return;
            m_queue.push_back({type, expandBaseClasses});
        }
        m_condition.notify_one();
    }

private:
    struct WorkItem {
        const ClassInfo* type = nullptr;
        bool expandBaseClasses = false;
    };

    static std::wstring GradeKeyFor(const ClassInfo& type, bool expandBaseClasses) {
        // Must match ClassGradeCache::GradeKey so the queued-set entries line
        // up with the cache namespace the worker writes into.
        return ClassGradeCache::GradeKey(type, expandBaseClasses);
    }


    void Worker() {
        for (;;) {
            WorkItem item;
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                m_condition.wait(lock, [this]() { return m_stop || !m_queue.empty(); });
                if (m_stop) return;
                item = m_queue.front();
                m_queue.pop_front();
                m_queued.erase(GradeKeyFor(*item.type, item.expandBaseClasses));
            }
            if (!item.type) continue;
            if (!g_classGradeCache.Contains(*item.type, item.expandBaseClasses)) {
                g_classGradeCache.ComputeAndStore(*item.type, item.expandBaseClasses);
            }
            InvalidateRect(hListView, nullptr, FALSE);
        }
    }

    std::mutex m_mutex;
    std::condition_variable m_condition;
    std::deque<WorkItem> m_queue;
    std::set<std::wstring> m_queued;
    std::thread m_worker;
    bool m_stop = true;
};

GradePrefetchQueue g_gradePrefetch;

ListViewContentMode g_listViewContentMode = ListViewContentMode::Empty;
std::vector<ListViewRow> g_detailRows;

void GetVirtualFunctionText(size_t index, size_t subItem, std::wstring& text) {
    if (index >= g_moduleInfo.functions.size()) return;
    const auto& func = g_moduleInfo.functions[index];
    switch (subItem) {
        case 0: text = func.undecoratedName.empty() ? func.name : func.undecoratedName; break;
        case 1: text = func.returnType; break;
        case 2: text = PDBParser::CallingConventionToString(func.callingConvention); break;
        case 3: { std::wstringstream ss; ss << std::hex << std::showbase << func.rva; text = ss.str(); break; }
        case 4: text = std::to_wstring(func.size); break;
        case 5: text = func.className; break;
    }
}

void GetVirtualClassText(const std::vector<ClassInfo>& classes, size_t index,
                         size_t subItem, std::wstring& text) {
    if (index >= classes.size()) return;
    const auto& cls = classes[index];
    switch (subItem) {
        case 0: text = cls.name; break;
        case 1: text = std::to_wstring(cls.size); break;
        case 2: text = std::to_wstring(cls.MemberCount()); break;
        case 3: text = std::to_wstring(cls.baseClasses.size()); break;
        case 4: {
            text = g_classGradeCache.Get(classes, index, g_expandBaseClasses);
            if (text.empty()) {
                // Keep the cell responsive and let the worker fill the grade.
                g_gradePrefetch.Start();
                g_gradePrefetch.Enqueue(&cls, g_expandBaseClasses);
            }
            break;
        }
    }
}

void GetVirtualEnumText(size_t index, size_t subItem, std::wstring& text) {
    if (index >= g_moduleInfo.enums.size()) return;
    const auto& enm = g_moduleInfo.enums[index];
    switch (subItem) {
        case 0: text = enm.name; break;
        case 1: text = enm.underlyingType; break;
        case 2: text = std::to_wstring(enm.values.size()); break;
    }
}

void GetVirtualGlobalText(size_t index, size_t subItem, std::wstring& text) {
    if (index >= g_moduleInfo.globalVariables.size()) return;
    const auto& var = g_moduleInfo.globalVariables[index];
    switch (subItem) {
        case 0: text = var.name; break;
        case 1: text = var.type; break;
        case 2: { std::wstringstream ss; ss << std::hex << std::showbase << var.rva; text = ss.str(); break; }
        case 3: { std::wstringstream ss; ss << std::hex << std::showbase << var.virtualAddress; text = ss.str(); break; }
        case 4: text = std::to_wstring(var.size); break;
    }
}

void GetDetailText(size_t index, size_t subItem, std::wstring& text) {
    if (index >= g_detailRows.size()) return;
    const auto& row = g_detailRows[index];
    text = subItem == 0 ? row.name : row.value;
}
}  // namespace

void ShutdownListViewManager() {
    g_gradePrefetch.Stop();
    g_classGradeCache.Clear();
}

void HandleListViewGetDispInfo(NMLVDISPINFOW* info) {
    if (!info || !info->item.pszText) return;
    if (!(info->item.mask & LVIF_TEXT)) return;

    std::wstring text;
    const size_t index = static_cast<size_t>(info->item.iItem);
    const size_t subItem = static_cast<size_t>(info->item.iSubItem);
    switch (g_listViewContentMode) {
        case ListViewContentMode::Functions:
            GetVirtualFunctionText(index, subItem, text);
            break;
        case ListViewContentMode::Classes:
            GetVirtualClassText(g_moduleInfo.classes, index, subItem, text);
            break;
        case ListViewContentMode::Structs:
            GetVirtualClassText(g_moduleInfo.structs, index, subItem, text);
            break;
        case ListViewContentMode::Unions:
            GetVirtualClassText(g_moduleInfo.unions, index, subItem, text);
            break;
        case ListViewContentMode::Enums:
            GetVirtualEnumText(index, subItem, text);
            break;
        case ListViewContentMode::GlobalVariables:
            GetVirtualGlobalText(index, subItem, text);
            break;
        case ListViewContentMode::Details:
            GetDetailText(index, subItem, text);
            break;
        default:
            return;
    }

    const size_t capacity = static_cast<size_t>(info->item.cchTextMax);
    if (capacity == 0) return;
    wcsncpy_s(info->item.pszText, capacity, text.c_str(), _TRUNCATE);
}

void PopulateListView(HTREEITEM hItem)
{
    if (hItem) {
        TVITEM treeItem{};
        treeItem.hItem = hItem;
        treeItem.mask = TVIF_PARAM | TVIF_CHILDREN;
        if (TreeView_GetItem(hTreeView, &treeItem) &&
            treeItem.lParam >= 1 && treeItem.lParam <= 6 &&
            treeItem.cChildren == 1) {
            ExpandLazyTreeItem(hItem);
        }
    }

    ListView_DeleteAllItems(hListView);
    SendMessageW(hListView, WM_SETREDRAW, FALSE, 0);
    g_listViewContentMode = ListViewContentMode::Empty;
    g_detailRows.clear();
    // Base-class expansion changes the derived grade, but the cache key already
    // distinguishes both modes, so cached entries stay valid across toggles.
    ListView_SetItemCountEx(hListView, 0, LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);

    for (int i = Header_GetItemCount(ListView_GetHeader(hListView)) - 1; i >= 0; --i)
    {
        ListView_DeleteColumn(hListView, i);
    }

    if (!hItem || !g_pdbLoaded) {
        SendMessageW(hListView, WM_SETREDRAW, TRUE, 0);
        return;
    }

    TVITEM tvi;
    tvi.hItem = hItem;
    tvi.mask = TVIF_PARAM;
    TreeView_GetItem(hTreeView, &tvi);

    DWORD param = (DWORD)tvi.lParam;
    if (param == 0)
    {
        g_listViewContentMode = ListViewContentMode::Details;
        AddListViewColumn(0, LANG_STR(L"col_type"), 200);
        AddListViewColumn(1, LANG_STR(L"col_count"), 140);
        g_detailRows = {
            {LANG_STR(L"tree_functions"), std::to_wstring(g_moduleInfo.functions.size())},
            {LANG_STR(L"tree_classes"), std::to_wstring(g_moduleInfo.classes.size())},
            {LANG_STR(L"tree_structs"), std::to_wstring(g_moduleInfo.structs.size())},
            {LANG_STR(L"tree_unions"), std::to_wstring(g_moduleInfo.unions.size())},
            {LANG_STR(L"tree_enums"), std::to_wstring(g_moduleInfo.enums.size())},
            {LANG_STR(L"tree_global_variables"), std::to_wstring(g_moduleInfo.globalVariables.size())}
        };
    }
    else if (param == 1)
    {
        g_listViewContentMode = ListViewContentMode::Functions;
        AddListViewColumn(0, LanguageManager::GetInstance().GetString(L"col_name", L"名称"), 200);
        AddListViewColumn(1, LanguageManager::GetInstance().GetString(L"col_return_type", L"返回类型"), 100);
        AddListViewColumn(2, LanguageManager::GetInstance().GetString(L"col_calling_convention", L"调用约定"), 100);
        AddListViewColumn(3, LanguageManager::GetInstance().GetString(L"col_rva", L"RVA"), 100);
        AddListViewColumn(4, LanguageManager::GetInstance().GetString(L"col_size", L"大小"), 80);
        AddListViewColumn(5, LanguageManager::GetInstance().GetString(L"col_class_name", L"类名"), 150);

        ListView_SetItemCountEx(hListView, static_cast<int>(g_moduleInfo.functions.size()),
            LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
    }
    else if (param == 2 || param == 3 || param == 4)
    {
        const std::vector<ClassInfo>* pClasses = nullptr;
        if (param == 2) {
            pClasses = &g_moduleInfo.classes;
            g_listViewContentMode = ListViewContentMode::Classes;
        } else if (param == 3) {
            pClasses = &g_moduleInfo.structs;
            g_listViewContentMode = ListViewContentMode::Structs;
        } else if (param == 4) {
            pClasses = &g_moduleInfo.unions;
            g_listViewContentMode = ListViewContentMode::Unions;
        }

        if (pClasses)
        {
            AddListViewColumn(0, LanguageManager::GetInstance().GetString(L"col_name", L"名称"), 250);
            AddListViewColumn(1, LanguageManager::GetInstance().GetString(L"col_size", L"大小"), 80);
            AddListViewColumn(2, LanguageManager::GetInstance().GetString(L"col_member_count", L"成员数量"), 100);
            AddListViewColumn(3, LanguageManager::GetInstance().GetString(L"col_base_count", L"基类数量"), 100);
            AddListViewColumn(4, LanguageManager::GetInstance().GetString(L"col_grade", L"等级"), 100);

            ListView_SetItemCountEx(hListView, static_cast<int>(pClasses->size()),
                LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
        }
    }
    else if (param == 5)
    {
        g_listViewContentMode = ListViewContentMode::Enums;
        AddListViewColumn(0, LanguageManager::GetInstance().GetString(L"col_name", L"名称"), 250);
        AddListViewColumn(1, LanguageManager::GetInstance().GetString(L"col_type", L"类型"), 150);
        AddListViewColumn(2, LanguageManager::GetInstance().GetString(L"col_member_count", L"值数量"), 100);

        ListView_SetItemCountEx(hListView, static_cast<int>(g_moduleInfo.enums.size()),
            LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
    }
    else if (param == 6)
    {
        g_listViewContentMode = ListViewContentMode::GlobalVariables;
        AddListViewColumn(0, LanguageManager::GetInstance().GetString(L"col_name", L"名称"), 250);
        AddListViewColumn(1, LanguageManager::GetInstance().GetString(L"col_type", L"类型"), 150);
        AddListViewColumn(2, LanguageManager::GetInstance().GetString(L"col_rva", L"RVA"), 100);
        AddListViewColumn(3, LanguageManager::GetInstance().GetString(L"col_virtual_address", L"虚拟地址"), 150);
        AddListViewColumn(4, LanguageManager::GetInstance().GetString(L"col_size", L"大小"), 80);

        ListView_SetItemCountEx(hListView, static_cast<int>(g_moduleInfo.globalVariables.size()),
            LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
    }
    else if (TreeNodeParamHelper::IsFunctionNode(param))
    {
        size_t idx = TreeNodeParamHelper::GetIndex(param);
        if (idx < g_moduleInfo.functions.size())
        {
            g_listViewContentMode = ListViewContentMode::Details;
            RecordView detail(g_moduleInfo.functions[idx]);
            const auto& func = detail.get();
            auto displayInfo = FunctionInfoDisplayManager::GetDisplayInfo(func);
            
            AddListViewColumn(0, LanguageManager::GetInstance().GetString(L"col_property", L"属性"), 150);
            AddListViewColumn(1, LanguageManager::GetInstance().GetString(L"col_value", L"值"), 400);

            auto addItem = [&](const std::wstring& name, const std::wstring& value) {
                g_detailRows.push_back({name, value});
            };

            addItem(LanguageManager::GetInstance().GetString(L"prop_name_decorated", L"名称 (修饰)"), func.name.empty() ? L"(未知)" : func.name);
            addItem(LanguageManager::GetInstance().GetString(L"prop_name_undecorated", L"名称 (未修饰)"), func.undecoratedName.empty() ? L"(未知)" : func.undecoratedName);
            addItem(LanguageManager::GetInstance().GetString(L"col_return_type", L"返回类型"), func.returnType.empty() ? L"(未知)" : func.returnType);
            addItem(LanguageManager::GetInstance().GetString(L"col_calling_convention", L"调用约定"), PDBParser::CallingConventionToString(func.callingConvention).empty() ? L"(未知)" : PDBParser::CallingConventionToString(func.callingConvention));
            
            std::wstringstream ssRVA;
            ssRVA << std::hex << std::showbase << func.rva;
            addItem(LanguageManager::GetInstance().GetString(L"prop_rva", L"RVA"), ssRVA.str());
            
            std::wstringstream ssVA;
            ssVA << std::hex << std::showbase << func.virtualAddress;
            addItem(LanguageManager::GetInstance().GetString(L"prop_virtual_address", L"虚拟地址"), ssVA.str());
            
            addItem(LanguageManager::GetInstance().GetString(L"col_size", L"大小"), PDBHeaderGenerator::FormatNumber(func.size, g_numberMode));
            
            addItem(LanguageManager::GetInstance().GetString(L"prop_static", L"静态"), func.isStatic ? LanguageManager::GetInstance().GetString(L"yes", L"是") : LanguageManager::GetInstance().GetString(L"no", L"否"));
            addItem(LanguageManager::GetInstance().GetString(L"prop_virtual", L"虚函数"), func.isVirtual ? LanguageManager::GetInstance().GetString(L"yes", L"是") : LanguageManager::GetInstance().GetString(L"no", L"否"));
            addItem(LanguageManager::GetInstance().GetString(L"prop_member_function", L"成员函数"), func.isMemberFunction ? LanguageManager::GetInstance().GetString(L"yes", L"是") : LanguageManager::GetInstance().GetString(L"no", L"否"));
            addItem(LanguageManager::GetInstance().GetString(L"prop_class", L"所属类"), func.className.empty() ? L"(无)" : func.className);

            if (func.parameters.empty()) {
                addItem(LanguageManager::GetInstance().GetString(L"prop_param_prefix", L"参数"), L"(无参数)");
            } else {
                for (size_t i = 0; i < func.parameters.size(); ++i)
                {
                    std::wstringstream ssName;
                    ssName << LanguageManager::GetInstance().GetString(L"prop_param_prefix", L"参数 ") << i;
                    std::wstring paramType = func.parameters[i].type.empty() ? L"(未知)" : func.parameters[i].type;
                    std::wstring paramName = func.parameters[i].name.empty() ? L"(未知)" : func.parameters[i].name;
                    std::wstring paramInfo = paramType + L" " + paramName;
                    addItem(ssName.str(), paramInfo);
                }
            }
            
            addItem(LanguageManager::GetInstance().GetString(L"prop_virtual_functions", L"信息完整性"), FunctionInfoDisplayManager::FormatCompletenessLabel(displayInfo.completenessPercent));
        }
    }
    else if (TreeNodeParamHelper::IsClassNode(param) || TreeNodeParamHelper::IsStructNode(param) || TreeNodeParamHelper::IsUnionNode(param))
    {
        size_t idx;
        ClassInfo* pClass = nullptr;
        
        if (TreeNodeParamHelper::IsClassNode(param))
        {
            idx = TreeNodeParamHelper::GetIndex(param);
            if (idx < g_moduleInfo.classes.size()) pClass = &g_moduleInfo.classes[idx];
        }
        else if (TreeNodeParamHelper::IsStructNode(param))
        {
            idx = TreeNodeParamHelper::GetIndex(param);
            if (idx < g_moduleInfo.structs.size()) pClass = &g_moduleInfo.structs[idx];
        }
        else if (TreeNodeParamHelper::IsUnionNode(param))
        {
            idx = TreeNodeParamHelper::GetIndex(param);
            if (idx < g_moduleInfo.unions.size()) pClass = &g_moduleInfo.unions[idx];
        }

        if (pClass)
        {
            g_listViewContentMode = ListViewContentMode::Details;
            AddListViewColumn(0, LanguageManager::GetInstance().GetString(L"col_property", L"属性"), 150);
            AddListViewColumn(1, LanguageManager::GetInstance().GetString(L"col_value", L"值"), 450);
            const TypeLayoutModel classLayout = TypeLayoutModel::Build(
                *pClass, &g_moduleInfo, g_expandBaseClasses, false);
            g_detailRows = BuildClassDetailRows(
                *pClass, classLayout, g_numberMode, g_expandBaseClasses,
                false);
        }
    }
    else if (TreeNodeParamHelper::IsEnumNode(param))
    {
        size_t idx = TreeNodeParamHelper::GetIndex(param);
        if (idx < g_moduleInfo.enums.size())
        {
            g_listViewContentMode = ListViewContentMode::Details;
            const auto& enm = g_moduleInfo.enums[idx];
            AddListViewColumn(0, LanguageManager::GetInstance().GetString(L"col_property", L"属性"), 150);
            AddListViewColumn(1, LanguageManager::GetInstance().GetString(L"col_value", L"值"), 450);
            
            const EnumLayoutModel enumLayout = TypeLayoutModel::BuildEnum(enm);
            g_detailRows = BuildEnumDetailRows(enm, enumLayout, g_numberMode);
        }
    }
    else if (TreeNodeParamHelper::IsGlobalVarNode(param))
    {
        size_t idx = TreeNodeParamHelper::GetIndex(param);
        if (idx < g_moduleInfo.globalVariables.size())
        {
            g_listViewContentMode = ListViewContentMode::Details;
            const auto& var = g_moduleInfo.globalVariables[idx];
            AddListViewColumn(0, LanguageManager::GetInstance().GetString(L"col_property", L"属性"), 150);
            AddListViewColumn(1, LanguageManager::GetInstance().GetString(L"col_value", L"值"), 450);
            
            auto addItem = [&](const std::wstring& name, const std::wstring& value) {
                g_detailRows.push_back({name, value});
            };
            
            addItem(LanguageManager::GetInstance().GetString(L"prop_name", L"名称"), var.name);
            addItem(LanguageManager::GetInstance().GetString(L"prop_type", L"类型"), var.type);
            
            std::wstringstream ssRVA;
            ssRVA << std::hex << std::showbase << var.rva;
            addItem(LanguageManager::GetInstance().GetString(L"prop_rva", L"RVA"), ssRVA.str());
            
            std::wstringstream ssVA;
            ssVA << std::hex << std::showbase << var.virtualAddress;
            addItem(LanguageManager::GetInstance().GetString(L"prop_virtual_address", L"虚拟地址"), ssVA.str());
            
            addItem(LanguageManager::GetInstance().GetString(L"col_size", L"大小"), PDBHeaderGenerator::FormatNumber(var.size, g_numberMode));
        }
    }
    if (g_listViewContentMode == ListViewContentMode::Details) {
        ListView_SetItemCountEx(hListView, static_cast<int>(g_detailRows.size()),
            LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
    }
    ResizeListViewColumns();
    SendMessageW(hListView, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(hListView, nullptr, TRUE);
}

void AddListViewColumn(int index, const std::wstring& text, int width)
{
    LVCOLUMN lvc;
    lvc.mask = LVCF_FMT | LVCF_WIDTH | LVCF_TEXT | LVCF_SUBITEM;
    lvc.iSubItem = index;
    lvc.pszText = (LPWSTR)text.c_str();
    lvc.cx = DPIManager::ScaleX(width);
    lvc.fmt = LVCFMT_LEFT;
    ListView_InsertColumn(hListView, index, &lvc);
}

void ResizeListViewColumns()
{
    if (!hListView) return;
    int count = Header_GetItemCount(ListView_GetHeader(hListView));
    if (count <= 0) return;

    RECT client{};
    GetClientRect(hListView, &client);
    int available = max(0, client.right - client.left);
    std::vector<int> widths(count);
    int total = 0;
    for (int i = 0; i < count; ++i) {
        widths[i] = ListView_GetColumnWidth(hListView, i);
        total += widths[i];
    }
    int flexible = count == 2 ? 1 : 0;
    widths[flexible] = max(DPIManager::ScaleX(128), widths[flexible] + available - total);
    for (int i = 0; i < count; ++i) ListView_SetColumnWidth(hListView, i, widths[i]);
}
