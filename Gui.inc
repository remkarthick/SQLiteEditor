// Gui.inc - visual DDL / DML tools. Included from SQLiteEditor.cpp (see patch.sh).
#include <shellapi.h>
#ifndef SCI_POSITIONFROMPOINTCLOSE
#define SCI_POSITIONFROMPOINTCLOSE 2023
#endif
#ifndef SCI_GOTOPOS
#define SCI_GOTOPOS 2025
#endif

// ======================================================= generic modal dialog
typedef std::function<bool(HWND, UINT, WPARAM, LPARAM, LRESULT &)> DlgFn;
struct DlgBase { DlgFn fn; };

static LRESULT CALLBACK GenDlgProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW *)l)->lpCreateParams);
    DlgBase *d = (DlgBase *)GetWindowLongPtrW(h, GWLP_USERDATA);
    LRESULT r = 0;
    if (d && d->fn && d->fn(h, m, w, l, r)) return r;
    return DefWindowProcW(h, m, w, l);
}
static void GuiInit() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = GenDlgProc;
    wc.hInstance = g_hInst;
    wc.hCursor = LoadCursor(0, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"SQLiteEdDlg";
    RegisterClassExW(&wc);
}
static HWND MkC(HWND p, const wchar_t *cls, const wchar_t *txt, DWORD st, DWORD ex, int id, int x, int y, int w, int h, HFONT f = nullptr) {
    HWND c = CreateWindowExW(ex, cls, txt, WS_CHILD | WS_VISIBLE | st, x, y, w, h, p, (HMENU)(INT_PTR)id, g_hInst, 0);
    SendMessage(c, WM_SETFONT, (WPARAM)(f ? f : g_font), TRUE);
    return c;
}
static void RunModal(HWND dlg, HWND owner) {
    HWND prev = g_dlgOwner;
    EnableWindow(owner, FALSE);
    g_dlgOwner = dlg;
    MSG msg;
    while (IsWindow(dlg) && GetMessageW(&msg, 0, 0, 0) > 0) {
        if (!IsDialogMessageW(dlg, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    g_dlgOwner = prev;
    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);
}
static void NewDlg(const wchar_t *title, int w, int h, DlgBase *b) {
    HWND owner = g_dlgOwner ? g_dlgOwner : g_npp._nppHandle;
    RECT r;
    GetWindowRect(owner, &r);
    int x = std::max(0, (int)(r.left + r.right - w) / 2), y = std::max(0, (int)(r.top + r.bottom - h) / 2);
    HWND d = CreateWindowExW(WS_EX_DLGMODALFRAME, L"SQLiteEdDlg", title, WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                             x, y, w, h, owner, 0, g_hInst, b);
    if (d) RunModal(d, owner);
}
static std::string TrimS(const std::string &s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
static std::string Crlf(const std::string &s) { std::string o; for (char c : s) { if (c == '\n') o += "\r\n"; else o += c; } return o; }
static void LvAddCol(HWND lv, int i, const wchar_t *t, int w) {
    LVCOLUMN c{};
    c.mask = LVCF_TEXT | LVCF_WIDTH;
    c.pszText = (LPWSTR)t;
    c.cx = w;
    ListView_InsertColumn(lv, i, &c);
}
static void LvAddItem(HWND lv, int i, const std::wstring &t) {
    LVITEM it{};
    it.mask = LVIF_TEXT;
    it.iItem = i;
    it.pszText = (LPWSTR)t.c_str();
    ListView_InsertItem(lv, &it);
}

// ============================================================ table designer
struct ColDef {
    std::string orig, name, type, dflt, fkT, fkC, fkDel, fkUpd;
    bool pk = false, ai = false, nn = false, uq = false;
};
struct DesignState {
    std::string orig, name;
    std::vector<ColDef> cols;
    std::vector<std::string> extras;      // indexes / triggers to recreate
    bool wr = false, ine = true, ready = false;
    HWND dlg = 0, list = 0, nameE = 0, prev = 0;
    int dragIdx = -1, mode = 0;           // mode: 0 cancel, 1 apply, 2 copy to editor
    std::string script, body;
};
static const char *kTypes[] = {"INTEGER", "TEXT", "REAL", "NUMERIC", "BLOB", "DATE", "DATETIME", "BOOLEAN", "VARCHAR(255)", ""};

static std::string NormDefault(const std::string &in) {
    std::string t = TrimS(in);
    if (t.empty()) return "";
    char f = t[0];
    if (isdigit((unsigned char)f) || f == '-' || f == '+' || f == '.') { char *e; strtod(t.c_str(), &e); if (*e == 0) return t; }
    if (f == '\'' || f == '"' || f == '(') return t;
    std::string u = t;
    for (auto &c : u) c = (char)toupper((unsigned char)c);
    if (u == "NULL" || u == "TRUE" || u == "FALSE" || u.rfind("CURRENT_", 0) == 0) return u;
    return QuoteStr(t);
}
static std::string GenCreate(const std::string &tname, const std::vector<ColDef> &cs, bool ine, bool wr) {
    int npk = 0;
    for (auto &c : cs) if (c.pk && !c.name.empty()) ++npk;
    std::string o = "CREATE TABLE " + std::string(ine ? "IF NOT EXISTS " : "") + QuoteId(tname) + " (\n";
    bool first = true;
    for (auto &c : cs) {
        if (c.name.empty()) continue;
        if (!first) o += ",\n";
        first = false;
        o += "  " + QuoteId(c.name);
        if (!c.type.empty()) o += " " + c.type;
        bool single = c.pk && npk == 1;
        if (single) { o += " PRIMARY KEY"; if (c.ai && Lower(c.type) == "integer") o += " AUTOINCREMENT"; }
        if (c.nn) o += " NOT NULL";
        if (c.uq && !single) o += " UNIQUE";
        if (!c.dflt.empty()) o += " DEFAULT " + c.dflt;
        if (!c.fkT.empty()) {
            o += " REFERENCES " + QuoteId(c.fkT);
            if (!c.fkC.empty()) o += "(" + QuoteId(c.fkC) + ")";
            if (!c.fkDel.empty() && c.fkDel != "NO ACTION") o += " ON DELETE " + c.fkDel;
            if (!c.fkUpd.empty() && c.fkUpd != "NO ACTION") o += " ON UPDATE " + c.fkUpd;
        }
    }
    if (npk > 1) {
        o += ",\n  PRIMARY KEY (";
        bool f = true;
        for (auto &c : cs) if (c.pk && !c.name.empty()) { if (!f) o += ", "; f = false; o += QuoteId(c.name); }
        o += ")";
    }
    o += "\n)";
    if (wr) o += " WITHOUT ROWID";
    return o;
}
static std::string GenRebuild(const std::string &orig, const std::vector<ColDef> &cs, bool wr, const std::vector<std::string> &extras) {
    std::string tmp = orig + "__studio_new";
    std::string s = GenCreate(tmp, cs, false, wr) + ";\n", dst, src;
    for (auto &c : cs) {
        if (c.orig.empty() || c.name.empty()) continue;
        if (!dst.empty()) { dst += ", "; src += ", "; }
        dst += QuoteId(c.name);
        src += QuoteId(c.orig);
    }
    if (!dst.empty()) s += "INSERT INTO " + QuoteId(tmp) + " (" + dst + ")\n  SELECT " + src + " FROM " + QuoteId(orig) + ";\n";
    s += "DROP TABLE " + QuoteId(orig) + ";\nALTER TABLE " + QuoteId(tmp) + " RENAME TO " + QuoteId(orig) + ";\n";
    for (auto &e : extras) s += e + ";\n";
    return s;
}
static bool LoadDefs(const std::string &t, DesignState &s, std::string &warn) {
    std::string sql;
    DbQuery("SELECT sql FROM sqlite_master WHERE type='table' AND name=?1", [&](sqlite3_stmt *st) { sql = Col(st, 0); }, {t});
    if (sql.empty()) { Msg(L"Cannot read the table definition."); return false; }
    std::string ls = Lower(sql);
    s.wr = ls.find("without rowid") != std::string::npos;
    int hidden = 0;
    bool compFk = false, compUq = false;
    DbQuery("SELECT name,type,\"notnull\",dflt_value,pk,hidden FROM pragma_table_xinfo(?1)", [&](sqlite3_stmt *st) {
        if (sqlite3_column_int(st, 5) != 0) { ++hidden; return; }
        ColDef c;
        c.orig = c.name = Col(st, 0);
        c.type = Col(st, 1);
        c.nn = sqlite3_column_int(st, 2) != 0;
        c.dflt = Col(st, 3);
        c.pk = sqlite3_column_int(st, 4) > 0;
        s.cols.push_back(c);
    }, {t});
    int npk = 0;
    for (auto &c : s.cols) if (c.pk) ++npk;
    bool ai = ls.find("autoincrement") != std::string::npos;
    for (auto &c : s.cols) if (ai && npk == 1 && c.pk) c.ai = true;
    DbQuery("SELECT seq,\"table\",\"from\",\"to\",on_update,on_delete FROM pragma_foreign_key_list(?1)", [&](sqlite3_stmt *st) {
        if (sqlite3_column_int(st, 0) > 0) { compFk = true; return; }
        std::string from = Col(st, 2);
        for (auto &c : s.cols) if (c.name == from) { c.fkT = Col(st, 1); c.fkC = Col(st, 3); c.fkUpd = Col(st, 4); c.fkDel = Col(st, 5); }
    }, {t});
    std::vector<std::string> uqs;
    DbQuery("SELECT name FROM pragma_index_list(?1) WHERE origin='u' AND \"unique\"=1", [&](sqlite3_stmt *st) { uqs.push_back(Col(st, 0)); }, {t});
    for (auto &u : uqs) {
        std::vector<std::string> ic;
        DbQuery("SELECT name FROM pragma_index_info(?1)", [&](sqlite3_stmt *st) { ic.push_back(Col(st, 0)); }, {u});
        if (ic.size() == 1) { for (auto &c : s.cols) if (c.name == ic[0]) c.uq = true; }
        else compUq = true;
    }
    DbQuery("SELECT sql FROM sqlite_master WHERE tbl_name=?1 AND type IN ('index','trigger') AND sql IS NOT NULL",
            [&](sqlite3_stmt *st) { s.extras.push_back(Col(st, 0)); }, {t});
    std::string why;
    auto add = [&](const char *x) { if (!why.empty()) why += ", "; why += x; };
    if (hidden) add("generated/hidden columns");
    if (compFk) add("multi-column foreign keys");
    if (compUq) add("multi-column UNIQUE");
    if (ls.find("check") != std::string::npos) add("CHECK");
    if (ls.find("collate") != std::string::npos) add("COLLATE");
    if (ls.find("constraint") != std::string::npos) add("named constraints");
    if (ls.find("strict") != std::string::npos) add("STRICT");
    if (!why.empty())
        warn = "This table may use features the visual designer cannot preserve:\n  " + why +
               "\n\nRebuilding it would DROP them (the script is shown in the preview first).\n\nContinue anyway?";
    return true;
}
static std::string DName(DesignState &s) { wchar_t b[512]; GetWindowTextW(s.nameE, b, 512); return TrimS(U(b)); }
static void DBuild(DesignState &s, std::string &script, std::string &body) {
    if (s.orig.empty()) { body = script = GenCreate(s.name, s.cols, s.ine, s.wr) + ";\n"; }
    else {
        body = GenRebuild(s.orig, s.cols, s.wr, s.extras);
        script = "PRAGMA foreign_keys=OFF;\nBEGIN;\n" + body + "COMMIT;\nPRAGMA foreign_keys=ON;\n";
    }
}
static void DPreview(DesignState &s) {
    if (!s.ready) return;
    s.name = s.orig.empty() ? DName(s) : s.orig;
    s.ine = IsDlgButtonChecked(s.dlg, 302) == BST_CHECKED;
    s.wr = IsDlgButtonChecked(s.dlg, 303) == BST_CHECKED;
    std::string script, body;
    DBuild(s, script, body);
    std::string t = s.orig.empty() ? body : "-- SQLite cannot change columns in place: the table is rebuilt (data is copied)\n-- inside a transaction that is rolled back on any error.\n" + script;
    SetWindowTextW(s.prev, W(Crlf(t)).c_str());
}
static void DFill(DesignState &s, int sel) {
    ListView_DeleteAllItems(s.list);
    for (size_t i = 0; i < s.cols.size(); ++i) {
        ColDef &c = s.cols[i];
        LvAddItem(s.list, (int)i, W(c.name));
        auto set = [&](int sub, const std::wstring &t) { ListView_SetItemText(s.list, (int)i, sub, (LPWSTR)t.c_str()); };
        set(1, W(c.type));
        set(2, c.pk ? L"X" : L"");
        set(3, c.ai ? L"X" : L"");
        set(4, c.nn ? L"X" : L"");
        set(5, c.uq ? L"X" : L"");
        set(6, W(c.dflt));
        std::string ref = c.fkT.empty() ? "" : c.fkT + (c.fkC.empty() ? "" : "." + c.fkC) +
                          ((!c.fkDel.empty() && c.fkDel != "NO ACTION") ? "  (DEL " + c.fkDel + ")" : "");
        set(7, W(ref));
    }
    if (sel >= 0 && sel < (int)s.cols.size()) ListView_SetItemState(s.list, sel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    DPreview(s);
}
static int PopupHere(HWND owner, HMENU m) {
    POINT p;
    GetCursorPos(&p);
    int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN, p.x, p.y, 0, owner, 0);
    DestroyMenu(m);
    return c;
}
static void DCell(DesignState &s, int r, int c, bool dbl) {
    if (r < 0 || r >= (int)s.cols.size() || c < 0) return;
    ColDef &d = s.cols[(size_t)r];
    if (c >= 2 && c <= 5) {
        if (dbl) return;
        if (c == 2) { d.pk = !d.pk; if (!d.pk) d.ai = false; }
        else if (c == 3) { d.ai = !d.ai; if (d.ai) { d.pk = true; d.type = "INTEGER"; } }
        else if (c == 4) d.nn = !d.nn;
        else d.uq = !d.uq;
        DFill(s, r);
        return;
    }
    if (!dbl) return;
    if (c == 0) {
        std::wstring v = W(d.name);
        if (InputBox(L"Column name", L"Column name:", v) && !v.empty()) { d.name = U(v); DFill(s, r); }
    } else if (c == 1) {
        HMENU m = CreatePopupMenu();
        for (int i = 0; i < 10; ++i)
            AppendMenuW(m, MF_STRING | (Lower(d.type) == Lower(kTypes[i]) ? MF_CHECKED : 0), i + 1, i == 9 ? L"(no type)" : W(kTypes[i]).c_str());
        AppendMenuW(m, MF_SEPARATOR, 0, 0);
        AppendMenuW(m, MF_STRING, 20, L"Other...");
        int cmd = PopupHere(s.dlg, m);
        if (cmd >= 1 && cmd <= 10) { d.type = kTypes[cmd - 1]; DFill(s, r); }
        else if (cmd == 20) { std::wstring v = W(d.type); if (InputBox(L"Column type", L"Type (e.g. DECIMAL(10,2)):", v)) { d.type = U(v); DFill(s, r); } }
    } else if (c == 6) {
        std::wstring v = W(d.dflt);
        if (InputBox(L"Default value", L"Default (text is quoted automatically; numbers, NULL, CURRENT_TIMESTAMP or (expression) are kept). Empty = none:", v)) {
            d.dflt = NormDefault(U(v));
            DFill(s, r);
        }
    } else if (c == 7) {
        std::vector<std::pair<std::string, std::string>> items;
        std::vector<std::string> tabs;
        DbQuery("SELECT name FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%' ORDER BY name",
                [&](sqlite3_stmt *st) { tabs.push_back(Col(st, 0)); });
        HMENU m = CreatePopupMenu();
        AppendMenuW(m, MF_STRING, 1, L"(no reference)");
        AppendMenuW(m, MF_SEPARATOR, 0, 0);
        for (auto &t : tabs) {
            HMENU sub = CreatePopupMenu();
            items.push_back({t, ""});
            AppendMenuW(sub, MF_STRING, (UINT_PTR)(100 + items.size() - 1), L"(primary key)");
            std::vector<std::string> cc;
            DbQuery("SELECT name FROM pragma_table_info(?1)", [&](sqlite3_stmt *st) { cc.push_back(Col(st, 0)); }, {t});
            for (auto &x : cc) { items.push_back({t, x}); AppendMenuW(sub, MF_STRING, (UINT_PTR)(100 + items.size() - 1), W(x).c_str()); }
            AppendMenuW(m, MF_POPUP, (UINT_PTR)sub, W(t).c_str());
        }
        int cmd = PopupHere(s.dlg, m);
        if (cmd == 1) { d.fkT.clear(); d.fkC.clear(); d.fkDel.clear(); d.fkUpd.clear(); DFill(s, r); }
        else if (cmd >= 100 && (size_t)(cmd - 100) < items.size()) { d.fkT = items[(size_t)cmd - 100].first; d.fkC = items[(size_t)cmd - 100].second; DFill(s, r); }
    }
}
static void ExecRebuild(const std::string &orig, const std::string &body) {
    ShowPanel();
    ClearGrid(); ClearMsg();
    bool autoc = sqlite3_get_autocommit(g_db) != 0;
    if (autoc) { g_internal = true; sqlite3_exec(g_db, "PRAGMA foreign_keys=OFF", 0, 0, 0); g_internal = false; }
    sqlite3_exec(g_db, "SAVEPOINT studio_redesign", 0, 0, 0);
    char *err = nullptr;
    int rc = sqlite3_exec(g_db, body.c_str(), 0, 0, &err);
    std::wstring e = err ? W(err) : L"";
    sqlite3_free(err);
    if (rc != SQLITE_OK) sqlite3_exec(g_db, "ROLLBACK TO studio_redesign", 0, 0, 0);
    sqlite3_exec(g_db, "RELEASE studio_redesign", 0, 0, 0);
    if (autoc) { g_internal = true; sqlite3_exec(g_db, "PRAGMA foreign_keys=ON", 0, 0, 0); g_internal = false; }
    RefreshSchema();
    if (rc == SQLITE_OK) { Browse(orig); Msg(L"[DDL] Table " + W(orig) + L" was redesigned (data preserved)."); }
    else Msg(L"[DDL] Redesign FAILED, nothing was changed: " + e);
    UpdateStatus();
}
static void DesignTable(const std::string &tname) {
    if (!g_db) { ShowPanel(); ClearMsg(); Msg(L"Open a database first."); return; }
    if (g_ro) { ShowPanel(); ClearMsg(); Msg(L"The database is read-only."); return; }
    DesignState s;
    s.orig = tname;
    if (tname.empty()) {
        ColDef a, b;
        a.name = "id"; a.type = "INTEGER"; a.pk = true; a.ai = true;
        b.name = "name"; b.type = "TEXT";
        s.cols = {a, b};
    } else {
        std::string warn;
        if (!LoadDefs(tname, s, warn)) return;
        if (!warn.empty() && MessageBoxW(g_npp._nppHandle, W(warn).c_str(), L"Design table", MB_YESNO | MB_ICONWARNING) != IDYES) return;
    }
    DlgBase base;
    base.fn = [&](HWND h, UINT m, WPARAM w, LPARAM l, LRESULT &r) -> bool {
        r = 0;
        switch (m) {
        case WM_CREATE: {
            s.dlg = h;
            MkC(h, L"STATIC", L"Table name:", 0, 0, 0, 12, 14, 80, 18);
            s.nameE = MkC(h, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL | (s.orig.empty() ? 0 : ES_READONLY), WS_EX_CLIENTEDGE, 301, 95, 10, 260, 24);
            MkC(h, L"BUTTON", L"IF NOT EXISTS", WS_TABSTOP | BS_AUTOCHECKBOX, 0, 302, 380, 11, 130, 22);
            MkC(h, L"BUTTON", L"WITHOUT ROWID", WS_TABSTOP | BS_AUTOCHECKBOX, 0, 303, 520, 11, 140, 22);
            s.list = MkC(h, WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, WS_EX_CLIENTEDGE, 310, 10, 42, 820, 240);
            ListView_SetExtendedListViewStyle(s.list, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
            const wchar_t *hn[] = {L"Name", L"Type", L"PK", L"AI", L"NN", L"UQ", L"Default", L"References"};
            int hw[] = {170, 110, 40, 40, 40, 40, 170, 200};
            for (int i = 0; i < 8; ++i) LvAddCol(s.list, i, hn[i], hw[i]);
            MkC(h, L"BUTTON", L"Add column", WS_TABSTOP, 0, 320, 10, 290, 90, 26);
            MkC(h, L"BUTTON", L"Delete", WS_TABSTOP, 0, 321, 105, 290, 80, 26);
            MkC(h, L"BUTTON", L"Move up", WS_TABSTOP, 0, 322, 190, 290, 80, 26);
            MkC(h, L"BUTTON", L"Move down", WS_TABSTOP, 0, 323, 275, 290, 90, 26);
            MkC(h, L"STATIC", L"Click X-cells to toggle | double-click to edit | drag rows to reorder | right-click for more", 0, 0, 0, 380, 296, 455, 18);
            MkC(h, L"STATIC", L"SQL preview:", 0, 0, 0, 10, 320, 200, 16);
            s.prev = MkC(h, L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL | WS_VSCROLL | WS_HSCROLL, WS_EX_CLIENTEDGE, 330, 10, 338, 820, 190, g_mono);
            MkC(h, L"BUTTON", L"Copy SQL to editor", WS_TABSTOP, 0, 331, 10, 540, 150, 28);
            MkC(h, L"BUTTON", s.orig.empty() ? L"Create table" : L"Apply changes", WS_TABSTOP, 0, 340, 590, 540, 130, 28);
            MkC(h, L"BUTTON", L"Cancel", WS_TABSTOP, 0, IDCANCEL, 730, 540, 100, 28);
            CheckDlgButton(h, 302, s.orig.empty() ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(h, 303, s.wr ? BST_CHECKED : BST_UNCHECKED);
            if (!s.orig.empty()) { EnableWindow(GetDlgItem(h, 302), FALSE); EnableWindow(GetDlgItem(h, 303), FALSE); }
            SetWindowTextW(s.nameE, W(s.orig.empty() ? "new_table" : s.orig).c_str());
            s.ready = true;
            DFill(s, 0);
            return true;
        }
        case WM_COMMAND: {
            int id = LOWORD(w), code = HIWORD(w);
            int sel = ListView_GetNextItem(s.list, -1, LVNI_SELECTED);
            if (id == 301 && code == EN_CHANGE) { DPreview(s); return true; }
            if ((id == 302 || id == 303) && code == BN_CLICKED) { DPreview(s); return true; }
            if (code != BN_CLICKED) return false;
            if (id == 320) {
                ColDef c;
                c.name = "column" + std::to_string(s.cols.size() + 1);
                c.type = "TEXT";
                s.cols.push_back(c);
                DFill(s, (int)s.cols.size() - 1);
                DCell(s, (int)s.cols.size() - 1, 0, true);
            } else if (id == 321 && sel >= 0) { s.cols.erase(s.cols.begin() + sel); DFill(s, std::min(sel, (int)s.cols.size() - 1)); }
            else if (id == 322 && sel > 0) { std::swap(s.cols[(size_t)sel], s.cols[(size_t)sel - 1]); DFill(s, sel - 1); }
            else if (id == 323 && sel >= 0 && sel + 1 < (int)s.cols.size()) { std::swap(s.cols[(size_t)sel], s.cols[(size_t)sel + 1]); DFill(s, sel + 1); }
            else if (id == 331 || id == 340) {
                DPreview(s);
                if (s.name.empty()) { MessageBoxW(h, L"Enter a table name.", L"Table designer", MB_ICONINFORMATION); return true; }
                std::set<std::string> seen;
                int n = 0;
                for (auto &c : s.cols) {
                    if (c.name.empty()) continue;
                    ++n;
                    if (!seen.insert(Lower(c.name)).second) { MessageBoxW(h, (L"Duplicate column name: " + W(c.name)).c_str(), L"Table designer", MB_ICONWARNING); return true; }
                }
                if (!n) { MessageBoxW(h, L"Add at least one column.", L"Table designer", MB_ICONINFORMATION); return true; }
                std::string script, body;
                DBuild(s, script, body);
                s.script = script; s.body = body;
                s.mode = id == 340 ? 1 : 2;
                DestroyWindow(h);
            } else if (id == IDCANCEL) DestroyWindow(h);
            else return false;
            return true;
        }
        case WM_NOTIFY: {
            NMHDR *nh = (NMHDR *)l;
            if (nh->idFrom != 310) return false;
            if (nh->code == (UINT)LVN_BEGINDRAG) {
                s.dragIdx = ((NMLISTVIEW *)l)->iItem;
                SetCapture(h);
                return true;
            }
            if (nh->code == (UINT)NM_CLICK || nh->code == (UINT)NM_DBLCLK || nh->code == (UINT)NM_RCLICK) {
                NMITEMACTIVATE *a = (NMITEMACTIVATE *)l;
                LVHITTESTINFO hi{};
                hi.pt = a->ptAction;
                ListView_SubItemHitTest(s.list, &hi);
                if (nh->code != (UINT)NM_RCLICK) { DCell(s, hi.iItem, hi.iSubItem, nh->code == (UINT)NM_DBLCLK); return true; }
                int row = hi.iItem;
                HMENU mn = CreatePopupMenu();
                bool has = row >= 0 && row < (int)s.cols.size();
                AppendMenuW(mn, MF_STRING, 1, L"Add column");
                AppendMenuW(mn, MF_STRING | (has ? 0 : MF_GRAYED), 2, L"Duplicate column");
                AppendMenuW(mn, MF_STRING | (has ? 0 : MF_GRAYED), 3, L"Delete column");
                AppendMenuW(mn, MF_SEPARATOR, 0, 0);
                AppendMenuW(mn, MF_STRING | (has ? 0 : MF_GRAYED), 4, L"Move up");
                AppendMenuW(mn, MF_STRING | (has ? 0 : MF_GRAYED), 5, L"Move down");
                AppendMenuW(mn, MF_SEPARATOR, 0, 0);
                bool fk = has && !s.cols[(size_t)row].fkT.empty();
                const wchar_t *acts[] = {L"ON DELETE NO ACTION", L"ON DELETE CASCADE", L"ON DELETE SET NULL", L"ON DELETE RESTRICT"};
                for (int i = 0; i < 4; ++i) AppendMenuW(mn, MF_STRING | (fk ? 0 : MF_GRAYED), 10 + i, acts[i]);
                int cmd = PopupHere(h, mn);
                if (cmd == 1) SendMessage(h, WM_COMMAND, MAKEWPARAM(320, BN_CLICKED), 0);
                else if (cmd == 2 && has) { ColDef c = s.cols[(size_t)row]; c.orig.clear(); c.name += "_copy"; c.pk = c.ai = false; s.cols.insert(s.cols.begin() + row + 1, c); DFill(s, row + 1); }
                else if (cmd == 3 && has) { s.cols.erase(s.cols.begin() + row); DFill(s, std::min(row, (int)s.cols.size() - 1)); }
                else if (cmd == 4 && row > 0) { std::swap(s.cols[(size_t)row], s.cols[(size_t)row - 1]); DFill(s, row - 1); }
                else if (cmd == 5 && has && row + 1 < (int)s.cols.size()) { std::swap(s.cols[(size_t)row], s.cols[(size_t)row + 1]); DFill(s, row + 1); }
                else if (cmd >= 10 && cmd <= 13 && fk) {
                    const char *v[] = {"NO ACTION", "CASCADE", "SET NULL", "RESTRICT"};
                    s.cols[(size_t)row].fkDel = v[cmd - 10];
                    DFill(s, row);
                }
                return true;
            }
            return false;
        }
        case WM_SETCURSOR:
            if (s.dragIdx >= 0) { SetCursor(LoadCursor(0, IDC_SIZENS)); r = TRUE; return true; }
            return false;
        case WM_MOUSEMOVE:
            if (s.dragIdx >= 0) {
                POINT p;
                GetCursorPos(&p);
                ScreenToClient(s.list, &p);
                LVHITTESTINFO hi{};
                hi.pt = p;
                int idx = ListView_HitTest(s.list, &hi);
                if (idx >= 0) ListView_SetItemState(s.list, idx, LVIS_SELECTED, LVIS_SELECTED);
                return true;
            }
            return false;
        case WM_LBUTTONUP:
            if (s.dragIdx >= 0) {
                ReleaseCapture();
                POINT p;
                GetCursorPos(&p);
                ScreenToClient(s.list, &p);
                LVHITTESTINFO hi{};
                hi.pt = p;
                int to = ListView_HitTest(s.list, &hi), from = s.dragIdx;
                s.dragIdx = -1;
                if (to >= 0 && to != from && from < (int)s.cols.size()) {
                    ColDef c = s.cols[(size_t)from];
                    s.cols.erase(s.cols.begin() + from);
                    s.cols.insert(s.cols.begin() + std::min(to, (int)s.cols.size()), c);
                    DFill(s, to);
                } else DFill(s, from);
                return true;
            }
            return false;
        case WM_CLOSE: DestroyWindow(h); return true;
        }
        return false;
    };
    NewDlg(tname.empty() ? L"Design new table" : (L"Design table - " + W(tname)).c_str(), 860, 625, &base);
    if (s.mode == 2) { InsertAtCaret(s.script); return; }
    if (s.mode != 1) return;
    if (s.orig.empty()) RunSql(s.script);
    else ExecRebuild(s.orig, s.body);
}

// ================================================================ row form (DML)
struct RowCol { std::string name, type; bool pk = false, lock = false; int st = 2; std::wstring val; };   // st: 0 value, 1 NULL, 2 default

static bool RowDialog(const std::wstring &title, std::vector<RowCol> &cs, bool insert) {
    bool ok = false;
    HWND list = 0;
    auto shown = [&](size_t i) -> std::wstring {
        if (cs[i].lock) return L"[BLOB - not editable]";
        return cs[i].st == 1 ? L"NULL" : cs[i].st == 2 ? L"<default>" : cs[i].val;
    };
    auto show = [&](size_t i) { std::wstring t = shown(i); ListView_SetItemText(list, (int)i, 2, (LPWSTR)t.c_str()); };
    auto edit = [&](int i) {
        if (i < 0 || i >= (int)cs.size() || cs[(size_t)i].lock) return;
        RowCol &c = cs[(size_t)i];
        std::wstring v = c.st == 1 ? L"NULL" : c.st == 2 ? L"" : c.val;
        std::wstring lab = L"Value for '" + W(c.name) + L"' (" + W(c.type) + L").  NULL = null" + (insert ? L", empty = default" : L"");
        if (!InputBox(L"Edit value", lab, v)) return;
        if (v == L"NULL") c.st = 1;
        else if (insert && v.empty()) c.st = 2;
        else { c.st = 0; c.val = v; }
        show((size_t)i);
    };
    DlgBase base;
    base.fn = [&](HWND h, UINT m, WPARAM w, LPARAM l, LRESULT &r) -> bool {
        r = 0;
        switch (m) {
        case WM_CREATE: {
            MkC(h, L"STATIC", insert ? L"Double-click a value to edit it.  <default> lets SQLite fill the column; type NULL for NULL."
                                     : L"Double-click a value to edit it.  Type NULL for NULL.", 0, 0, 0, 10, 10, 584, 30);
            list = MkC(h, WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, WS_EX_CLIENTEDGE, 310, 10, 44, 584, 350);
            ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
            LvAddCol(list, 0, L"Column", 170); LvAddCol(list, 1, L"Type", 110); LvAddCol(list, 2, L"Value", 280);
            for (size_t i = 0; i < cs.size(); ++i) {
                LvAddItem(list, (int)i, W(cs[i].name) + (cs[i].pk ? L"  (PK)" : L""));
                ListView_SetItemText(list, (int)i, 1, (LPWSTR)W(cs[i].type).c_str());
                show(i);
            }
            MkC(h, L"BUTTON", insert ? L"Insert" : L"Save", WS_TABSTOP | BS_DEFPUSHBUTTON, 0, IDOK, 414, 372, 85, 28);
            MkC(h, L"BUTTON", L"Cancel", WS_TABSTOP, 0, IDCANCEL, 509, 372, 85, 28);
            return true;
        }
        case WM_COMMAND:
            if (LOWORD(w) == IDOK) { ok = true; DestroyWindow(h); return true; }
            if (LOWORD(w) == IDCANCEL) { DestroyWindow(h); return true; }
            return false;
        case WM_NOTIFY: {
            NMHDR *nh = (NMHDR *)l;
            if (nh->idFrom != 310) return false;
            if (nh->code == (UINT)NM_DBLCLK) {
                NMITEMACTIVATE *a = (NMITEMACTIVATE *)l;
                LVHITTESTINFO hi{};
                hi.pt = a->ptAction;
                ListView_SubItemHitTest(list, &hi);
                edit(hi.iItem);
                return true;
            }
            if (nh->code == (UINT)NM_RCLICK) {
                NMITEMACTIVATE *a = (NMITEMACTIVATE *)l;
                LVHITTESTINFO hi{};
                hi.pt = a->ptAction;
                ListView_SubItemHitTest(list, &hi);
                int i = hi.iItem;
                if (i < 0 || cs[(size_t)i].lock) return true;
                HMENU mn = CreatePopupMenu();
                AppendMenuW(mn, MF_STRING, 1, L"Edit value...");
                AppendMenuW(mn, MF_STRING, 2, L"Set NULL");
                AppendMenuW(mn, MF_STRING | (insert ? 0 : MF_GRAYED), 3, L"Use column default");
                AppendMenuW(mn, MF_STRING, 4, L"Set empty text");
                int cmd = PopupHere(h, mn);
                RowCol &c = cs[(size_t)i];
                if (cmd == 1) edit(i);
                else if (cmd == 2) { c.st = 1; show((size_t)i); }
                else if (cmd == 3) { c.st = 2; show((size_t)i); }
                else if (cmd == 4) { c.st = 0; c.val.clear(); show((size_t)i); }
                return true;
            }
            return false;
        }
        case WM_CLOSE: DestroyWindow(h); return true;
        }
        return false;
    };
    NewDlg(title.c_str(), 620, 470, &base);
    return ok;
}
static bool TableInfo(const std::string &t, std::vector<RowCol> &cs) {
    DbQuery("SELECT name,type,pk FROM pragma_table_info(?1)", [&](sqlite3_stmt *st) {
        RowCol c;
        c.name = Col(st, 0); c.type = Col(st, 1); c.pk = sqlite3_column_int(st, 2) > 0;
        cs.push_back(c);
    }, {t});
    return !cs.empty();
}
static bool LoadRow(const std::string &t, long long rid, std::vector<RowCol> &cs) {
    if (!TableInfo(t, cs)) return false;
    std::string sel;
    for (size_t i = 0; i < cs.size(); ++i) sel += (i ? "," : "") + QuoteId(cs[i].name);
    bool found = false;
    DbQuery("SELECT " + sel + " FROM " + QuoteId(t) + " WHERE rowid=?1", [&](sqlite3_stmt *st) {
        found = true;
        for (size_t i = 0; i < cs.size(); ++i) {
            int ty = sqlite3_column_type(st, (int)i);
            if (ty == SQLITE_NULL) cs[i].st = 1;
            else if (ty == SQLITE_BLOB) { cs[i].lock = true; cs[i].st = 2; }
            else { cs[i].st = 0; cs[i].val = W(Col(st, (int)i)); }
        }
    }, {std::to_string(rid)});
    return found;
}
static void BindRc(sqlite3_stmt *st, int idx, const RowCol &c) {
    if (c.st == 1) sqlite3_bind_null(st, idx);
    else { std::string u = U(c.val); sqlite3_bind_text(st, idx, u.c_str(), (int)u.size(), SQLITE_TRANSIENT); }
}
static void DoInsert(const std::string &t, const std::vector<RowCol> &cs) {
    std::string cols, ph;
    std::vector<const RowCol *> use;
    for (auto &c : cs) if (c.st != 2 && !c.lock) { cols += (use.empty() ? "" : ", ") + QuoteId(c.name); ph += use.empty() ? "?" : ",?"; use.push_back(&c); }
    std::string sql = use.empty() ? "INSERT INTO " + QuoteId(t) + " DEFAULT VALUES"
                                  : "INSERT INTO " + QuoteId(t) + " (" + cols + ") VALUES (" + ph + ")";
    sqlite3_stmt *st = nullptr;
    std::wstring err;
    long long rid = 0;
    if (sqlite3_prepare_v2(g_db, sql.c_str(), -1, &st, 0) != SQLITE_OK) err = W(sqlite3_errmsg(g_db));
    else {
        for (size_t i = 0; i < use.size(); ++i) BindRc(st, (int)i + 1, *use[i]);
        if (sqlite3_step(st) != SQLITE_DONE) err = W(sqlite3_errmsg(g_db)); else rid = sqlite3_last_insert_rowid(g_db);
    }
    if (st) sqlite3_finalize(st);
    Browse(t);
    Msg(err.empty() ? L"[DML] Row inserted (rowid " + std::to_wstring(rid) + L")." : L"[DML] INSERT failed: " + err);
    UpdateStatus();
}
static void DoUpdate(const std::string &t, const std::vector<RowCol> &cs, long long rid) {
    std::string set;
    std::vector<const RowCol *> use;
    for (auto &c : cs) if (!c.lock) { set += (use.empty() ? "" : ", ") + QuoteId(c.name) + "=?"; use.push_back(&c); }
    if (use.empty()) return;
    std::string sql = "UPDATE " + QuoteId(t) + " SET " + set + " WHERE rowid=?";
    sqlite3_stmt *st = nullptr;
    std::wstring err;
    if (sqlite3_prepare_v2(g_db, sql.c_str(), -1, &st, 0) != SQLITE_OK) err = W(sqlite3_errmsg(g_db));
    else {
        for (size_t i = 0; i < use.size(); ++i) BindRc(st, (int)i + 1, *use[i]);
        sqlite3_bind_int64(st, (int)use.size() + 1, rid);
        if (sqlite3_step(st) != SQLITE_DONE) err = W(sqlite3_errmsg(g_db));
    }
    if (st) sqlite3_finalize(st);
    Browse(t);
    Msg(err.empty() ? L"[DML] Row updated." : L"[DML] UPDATE failed: " + err);
    UpdateStatus();
}
static bool WritableCheck() {
    if (!g_db) { ShowPanel(); ClearMsg(); Msg(L"Open a database first."); return false; }
    if (g_ro) { ShowPanel(); ClearMsg(); Msg(L"The database is read-only."); return false; }
    return true;
}
static void AddRowGui(const std::string &t) {
    if (!WritableCheck()) return;
    ShowPanel();
    std::vector<RowCol> cs;
    if (!TableInfo(t, cs)) return;
    if (RowDialog(L"Insert row into " + W(t), cs, true)) DoInsert(t, cs);
}
static long long RowIdOf(int r) { return (r >= 0 && r < (int)g_rows.size()) ? _wcstoi64(g_rows[(size_t)r].back().c_str(), 0, 10) : 0; }
static void EditRowGui(int r) {
    if (!g_browse.active || !g_browse.editable || r < 0 || r >= (int)g_rows.size()) return;
    long long rid = RowIdOf(r);
    std::string t = g_browse.table;
    std::vector<RowCol> cs;
    if (!LoadRow(t, rid, cs)) { Msg(L"Row no longer exists."); return; }
    if (RowDialog(L"Edit row " + std::to_wstring(rid) + L" of " + W(t), cs, false)) DoUpdate(t, cs, rid);
}
static void DuplicateRowGui(int r) {
    if (!g_browse.active || !g_browse.editable || r < 0 || r >= (int)g_rows.size()) return;
    std::string t = g_browse.table;
    std::vector<RowCol> cs;
    if (!LoadRow(t, RowIdOf(r), cs)) return;
    int npk = 0;
    for (auto &c : cs) if (c.pk) ++npk;
    for (auto &c : cs) if (c.pk && npk == 1 && Lower(c.type) == "integer") c.st = 2;     // let SQLite assign a new id
    if (RowDialog(L"Duplicate row into " + W(t), cs, true)) DoInsert(t, cs);
}
static void SetCellNull(int r, int c) {
    if (!g_browse.active || !g_browse.editable || r < 0 || r >= (int)g_rows.size() || c < 0 || c >= (int)g_hdr.size()) return;
    std::string t = g_browse.table, sql = "UPDATE " + QuoteId(t) + " SET " + QuoteId(U(g_hdr[(size_t)c])) + "=NULL WHERE rowid=?1";
    sqlite3_stmt *st = nullptr;
    std::wstring err;
    if (sqlite3_prepare_v2(g_db, sql.c_str(), -1, &st, 0) != SQLITE_OK) err = W(sqlite3_errmsg(g_db));
    else { sqlite3_bind_int64(st, 1, RowIdOf(r)); if (sqlite3_step(st) != SQLITE_DONE) err = W(sqlite3_errmsg(g_db)); }
    if (st) sqlite3_finalize(st);
    Browse(t);
    Msg(err.empty() ? L"[DML] Cell set to NULL." : L"[DML] ERROR: " + err);
}
static void CopyAsInsert() {
    if (!g_browse.active) return;
    std::string out;
    int i = -1;
    while ((i = ListView_GetNextItem(g_hList, i, LVNI_SELECTED)) >= 0 && i < (int)g_rows.size()) {
        std::string t = g_browse.table;
        DbQuery("SELECT * FROM " + QuoteId(t) + " WHERE rowid=?1", [&](sqlite3_stmt *st) {
            std::string o = "INSERT INTO " + QuoteId(t) + " VALUES(";
            int nc = sqlite3_column_count(st);
            for (int k = 0; k < nc; ++k) { if (k) o += ", "; SqlLit(st, k, o); }
            out += o + ");\r\n";
        }, {std::to_string(RowIdOf(i))});
    }
    if (!out.empty()) { SetClip(W(out)); Msg(L"INSERT statement(s) copied to the clipboard."); }
}
static void AddRowCurrent() {
    if (g_browse.active) { AddRowGui(g_browse.table); return; }
    HTREEITEM it = TreeView_GetSelection(g_hTree);
    Node *n = it ? NodeOf(it) : nullptr;
    if (n && n->kind == 1) { AddRowGui(n->name); return; }
    ShowPanel(); ClearMsg();
    Msg(L"Select a table in the tree (or browse one) first.");
}

// ============================================================ context menus
static void OnTreeContext(int x, int y) {
    POINT pt = {x, y};
    if (x == -1) GetCursorPos(&pt);
    POINT c = pt;
    ScreenToClient(g_hTree, &c);
    TVHITTESTINFO h{};
    h.pt = c;
    HTREEITEM it = TreeView_HitTest(g_hTree, &h);
    if (!it && x == -1) it = TreeView_GetSelection(g_hTree);
    if (it) TreeView_SelectItem(g_hTree, it);
    Node *n = it ? NodeOf(it) : nullptr;
    int kind = n ? n->kind : -1;
    std::string name = n ? n->name : "", table;
    if (kind == 5) {
        HTREEITEM par = TreeView_GetParent(g_hTree, it);
        Node *pn = par ? NodeOf(par) : nullptr;
        if (pn) table = pn->name;
    }
    HMENU m = CreatePopupMenu();
    auto add = [&](int id, const wchar_t *t) { AppendMenuW(m, MF_STRING, id, t); };
    auto sep = [&]() { if (GetMenuItemCount(m) > 0) AppendMenuW(m, MF_SEPARATOR, 0, 0); };
    if (kind == 1 || kind == 2) {
        add(1, L"Browse / edit data");
        if (kind == 1) add(20, L"Add row...");
        if (kind == 1) add(21, L"Design table (columns)...");
        sep();
        add(2, L"SELECT top 100 rows");
        add(3, L"Count rows");
        add(4, L"Table info (columns)");
        sep();
        add(5, L"Show CREATE statement (new tab)");
        add(6, L"Insert name into editor");
        if (kind == 1) add(7, L"Generate INSERT template");
    }
    if (kind == 1) {
        sep();
        add(14, L"Import CSV into this table ...");
        add(16, L"Export table to CSV ...");
        sep();
        add(10, L"Rename table ...");
        add(11, L"Quick add column ...");
        add(12, L"Create index ...");
        add(22, L"Copy table (data only) ...");
        add(13, L"Empty table (DELETE all rows) ...");
    }
    if (kind == 3 || kind == 4) { add(5, L"Show CREATE statement (new tab)"); add(6, L"Insert name into editor"); }
    if (kind >= 1 && kind <= 4) add(15, L"Drop ...");
    if (kind == 5) { add(6, L"Insert column name"); add(25, L"Rename column ..."); add(26, L"Drop column ..."); }
    if (kind == 0 && name == "table") { add(23, L"New table (designer) ..."); add(14, L"Import CSV as new table ..."); }
    if (kind == 0 && name == "view") add(24, L"New view (template in editor)");
    if (kind == -1) add(23, L"New table (designer) ...");
    sep();
    add(8, L"Refresh schema");
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hPanel, 0);
    DestroyMenu(m);
    static const char *kinds[] = {"", "TABLE", "VIEW", "INDEX", "TRIGGER"};
    std::string q = QuoteId(name);
    switch (cmd) {
    case 1: g_where.clear(); Browse(name); break;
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
    case 14: cmdImport(kind == 1 ? name : ""); break;
    case 15:
        if (MessageBoxW(g_npp._nppHandle, (L"Really drop " + W(name) + L" ? This cannot be undone.").c_str(), L"SQLite Editor", MB_YESNO | MB_ICONWARNING) == IDYES)
            RunSql(std::string("DROP ") + kinds[kind] + " " + q + ";");
        break;
    case 16: g_lastSelect = "SELECT * FROM " + q; cmdExport(); break;
    case 20: AddRowGui(name); break;
    case 21: DesignTable(name); break;
    case 22: { std::wstring v = W(name + "_copy"); if (InputBox(L"Copy table", L"New table name (structure is not copied, only columns and data):", v) && !v.empty()) RunSql("CREATE TABLE " + QuoteId(U(v)) + " AS SELECT * FROM " + q + ";"); break; }
    case 23: DesignTable(""); break;
    case 24: InsertAtCaret("CREATE VIEW view_name AS\nSELECT * FROM table_name;\n"); break;
    case 25: { std::wstring v = W(name); if (InputBox(L"Rename column", L"New column name:", v) && !v.empty()) RunSql("ALTER TABLE " + QuoteId(table) + " RENAME COLUMN " + q + " TO " + QuoteId(U(v)) + ";"); break; }
    case 26:
        if (MessageBoxW(g_npp._nppHandle, (L"Drop column " + W(name) + L" from " + W(table) + L" ?").c_str(), L"SQLite Editor", MB_YESNO | MB_ICONWARNING) == IDYES)
            RunSql("ALTER TABLE " + QuoteId(table) + " DROP COLUMN " + q + ";");
        break;
    }
}
static void OnListContext(int x, int y) {
    POINT pt = {x, y};
    if (x == -1) GetCursorPos(&pt);
    POINT c = pt;
    ScreenToClient(g_hList, &c);
    LVHITTESTINFO h{};
    h.pt = c;
    ListView_SubItemHitTest(g_hList, &h);
    bool hit = h.iItem >= 0 && h.iItem < (int)g_rows.size() && h.iSubItem >= 0 && h.iSubItem < (int)g_hdr.size();
    int row = hit ? h.iItem : ListView_GetNextItem(g_hList, -1, LVNI_SELECTED);
    bool ed = g_browse.active && g_browse.editable;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1, L"Copy cell");
    AppendMenuW(m, MF_STRING, 2, L"Copy selected rows");
    AppendMenuW(m, MF_STRING, 3, L"Copy all (with header)");
    AppendMenuW(m, MF_STRING, 4, L"Export full result to CSV ...");
    if (g_browse.active) {
        AppendMenuW(m, MF_SEPARATOR, 0, 0);
        AppendMenuW(m, MF_STRING, 12, L"Filter rows (WHERE) ...");
        if (!g_where.empty()) AppendMenuW(m, MF_STRING, 13, L"Clear filter");
        AppendMenuW(m, MF_STRING, 14, L"Reload");
    }
    if (ed) {
        AppendMenuW(m, MF_SEPARATOR, 0, 0);
        AppendMenuW(m, MF_STRING, 5, L"Insert row ...");
        AppendMenuW(m, MF_STRING | (row >= 0 ? 0 : MF_GRAYED), 6, L"Edit row (form) ...");
        AppendMenuW(m, MF_STRING | (row >= 0 ? 0 : MF_GRAYED), 7, L"Duplicate row ...");
        AppendMenuW(m, MF_STRING | (hit ? 0 : MF_GRAYED), 8, L"Edit cell ...");
        AppendMenuW(m, MF_STRING | (hit ? 0 : MF_GRAYED), 9, L"Set cell to NULL");
        AppendMenuW(m, MF_STRING, 10, L"Delete selected row(s) ...");
        AppendMenuW(m, MF_STRING, 11, L"Copy selected rows as INSERT statements");
    }
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hPanel, 0);
    DestroyMenu(m);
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
    else if (cmd == 5) AddRowGui(g_browse.table);
    else if (cmd == 6) EditRowGui(row);
    else if (cmd == 7) DuplicateRowGui(row);
    else if (cmd == 8 && hit) EditCell(h.iItem, h.iSubItem);
    else if (cmd == 9 && hit) SetCellNull(h.iItem, h.iSubItem);
    else if (cmd == 10) DeleteRows();
    else if (cmd == 11) CopyAsInsert();
    else if (cmd == 12) {
        std::wstring v;
        if (InputBox(L"Filter rows", L"WHERE condition, e.g.  price > 10 AND name LIKE 'A%':", v) && !v.empty()) {
            std::string t = g_browse.table;
            g_where = " WHERE " + U(v);
            Browse(t);
            if (!g_browse.active) { g_where.clear(); Browse(t); Msg(L"Invalid filter - showing all rows."); }
        }
    } else if (cmd == 13 || cmd == 14) {
        std::string t = g_browse.table;
        if (cmd == 13) g_where.clear();
        Browse(t);
    }
}

// ================================================= drag and drop (tree -> editor, files -> panel)
static bool g_dragging = false;
static int g_dragKind = 0;
static std::string g_dragName;
static bool IsSciWnd(HWND w) { return w && (w == g_npp._scintillaMainHandle || w == g_npp._scintillaSecondHandle); }

static void HandleDroppedFile(const std::wstring &p) {
    size_t dot = p.find_last_of(L'.');
    std::wstring ext = dot == std::wstring::npos ? L"" : p.substr(dot);
    for (auto &ch : ext) ch = (wchar_t)towlower(ch);
    if (ext == L".db" || ext == L".sqlite" || ext == L".sqlite3" || ext == L".db3" || ext == L".s3db") { ShowPanel(); OpenDb(p, false); }
    else if (ext == L".csv" || ext == L".tsv" || ext == L".txt") {
        if (!g_db) { ShowPanel(); ClearMsg(); Msg(L"Open a database first, then drop the CSV file."); return; }
        g_importPath = p;
        cmdImport("");
        g_importPath.clear();
    } else if (ext == L".sql") {
        if (!g_db) { ShowPanel(); ClearMsg(); Msg(L"Open a database first, then drop the SQL file."); return; }
        if (MessageBoxW(g_npp._nppHandle, (L"Run this SQL script on the open database?\n\n" + p).c_str(), L"SQLite Editor", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
        FILE *f = _wfopen(p.c_str(), L"rb");
        if (!f) return;
        std::string d;
        char buf[65536];
        size_t k;
        while ((k = fread(buf, 1, sizeof(buf), f)) > 0) d.append(buf, k);
        fclose(f);
        if (d.compare(0, 3, "\xEF\xBB\xBF") == 0) d.erase(0, 3);
        RunSql(d);
    }
}
static bool GuiPanelMsg(HWND h, UINT m, WPARAM w, LPARAM l, LRESULT &r) {
    r = 0;
    switch (m) {
    case WM_CREATE: DragAcceptFiles(h, TRUE); return false;
    case WM_NOTIFY: {
        NMHDR *nh = (NMHDR *)l;
        if (nh->hwndFrom == g_hTree && nh->code == (UINT)TVN_BEGINDRAG) {
            NMTREEVIEW *nt = (NMTREEVIEW *)l;
            Node *n = NodeOf(nt->itemNew.hItem);
            if (!n || n->kind < 1) return false;
            g_dragKind = n->kind;
            g_dragName = n->name;
            g_dragging = true;
            SetCapture(h);
            SetWindowTextW(g_hStatus, (L"Dragging '" + W(n->name) + L"' - drop it onto the editor (hold Ctrl for a SELECT statement)").c_str());
            return true;
        }
        return false;
    }
    case WM_SETCURSOR:
        if (g_dragging) {
            POINT p;
            GetCursorPos(&p);
            SetCursor(LoadCursor(0, IsSciWnd(WindowFromPoint(p)) ? IDC_HAND : IDC_NO));
            r = TRUE;
            return true;
        }
        return false;
    case WM_RBUTTONDOWN:
        if (g_dragging) { g_dragging = false; ReleaseCapture(); UpdateStatus(); return true; }
        return false;
    case WM_LBUTTONUP:
        if (g_dragging) {
            g_dragging = false;
            ReleaseCapture();
            POINT p;
            GetCursorPos(&p);
            HWND t = WindowFromPoint(p);
            if (IsSciWnd(t)) {
                std::string text = IdForSql(g_dragName);
                if ((GetKeyState(VK_CONTROL) & 0x8000) && (g_dragKind == 1 || g_dragKind == 2)) {
                    std::string cols;
                    for (auto &c : g_cols[Lower(g_dragName)]) cols += (cols.empty() ? "" : ", ") + IdForSql(c);
                    text = "SELECT " + (cols.empty() ? std::string("*") : cols) + "\nFROM " + IdForSql(g_dragName) + ";\n";
                }
                POINT cp = p;
                ScreenToClient(t, &cp);
                LRESULT pos = SendMessage(t, SCI_POSITIONFROMPOINTCLOSE, (WPARAM)cp.x, (LPARAM)cp.y);
                if (pos >= 0) SendMessage(t, SCI_GOTOPOS, (WPARAM)pos, 0);
                SendMessage(t, SCI_REPLACESEL, 0, (LPARAM)text.c_str());
                SetFocus(t);
            }
            UpdateStatus();
            return true;
        }
        return false;
    case WM_DROPFILES: {
        HDROP d = (HDROP)w;
        UINT n = DragQueryFileW(d, 0xFFFFFFFF, 0, 0);
        std::vector<std::wstring> files;
        for (UINT i = 0; i < n; ++i) {
            wchar_t buf[MAX_PATH * 2];
            if (DragQueryFileW(d, i, buf, MAX_PATH * 2)) files.push_back(buf);
        }
        DragFinish(d);
        for (auto &f : files) HandleDroppedFile(f);
        return true;
    }
    }
    return false;
}

