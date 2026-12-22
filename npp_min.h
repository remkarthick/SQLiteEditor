// npp_min.h - minimal Notepad++ / Scintilla definitions
#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <stdint.h>
#include <stddef.h>

typedef void (__cdecl *PFUNCPLUGINCMD)();

struct NppData { HWND _nppHandle; HWND _scintillaMainHandle; HWND _scintillaSecondHandle; };
struct ShortcutKey { bool _isCtrl; bool _isAlt; bool _isShift; UCHAR _key; };
struct FuncItem {
    wchar_t _itemName[64];
    PFUNCPLUGINCMD _pFunc;
    int _cmdID;
    bool _init2Check;
    ShortcutKey *_pShKey;
};

struct tTbData {
    HWND hClient;
    const wchar_t *pszName;
    int dlgID;
    UINT uMask;
    HICON hIconTab;
    const wchar_t *pszAddInfo;
    RECT rcFloat;
    int iPrevCont;
    const wchar_t *pszModuleName;
};
#define DWS_DF_CONT_BOTTOM (3u << 28)
#define DMN_FIRST 1050
#define DMN_CLOSE (DMN_FIRST + 1)

#define NPPMSG (WM_USER + 1000)
#define NPPM_GETCURRENTSCINTILLA (NPPMSG + 4)
#define NPPM_GETCURRENTLANGTYPE  (NPPMSG + 5)
#define NPPM_SETCURRENTLANGTYPE  (NPPMSG + 6)
#define NPPM_DMMSHOW             (NPPMSG + 30)
#define NPPM_DMMHIDE             (NPPMSG + 31)
#define NPPM_DMMREGASDCKDLG      (NPPMSG + 33)
#define NPPM_SETMENUITEMCHECK    (NPPMSG + 40)
#define L_SQL 17
#define IDM_FILE_NEW 41001

#define NPPN_FIRST 1000
#define NPPN_SHUTDOWN (NPPN_FIRST + 9)

struct NotifyHeader { void *hwndFrom; uintptr_t idFrom; unsigned int code; };
struct SCNotif { NotifyHeader nmhdr; ptrdiff_t position; int ch; };
#define SCN_CHARADDED 2001

#define SCI_GETLENGTH       2006
#define SCI_GETCURRENTPOS   2008
#define SCI_SETTEXT         2181
#define SCI_GETTEXT         2182
#define SCI_GETSELTEXT      2161
#define SCI_REPLACESEL      2170
#define SCI_SELECTALL       2013
#define SCI_GETCURLINE      2027
#define SCI_AUTOCSHOW       2100
#define SCI_AUTOCACTIVE     2102
#define SCI_AUTOCSETSEPARATOR 2106
#define SCI_AUTOCSETIGNORECASE 2115
#define SCI_AUTOCSETORDER   2660

