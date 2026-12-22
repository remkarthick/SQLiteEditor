// SQLiteEditor.cpp - native SQLite client panel for Notepad++ (Win32, C++17)
#include "npp_min.h"
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <deque>
#include <algorithm>
#include <functional>
#include "sqlite3.h"

static const size_t kMaxRows = 100000;
enum { P_SELECT = 1, P_INSERT = 2, P_UPDATE = 4, P_DELETE = 8, P_CREATE = 16, P_DROP = 32,
       P_ALTER = 64, P_PRAGMA = 128, P_ATTACH = 256, P_ALL = 511 };
static const char *kPerm[] = {"SELECT", "INSERT", "UPDATE", "DELETE", "CREATE", "DROP", "ALTER", "PRAGMA", "ATTACH"};

enum {
    ID_OPEN = 101, ID_NEW, ID_CLOSEDB, ID_RUN, ID_STMT, ID_EXPLAIN, ID_BEGIN, ID_COMMIT,
    ID_ROLLBACK, ID_EXPORT, ID_SNIP, ID_TOOLS, ID_HIST, ID_REFRESH,
    ID_TREE = 150, ID_LIST, ID_MSG, ID_STATUS
};
struct BtnDef { int id; const wchar_t *text; };
static const BtnDef kBtns[] = {
    {ID_OPEN, L"Open"}, {ID_NEW, L"New"}, {ID_CLOSEDB, L"Close"}, {ID_RUN, L"Run"},
    {ID_STMT, L"Run Stmt"}, {ID_EXPLAIN, L"Explain"}, {ID_BEGIN, L"Begin"}, {ID_COMMIT, L"Commit"},
    {ID_ROLLBACK, L"Rollback"}, {ID_EXPORT, L"CSV"}, {ID_SNIP, L"Snippets"}, {ID_TOOLS, L"Tools"},
    {ID_HIST, L"History"}, {ID_REFRESH, L"Refresh"}};

static const char *kKeywords[] = {
 "ABORT","ADD","ALL","ALTER","ANALYZE","AND","AS","ASC","ATTACH","AUTOINCREMENT","BEGIN","BETWEEN","BY",
 "CASCADE","CASE","CAST","CHECK","COLLATE","COLUMN","COMMIT","CONFLICT","CONSTRAINT","CREATE","CROSS",
 "CURRENT_DATE","CURRENT_TIME","CURRENT_TIMESTAMP","DEFAULT","DEFERRABLE","DELETE","DESC","DETACH",
 "DISTINCT","DROP","EACH","ELSE","END","ESCAPE","EXCEPT","EXCLUSIVE","EXISTS","EXPLAIN","FAIL","FOR",
 "FOREIGN","FROM","FULL","GLOB","GRANT","GROUP","HAVING","IF","IGNORE","IMMEDIATE","IN","INDEX","INDEXED",
 "INITIALLY","INNER","INSERT","INSTEAD","INTERSECT","INTO","IS","ISNULL","JOIN","KEY","LEFT","LIKE",
 "LIMIT","MATCH","NATURAL","NO","NOT","NOTNULL","NULL","OF","OFFSET","ON","OR","ORDER","OUTER","PLAN",
 "PRAGMA","PRIMARY","QUERY","RAISE","RECURSIVE","REFERENCES","REGEXP","REINDEX","RELEASE","RENAME",
 "REPLACE","RESTRICT","RETURNING","REVOKE","RIGHT","ROLLBACK","ROW","SAVEPOINT","SELECT","SET","TABLE","TEMP",
 "TEMPORARY","THEN","TO","TRANSACTION","TRIGGER","UNION","UNIQUE","UPDATE","USING","VACUUM","VALUES",
 "VIEW","VIRTUAL","WHEN","WHERE","WITH","WITHOUT"};
static const char *kFunctions[] = {
 "COUNT","SUM","AVG","MIN","MAX","COALESCE","IFNULL","NULLIF","LENGTH","SUBSTR","UPPER","LOWER","TRIM",
 "LTRIM","RTRIM","ROUND","ABS","DATE","TIME","DATETIME","STRFTIME","JULIANDAY","JSON_EXTRACT","JSON",
 "GROUP_CONCAT","TYPEOF","RANDOM","INSTR","PRINTF","IIF","HEX","QUOTE","LAST_INSERT_ROWID","CHANGES",
 "ROW_NUMBER","RANK","DENSE_RANK","LAG","LEAD","OVER","PARTITION","INTEGER","TEXT","REAL","BLOB","NUMERIC"};

struct Snip { const wchar_t *name; const char *text; };
static const Snip kSnips[] = {
 {L"DQL  SELECT with filter", "SELECT *\nFROM table_name\nWHERE condition\nORDER BY 1\nLIMIT 100;\n"},
 {L"DQL  JOIN", "SELECT a.*, b.*\nFROM a\nJOIN b ON b.a_id = a.id;\n"},
 {L"DQL  Recursive CTE", "WITH RECURSIVE cnt(x) AS (\n  SELECT 1 UNION ALL SELECT x+1 FROM cnt WHERE x < 10\n)\nSELECT x FROM cnt;\n"},
 {L"DDL  CREATE TABLE", "CREATE TABLE IF NOT EXISTS table_name (\n  id INTEGER PRIMARY KEY AUTOINCREMENT,\n  name TEXT NOT NULL,\n  created_at TEXT DEFAULT CURRENT_TIMESTAMP\n);\n"},
 {L"DDL  CREATE INDEX", "CREATE INDEX IF NOT EXISTS idx_name ON table_name (column_name);\n"},
 {L"DDL  CREATE VIEW", "CREATE VIEW view_name AS\nSELECT * FROM table_name;\n"},
 {L"DDL  CREATE TRIGGER", "CREATE TRIGGER trg_name AFTER INSERT ON table_name\nBEGIN\n  UPDATE table_name SET name = name WHERE id = NEW.id;\nEND;\n"},
 {L"DDL  ALTER TABLE", "ALTER TABLE table_name ADD COLUMN new_col TEXT;\n"},
 {L"DDL  DROP TABLE", "DROP TABLE IF EXISTS table_name;\n"},
 {L"DML  INSERT", "INSERT INTO table_name (col1, col2)\nVALUES (1, 'x');\n"},
 {L"DML  UPSERT", "INSERT INTO t (id, v) VALUES (1, 'a')\nON CONFLICT(id) DO UPDATE SET v = excluded.v;\n"},
 {L"DML  UPDATE", "UPDATE table_name\nSET col = value\nWHERE condition;\n"},
 {L"DML  DELETE", "DELETE FROM table_name\nWHERE condition;\n"},
 {L"TCL  Transaction", "BEGIN;\n-- statements\nCOMMIT;\n"},
 {L"TCL  Savepoint", "SAVEPOINT sp1;\n-- statements\nROLLBACK TO sp1;\nRELEASE sp1;\n"},
 {L"DCL  REVOKE (session)", "REVOKE DELETE, DROP;\n"},
 {L"DCL  GRANT (session)", "GRANT ALL;\n"}};

// ------------------------------------------------------------------ globals
static HINSTANCE g_hInst;
static NppData g_npp;
static const int NB_FUNC = 17;
static FuncItem g_funcs[NB_FUNC];
static ShortcutKey g_skRun  = {false, false, false, VK_F9};
static ShortcutKey g_skStmt = {false, false, true,  VK_F9};
enum { I_PANEL = 0, I_AUTOCOMP = 11 };

static HWND g_hPanel, g_hTree, g_hList, g_hMsg, g_hStatus;
static HFONT g_font, g_mono;
static bool g_autoComp = true, g_atomic = false;

static sqlite3 *g_db = nullptr;
static std::wstring g_dbPath;
static bool g_ro = false;
static bool g_internal = false;
static int g_perm = P_ALL;
static int g_schemaVer = -1;

struct Node { int kind; std::string name; };   // 0 group,1 table,2 view,3 index,4 trigger,5 column
static std::vector<Node> g_nodes;
static std::map<std::string, std::vector<std::string>> g_cols;
static std::vector<std::string> g_objs;

static std::vector<std::wstring> g_hdr;
static std::vector<std::vector<std::wstring>> g_rows;   // browse mode: extra last element = rowid
static std::string g_lastSelect;
static int g_sortCol = -1;
static bool g_sortAsc = true;
static std::deque<std::string> g_hist;
struct BrowseState { bool active = false, editable = false; std::string table; };
static BrowseState g_browse;

static void ShowPanel();
static void RunSql(const std::string &sql);
static bool CloseDb();
static void RefreshSchema();
static void Browse(const std::string &table);

// ------------------------------------------------------------------ helpers
static std::string U(const std::wstring &w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), 0, 0, 0, 0);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, 0, 0);
    return s;
}
static std::wstring W(const std::string &s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), 0, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
static std::string Lower(std::string s) { for (auto &c : s) c = (char)tolower((unsigned char)c); return s; }
static bool IsId(char c) { return isalnum((unsigned char)c) || c == '_'; }
static bool StartsNoCase(const std::string &s, const std::string &p) {
    if (p.size() > s.size()) return false;
    for (size_t i = 0; i < p.size(); ++i)
        if (tolower((unsigned char)s[i]) != tolower((unsigned char)p[i])) return false;
    return true;
}
static std::string QuoteId(const std::string &id) {
    std::string r = "\"";
    for (char c : id) { if (c == '"') r += '"'; r += c; }
    return r + "\"";
}
static std::string QuoteStr(const std::string &s) {
    std::string r = "'";
    for (char c : s) { if (c == '\'') r += '\''; r += c; }
    return r + "'";
}
static std::string IdForSql(const std::string &n) {
    bool plain = !n.empty() && !isdigit((unsigned char)n[0]);
    for (char c : n) if (!IsId(c)) plain = false;
    return plain ? n : QuoteId(n);
}
static std::string PermList() {
    std::string s;
    for (int i = 0; i < 9; ++i) if (g_perm & (1 << i)) { if (!s.empty()) s += ", "; s += kPerm[i]; }
    return s.empty() ? "(nothing)" : s;
}
static void ClearMsg() { if (g_hMsg) SetWindowTextW(g_hMsg, L""); }
static void Msg(const std::wstring &t) {
    if (!g_hMsg) return;
    int n = GetWindowTextLengthW(g_hMsg);
    SendMessageW(g_hMsg, EM_SETSEL, n, n);
    std::wstring x = t + L"\r\n";
    SendMessageW(g_hMsg, EM_REPLACESEL, FALSE, (LPARAM)x.c_str());
}
static void UpdateStatus(const std::wstring &extra = L"") {
    if (!g_hStatus) return;
    std::wstring s = g_db ? L"DB: " + g_dbPath + (g_ro ? L" (READ-ONLY)" : L"") : L"No database open";
    if (g_db) s += sqlite3_get_autocommit(g_db) ? L"   |   autocommit" : L"   |   TRANSACTION OPEN";
    if (g_atomic) s += L"   |   atomic scripts";
    if (g_perm != P_ALL) s += L"   |   RESTRICTED: " + W(PermList());
    if (!extra.empty()) s += L"   |   " + extra;
    SetWindowTextW(g_hStatus, s.c_str());
}

// ------------------------------------------------------------ input dialog
struct IBData { std::wstring title, label, val; bool ok; };
static LRESULT CALLBACK IBProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    IBData *d = (IBData *)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_CREATE) {
        d = (IBData *)((CREATESTRUCTW *)l)->lpCreateParams;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)d);
        HWND s = CreateWindowExW(0, L"STATIC", d->label.c_str(), WS_CHILD | WS_VISIBLE, 10, 10, 420, 36, h, 0, g_hInst, 0);
        HWND e = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", d->val.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                 10, 50, 420, 24, h, (HMENU)(INT_PTR)200, g_hInst, 0);
        HWND ok = CreateWindowExW(0, L"BUTTON", L"OK", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 270, 86, 75, 26, h, (HMENU)(INT_PTR)IDOK, g_hInst, 0);
        HWND ca = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 355, 86, 75, 26, h, (HMENU)(INT_PTR)IDCANCEL, g_hInst, 0);
        SendMessage(s, WM_SETFONT, (WPARAM)g_font, TRUE); SendMessage(e, WM_SETFONT, (WPARAM)g_font, TRUE);
        SendMessage(ok, WM_SETFONT, (WPARAM)g_font, TRUE); SendMessage(ca, WM_SETFONT, (WPARAM)g_font, TRUE);
        SetFocus(e);
        SendMessage(e, EM_SETSEL, 0, -1);
        return 0;
    }
    if (m == WM_COMMAND) {
        if (LOWORD(w) == IDOK) {
            wchar_t buf[4096];
            GetDlgItemTextW(h, 200, buf, 4096);
            d->val = buf; d->ok = true;
            DestroyWindow(h);
        } else if (LOWORD(w) == IDCANCEL) DestroyWindow(h);
        return 0;
    }
    if (m == WM_CLOSE) { DestroyWindow(h); return 0; }
    return DefWindowProcW(h, m, w, l);
}
static bool InputBox(const std::wstring &title, const std::wstring &label, std::wstring &val) {
    IBData d{title, label, val, false};
    HWND owner = g_npp._nppHandle;
    RECT r;
    GetWindowRect(owner, &r);
    int Wd = 460, Ht = 165;
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, L"SQLiteEdInput", title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                             (r.left + r.right - Wd) / 2, (r.top + r.bottom - Ht) / 2, Wd, Ht, owner, 0, g_hInst, &d);
    if (!h) return false;
    EnableWindow(owner, FALSE);
    MSG msg;
    while (IsWindow(h) && GetMessageW(&msg, 0, 0, 0) > 0) {
        if (!IsDialogMessageW(h, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);
    if (d.ok) val = d.val;
    return d.ok;
}

// --------------------------------------------------------------- Scintilla io
static HWND CurSci() {
    int which = 0;
    SendMessage(g_npp._nppHandle, NPPM_GETCURRENTSCINTILLA, 0, (LPARAM)&which);
    return which == 0 ? g_npp._scintillaMainHandle : g_npp._scintillaSecondHandle;
}
static std::string GetSel(HWND sci) {
    LRESULT n = SendMessage(sci, SCI_GETSELTEXT, 0, 0);
    if (n <= 1) return std::string();
    std::string s((size_t)n, '\0');
    SendMessage(sci, SCI_GETSELTEXT, 0, (LPARAM)&s[0]);
    s.resize((size_t)n - 1);
    return s;
}
static std::string GetAll(HWND sci) {
    LRESULT n = SendMessage(sci, SCI_GETLENGTH, 0, 0);
    std::string s((size_t)n + 1, '\0');
    SendMessage(sci, SCI_GETTEXT, (WPARAM)n + 1, (LPARAM)&s[0]);
    s.resize((size_t)n);
    return s;
}
static void InsertAtCaret(const std::string &t) { SendMessage(CurSci(), SCI_REPLACESEL, 0, (LPARAM)t.c_str()); }
static std::string CurrentStatement() {
    HWND sci = CurSci();
    std::string t = GetAll(sci);
    size_t pos = (size_t)SendMessage(sci, SCI_GETCURRENTPOS, 0, 0);
    if (pos > t.size()) pos = t.size();
    if (pos > 0 && t[pos - 1] == ';') --pos;
    size_t s = pos == 0 ? std::string::npos : t.rfind(';', pos - 1);
    s = (s == std::string::npos) ? 0 : s + 1;
    size_t e = t.find(';', pos);
    e = (e == std::string::npos) ? t.size() : e + 1;
    return t.substr(s, e - s);
}

// ------------------------------------------------------------------- DB layer
static bool DbQuery(const std::string &sql, const std::function<void(sqlite3_stmt *)> &cb,
                    const std::vector<std::string> &binds = {}) {
    if (!g_db) return false;
    sqlite3_stmt *st = nullptr;
    g_internal = true;
    bool ok = sqlite3_prepare_v2(g_db, sql.c_str(), -1, &st, 0) == SQLITE_OK && st;
    if (ok) {
        for (size_t i = 0; i < binds.size(); ++i)
            sqlite3_bind_text(st, (int)i + 1, binds[i].c_str(), -1, SQLITE_TRANSIENT);
        while (sqlite3_step(st) == SQLITE_ROW) cb(st);
    }
    if (st) sqlite3_finalize(st);
    g_internal = false;
    return ok;
}
static std::string Col(sqlite3_stmt *st, int i) {
    const unsigned char *t = sqlite3_column_text(st, i);
    int n = sqlite3_column_bytes(st, i);
    return t ? std::string((const char *)t, (size_t)n) : std::string();
}
static int SchemaVer() {
    int v = 0;
    DbQuery("PRAGMA schema_version", [&](sqlite3_stmt *s) { v = sqlite3_column_int(s, 0); });
    return v;
}
static int ProgressCb(void *) { return (GetAsyncKeyState(VK_ESCAPE) & 0x8000) ? 1 : 0; }

// DCL emulation: SQLite authorizer enforces the session permissions
static int Auth(void *, int a, const char *z1, const char *, const char *, const char *) {
    if (g_internal) return SQLITE_OK;
    int need = 0;
    switch (a) {
    case SQLITE_SELECT: case SQLITE_READ: need = P_SELECT; break;
    case SQLITE_INSERT: need = P_INSERT; break;
    case SQLITE_UPDATE: need = P_UPDATE; break;
    case SQLITE_DELETE: need = P_DELETE; break;
    case SQLITE_CREATE_INDEX: case SQLITE_CREATE_TABLE: case SQLITE_CREATE_TEMP_INDEX:
    case SQLITE_CREATE_TEMP_TABLE: case SQLITE_CREATE_TEMP_TRIGGER: case SQLITE_CREATE_TEMP_VIEW:
    case SQLITE_CREATE_TRIGGER: case SQLITE_CREATE_VIEW: case SQLITE_CREATE_VTABLE: need = P_CREATE; break;
    case SQLITE_DROP_INDEX: case SQLITE_DROP_TABLE: case SQLITE_DROP_TEMP_INDEX:
    case SQLITE_DROP_TEMP_TABLE: case SQLITE_DROP_TEMP_TRIGGER: case SQLITE_DROP_TEMP_VIEW:
    case SQLITE_DROP_TRIGGER: case SQLITE_DROP_VIEW: case SQLITE_DROP_VTABLE: need = P_DROP; break;
    case SQLITE_ALTER_TABLE: need = P_ALTER; break;
    case SQLITE_PRAGMA: need = P_PRAGMA; break;
    case SQLITE_ATTACH: case SQLITE_DETACH: need = P_ATTACH; break;
    }
    if (need && z1 && strncmp(z1, "sqlite_", 7) == 0 &&
        (a == SQLITE_INSERT || a == SQLITE_UPDATE || a == SQLITE_DELETE || a == SQLITE_READ))
        return SQLITE_OK;
    return (g_perm & need) == need ? SQLITE_OK : SQLITE_DENY;
}
static bool Dcl(const std::string &stmt, bool grant, std::string &msg) {
    std::vector<std::string> t;
    std::string cur;
    for (char c : stmt) {
        if (isalpha((unsigned char)c)) cur += (char)toupper((unsigned char)c);
        else if (!cur.empty()) { t.push_back(cur); cur.clear(); }
    }
    if (!cur.empty()) t.push_back(cur);
    size_t i = 0;
    while (i < t.size() && t[i] != "GRANT" && t[i] != "REVOKE") ++i;
    int mask = 0;
    for (++i; i < t.size(); ++i) {
        const std::string &k = t[i];
        if (k == "ON" || k == "TO" || k == "FROM") break;
        if (k == "PRIVILEGES") continue;
        if (k == "ALL") { mask = P_ALL; continue; }
        bool found = false;
        for (int b = 0; b < 9; ++b) if (k == kPerm[b]) { mask |= 1 << b; found = true; }
        if (!found) { msg = "Unknown privilege '" + k + "'. Use ALL, SELECT, INSERT, UPDATE, DELETE, CREATE, DROP, ALTER, PRAGMA, ATTACH"; return false; }
    }
    if (!mask) { msg = "Syntax: GRANT|REVOKE <privileges>;   e.g.  REVOKE DELETE, DROP;"; return false; }
    if (grant) g_perm |= mask; else g_perm &= ~mask;
    msg = "SQLite has no users: this changes the permissions of this session. Allowed now: " + PermList();
    return true;
}

// ---------------------------------------------------------------- schema tree
static HTREEITEM AddNode(HTREEITEM parent, const std::wstring &text, int kind, const std::string &name) {
    g_nodes.push_back({kind, name});
    TVINSERTSTRUCT t{};
    t.hParent = parent;
    t.hInsertAfter = TVI_LAST;
    t.item.mask = TVIF_TEXT | TVIF_PARAM;
    t.item.pszText = (LPWSTR)text.c_str();
    t.item.lParam = (LPARAM)(g_nodes.size() - 1);
    return TreeView_InsertItem(g_hTree, &t);
}
static Node *NodeOf(HTREEITEM it) {
    TVITEM t{};
    t.mask = TVIF_PARAM;
    t.hItem = it;
    if (!TreeView_GetItem(g_hTree, &t)) return nullptr;
    return (t.lParam >= 0 && t.lParam < (LPARAM)g_nodes.size()) ? &g_nodes[(size_t)t.lParam] : nullptr;
}
static void RefreshSchema() {
    g_cols.clear(); g_objs.clear(); g_nodes.clear();
    if (!g_hTree) return;
    SendMessage(g_hTree, WM_SETREDRAW, FALSE, 0);
    TreeView_DeleteAllItems(g_hTree);
    if (g_db) {
        const wchar_t *gn[4] = {L"Tables", L"Views", L"Indexes", L"Triggers"};
        const char *gt[4] = {"table", "view", "index", "trigger"};
        for (int g = 0; g < 4; ++g) {
            HTREEITEM root = AddNode(TVI_ROOT, gn[g], 0, "");
            std::vector<std::string> names;
            DbQuery(std::string("SELECT name FROM sqlite_master WHERE type='") + gt[g] +
                    "' AND name NOT LIKE 'sqlite_%' ORDER BY name",
                    [&](sqlite3_stmt *s) { names.push_back(Col(s, 0)); });
            for (auto &n : names) {
                HTREEITEM it = AddNode(root, W(n), g + 1, n);
                if (g < 2) {
                    g_objs.push_back(n);
                    std::vector<std::string> &cols = g_cols[Lower(n)];
                    DbQuery("PRAGMA table_info(" + QuoteId(n) + ")", [&](sqlite3_stmt *s) {
                        std::string c = Col(s, 1), ty = Col(s, 2);
                        bool pk = sqlite3_column_int(s, 5) > 0;
                        cols.push_back(c);
                        AddNode(it, W(c + "   " + ty + (pk ? "   [PK]" : "")), 5, c);
                    });
                }
            }
            TreeView_Expand(g_hTree, root, TVE_EXPAND);
        }
        g_schemaVer = SchemaVer();
    }
    SendMessage(g_hTree, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_hTree, 0, TRUE);
}

// --------------------------------------------------------------------- grid
static void ClearGrid() {
    g_rows.clear(); g_hdr.clear(); g_sortCol = -1;
    g_browse = BrowseState();
    if (!g_hList) return;
    ListView_SetItemCount(g_hList, 0);
    while (ListView_DeleteColumn(g_hList, 0)) {}
}
static void FillGrid() {
    ListView_SetItemCount(g_hList, 0);
    while (ListView_DeleteColumn(g_hList, 0)) {}
    for (size_t c = 0; c < g_hdr.size(); ++c) {
        size_t mx = g_hdr[c].size();
        for (size_t r = 0; r < g_rows.size() && r < 100; ++r) mx = std::max(mx, g_rows[r][c].size());
        LVCOLUMN col{};
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = (LPWSTR)g_hdr[c].c_str();
        col.cx = (int)std::min<size_t>(std::max<size_t>(mx * 8 + 24, 60), 420);
        ListView_InsertColumn(g_hList, (int)c, &col);
    }
    ListView_SetItemCount(g_hList, (int)g_rows.size());
}
static std::wstring CellText(sqlite3_stmt *st, int i) {
    switch (sqlite3_column_type(st, i)) {
    case SQLITE_NULL: return L"NULL";
    case SQLITE_BLOB: return L"[BLOB " + std::to_wstring(sqlite3_column_bytes(st, i)) + L" bytes]";
    default: {
        std::wstring w = W(Col(st, i));
        for (auto &c : w) if (c == L'\n' || c == L'\r' || c == L'\t') c = L' ';
        return w;
    }}
}

// ------------------------------------------------------------- open / close
static bool OpenDb(const std::wstring &path, bool create) {
    if (!CloseDb()) return false;
    sqlite3 *db = nullptr;
    std::string p = U(path);
    int rc = sqlite3_open_v2(p.c_str(), &db, SQLITE_OPEN_READWRITE | (create ? SQLITE_OPEN_CREATE : 0), 0);
    bool ro = false;
    if (rc != SQLITE_OK) {
        if (db) sqlite3_close(db);
        db = nullptr;
        rc = sqlite3_open_v2(p.c_str(), &db, SQLITE_OPEN_READONLY, 0);
        if (rc != SQLITE_OK) {
            std::wstring e = db ? W(sqlite3_errmsg(db)) : L"unknown error";
            if (db) sqlite3_close(db);
            ClearMsg(); Msg(L"Cannot open database: " + e);
            return false;
        }
        ro = true;
    }
    if (sqlite3_exec(db, "SELECT count(*) FROM sqlite_master", 0, 0, 0) != SQLITE_OK) {
        std::wstring e = W(sqlite3_errmsg(db));
        sqlite3_close(db);
        ClearMsg(); Msg(L"Not a valid SQLite database: " + e);
        return false;
    }
    sqlite3_busy_timeout(db, 3000);
    sqlite3_exec(db, "PRAGMA foreign_keys=ON", 0, 0, 0);
    sqlite3_progress_handler(db, 20000, ProgressCb, 0);
    sqlite3_set_authorizer(db, Auth, 0);
    g_db = db; g_dbPath = path; g_ro = ro;
    ClearGrid(); ClearMsg();
    Msg(L"Opened " + path + (ro ? L"  (READ-ONLY)" : L""));
    RefreshSchema();
    UpdateStatus();
    return true;
}
static bool CloseDb() {
    if (!g_db) return true;
    if (!sqlite3_get_autocommit(g_db)) {
        int r = MessageBoxW(g_npp._nppHandle,
            L"A transaction is still open.\n\nYes = COMMIT\nNo = ROLLBACK\nCancel = keep database open",
            L"SQLite Editor", MB_YESNOCANCEL | MB_ICONQUESTION);
        if (r == IDCANCEL) return false;
        sqlite3_exec(g_db, r == IDYES ? "COMMIT" : "ROLLBACK", 0, 0, 0);
    }
    sqlite3_close_v2(g_db);
    g_db = nullptr; g_dbPath.clear(); g_ro = false;
    ClearGrid(); RefreshSchema(); UpdateStatus();
    return true;
}
static void AddHistory(const std::string &sql) {
    if (!g_hist.empty() && g_hist.front() == sql) return;
    g_hist.push_front(sql);
    if (g_hist.size() > 50) g_hist.pop_back();
}

// ----------------------------------------------------------------- execution
static std::string FirstWord(const char *p) {
    for (;;) {
        while (*p && isspace((unsigned char)*p)) ++p;
        if (p[0] == '-' && p[1] == '-') { while (*p && *p != '\n') ++p; continue; }
        if (p[0] == '/' && p[1] == '*') { p += 2; while (*p && !(p[0] == '*' && p[1] == '/')) ++p; if (*p) p += 2; continue; }
        break;
    }
    std::string w;
    while (isalpha((unsigned char)*p)) w += (char)toupper((unsigned char)*p++);
    return w;
}
static const char *KindOf(const std::string &w, int nc) {
    if (w == "SELECT" || w == "VALUES" || w == "EXPLAIN") return "DQL";
    if (w == "WITH") return nc > 0 ? "DQL" : "DML";
    if (w == "CREATE" || w == "ALTER" || w == "DROP" || w == "REINDEX") return "DDL";
    if (w == "INSERT" || w == "UPDATE" || w == "DELETE" || w == "REPLACE") return "DML";
    if (w == "BEGIN" || w == "COMMIT" || w == "END" || w == "ROLLBACK" || w == "SAVEPOINT" || w == "RELEASE") return "TCL";
    if (w == "PRAGMA") return nc > 0 ? "DQL" : "ADMIN";
    return "ADMIN";
}
static void RunSql(const std::string &sql) {
    ShowPanel();
    ClearMsg();
    if (!g_db) { Msg(L"No database open. Use Open or New first."); return; }
    if (sql.find_first_not_of(" \t\r\n;") == std::string::npos) { Msg(L"Nothing to execute."); return; }
    AddHistory(sql);
    ClearGrid();
    g_lastSelect.clear();

    ULONGLONG t0 = GetTickCount64();
    int n = 0;
    bool failed = false, wrapped = false;
    if (g_atomic && sqlite3_get_autocommit(g_db))
        wrapped = sqlite3_exec(g_db, "SAVEPOINT studio_atomic", 0, 0, 0) == SQLITE_OK;
    const char *base = sql.c_str(), *p = base;
    while (*p) {
        std::string w = FirstWord(p);
        if (w == "GRANT" || w == "REVOKE") {
            const char *e = strchr(p, ';');
            std::string s = e ? std::string(p, (size_t)(e - p)) : std::string(p), msg;
            ++n;
            if (Dcl(s, w == "GRANT", msg)) Msg(L"[DCL] Statement " + std::to_wstring(n) + L": " + W(msg));
            else { Msg(L"[DCL] ERROR: " + W(msg)); failed = true; break; }
            p = e ? e + 1 : p + strlen(p);
            continue;
        }
        sqlite3_stmt *st = nullptr;
        const char *tail = nullptr;
        int rc = sqlite3_prepare_v2(g_db, p, -1, &st, &tail);
        if (rc != SQLITE_OK) {
            int off = sqlite3_error_offset(g_db);
            size_t upto = (size_t)(p - base) + (off > 0 ? (size_t)off : 0);
            int line = 1;
            for (size_t i = 0; i < upto && i < sql.size(); ++i) if (sql[i] == '\n') ++line;
            std::wstring e = W(sqlite3_errmsg(g_db));
            if (sqlite3_errcode(g_db) == SQLITE_AUTH) e += L"  (denied by session permissions - see Tools > Permissions)";
            Msg(L"ERROR (line " + std::to_wstring(line) + L"): " + e);
            failed = true;
            break;
        }
        if (!st) { if (!tail || tail <= p) break; p = tail; continue; }
        ++n;
        int nc = sqlite3_column_count(st);
        std::wstring tag = L"[" + W(KindOf(w, nc)) + L"] Statement " + std::to_wstring(n);
        sqlite3_int64 chBefore = sqlite3_total_changes64(g_db);
        bool trunc = false;
        if (nc > 0) {
            g_hdr.clear(); g_rows.clear();
            for (int i = 0; i < nc; ++i) g_hdr.push_back(W(sqlite3_column_name(st, i)));
            const char *s = sqlite3_sql(st);
            g_lastSelect = s ? s : "";
        }
        while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
            if (nc > 0) {
                if (g_rows.size() >= kMaxRows) { trunc = true; break; }
                std::vector<std::wstring> r;
                r.reserve((size_t)nc);
                for (int i = 0; i < nc; ++i) r.push_back(CellText(st, i));
                g_rows.push_back(std::move(r));
            }
        }
        if (trunc) rc = SQLITE_DONE;
        if (rc != SQLITE_DONE) {
            if (rc == SQLITE_INTERRUPT) Msg(tag + L": CANCELLED (Esc)");
            else {
                std::wstring e = W(sqlite3_errmsg(g_db));
                if (sqlite3_errcode(g_db) == SQLITE_AUTH) e += L"  (denied by session permissions - see Tools > Permissions)";
                Msg(tag + L" ERROR: " + e);
            }
            sqlite3_finalize(st);
            failed = true;
            break;
        }
        if (nc > 0)
            Msg(tag + L": " + std::to_wstring(g_rows.size()) + L" row(s) returned" +
                (trunc ? L"  (truncated at 100000 - use CSV export for everything)" : L""));
        else
            Msg(tag + L" OK" + (sqlite3_total_changes64(g_db) != chBefore
                ? L" - " + std::to_wstring(sqlite3_changes(g_db)) + L" row(s) affected" : L""));
        sqlite3_finalize(st);
        p = tail;
    }
    if (wrapped) {
        if (failed) { sqlite3_exec(g_db, "ROLLBACK TO studio_atomic", 0, 0, 0); Msg(L"Atomic mode: error, all changes of this script rolled back."); }
        sqlite3_exec(g_db, "RELEASE studio_atomic", 0, 0, 0);
    }
    FillGrid();
    if (SchemaVer() != g_schemaVer) RefreshSchema();
    ULONGLONG ms = GetTickCount64() - t0;
    Msg(L"Done: " + std::to_wstring(n) + L" statement(s) in " + std::to_wstring(ms) + L" ms");
    UpdateStatus(std::to_wstring(g_rows.size()) + L" rows, " + std::to_wstring(ms) + L" ms");
}

// ----------------------------------------------------- browse / edit data (DML)
static void Browse(const std::string &table) {
    if (!g_db) return;
    ShowPanel();
    ClearGrid(); ClearMsg();
    std::string q = QuoteId(table);
    bool hasRid = true;
    sqlite3_stmt *st = nullptr;
    if (sqlite3_prepare_v2(g_db, ("SELECT rowid AS _rid_,* FROM " + q + " LIMIT 1000").c_str(), -1, &st, 0) != SQLITE_OK) {
        if (st) sqlite3_finalize(st);
        st = nullptr;
        hasRid = false;
        if (sqlite3_prepare_v2(g_db, ("SELECT * FROM " + q + " LIMIT 1000").c_str(), -1, &st, 0) != SQLITE_OK) {
            std::wstring e = W(sqlite3_errmsg(g_db));
            if (st) sqlite3_finalize(st);
            Msg(L"Cannot browse: " + e);
            return;
        }
    }
    int nc = sqlite3_column_count(st), first = hasRid ? 1 : 0;
    for (int i = first; i < nc; ++i) g_hdr.push_back(W(sqlite3_column_name(st, i)));
    while (sqlite3_step(st) == SQLITE_ROW) {
        std::vector<std::wstring> r;
        for (int i = first; i < nc; ++i) r.push_back(CellText(st, i));
        if (hasRid) r.push_back(std::to_wstring((long long)sqlite3_column_int64(st, 0)));
        g_rows.push_back(std::move(r));
    }
    sqlite3_finalize(st);
    g_browse.active = true;
    g_browse.editable = hasRid && !g_ro;
    g_browse.table = table;
    g_lastSelect = "SELECT * FROM " + q;
    FillGrid();
    Msg(L"Browsing " + W(table) + L": " + std::to_wstring(g_rows.size()) + L" row(s) (first 1000)." +
        (g_browse.editable ? L"  Double-click a cell to edit (type NULL for null). Right-click for more." : L"  Read-only view."));
    UpdateStatus();
}
static void EditCell(int r, int c) {
    if (!g_browse.active || !g_browse.editable || r < 0 || r >= (int)g_rows.size() || c < 0 || c >= (int)g_hdr.size()) return;
    std::wstring v = g_rows[(size_t)r][(size_t)c];
    if (!InputBox(L"Edit cell", L"New value for column '" + g_hdr[(size_t)c] + L"'  (NULL = null):", v)) return;
    std::string sql = "UPDATE " + QuoteId(g_browse.table) + " SET " + QuoteId(U(g_hdr[(size_t)c])) + "=?1 WHERE rowid=?2";
    sqlite3_stmt *st = nullptr;
    std::wstring err;
    if (sqlite3_prepare_v2(g_db, sql.c_str(), -1, &st, 0) != SQLITE_OK) err = W(sqlite3_errmsg(g_db));
    else {
        std::string u = U(v);
        if (v == L"NULL") sqlite3_bind_null(st, 1); else sqlite3_bind_text(st, 1, u.c_str(), (int)u.size(), SQLITE_TRANSIENT);
        sqlite3_bind_int64(st, 2, _wcstoi64(g_rows[(size_t)r].back().c_str(), 0, 10));
        if (sqlite3_step(st) != SQLITE_DONE) err = W(sqlite3_errmsg(g_db));
    }
    if (st) sqlite3_finalize(st);
    std::string t = g_browse.table;
    Browse(t);
    Msg(err.empty() ? L"[DML] Cell updated." : L"[DML] ERROR: " + err);
    UpdateStatus();
}
static void DeleteRows() {
    if (!g_browse.active || !g_browse.editable) return;
    std::vector<long long> ids;
    int i = -1;
    while ((i = ListView_GetNextItem(g_hList, i, LVNI_SELECTED)) >= 0 && i < (int)g_rows.size())
        ids.push_back(_wcstoi64(g_rows[(size_t)i].back().c_str(), 0, 10));
    if (ids.empty()) { Msg(L"Select one or more rows first."); return; }
    if (MessageBoxW(g_npp._nppHandle, (L"Delete " + std::to_wstring(ids.size()) + L" selected row(s)?").c_str(),
                    L"SQLite Editor", MB_YESNO | MB_ICONWARNING) != IDYES) return;
    sqlite3_stmt *st = nullptr;
    std::wstring err;
    if (sqlite3_prepare_v2(g_db, ("DELETE FROM " + QuoteId(g_browse.table) + " WHERE rowid=?1").c_str(), -1, &st, 0) != SQLITE_OK)
        err = W(sqlite3_errmsg(g_db));
    else for (long long id : ids) {
        sqlite3_bind_int64(st, 1, id);
        if (sqlite3_step(st) != SQLITE_DONE) { err = W(sqlite3_errmsg(g_db)); break; }
        sqlite3_reset(st);
    }
    if (st) sqlite3_finalize(st);
    std::string t = g_browse.table;
    Browse(t);
    Msg(err.empty() ? L"[DML] " + std::to_wstring(ids.size()) + L" row(s) deleted." : L"[DML] ERROR: " + err);
    UpdateStatus();
}
static void InsertTemplate(const std::string &table) {
    auto it = g_cols.find(Lower(table));
    std::string c, v;
    if (it != g_cols.end())
        for (size_t i = 0; i < it->second.size(); ++i) { c += (i ? ", " : "") + QuoteId(it->second[i]); v += i ? ", ?" : "?"; }
    InsertAtCaret("INSERT INTO " + QuoteId(table) + " (" + c + ")\nVALUES (" + v + ");\n");
}

// ----------------------------------------------------------------- UI helpers
static bool PickFile(int mode, const wchar_t *filter, const wchar_t *defExt, std::wstring &out) {
    wchar_t buf[MAX_PATH * 4] = {0};
    if (!out.empty()) wcsncpy(buf, out.c_str(), MAX_PATH * 4 - 1);
    OPENFILENAMEW o{};
    o.lStructSize = sizeof(o);
    o.hwndOwner = g_npp._nppHandle;
    o.lpstrFilter = filter;
    o.lpstrFile = buf;
    o.nMaxFile = MAX_PATH * 4;
    o.lpstrDefExt = defExt;
    o.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR |
              (mode == 0 ? OFN_FILEMUSTEXIST : (mode == 1 ? OFN_OVERWRITEPROMPT : 0));
    BOOL ok = mode == 0 ? GetOpenFileNameW(&o) : GetSaveFileNameW(&o);
    if (!ok) return false;
    out = buf;
    return true;
}
static void SetClip(const std::wstring &s) {
    if (!OpenClipboard(g_hPanel)) return;
    EmptyClipboard();
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t));
    if (h) {
        memcpy(GlobalLock(h), s.c_str(), (s.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(h);
        SetClipboardData(CF_UNICODETEXT, h);
    }
    CloseClipboard();
}
static void SortGrid(int col) {
    if (col == g_sortCol) g_sortAsc = !g_sortAsc; else { g_sortCol = col; g_sortAsc = true; }
    bool asc = g_sortAsc;
    std::stable_sort(g_rows.begin(), g_rows.end(),
        [&](const std::vector<std::wstring> &a, const std::vector<std::wstring> &b) {
            const std::wstring &x = a[(size_t)col], &y = b[(size_t)col];
            wchar_t *e1, *e2;
            double dx = wcstod(x.c_str(), &e1), dy = wcstod(y.c_str(), &e2);
            bool nx = !x.empty() && *e1 == 0, ny = !y.empty() && *e2 == 0;
            int c = (nx && ny) ? (dx < dy ? -1 : (dx > dy ? 1 : 0)) : _wcsicmp(x.c_str(), y.c_str());
            return asc ? c < 0 : c > 0;
        });
    InvalidateRect(g_hList, 0, TRUE);
}
static int PopupAt(HWND btn, HMENU m) {
    RECT r;
    GetWindowRect(btn, &r);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN, r.left, r.bottom, 0, g_hPanel, 0);
    DestroyMenu(m);
    return cmd;
}

// ------------------------------------------------------------------- commands
static void cmdOpen() {
    std::wstring p;
    if (PickFile(0, L"SQLite databases\0*.db;*.sqlite;*.sqlite3;*.db3;*.s3db\0All files\0*.*\0", L"db", p)) { ShowPanel(); OpenDb(p, false); }
}
static void cmdNew() {
    std::wstring p;
    if (PickFile(2, L"SQLite databases\0*.db;*.sqlite;*.sqlite3\0All files\0*.*\0", L"db", p)) { ShowPanel(); OpenDb(p, true); }
}
static void cmdClose() { CloseDb(); }
static void cmdRun() { HWND s = CurSci(); std::string t = GetSel(s); if (t.empty()) t = GetAll(s); RunSql(t); }
static void cmdStmt() { std::string t = GetSel(CurSci()); if (t.empty()) t = CurrentStatement(); RunSql(t); }
static void cmdExplain() {
    std::string t = GetSel(CurSci());
    if (t.empty()) t = CurrentStatement();
    RunSql("EXPLAIN QUERY PLAN " + t);
}
static void cmdTxn(const char *sql, bool needOpen) {
    if (!g_db) return;
    bool autoc = sqlite3_get_autocommit(g_db) != 0;
    if (needOpen && autoc) { ClearMsg(); Msg(L"No open transaction."); return; }
    if (!needOpen && !autoc) { ClearMsg(); Msg(L"A transaction is already open."); return; }
    RunSql(sql);
}
static void cmdRefresh() { RefreshSchema(); UpdateStatus(); }

static void cmdExport() {
    if (!g_db || g_lastSelect.empty()) { MessageBoxW(g_npp._nppHandle, L"Run a SELECT or browse a table first.", L"SQLite Editor", MB_ICONINFORMATION); return; }
    std::wstring path;
    if (!PickFile(1, L"CSV files\0*.csv\0All files\0*.*\0", L"csv", path)) return;
    FILE *f = _wfopen(path.c_str(), L"wb");
    if (!f) { Msg(L"Cannot write file."); return; }
    sqlite3_stmt *st = nullptr;
    if (sqlite3_prepare_v2(g_db, g_lastSelect.c_str(), -1, &st, 0) != SQLITE_OK) { Msg(L"Export failed: " + W(sqlite3_errmsg(g_db))); fclose(f); return; }
    fputs("\xEF\xBB\xBF", f);
    auto put = [&](const std::string &s) {
        if (s.find_first_of(",\"\r\n") != std::string::npos) {
            fputc('"', f);
            for (char c : s) { if (c == '"') fputc('"', f); fputc(c, f); }
            fputc('"', f);
        } else fwrite(s.data(), 1, s.size(), f);
    };
    int nc = sqlite3_column_count(st);
    for (int i = 0; i < nc; ++i) { if (i) fputc(',', f); put(sqlite3_column_name(st, i)); }
    fputs("\r\n", f);
    size_t rows = 0;
    while (sqlite3_step(st) == SQLITE_ROW) {
        for (int i = 0; i < nc; ++i) {
            if (i) fputc(',', f);
            int ty = sqlite3_column_type(st, i);
            if (ty == SQLITE_NULL) continue;
            if (ty == SQLITE_BLOB) {
                const unsigned char *b = (const unsigned char *)sqlite3_column_blob(st, i);
                int bl = sqlite3_column_bytes(st, i);
                for (int k = 0; k < bl; ++k) fprintf(f, "%02X", b[k]);
            } else put(Col(st, i));
        }
        fputs("\r\n", f);
        ++rows;
    }
    sqlite3_finalize(st);
    fclose(f);
    Msg(L"Exported " + std::to_wstring(rows) + L" rows to " + path);
}

static void SqlLit(sqlite3_stmt *s, int i, std::string &o) {
    switch (sqlite3_column_type(s, i)) {
    case SQLITE_NULL: o += "NULL"; break;
    case SQLITE_INTEGER: o += std::to_string((long long)sqlite3_column_int64(s, i)); break;
    case SQLITE_FLOAT: { char b[40]; snprintf(b, 40, "%.17g", sqlite3_column_double(s, i)); o += b; break; }
    case SQLITE_BLOB: {
        const unsigned char *b = (const unsigned char *)sqlite3_column_blob(s, i);
        int n = sqlite3_column_bytes(s, i);
        o += "X'";
        for (int k = 0; k < n; ++k) { char h[3]; snprintf(h, 3, "%02X", b[k]); o += h; }
        o += "'";
        break;
    }
    default: o += QuoteStr(Col(s, i));
    }
}
static void cmdDump() {
    if (!g_db) return;
    std::wstring path;
    if (!PickFile(1, L"SQL scripts\0*.sql\0All files\0*.*\0", L"sql", path)) return;
    FILE *f = _wfopen(path.c_str(), L"wb");
    if (!f) return;
    fputs("PRAGMA foreign_keys=OFF;\nBEGIN TRANSACTION;\n", f);
    std::vector<std::pair<std::string, std::string>> tables;
    std::vector<std::string> others;
    DbQuery("SELECT type,name,sql FROM sqlite_master WHERE sql IS NOT NULL AND name NOT LIKE 'sqlite_%' ORDER BY rowid",
        [&](sqlite3_stmt *s) {
            std::string ty = Col(s, 0);
            if (ty == "table") tables.push_back({Col(s, 1), Col(s, 2)});
            else others.push_back(Col(s, 2));
        });
    for (auto &t : tables) {
        fprintf(f, "%s;\n", t.second.c_str());
        if (Lower(t.second).rfind("create virtual", 0) == 0) continue;
        DbQuery("SELECT * FROM " + QuoteId(t.first), [&](sqlite3_stmt *s) {
            std::string o = "INSERT INTO " + QuoteId(t.first) + " VALUES(";
            int nc = sqlite3_column_count(s);
            for (int i = 0; i < nc; ++i) { if (i) o += ","; SqlLit(s, i, o); }
            fprintf(f, "%s);\n", o.c_str());
        });
    }
    for (auto &o : others) fprintf(f, "%s;\n", o.c_str());
    fputs("COMMIT;\n", f);
    fclose(f);
    Msg(L"Database dumped to " + path);
}
static void cmdBackup() {
    if (!g_db) return;
    std::wstring path;
    if (!PickFile(1, L"SQLite databases\0*.db;*.sqlite\0All files\0*.*\0", L"db", path)) return;
    sqlite3 *dst = nullptr;
    if (sqlite3_open_v2(U(path).c_str(), &dst, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, 0) != SQLITE_OK) {
        Msg(L"Backup failed: " + W(dst ? sqlite3_errmsg(dst) : "cannot open"));
        if (dst) sqlite3_close(dst);
        return;
    }
    sqlite3_backup *b = sqlite3_backup_init(dst, "main", g_db, "main");
    if (b) { sqlite3_backup_step(b, -1); sqlite3_backup_finish(b); }
    bool ok = sqlite3_errcode(dst) == SQLITE_OK;
    std::wstring e = W(sqlite3_errmsg(dst));
    sqlite3_close(dst);
    Msg(ok ? L"Backup saved to " + path : L"Backup failed: " + e);
}

// CSV import (DML)
static bool NextRec(const std::string &s, size_t &i, char d, std::vector<std::string> &rec) {
    rec.clear();
    if (i >= s.size()) return false;
    std::string f;
    bool q = false;
    while (i < s.size()) {
        char c = s[i];
        if (q) {
            if (c == '"') { if (i + 1 < s.size() && s[i + 1] == '"') { f += '"'; i += 2; continue; } q = false; ++i; continue; }
            f += c; ++i; continue;
        }
        if (c == '"' && f.empty()) { q = true; ++i; continue; }
        if (c == d) { rec.push_back(f); f.clear(); ++i; continue; }
        if (c == '\r') { ++i; continue; }
        if (c == '\n') { ++i; rec.push_back(f); return true; }
        f += c; ++i;
    }
    rec.push_back(f);
    return true;
}
static void cmdImport(const std::string &table0) {
    if (!g_db) { ClearMsg(); Msg(L"No database open."); return; }
    std::wstring p;
    if (!PickFile(0, L"CSV / text files\0*.csv;*.tsv;*.txt\0All files\0*.*\0", L"csv", p)) return;
    std::wstring t = W(table0);
    if (t.empty()) {
        size_t sl = p.find_last_of(L"\\/"), dot = p.find_last_of(L'.');
        t = p.substr(sl == std::wstring::npos ? 0 : sl + 1);
        if (dot != std::wstring::npos && dot > sl) t = p.substr(sl + 1, dot - sl - 1);
    }
    if (!InputBox(L"Import CSV", L"Target table (created if missing, first row = header):", t) || t.empty()) return;
    FILE *f = _wfopen(p.c_str(), L"rb");
    if (!f) { Msg(L"Cannot read file."); return; }
    std::string data;
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) data.append(buf, n);
    fclose(f);
    if (data.compare(0, 3, "\xEF\xBB\xBF") == 0) data.erase(0, 3);
    size_t le = data.find('\n');
    std::string l1 = data.substr(0, le);
    char d = ',';
    size_t best = std::count(l1.begin(), l1.end(), ',');
    for (char c : std::string(";\t|")) { size_t k = std::count(l1.begin(), l1.end(), c); if (k > best) { best = k; d = c; } }
    size_t i = 0;
    std::vector<std::string> rec, names;
    if (!NextRec(data, i, d, names)) { Msg(L"File is empty."); return; }
    std::set<std::string> seen;
    for (auto &nm : names) {
        if (nm.empty()) nm = "col";
        std::string b = nm;
        int k = 2;
        while (seen.count(Lower(nm))) nm = b + "_" + std::to_string(k++);
        seen.insert(Lower(nm));
    }
    std::string tn = U(t);
    bool exists = false;
    DbQuery("SELECT 1 FROM sqlite_master WHERE type='table' AND lower(name)=lower(?1)", [&](sqlite3_stmt *) { exists = true; }, {tn});
    ClearMsg();
    if (!exists) {
        std::string ddl = "CREATE TABLE " + QuoteId(tn) + " (";
        for (size_t k = 0; k < names.size(); ++k) ddl += (k ? ", " : "") + QuoteId(names[k]) + " TEXT";
        if (sqlite3_exec(g_db, (ddl + ")").c_str(), 0, 0, 0) != SQLITE_OK) { Msg(L"[DDL] ERROR: " + W(sqlite3_errmsg(g_db))); return; }
        Msg(L"[DDL] Table created.");
    }
    std::string ins = "INSERT INTO " + QuoteId(tn) + " (", ph;
    for (size_t k = 0; k < names.size(); ++k) { ins += (k ? "," : "") + QuoteId(names[k]); ph += k ? ",?" : "?"; }
    ins += ") VALUES (" + ph + ")";
    sqlite3_stmt *st = nullptr;
    if (sqlite3_prepare_v2(g_db, ins.c_str(), -1, &st, 0) != SQLITE_OK) { Msg(L"Import failed: " + W(sqlite3_errmsg(g_db))); if (st) sqlite3_finalize(st); return; }
    sqlite3_exec(g_db, "SAVEPOINT studio_import", 0, 0, 0);
    long long rows = 0, line = 1;
    std::wstring err;
    while (NextRec(data, i, d, rec)) {
        ++line;
        if (rec.size() == 1 && rec[0].empty()) continue;
        for (size_t k = 0; k < names.size(); ++k) {
            if (k < rec.size()) sqlite3_bind_text(st, (int)k + 1, rec[k].c_str(), (int)rec[k].size(), SQLITE_TRANSIENT);
            else sqlite3_bind_null(st, (int)k + 1);
        }
        if (sqlite3_step(st) != SQLITE_DONE) { err = L"Line " + std::to_wstring(line) + L": " + W(sqlite3_errmsg(g_db)); break; }
        sqlite3_reset(st);
        ++rows;
    }
    sqlite3_finalize(st);
    if (!err.empty()) {
        sqlite3_exec(g_db, "ROLLBACK TO studio_import", 0, 0, 0);
        Msg(L"[DML] Import failed, rolled back. " + err);
    } else Msg(L"[DML] Imported " + std::to_wstring(rows) + L" row(s) into " + t);
    sqlite3_exec(g_db, "RELEASE studio_import", 0, 0, 0);
    RefreshSchema(); UpdateStatus();
}

static std::string UpperKeywords(const std::string &s) {
    static std::set<std::string> kw(std::begin(kKeywords), std::end(kKeywords));
    std::string out;
    size_t i = 0, n = s.size();
    while (i < n) {
        char c = s[i];
        if (c == '\'' || c == '"' || c == '`') {
            size_t j = i + 1;
            while (j < n) { if (s[j] == c) { if (j + 1 < n && s[j + 1] == c) { j += 2; continue; } break; } ++j; }
            j = std::min(j + 1, n);
            out.append(s, i, j - i); i = j;
        } else if (c == '-' && i + 1 < n && s[i + 1] == '-') {
            size_t j = s.find('\n', i); if (j == std::string::npos) j = n;
            out.append(s, i, j - i); i = j;
        } else if (c == '/' && i + 1 < n && s[i + 1] == '*') {
            size_t j = s.find("*/", i + 2); j = (j == std::string::npos) ? n : j + 2;
            out.append(s, i, j - i); i = j;
        } else if (isalpha((unsigned char)c) || c == '_') {
            size_t j = i;
            while (j < n && IsId(s[j])) ++j;
            std::string w = s.substr(i, j - i), u = w;
            for (auto &ch : u) ch = (char)toupper((unsigned char)ch);
            out += kw.count(u) ? u : w;
            i = j;
        } else { out += c; ++i; }
    }
    return out;
}
static void cmdFormat() {
    HWND s = CurSci();
    std::string t = GetSel(s);
    if (t.empty()) { SendMessage(s, SCI_SELECTALL, 0, 0); t = GetSel(s); }
    if (t.empty()) return;
    SendMessage(s, SCI_REPLACESEL, 0, (LPARAM)UpperKeywords(t).c_str());
}
static void cmdSetSql() { SendMessage(g_npp._nppHandle, NPPM_SETCURRENTLANGTYPE, 0, L_SQL); }
static void cmdAutoComp() {
    g_autoComp = !g_autoComp;
    SendMessage(g_npp._nppHandle, NPPM_SETMENUITEMCHECK, (WPARAM)g_funcs[I_AUTOCOMP]._cmdID, g_autoComp);
}
static void cmdAbout() {
    MessageBoxW(g_npp._nppHandle,
        L"SQLite Editor for Notepad++ (native)\n\nF9 = run selection / all document\nShift+F9 = run statement at caret\n"
        L"Esc = cancel a running query\n\nDouble-click a table in the tree to browse and edit its data.\n"
        L"GRANT / REVOKE change the permissions of the current session (SQLite has no users).",
        L"About SQLite Editor", MB_ICONINFORMATION);
}
static void cmdPerms() {
    for (;;) {
        HMENU m = CreatePopupMenu();
        for (int i = 0; i < 9; ++i)
            AppendMenuW(m, MF_STRING | ((g_perm & (1 << i)) ? MF_CHECKED : 0), 200 + i, W(kPerm[i]).c_str());
        AppendMenuW(m, MF_SEPARATOR, 0, 0);
        AppendMenuW(m, MF_STRING, 220, L"Preset: read-only");
        AppendMenuW(m, MF_STRING, 221, L"Preset: data only (no DDL)");
        AppendMenuW(m, MF_STRING, 222, L"Preset: full access");
        int c = PopupAt(GetDlgItem(g_hPanel, ID_TOOLS), m);
        if (!c) break;
        if (c >= 200 && c < 209) g_perm ^= 1 << (c - 200);
        else if (c == 220) g_perm = P_SELECT | P_PRAGMA;
        else if (c == 221) g_perm = P_SELECT | P_INSERT | P_UPDATE | P_DELETE | P_PRAGMA;
        else if (c == 222) g_perm = P_ALL;
        UpdateStatus();
    }
}
static void cmdTools() {
    if (!g_db) { ClearMsg(); Msg(L"No database open."); return; }
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1, L"Database info");
    AppendMenuW(m, MF_STRING, 2, L"Integrity check");
    AppendMenuW(m, MF_STRING, 3, L"Foreign key check");
    AppendMenuW(m, MF_STRING, 13, L"Table sizes");
    AppendMenuW(m, MF_SEPARATOR, 0, 0);
    AppendMenuW(m, MF_STRING, 4, L"Analyze");
    AppendMenuW(m, MF_STRING, 5, L"Reindex");
    AppendMenuW(m, MF_STRING, 6, L"Vacuum");
    AppendMenuW(m, MF_SEPARATOR, 0, 0);
    AppendMenuW(m, MF_STRING, 7, L"Import CSV into table ...");
    AppendMenuW(m, MF_STRING, 8, L"Dump database to .sql ...");
    AppendMenuW(m, MF_STRING, 9, L"Backup database to file ...");
    AppendMenuW(m, MF_STRING, 12, L"Attach another database ...");
    AppendMenuW(m, MF_SEPARATOR, 0, 0);
    AppendMenuW(m, MF_STRING, 10, L"Permissions (GRANT/REVOKE) ...");
    AppendMenuW(m, MF_STRING | (g_atomic ? MF_CHECKED : 0), 11, L"Atomic scripts (all-or-nothing)");
    switch (PopupAt(GetDlgItem(g_hPanel, ID_TOOLS), m)) {
    case 1: RunSql("SELECT sqlite_version() AS sqlite_version,(SELECT page_size FROM pragma_page_size) AS page_size,"
                   "(SELECT page_count FROM pragma_page_count) AS page_count,(SELECT journal_mode FROM pragma_journal_mode) AS journal_mode,"
                   "(SELECT foreign_keys FROM pragma_foreign_keys) AS foreign_keys,(SELECT user_version FROM pragma_user_version) AS user_version,"
                   "(SELECT encoding FROM pragma_encoding) AS encoding;"); break;
    case 2: RunSql("PRAGMA integrity_check;"); break;
    case 3: RunSql("PRAGMA foreign_key_check;"); break;
    case 13: RunSql("SELECT name, SUM(pgsize) AS bytes, COUNT(*) AS pages FROM dbstat GROUP BY name ORDER BY bytes DESC;"); break;
    case 4: RunSql("ANALYZE;"); break;
    case 5: RunSql("REINDEX;"); break;
    case 6: RunSql("VACUUM;"); break;
    case 7: cmdImport(""); break;
    case 8: cmdDump(); break;
    case 9: cmdBackup(); break;
    case 10: cmdPerms(); break;
    case 11: g_atomic = !g_atomic; UpdateStatus(); break;
    case 12: {
        std::wstring p;
        if (PickFile(0, L"SQLite databases\0*.db;*.sqlite;*.sqlite3\0All files\0*.*\0", L"db", p)) {
            std::wstring a = L"db2";
            if (InputBox(L"Attach database", L"Schema alias:", a) && !a.empty())
                RunSql("ATTACH DATABASE " + QuoteStr(U(p)) + " AS " + QuoteId(U(a)) + ";");
        }
        break;
    }}
}
static void cmdSnippets() {
    HMENU m = CreatePopupMenu();
    for (size_t i = 0; i < sizeof(kSnips) / sizeof(kSnips[0]); ++i) AppendMenuW(m, MF_STRING, (UINT_PTR)i + 1, kSnips[i].name);
    int c = PopupAt(GetDlgItem(g_hPanel, ID_SNIP), m);
    if (c > 0) InsertAtCaret(kSnips[c - 1].text);
}
static void cmdHistory() {
    if (g_hist.empty()) return;
    HMENU m = CreatePopupMenu();
    for (size_t i = 0; i < g_hist.size() && i < 25; ++i) {
        std::wstring w = W(g_hist[i]);
        for (auto &c : w) if (c == L'\r' || c == L'\n' || c == L'\t') c = L' ';
        if (w.size() > 70) w = w.substr(0, 70) + L"...";
        AppendMenuW(m, MF_STRING, (UINT_PTR)i + 1, w.c_str());
    }
    int c = PopupAt(GetDlgItem(g_hPanel, ID_HIST), m);
    if (c > 0) InsertAtCaret(g_hist[(size_t)c - 1]);
}

// -------------------------------------------------------------- tree / list UI
static void ShowCreate(const std::string &name) {
    std::string sql;
    DbQuery("SELECT sql FROM sqlite_master WHERE name=?1", [&](sqlite3_stmt *s) { sql = Col(s, 0); }, {name});
    if (sql.empty()) return;
    SendMessage(g_npp._nppHandle, WM_COMMAND, IDM_FILE_NEW, 0);
    SendMessage(CurSci(), SCI_SETTEXT, 0, (LPARAM)(sql + ";\n").c_str());
    cmdSetSql();
}
static void OnTreeDblClick() {
    DWORD pos = GetMessagePos();
    POINT pt = {GET_X_LPARAM(pos), GET_Y_LPARAM(pos)};
    ScreenToClient(g_hTree, &pt);
    TVHITTESTINFO h{};
    h.pt = pt;
    HTREEITEM it = TreeView_HitTest(g_hTree, &h);
    if (!it) return;
    Node *n = NodeOf(it);
    if (!n) return;
    if (n->kind == 1 || n->kind == 2) Browse(n->name);
    else if (n->kind == 5) InsertAtCaret(IdForSql(n->name));
    else if (n->kind >= 3) ShowCreate(n->name);
}
static void OnTreeContext(int x, int y) {
    POINT pt = {x, y};
    if (x == -1) GetCursorPos(&pt);
    POINT c = pt;
    ScreenToClient(g_hTree, &c);
    TVHITTESTINFO h{};
    h.pt = c;
    HTREEITEM it = TreeView_HitTest(g_hTree, &h);
    if (it) TreeView_SelectItem(g_hTree, it);
    else it = TreeView_GetSelection(g_hTree);
    Node *n = it ? NodeOf(it) : nullptr;
    int kind = n ? n->kind : 0;
    std::string name = n ? n->name : "";
    HMENU m = CreatePopupMenu();
    if (kind == 1 || kind == 2) {
        AppendMenuW(m, MF_STRING, 1, L"Browse / edit data");
        AppendMenuW(m, MF_STRING, 2, L"SELECT top 100 rows");
        AppendMenuW(m, MF_STRING, 3, L"Count rows");
        AppendMenuW(m, MF_STRING, 4, L"Table info (columns)");
    }
    if (kind >= 1 && kind <= 4) {
        AppendMenuW(m, MF_STRING, 5, L"Show CREATE statement (new tab)");
        AppendMenuW(m, MF_STRING, 6, L"Insert name into editor");
    }
    if (kind == 1) {
        AppendMenuW(m, MF_SEPARATOR, 0, 0);
        AppendMenuW(m, MF_STRING, 7, L"Generate INSERT template");
        AppendMenuW(m, MF_STRING, 14, L"Import CSV into this table ...");
        AppendMenuW(m, MF_STRING, 16, L"Export table to CSV ...");
        AppendMenuW(m, MF_SEPARATOR, 0, 0);
        AppendMenuW(m, MF_STRING, 10, L"Rename table ...");
        AppendMenuW(m, MF_STRING, 11, L"Add column ...");
        AppendMenuW(m, MF_STRING, 12, L"Create index ...");
        AppendMenuW(m, MF_STRING, 13, L"Empty table (DELETE all rows) ...");
    }
    if (kind >= 1 && kind <= 4) AppendMenuW(m, MF_STRING, 15, L"Drop ...");
    if (kind == 5) AppendMenuW(m, MF_STRING, 6, L"Insert column name");
    if (GetMenuItemCount(m) > 0) AppendMenuW(m, MF_SEPARATOR, 0, 0);
    AppendMenuW(m, MF_STRING, 8, L"Refresh schema");
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hPanel, 0);
    DestroyMenu(m);
    static const char *kinds[] = {"", "TABLE", "VIEW", "INDEX", "TRIGGER"};
    std::string q = QuoteId(name);
    switch (cmd) {
    case 1: Browse(name); break;
    case 2: RunSql("SELECT * FROM " + q + " LIMIT 100;"); break;
    case 3: RunSql("SELECT COUNT(*) AS row_count FROM " + q + ";"); break;
    case 4: RunSql("PRAGMA table_info(" + q + ");"); break;
    case 5: ShowCreate(name); break;
    case 6: InsertAtCaret(IdForSql(name)); break;
    case 7: InsertTemplate(name); break;
    case 8: cmdRefresh(); break;
    case 10: { std::wstring v = W(name); if (InputBox(L"Rename table", L"New table name:", v) && !v.empty()) RunSql("ALTER TABLE " + q + " RENAME TO " + QuoteId(U(v)) + ";"); break; }
    case 11: { std::wstring v = L"new_column TEXT"; if (InputBox(L"Add column", L"Column definition (name TYPE [constraints]):", v) && !v.empty()) RunSql("ALTER TABLE " + q + " ADD COLUMN " + U(v) + ";"); break; }
    case 12: {
        std::wstring v = W("idx_" + name + "_");
        if (!InputBox(L"Create index", L"Index name:", v) || v.empty()) break;
        std::wstring cols = g_cols[Lower(name)].empty() ? L"" : W(g_cols[Lower(name)][0]);
        if (InputBox(L"Create index", L"Columns (comma separated, e.g. a, b DESC):", cols) && !cols.empty())
            RunSql("CREATE INDEX " + QuoteId(U(v)) + " ON " + q + " (" + U(cols) + ");");
        break;
    }
    case 13:
        if (MessageBoxW(g_npp._nppHandle, (L"Delete ALL rows from " + W(name) + L" ?").c_str(), L"SQLite Editor", MB_YESNO | MB_ICONWARNING) == IDYES)
            RunSql("DELETE FROM " + q + ";");
        break;
    case 14: cmdImport(name); break;
    case 15:
        if (MessageBoxW(g_npp._nppHandle, (L"Really drop " + W(name) + L" ? This cannot be undone.").c_str(), L"SQLite Editor", MB_YESNO | MB_ICONWARNING) == IDYES)
            RunSql(std::string("DROP ") + kinds[kind] + " " + q + ";");
        break;
    case 16: g_lastSelect = "SELECT * FROM " + q; cmdExport(); break;
    }
}
static std::wstring RowTsv(size_t r) {
    std::wstring s;
    for (size_t c = 0; c < g_hdr.size(); ++c) { if (c) s += L'\t'; s += g_rows[r][c]; }
    return s + L"\r\n";
}
static void OnListContext(int x, int y) {
    POINT pt = {x, y};
    if (x == -1) GetCursorPos(&pt);
    POINT c = pt;
    ScreenToClient(g_hList, &c);
    LVHITTESTINFO h{};
    h.pt = c;
    ListView_SubItemHitTest(g_hList, &h);
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1, L"Copy cell");
    AppendMenuW(m, MF_STRING, 2, L"Copy selected rows");
    AppendMenuW(m, MF_STRING, 3, L"Copy all (with header)");
    AppendMenuW(m, MF_SEPARATOR, 0, 0);
    AppendMenuW(m, MF_STRING, 4, L"Export full result to CSV ...");
    if (g_browse.active && g_browse.editable) {
        AppendMenuW(m, MF_SEPARATOR, 0, 0);
        AppendMenuW(m, MF_STRING, 5, L"Edit cell ...");
        AppendMenuW(m, MF_STRING, 6, L"Delete selected row(s) ...");
        AppendMenuW(m, MF_STRING, 7, L"Generate INSERT template");
        AppendMenuW(m, MF_STRING, 8, L"Reload");
    }
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hPanel, 0);
    DestroyMenu(m);
    bool hit = h.iItem >= 0 && h.iItem < (int)g_rows.size() && h.iSubItem >= 0 && h.iSubItem < (int)g_hdr.size();
    if (cmd == 1 && hit) SetClip(g_rows[(size_t)h.iItem][(size_t)h.iSubItem]);
    else if (cmd == 2) {
        std::wstring s;
        int i = -1;
        while ((i = ListView_GetNextItem(g_hList, i, LVNI_SELECTED)) >= 0 && i < (int)g_rows.size()) s += RowTsv((size_t)i);
        SetClip(s);
    } else if (cmd == 3) {
        std::wstring s;
        for (size_t k = 0; k < g_hdr.size(); ++k) { if (k) s += L'\t'; s += g_hdr[k]; }
        s += L"\r\n";
        for (size_t r = 0; r < g_rows.size(); ++r) s += RowTsv(r);
        SetClip(s);
    } else if (cmd == 4) cmdExport();
    else if (cmd == 5 && hit) EditCell(h.iItem, h.iSubItem);
    else if (cmd == 6) DeleteRows();
    else if (cmd == 7) InsertTemplate(g_browse.table);
    else if (cmd == 8) { std::string t = g_browse.table; Browse(t); }
}

// -------------------------------------------------------------- auto-complete
static std::string ResolveAlias(const std::string &alias) {
    std::string txt = Lower(GetAll(CurSci()));
    std::vector<std::string> w;
    size_t i = 0;
    while (i < txt.size()) {
        if (IsId(txt[i])) { size_t j = i; while (j < txt.size() && IsId(txt[j])) ++j; w.push_back(txt.substr(i, j - i)); i = j; }
        else ++i;
    }
    for (size_t k = 1; k < w.size(); ++k)
        if (w[k] == alias) {
            if (g_cols.count(w[k - 1])) return w[k - 1];
            if (k >= 2 && w[k - 1] == "as" && g_cols.count(w[k - 2])) return w[k - 2];
        }
    return alias;
}
static void OnChar(int ch) {
    if (!g_autoComp) return;
    if (!((ch < 128 && isalnum(ch)) || ch == '_' || ch == '.')) return;
    int lang = -1;
    SendMessage(g_npp._nppHandle, NPPM_GETCURRENTLANGTYPE, 0, (LPARAM)&lang);
    if (lang != L_SQL) return;
    HWND sci = CurSci();
    if (ch != '.' && SendMessage(sci, SCI_AUTOCACTIVE, 0, 0)) return;
    char buf[1024];
    LRESULT col = SendMessage(sci, SCI_GETCURLINE, sizeof(buf), (LPARAM)buf);
    if (col <= 0 || col >= (LRESULT)sizeof(buf)) return;
    std::string l(buf, (size_t)col);
    size_t i = l.size();
    while (i > 0 && IsId(l[i - 1])) --i;
    std::string prefix = l.substr(i);
    std::set<std::string> cand;
    if (i > 0 && l[i - 1] == '.') {
        size_t j = i - 1, k = j;
        while (k > 0 && IsId(l[k - 1])) --k;
        std::string t = Lower(l.substr(k, j - k));
        auto it = g_cols.find(t);
        if (it == g_cols.end()) it = g_cols.find(ResolveAlias(t));
        if (it == g_cols.end()) return;
        for (auto &c : it->second) cand.insert(c);
    } else {
        if (prefix.size() < 2) return;
        for (auto k : kKeywords) cand.insert(k);
        for (auto k : kFunctions) cand.insert(k);
        for (auto &o : g_objs) cand.insert(o);
        for (auto &kv : g_cols) for (auto &c : kv.second) cand.insert(c);
    }
    std::string list;
    for (auto &c : cand) {
        if (c.find(' ') != std::string::npos || !StartsNoCase(c, prefix)) continue;
        if (!list.empty()) list += ' ';
        list += c;
    }
    if (list.empty()) return;
    SendMessage(sci, SCI_AUTOCSETSEPARATOR, ' ', 0);
    SendMessage(sci, SCI_AUTOCSETIGNORECASE, 1, 0);
    SendMessage(sci, SCI_AUTOCSETORDER, 1, 0);
    SendMessage(sci, SCI_AUTOCSHOW, prefix.size(), (LPARAM)list.c_str());
}

// ---------------------------------------------------------------------- panel
static HWND Mk(const wchar_t *cls, const wchar_t *txt, DWORD style, DWORD ex, int id, HWND parent, HFONT font) {
    HWND h = CreateWindowExW(ex, cls, txt, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, parent,
                             (HMENU)(INT_PTR)id, g_hInst, 0);
    SendMessage(h, WM_SETFONT, (WPARAM)font, TRUE);
    SendMessage(h, CCM_SETUNICODEFORMAT, TRUE, 0);
    return h;
}
static void Layout() {
    if (!g_hPanel || !g_hTree) return;
    RECT rc;
    GetClientRect(g_hPanel, &rc);
    int W_ = rc.right, H_ = rc.bottom, x = 2, y = 2, bw = 64, bh = 24;
    for (auto &b : kBtns) {
        if (x + bw > W_ && x > 2) { x = 2; y += bh + 2; }
        MoveWindow(GetDlgItem(g_hPanel, b.id), x, y, bw, bh, TRUE);
        x += bw + 2;
    }
    y += bh + 2;
    MoveWindow(g_hStatus, 4, y, std::max(W_ - 8, 10), 18, TRUE);
    y += 20;
    int bodyH = std::max(H_ - y, 50);
    int treeW = std::min(W_ / 3, 280);
    MoveWindow(g_hTree, 0, y, treeW, bodyH, TRUE);
    int rx = treeW + 2, rw = std::max(W_ - rx, 10), listH = bodyH * 68 / 100;
    MoveWindow(g_hList, rx, y, rw, listH, TRUE);
    MoveWindow(g_hMsg, rx, y + listH + 2, rw, std::max(bodyH - listH - 2, 10), TRUE);
}
static void OnCommand(int id) {
    switch (id) {
    case ID_OPEN: cmdOpen(); break;       case ID_NEW: cmdNew(); break;
    case ID_CLOSEDB: cmdClose(); break;   case ID_RUN: cmdRun(); break;
    case ID_STMT: cmdStmt(); break;       case ID_EXPLAIN: cmdExplain(); break;
    case ID_BEGIN: cmdTxn("BEGIN;", false); break;
    case ID_COMMIT: cmdTxn("COMMIT;", true); break;
    case ID_ROLLBACK: cmdTxn("ROLLBACK;", true); break;
    case ID_EXPORT: cmdExport(); break;   case ID_SNIP: cmdSnippets(); break;
    case ID_TOOLS: cmdTools(); break;     case ID_HIST: cmdHistory(); break;
    case ID_REFRESH: cmdRefresh(); break;
    }
}
static LRESULT CALLBACK PanelProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE:
        for (auto &b : kBtns) Mk(L"BUTTON", b.text, BS_PUSHBUTTON | WS_TABSTOP, 0, b.id, h, g_font);
        g_hStatus = Mk(L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, 0, ID_STATUS, h, g_font);
        g_hTree = Mk(WC_TREEVIEWW, L"", TVS_HASBUTTONS | TVS_HASLINES | TVS_LINESATROOT | TVS_SHOWSELALWAYS | WS_TABSTOP,
                     WS_EX_CLIENTEDGE, ID_TREE, h, g_font);
        g_hList = Mk(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | WS_TABSTOP,
                     WS_EX_CLIENTEDGE, ID_LIST, h, g_font);
        ListView_SetExtendedListViewStyle(g_hList, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
        g_hMsg = Mk(L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL, WS_EX_CLIENTEDGE, ID_MSG, h, g_mono);
        SendMessage(g_hMsg, EM_LIMITTEXT, 1 << 24, 0);
        UpdateStatus();
        return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_COMMAND:
        if (HIWORD(w) == BN_CLICKED) OnCommand(LOWORD(w));
        return 0;
    case WM_CONTEXTMENU:
        if ((HWND)w == g_hTree) OnTreeContext(GET_X_LPARAM(l), GET_Y_LPARAM(l));
        else if ((HWND)w == g_hList) OnListContext(GET_X_LPARAM(l), GET_Y_LPARAM(l));
        return 0;
    case WM_NOTIFY: {
        NMHDR *nh = (NMHDR *)l;
        if (nh->hwndFrom == g_hList) {
            if (nh->code == LVN_GETDISPINFOW) {
                NMLVDISPINFOW *d = (NMLVDISPINFOW *)l;
                if ((d->item.mask & LVIF_TEXT) && d->item.iItem >= 0 && d->item.iItem < (int)g_rows.size() &&
                    d->item.iSubItem >= 0 && d->item.iSubItem < (int)g_hdr.size())
                    d->item.pszText = (LPWSTR)g_rows[(size_t)d->item.iItem][(size_t)d->item.iSubItem].c_str();
            } else if (nh->code == LVN_COLUMNCLICK) SortGrid(((NMLISTVIEW *)l)->iSubItem);
            else if (nh->code == (UINT)NM_DBLCLK) {
                NMITEMACTIVATE *a = (NMITEMACTIVATE *)l;
                EditCell(a->iItem, a->iSubItem);
            }
        } else if (nh->hwndFrom == g_hTree) {
            if (nh->code == (UINT)NM_DBLCLK) OnTreeDblClick();
        } else if (LOWORD(nh->code) == DMN_CLOSE) {
            SendMessage(g_npp._nppHandle, NPPM_SETMENUITEMCHECK, (WPARAM)g_funcs[I_PANEL]._cmdID, FALSE);
        }
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}
static void CreatePanelIfNeeded() {
    if (g_hPanel) return;
    g_hPanel = CreateWindowExW(0, L"SQLiteEdPanel", L"SQLite Editor", WS_CHILD | WS_CLIPCHILDREN,
                               0, 0, 400, 300, g_npp._nppHandle, 0, g_hInst, 0);
    static tTbData td;
    ZeroMemory(&td, sizeof(td));
    td.hClient = g_hPanel;
    td.pszName = L"SQLite Editor";
    td.dlgID = g_funcs[I_PANEL]._cmdID;
    td.uMask = DWS_DF_CONT_BOTTOM;
    td.pszModuleName = L"SQLiteEditor.dll";
    SendMessage(g_npp._nppHandle, NPPM_DMMREGASDCKDLG, 0, (LPARAM)&td);
}
static void ShowPanel() {
    CreatePanelIfNeeded();
    if (!IsWindowVisible(g_hPanel)) SendMessage(g_npp._nppHandle, NPPM_DMMSHOW, 0, (LPARAM)g_hPanel);
    SendMessage(g_npp._nppHandle, NPPM_SETMENUITEMCHECK, (WPARAM)g_funcs[I_PANEL]._cmdID, TRUE);
}
static void cmdTogglePanel() {
    CreatePanelIfNeeded();
    bool vis = IsWindowVisible(g_hPanel) != 0;
    SendMessage(g_npp._nppHandle, vis ? NPPM_DMMHIDE : NPPM_DMMSHOW, 0, (LPARAM)g_hPanel);
    SendMessage(g_npp._nppHandle, NPPM_SETMENUITEMCHECK, (WPARAM)g_funcs[I_PANEL]._cmdID, !vis);
}

// ------------------------------------------------------- plugin entry points
static void SetCmd(int i, const wchar_t *name, PFUNCPLUGINCMD f, ShortcutKey *sk = nullptr, bool chk = false) {
    wcsncpy(g_funcs[i]._itemName, name, 63);
    g_funcs[i]._itemName[63] = 0;
    g_funcs[i]._pFunc = f;
    g_funcs[i]._cmdID = 0;
    g_funcs[i]._init2Check = chk;
    g_funcs[i]._pShKey = sk;
}
extern "C" BOOL APIENTRY DllMain(HINSTANCE h, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) g_hInst = h;
    return TRUE;
}
extern "C" __declspec(dllexport) void setInfo(NppData d) {
    g_npp = d;
    INITCOMMONCONTROLSEX ic = {sizeof(ic), ICC_TREEVIEW_CLASSES | ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES};
    InitCommonControlsEx(&ic);
    g_font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    g_mono = CreateFontW(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY,
                         FIXED_PITCH | FF_MODERN, L"Consolas");
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = PanelProc;
    wc.hInstance = g_hInst;
    wc.hCursor = LoadCursor(0, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"SQLiteEdPanel";
    RegisterClassExW(&wc);
    WNDCLASSEXW w2 = wc;
    w2.lpfnWndProc = IBProc;
    w2.lpszClassName = L"SQLiteEdInput";
    RegisterClassExW(&w2);

    SetCmd(0,  L"Show / Hide SQLite Panel", cmdTogglePanel);
    SetCmd(1,  L"Open Database...", cmdOpen);
    SetCmd(2,  L"New Database...", cmdNew);
    SetCmd(3,  L"Close Database", cmdClose);
    SetCmd(4,  L"---", nullptr);
    SetCmd(5,  L"Run (selection or all)", cmdRun, &g_skRun);
    SetCmd(6,  L"Run Current Statement", cmdStmt, &g_skStmt);
    SetCmd(7,  L"Explain Query Plan", cmdExplain);
    SetCmd(8,  L"---", nullptr);
    SetCmd(9,  L"Uppercase SQL Keywords", cmdFormat);
    SetCmd(10, L"Set Language to SQL", cmdSetSql);
    SetCmd(11, L"SQL Auto-completion", cmdAutoComp, nullptr, true);
    SetCmd(12, L"---", nullptr);
    SetCmd(13, L"Export Last Result to CSV...", cmdExport);
    SetCmd(14, L"Dump Database to .sql...", cmdDump);
    SetCmd(15, L"---", nullptr);
    SetCmd(16, L"About", cmdAbout);
}
extern "C" __declspec(dllexport) const wchar_t *getName() { return L"SQLite Editor"; }
extern "C" __declspec(dllexport) FuncItem *getFuncsArray(int *n) { *n = NB_FUNC; return g_funcs; }
extern "C" __declspec(dllexport) void beNotified(SCNotif *n) {
    if (n->nmhdr.code == SCN_CHARADDED) OnChar(n->ch);
    else if (n->nmhdr.code == NPPN_SHUTDOWN) {
        if (g_db) {
            if (!sqlite3_get_autocommit(g_db)) sqlite3_exec(g_db, "ROLLBACK", 0, 0, 0);
            sqlite3_close_v2(g_db);
            g_db = nullptr;
        }
    }
}
extern "C" __declspec(dllexport) LRESULT messageProc(UINT, WPARAM, LPARAM) { return TRUE; }
extern "C" __declspec(dllexport) BOOL isUnicode() { return TRUE; }

