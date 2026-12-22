#!/usr/bin/env bash
set -e
cd "$(dirname "$0")"
[ -f SQLiteEditor.cpp.bak ] || cp SQLiteEditor.cpp SQLiteEditor.cpp.bak
python3 - <<'PYEND'
import sys
s = open('SQLiteEditor.cpp', encoding='utf-8').read()
def rep(old, new):
    global s
    if s.count(old) != 1:
        sys.exit("PATCH FAILED (pattern not found exactly once - already patched?):\n" + old[:90])
    s = s.replace(old, new)

# globals needed by the new code
rep('static void ShowPanel();\nstatic void RunSql(const std::string &sql);',
    'static std::string g_where;\nstatic std::wstring g_importPath;\nstatic HWND g_dlgOwner = nullptr;\nstatic void ShowPanel();\nstatic void RunSql(const std::string &sql);')
# group nodes remember which kind of group they are
rep('HTREEITEM root = AddNode(TVI_ROOT, gn[g], 0, "");', 'HTREEITEM root = AddNode(TVI_ROOT, gn[g], 0, gt[g]);')
# browse with filter
rep('static void Browse(const std::string &table) {\n    if (!g_db) return;\n',
    'static void Browse(const std::string &table) {\n    if (!g_db) return;\n    if (g_browse.table != table) g_where.clear();\n')
rep('"SELECT rowid AS _rid_,* FROM " + q + " LIMIT 1000"', '"SELECT rowid AS _rid_,* FROM " + q + g_where + " LIMIT 1000"')
rep('("SELECT * FROM " + q + " LIMIT 1000")', '("SELECT * FROM " + q + g_where + " LIMIT 1000")')
rep('g_lastSelect = "SELECT * FROM " + q;\n    FillGrid();', 'g_lastSelect = "SELECT * FROM " + q + g_where;\n    FillGrid();')
# nested dialogs use the topmost dialog as owner
rep('HWND owner = g_npp._nppHandle;\n    RECT r;', 'HWND owner = g_dlgOwner ? g_dlgOwner : g_npp._nppHandle;\n    RECT r;')
# CSV import can take a dropped file
rep('if (!PickFile(0, L"CSV / text files\\0*.csv;*.tsv;*.txt\\0All files\\0*.*\\0", L"csv", p)) return;',
    'if (!g_importPath.empty()) { p = g_importPath; g_importPath.clear(); }\n    else if (!PickFile(0, L"CSV / text files\\0*.csv;*.tsv;*.txt\\0All files\\0*.*\\0", L"csv", p)) return;')
# replace old context menus by the new ones in Gui.inc
a = s.index('static void OnTreeContext(int x, int y) {')
b = s.index('static std::wstring RowTsv(size_t r) {')
s = s[:a] + s[b:]
a = s.index('static void OnListContext(int x, int y) {')
b = s.index('static std::string ResolveAlias')
s = s[:a] + '#include "Gui.inc"\n\n' + s[b:]
# panel hook
rep('static LRESULT CALLBACK PanelProc(HWND h, UINT m, WPARAM w, LPARAM l) {\n',
    'static LRESULT CALLBACK PanelProc(HWND h, UINT m, WPARAM w, LPARAM l) {\n    { LRESULT gr = 0; if (GuiPanelMsg(h, m, w, l, gr)) return gr; }\n')
rep('EditCell(a->iItem, a->iSubItem);',
    'LVHITTESTINFO hi{}; hi.pt = a->ptAction; ListView_SubItemHitTest(g_hList, &hi); EditCell(hi.iItem, hi.iSubItem);')
# toolbar
rep('{ID_HIST, L"History"}, {ID_REFRESH, L"Refresh"}};', '{ID_HIST, L"History"}, {ID_REFRESH, L"Refresh"}, {ID_NEWTBL, L"New Table"}, {ID_ADDROW, L"Add Row"}};')
rep('ID_HIST, ID_REFRESH,\n    ID_TREE', 'ID_HIST, ID_REFRESH, ID_NEWTBL, ID_ADDROW,\n    ID_TREE')
rep('case ID_REFRESH: cmdRefresh(); break;', 'case ID_REFRESH: cmdRefresh(); break;\n    case ID_NEWTBL: DesignTable(""); break;\n    case ID_ADDROW: AddRowCurrent(); break;')
rep('bw = 64, bh = 24', 'bw = 72, bh = 26')
rep('RegisterClassExW(&w2);', 'RegisterClassExW(&w2);\n    GuiInit();')
open('SQLiteEditor.cpp', 'w', encoding='utf-8').write(s)
print("SQLiteEditor.cpp patched")
PYEND
grep -q lshell32 build.sh || sed -i 's/-lcomdlg32/-lcomdlg32 -lshell32/' build.sh
echo "Done. Now run ./build.sh"

