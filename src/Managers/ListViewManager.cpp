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

    bool Contains(const ClassInfo& cls, bool expandBaseClasses) const {
        const std::wstring key = GradeKey(cls, expandBaseClasses);
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_entries.find(key) != m_entries.end();
    }

    static bool IsInventoryOnly(const ClassInfo& cls) {
        return cls.members.empty() && cls.baseClasses.empty() &&
            cls.nestedTypes.empty() && cls.size == 0;
    }

    static std::wstring GradeKey(const ClassInfo& cls, bool expandBaseClasses) {
        std::wstring key = cls.name +
            (expandBaseClasses ? L"\x1fbase" : L"\x1fflat");
        // Inventory records only know a name and a size. Keep them in a
        // separate cache namespace from fully materialized records so a
        // background prefetch cannot poison the grade shown after selection.
        key += IsInventoryOnly(cls) ? L"\x1finventory" : L"\x1fdetail";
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
        }
        m_condition.notify_all();
        if (m_worker.joinable()) m_worker.join();
    }

    void Enqueue(const ClassInfo* type, bool expandBaseClasses) {
        if (!type) return;
        // Inventory-only records have no member/base/nested detail yet. Letting
        // the prefetch worker compute a grade for them would publish a
        // layout-only answer that is wrong the moment the record is
        // materialized on demand.
        if (ClassGradeCache::IsInventoryOnly(*type)) return;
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
            HWND listView = hListView;
            if (listView) InvalidateRect(listView, nullptr, FALSE);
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

// DIA materialization is not free for large records, so run it on a dedicated
// worker and publish the result back to the UI thread. The parser session
// methods are not internally synchronized, so every request funnels through
// this single worker; that serializes access without opening a second PDB.
// The same worker also runs a bounded low-priority look-ahead over adjacent
// inventory rows, so scrolling a large lazy list keeps hitting warm records
// without ever competing with the record the user actually selected.
struct MaterializeRequest {
    HWND owner = nullptr;
    int group = 0;  // 0 = classes, 1 = structs, 2 = unions
    size_t index = 0;
    std::wstring name;
    size_t occurrence = 0;
    bool prefetch = false;
};

struct MaterializeResult {
    HWND owner = nullptr;
    int group = 0;
    size_t index = 0;
    std::wstring name;
    bool success = false;
    bool prefetch = false;
    ClassInfo classInfo;
};

class ClassMaterializer {
public:
    // How many inventory rows on either side of a selection are materialized
    // ahead of the scrollbar. Kept small: DIA detail walks are the expensive
    // part, and a deep window would delay the record the user is waiting on.
    static constexpr size_t kPrefetchRadius = 4;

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
            m_foreground.clear();
            m_background.clear();
            m_pendingKeys.clear();
        }
        m_condition.notify_all();
        if (m_worker.joinable()) m_worker.join();
    }

    // The session is captured by value so a load that replaces the global
    // session while this request is queued cannot redirect it.
    void Enqueue(std::shared_ptr<PDBParser> session, MaterializeRequest request) {
        if (!session || request.name.empty()) return;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_stop) return;
            if (!TryInsertLocked(std::move(session), std::move(request))) return;
        }
        m_condition.notify_one();
    }

    // Queue the selected record first, then a bounded window of adjacent
    // inventory rows as low-priority work. Neighbors are only queued when they
    // are still inventory-only, so already-warm rows are not walked twice.
    void EnqueueWithPrefetch(std::shared_ptr<PDBParser> session,
                             MaterializeRequest request,
                             const std::vector<ClassInfo>& groupTypes) {
        if (!session || request.name.empty()) return;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_stop) return;
            if (!TryInsertLocked(session, request)) return;
            const size_t total = groupTypes.size();
            const size_t begin = request.index > kPrefetchRadius
                ? request.index - kPrefetchRadius : 0;
            const size_t wantedFinish = request.index + kPrefetchRadius + 1;
            const size_t finish = wantedFinish < total ? wantedFinish : total;
            for (size_t i = begin; i < finish; ++i) {
                if (i == request.index) continue;
                const ClassInfo& neighbor = groupTypes[i];
                if (!ClassGradeCache::IsInventoryOnly(neighbor)) continue;
                MaterializeRequest neighborRequest;
                neighborRequest.owner = request.owner;
                neighborRequest.group = request.group;
                neighborRequest.index = i;
                neighborRequest.name = neighbor.name;
                neighborRequest.occurrence = 0;
                for (size_t j = 0; j < i; ++j) {
                    if (groupTypes[j].name == neighborRequest.name) {
                        ++neighborRequest.occurrence;
                    }
                }
                neighborRequest.prefetch = true;
                TryInsertLocked(session, std::move(neighborRequest));
            }
        }
        m_condition.notify_one();
    }

    bool IsPending(int group, size_t index) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        const std::wstring key = PendingKey(group, index);
        return m_pendingKeys.find(key) != m_pendingKeys.end();
    }

private:
    struct Pending {
        std::shared_ptr<PDBParser> session;
        MaterializeRequest request;
    };

    static std::wstring PendingKey(int group, size_t index) {
        return std::to_wstring(group) + L"\x1f" + std::to_wstring(index);
    }

    bool TryInsertLocked(std::shared_ptr<PDBParser> session,
                         MaterializeRequest request) {
        const std::wstring key = PendingKey(request.group, request.index);
        if (!m_pendingKeys.insert(key).second) return false;
        Pending pending;
        pending.session = std::move(session);
        pending.request = std::move(request);
        if (pending.request.prefetch) {
            m_background.push_back(std::move(pending));
        } else {
            m_foreground.push_back(std::move(pending));
        }
        return true;
    }

    Pending PopNext() {
        Pending item;
        if (!m_foreground.empty()) {
            item = std::move(m_foreground.front());
            m_foreground.pop_front();
        } else {
            item = std::move(m_background.front());
            m_background.pop_front();
        }
        m_pendingKeys.erase(PendingKey(item.request.group, item.request.index));
        return item;
    }

    bool HasWork() const {
        return !m_foreground.empty() || !m_background.empty();
    }

    void Worker() {
        for (;;) {
            Pending item;
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                m_condition.wait(lock, [this]() { return m_stop || HasWork(); });
                if (m_stop) return;
                item = PopNext();
            }

            auto result = std::make_unique<MaterializeResult>();
            result->owner = item.request.owner;
            result->group = item.request.group;
            result->index = item.request.index;
            result->name = item.request.name;
            result->prefetch = item.request.prefetch;
            result->success = item.session->MaterializeType(
                item.request.name, result->classInfo, item.request.occurrence,
                true);

            MaterializeResult* raw = result.release();
            HWND owner = raw->owner;
            if (!IsWindow(owner) ||
                !PostMessageW(owner, WM_APP_TYPE_MATERIALIZED, 0,
                              reinterpret_cast<LPARAM>(raw))) {
                delete raw;
            }
        }
    }

    mutable std::mutex m_mutex;
    std::condition_variable m_condition;
    std::deque<Pending> m_foreground;
    std::deque<Pending> m_background;
    std::unordered_set<std::wstring> m_pendingKeys;
    std::thread m_worker;
    bool m_stop = true;
};
ClassMaterializer g_classMaterializer;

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
        case 2: text = std::to_wstring(cls.members.size()); break;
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
    g_classMaterializer.Stop();
    g_classGradeCache.Clear();
}

void HandleTypeMaterializedMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    UNREFERENCED_PARAMETER(message);
    UNREFERENCED_PARAMETER(wParam);
    std::unique_ptr<MaterializeResult> result(
        reinterpret_cast<MaterializeResult*>(lParam));
    if (!result) return;
    if (!result->success || result->name.empty()) return;

    std::vector<ClassInfo>* group = nullptr;
    switch (result->group) {
        case 0: group = &g_moduleInfo.classes; break;
        case 1: group = &g_moduleInfo.structs; break;
        case 2: group = &g_moduleInfo.unions; break;
        default: return;
    }
    if (result->index >= group->size()) return;
    // A newer load may have replaced the record while this request was in
    // flight; the identity guard drops a stale result instead of corrupting
    // the current module.
    ClassInfo& target = (*group)[result->index];
    if (target.name != result->name) return;
    if (!ClassGradeCache::IsInventoryOnly(target)) return;

    const bool wasPrefetch = result->prefetch;
    target = std::move(result->classInfo);
    g_classGradeCache.Clear();

    // Prefetched neighbors warm the inventory cache but must not force a UI
    // rebuild unless the user is actually looking at that row.

    // Only repaint the details if the user is still looking at this record.
    HTREEITEM selected = TreeView_GetSelection(hTreeView);
    if (selected) {
        TVITEM item{};
        item.hItem = selected;
        item.mask = TVIF_PARAM;
        if (TreeView_GetItem(hTreeView, &item)) {
            const DWORD param = static_cast<DWORD>(item.lParam);
            const bool matches =
                (result->group == 0 && TreeNodeParamHelper::IsClassNode(param) &&
                 TreeNodeParamHelper::GetIndex(param) == result->index) ||
                (result->group == 1 && TreeNodeParamHelper::IsStructNode(param) &&
                 TreeNodeParamHelper::GetIndex(param) == result->index) ||
                (result->group == 2 && TreeNodeParamHelper::IsUnionNode(param) &&
                 TreeNodeParamHelper::GetIndex(param) == result->index);
            if (matches && g_currentTabIndex == 0 && !wasPrefetch) {
                PopulateListView(selected);
            }
        }
    }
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
    if (param == 1)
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
            const auto& func = g_moduleInfo.functions[idx];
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
            const int materializeGroup = TreeNodeParamHelper::IsClassNode(param) ? 0
                : (TreeNodeParamHelper::IsStructNode(param) ? 1 : 2);
            const bool inventoryOnly = ClassGradeCache::IsInventoryOnly(*pClass);
            if (inventoryOnly) {
                // Ask the background worker for the full record; the details
                // list renders the inventory summary now and is rebuilt when
                // WM_APP_TYPE_MATERIALIZED arrives.
                auto parserSession = GetLazyParserSession();
                if (parserSession) {
                    g_classMaterializer.Start();
                    MaterializeRequest request;
                    request.owner = hListView ? GetParent(hListView) : nullptr;
                    request.group = materializeGroup;
                    request.index = idx;
                    request.name = pClass->name;
                    // DIA can expose several UDTs with the same name. The
                    // inventory lists them in enumeration order, so the row's
                    // position among earlier same-kind records is exactly the
                    // occurrence MaterializeType expects.
                    const std::vector<ClassInfo>* groupTypes =
                        materializeGroup == 0 ? &g_moduleInfo.classes
                        : (materializeGroup == 1 ? &g_moduleInfo.structs
                                                 : &g_moduleInfo.unions);
                    for (size_t i = 0; i < idx; ++i) {
                        if ((*groupTypes)[i].name == request.name) {
                            ++request.occurrence;
                        }
                    }
                    g_classMaterializer.EnqueueWithPrefetch(std::move(parserSession),
                                                         std::move(request),
                                                         *groupTypes);
                }
            }
            g_listViewContentMode = ListViewContentMode::Details;
            AddListViewColumn(0, LanguageManager::GetInstance().GetString(L"col_property", L"属性"), 150);
            AddListViewColumn(1, LanguageManager::GetInstance().GetString(L"col_value", L"值"), 450);
            const TypeLayoutModel classLayout = TypeLayoutModel::Build(
                *pClass, &g_moduleInfo, g_expandBaseClasses, false);
            g_detailRows = BuildClassDetailRows(
                *pClass, classLayout, g_numberMode, g_expandBaseClasses,
                ClassGradeCache::IsInventoryOnly(*pClass));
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
            
            auto addItem = [&](const std::wstring& name, const std::wstring& value) {
                g_detailRows.push_back({name, value});
            };

            const EnumLayoutModel enumLayout = TypeLayoutModel::BuildEnum(enm);

            addItem(LanguageManager::GetInstance().GetString(L"prop_name", L"名称"), enm.name);
            addItem(LanguageManager::GetInstance().GetString(L"col_type", L"底层类型"), enm.underlyingType);
            addItem(LanguageManager::GetInstance().GetString(L"col_member_count", L"值数量"), std::to_wstring(enm.values.size()));
            addItem(LanguageManager::GetInstance().GetString(L"prop_reconstruction", L"重建"),
                    TypeLayoutModel::GradeName(enumLayout.grade));
            std::wstring enumIssues;
            for (const auto& issue : enumLayout.issues) {
                if (!enumIssues.empty()) enumIssues += L"; ";
                enumIssues += LanguageManager::GetInstance().GetString(
                    std::wstring(L"comment_issue_") + issue.code, issue.code);
                if (!issue.detail.empty()) enumIssues += L": " + issue.detail;
            }
            if (enumIssues.empty()) {
                enumIssues = LanguageManager::GetInstance().GetString(L"prop_no_issues", L"(none)");
            }
            addItem(LanguageManager::GetInstance().GetString(L"prop_reconstruction_issues", L"重建问题"),
                    enumIssues);
            addItem(L"", L"");
            addItem(LanguageManager::GetInstance().GetString(L"prop_members_list", L"--- 枚举值列表 ---"), L"");
            
            for (size_t i = 0; i < enm.values.size(); ++i)
            {
                std::wstringstream ssValue;
                ssValue << enm.values[i].name;
                std::wstringstream ssVal;
                ssVal << std::hex << std::showbase << enm.values[i].value;
                addItem(ssValue.str(), ssVal.str());
            }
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
    int available = max(0, client.right - client.left - GetSystemMetrics(SM_CXVSCROLL));
    std::vector<int> widths(count);
    int total = 0;
    for (int i = 0; i < count; ++i) {
        widths[i] = ListView_GetColumnWidth(hListView, i);
        total += widths[i];
    }
    if (total < available) widths[count - 1] += available - total;
    for (int i = 0; i < count; ++i) ListView_SetColumnWidth(hListView, i, widths[i]);
}
