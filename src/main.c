/*
 * Skills Manager
 *
 * Lists agent skill folders from %USERPROFILE%\.agents\skills and
 * %USERPROFILE%\.agents\disabled-skills. Toggles and renames are queued in
 * memory and applied on demand. Every applied change is carried out as
 * copy -> modify -> delete so that a complete copy always exists on disk.
 */

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS

#include <windows.h>

#include <commctrl.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <uxtheme.h>
#include <wchar.h>
#include <windowsx.h>
#include <winnls.h>

#define APP_TITLE L"Skills Manager"
#define WINDOW_CLASS L"SkillsManagerMainWindow"

#define IDC_LIST_ENABLED 101
#define IDC_LIST_DISABLED 102
#define IDC_BTN_REFRESH 103
#define IDC_BTN_CANCEL 104
#define IDC_BTN_APPLY 105
#define IDC_RENAME_EDIT 201
#define IDC_CONFLICT_TEXT 202

#define NAME_CAP 256
#define PATH_CAP 1024
#define ITEM_HEIGHT 22
#define DIALOG_TEMPLATE_SIZE 512

#ifndef BP_CHECKBOX
#define BP_CHECKBOX 3
#endif
#ifndef CBS_UNCHECKEDNORMAL
#define CBS_UNCHECKEDNORMAL 1
#endif
#ifndef CBS_CHECKEDNORMAL
#define CBS_CHECKEDNORMAL 5
#endif

#define SIDE_DISABLED 0
#define SIDE_ENABLED 1

typedef struct {
        wchar_t disk_name[NAME_CAP];
        wchar_t name[NAME_CAP];
        int disk_side;
        int ui_side;
} Skill;

typedef struct {
        wchar_t *buf;
        size_t cap;
        const wchar_t *initial;
} RenameDialogState;

typedef struct {
        const wchar_t *message;
} MessageDialogState;

typedef union {
        DWORD align;
        BYTE bytes[DIALOG_TEMPLATE_SIZE];
} DialogTemplateBuffer;

static HINSTANCE g_inst;
static HWND g_hwnd;
static HWND g_lblEnabled;
static HWND g_lblDisabled;
static HWND g_listEnabled;
static HWND g_listDisabled;
static HWND g_btnRefresh;
static HWND g_btnCancel;
static HWND g_btnApply;
static HFONT g_font;
static BOOL g_font_owned;
static HTHEME g_button_theme;
static int g_dpi = 96;
static wchar_t g_dir[2][PATH_CAP];
static Skill *g_items;
static size_t g_count;
static size_t g_cap;

static int S(int value) { return MulDiv(value, g_dpi, 96); }

static BOOL ci_same(const wchar_t *a, const wchar_t *b) {
        return CompareStringOrdinal(a, -1, b, -1, TRUE) == CSTR_EQUAL;
}

static int name_compare(const wchar_t *a, const wchar_t *b) {
        int r = CompareStringOrdinal(a, -1, b, -1, TRUE);
        if (r == CSTR_LESS_THAN) {
                return -1;
        }
        if (r == CSTR_GREATER_THAN) {
                return 1;
        }
        int c = wcscmp(a, b);
        return c < 0 ? -1 : (c > 0 ? 1 : 0);
}

static BOOL path_join(wchar_t *out, size_t cap, const wchar_t *dir, const wchar_t *name) {
        int n = swprintf(out, cap, L"%ls\\%ls", dir, name);
        return n >= 0 && (size_t)n < cap;
}

static BOOL path_exists(const wchar_t *path) {
        return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

static BOOL path_is_dir(const wchar_t *path) {
        DWORD attrs = GetFileAttributesW(path);
        return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

static BOOL path_same(const wchar_t *a, const wchar_t *b) { return ci_same(a, b); }

static void set_font(HWND ctl) {
        if (ctl && g_font) {
                SendMessageW(ctl, WM_SETFONT, (WPARAM)g_font, TRUE);
        }
}

static void show_error(HWND owner, const wchar_t *message) {
        MessageBeep(MB_ICONERROR);
        MessageBoxW(owner, message, APP_TITLE, MB_OK | MB_ICONERROR);
}

/* Builds a DLGTEMPLATE header with no controls, no menu and no class. */
static void build_dialog_template(BYTE *buf, DWORD style, DWORD exstyle, short cx, short cy,
                                  const wchar_t *title) {
        ZeroMemory(buf, DIALOG_TEMPLATE_SIZE);
        DLGTEMPLATE *tpl = (DLGTEMPLATE *)buf;
        tpl->style = style;
        tpl->dwExtendedStyle = exstyle;
        tpl->cdit = 0;
        tpl->x = 0;
        tpl->y = 0;
        tpl->cx = cx;
        tpl->cy = cy;
        size_t i = 0;
        if (title) {
                for (; title[i] && i < 40; i++) {
                        WORD ch = (WORD)title[i];
                        buf[22 + i * 2] = (BYTE)(ch & 0xFF);
                        buf[22 + i * 2 + 1] = (BYTE)((ch >> 8) & 0xFF);
                }
        }
}

static void open_folder(HWND owner, const wchar_t *folder);

static INT_PTR CALLBACK ConflictDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_INITDIALOG: {
                MessageDialogState *st = (MessageDialogState *)lp;
                SetWindowLongPtrW(dlg, DWLP_USER, (LONG_PTR)st);
                RECT rc;
                GetClientRect(dlg, &rc);
                int pad = S(12);
                int gap = S(8);
                int btnH = S(26);
                int openW = S(100);
                int cancelW = S(80);
                int btnY = rc.bottom - pad - btnH;
                int textH = btnY - gap - pad;
                if (textH < S(18)) {
                        textH = S(18);
                }
                HWND text = CreateWindowExW(0, L"STATIC", st && st->message ? st->message : L"",
                                            WS_CHILD | WS_VISIBLE | SS_LEFT, pad, pad,
                                            rc.right - 2 * pad, textH, dlg,
                                            (HMENU)(INT_PTR)IDC_CONFLICT_TEXT, g_inst, NULL);
                set_font(text);
                int cancelX = rc.right - pad - cancelW;
                HWND cancel = CreateWindowExW(
                        0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                        cancelX, btnY, cancelW, btnH, dlg, (HMENU)(INT_PTR)IDCANCEL, g_inst, NULL);
                HWND open = CreateWindowExW(0, L"BUTTON", L"Open folder",
                                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                            cancelX - gap - openW, btnY, openW, btnH, dlg,
                                            (HMENU)(INT_PTR)IDOK, g_inst, NULL);
                set_font(cancel);
                set_font(open);
                SetFocus(open);
                return FALSE;
        }
        case WM_COMMAND:
                if (LOWORD(wp) == IDOK) {
                        EndDialog(dlg, IDOK);
                        return TRUE;
                }
                if (LOWORD(wp) == IDCANCEL) {
                        EndDialog(dlg, IDCANCEL);
                        return TRUE;
                }
                break;
        case WM_CLOSE:
                EndDialog(dlg, IDCANCEL);
                return TRUE;
        }
        return FALSE;
}

static void show_conflict(HWND owner, const wchar_t *message, const wchar_t *folder) {
        MessageBeep(MB_ICONERROR);
        DialogTemplateBuffer tpl;
        build_dialog_template(tpl.bytes,
                              WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER,
                              WS_EX_DLGMODALFRAME, 300, 80, APP_TITLE);
        MessageDialogState st;
        st.message = message;
        INT_PTR result = DialogBoxIndirectParamW(g_inst, (LPCDLGTEMPLATEW)tpl.bytes, owner,
                                                 ConflictDlgProc, (LPARAM)&st);
        if (result == IDOK) {
                open_folder(owner, folder);
        }
}

static INT_PTR CALLBACK RenameDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_INITDIALOG: {
                RenameDialogState *st = (RenameDialogState *)lp;
                SetWindowLongPtrW(dlg, DWLP_USER, (LONG_PTR)st);
                RECT rc;
                GetClientRect(dlg, &rc);
                int pad = S(12);
                int gap = S(8);
                int btnH = S(26);
                int btnW = S(76);
                int editH = S(24);
                HWND edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT",
                                            st && st->initial ? st->initial : L"",
                                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                            pad, pad, rc.right - 2 * pad, editH, dlg,
                                            (HMENU)(INT_PTR)IDC_RENAME_EDIT, g_inst, NULL);
                set_font(edit);
                int btnY = rc.bottom - pad - btnH;
                int cancelX = rc.right - pad - btnW;
                HWND cancel = CreateWindowExW(
                        0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                        cancelX, btnY, btnW, btnH, dlg, (HMENU)(INT_PTR)IDCANCEL, g_inst, NULL);
                HWND ok = CreateWindowExW(0, L"BUTTON", L"OK",
                                          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                          cancelX - gap - btnW, btnY, btnW, btnH, dlg,
                                          (HMENU)(INT_PTR)IDOK, g_inst, NULL);
                set_font(cancel);
                set_font(ok);
                SendMessageW(edit, EM_LIMITTEXT, NAME_CAP - 1, 0);
                SendMessageW(edit, EM_SETSEL, 0, -1);
                SetFocus(edit);
                return FALSE;
        }
        case WM_COMMAND: {
                WORD id = LOWORD(wp);
                if (id == IDOK) {
                        RenameDialogState *st =
                                (RenameDialogState *)GetWindowLongPtrW(dlg, DWLP_USER);
                        HWND edit = GetDlgItem(dlg, IDC_RENAME_EDIT);
                        if (st && st->buf && edit) {
                                GetWindowTextW(edit, st->buf, (int)st->cap);
                        }
                        EndDialog(dlg, IDOK);
                        return TRUE;
                }
                if (id == IDCANCEL) {
                        EndDialog(dlg, IDCANCEL);
                        return TRUE;
                }
                break;
        }
        case WM_CLOSE:
                EndDialog(dlg, IDCANCEL);
                return TRUE;
        }
        return FALSE;
}

static BOOL prompt_rename(HWND owner, wchar_t *buf, size_t cap) {
        RenameDialogState st;
        st.buf = buf;
        st.cap = cap;
        st.initial = buf;
        DialogTemplateBuffer tpl;
        build_dialog_template(tpl.bytes,
                              WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER,
                              WS_EX_DLGMODALFRAME, 240, 64, L"Rename");
        INT_PTR result = DialogBoxIndirectParamW(g_inst, (LPCDLGTEMPLATEW)tpl.bytes, owner,
                                                 RenameDlgProc, (LPARAM)&st);
        return result == IDOK;
}

static BOOL create_one_dir(const wchar_t *path) {
        if (CreateDirectoryW(path, NULL)) {
                return TRUE;
        }
        DWORD err = GetLastError();
        return err == ERROR_ALREADY_EXISTS && path_is_dir(path);
}

static BOOL ensure_directory(const wchar_t *path) {
        size_t len = wcslen(path);
        if (len == 0 || len >= PATH_CAP) {
                return FALSE;
        }
        wchar_t tmp[PATH_CAP];
        wcscpy(tmp, path);
        for (wchar_t *p = tmp; *p; p++) {
                if (*p == L'\\' || *p == L'/') {
                        if (p == tmp || p[-1] == L':') {
                                continue;
                        }
                        wchar_t saved = *p;
                        *p = 0;
                        BOOL ok = create_one_dir(tmp);
                        *p = saved;
                        if (!ok) {
                                return FALSE;
                        }
                }
        }
        return create_one_dir(tmp);
}

static DWORD copy_tree(const wchar_t *src, const wchar_t *dst) {
        DWORD attrs = GetFileAttributesW(src);
        if (attrs == INVALID_FILE_ATTRIBUTES) {
                return GetLastError();
        }
        if (!(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
                return ERROR_DIRECTORY;
        }
        if (!CreateDirectoryW(dst, NULL)) {
                DWORD err = GetLastError();
                if (err != ERROR_ALREADY_EXISTS) {
                        return err;
                }
        }
        wchar_t pattern[PATH_CAP];
        if (!path_join(pattern, PATH_CAP, src, L"*")) {
                return ERROR_BUFFER_OVERFLOW;
        }
        WIN32_FIND_DATAW fd;
        HANDLE find = FindFirstFileW(pattern, &fd);
        if (find == INVALID_HANDLE_VALUE) {
                DWORD err = GetLastError();
                return err == ERROR_FILE_NOT_FOUND ? 0 : err;
        }
        DWORD result = 0;
        do {
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) {
                        continue;
                }
                wchar_t childSrc[PATH_CAP];
                wchar_t childDst[PATH_CAP];
                if (!path_join(childSrc, PATH_CAP, src, fd.cFileName) ||
                    !path_join(childDst, PATH_CAP, dst, fd.cFileName)) {
                        result = ERROR_BUFFER_OVERFLOW;
                        break;
                }
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
                                if (!CreateDirectoryW(childDst, NULL)) {
                                        DWORD err = GetLastError();
                                        if (err != ERROR_ALREADY_EXISTS) {
                                                result = err;
                                                break;
                                        }
                                }
                        } else {
                                result = copy_tree(childSrc, childDst);
                                if (result != 0) {
                                        break;
                                }
                        }
                } else if (!CopyFileW(childSrc, childDst, TRUE)) {
                        result = GetLastError();
                        break;
                }
        } while (FindNextFileW(find, &fd));
        if (result == 0) {
                DWORD err = GetLastError();
                if (err != ERROR_NO_MORE_FILES) {
                        result = err;
                }
        }
        FindClose(find);
        return result;
}

static DWORD delete_tree(const wchar_t *path) {
        DWORD attrs = GetFileAttributesW(path);
        if (attrs == INVALID_FILE_ATTRIBUTES) {
                return 0;
        }
        if (!(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
                SetFileAttributesW(path, FILE_ATTRIBUTE_NORMAL);
                if (DeleteFileW(path)) {
                        return 0;
                }
                DWORD err = GetLastError();
                return err == ERROR_FILE_NOT_FOUND ? 0 : err;
        }
        if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
                if (RemoveDirectoryW(path)) {
                        return 0;
                }
                DWORD err = GetLastError();
                return err == ERROR_FILE_NOT_FOUND ? 0 : err;
        }
        wchar_t pattern[PATH_CAP];
        if (!path_join(pattern, PATH_CAP, path, L"*")) {
                return ERROR_BUFFER_OVERFLOW;
        }
        WIN32_FIND_DATAW fd;
        HANDLE find = FindFirstFileW(pattern, &fd);
        if (find != INVALID_HANDLE_VALUE) {
                DWORD result = 0;
                do {
                        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) {
                                continue;
                        }
                        wchar_t child[PATH_CAP];
                        if (!path_join(child, PATH_CAP, path, fd.cFileName)) {
                                if (result == 0) {
                                        result = ERROR_BUFFER_OVERFLOW;
                                }
                                continue;
                        }
                        DWORD err = 0;
                        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                                err = delete_tree(child);
                        } else {
                                SetFileAttributesW(child, FILE_ATTRIBUTE_NORMAL);
                                if (!DeleteFileW(child)) {
                                        err = GetLastError();
                                        if (err == ERROR_FILE_NOT_FOUND) {
                                                err = 0;
                                        }
                                }
                        }
                        if (err != 0 && result == 0) {
                                result = err;
                        }
                } while (FindNextFileW(find, &fd));
                FindClose(find);
                if (result != 0) {
                        return result;
                }
        } else {
                DWORD err = GetLastError();
                if (err != ERROR_FILE_NOT_FOUND) {
                        return err;
                }
        }
        SetFileAttributesW(path, FILE_ATTRIBUTE_NORMAL);
        if (RemoveDirectoryW(path)) {
                return 0;
        }
        DWORD err = GetLastError();
        return err == ERROR_FILE_NOT_FOUND ? 0 : err;
}

static DWORD make_staging_path(const wchar_t *dst, wchar_t *out, size_t cap) {
        for (int n = 0; n < 1000; n++) {
                int written;
                if (n == 0) {
                        written = swprintf(out, cap, L"%ls.skillmgr-tmp", dst);
                } else {
                        written = swprintf(out, cap, L"%ls.skillmgr-tmp%d", dst, n);
                }
                if (written < 0 || (size_t)written >= cap) {
                        return ERROR_BUFFER_OVERFLOW;
                }
                if (!path_exists(out)) {
                        return 0;
                }
        }
        return ERROR_ALREADY_EXISTS;
}

/*
 * Copy source to a staging folder, move the staging folder into place, then
 * delete the source. The source stays untouched until a full copy exists.
 */
static DWORD move_dir_safe(const wchar_t *src, const wchar_t *dst) {
        BOOL case_only = path_same(src, dst);
        wchar_t staging[PATH_CAP];
        DWORD err = make_staging_path(dst, staging, PATH_CAP);
        if (err != 0) {
                return err;
        }
        err = copy_tree(src, staging);
        if (err != 0) {
                delete_tree(staging);
                return err;
        }
        if (!case_only) {
                if (!MoveFileExW(staging, dst, 0)) {
                        err = GetLastError();
                        delete_tree(staging);
                        return err;
                }
                return delete_tree(src);
        }
        err = delete_tree(src);
        if (err != 0) {
                return err;
        }
        if (!MoveFileExW(staging, dst, 0)) {
                err = GetLastError();
                MoveFileExW(staging, src, 0);
                return err;
        }
        return 0;
}

static void open_folder(HWND owner, const wchar_t *folder) {
        if (!path_is_dir(folder)) {
                show_error(owner, L"Folder not found.");
                return;
        }
        HINSTANCE result = ShellExecuteW(owner, L"open", folder, NULL, NULL, SW_SHOWNORMAL);
        if ((INT_PTR)result <= 32) {
                show_error(owner, L"Failed to open folder.");
        }
}

static void open_item_folder(size_t idx) {
        if (idx >= g_count) {
                return;
        }
        Skill *it = &g_items[idx];
        wchar_t path[PATH_CAP];
        if (!path_join(path, PATH_CAP, g_dir[it->disk_side], it->disk_name)) {
                show_error(g_hwnd, L"Path is too long.");
                return;
        }
        open_folder(g_hwnd, path);
}

static Skill *items_add(void) {
        if (g_count == g_cap) {
                size_t next = g_cap ? g_cap * 2 : 32;
                Skill *grown = (Skill *)realloc(g_items, next * sizeof(Skill));
                if (!grown) {
                        return NULL;
                }
                g_items = grown;
                g_cap = next;
        }
        Skill *it = &g_items[g_count++];
        ZeroMemory(it, sizeof(*it));
        return it;
}

static int __cdecl cmp_index_by_name(const void *pa, const void *pb) {
        size_t ia = *(const size_t *)pa;
        size_t ib = *(const size_t *)pb;
        int r = name_compare(g_items[ia].name, g_items[ib].name);
        if (r != 0) {
                return r;
        }
        if (g_items[ia].ui_side != g_items[ib].ui_side) {
                return g_items[ia].ui_side - g_items[ib].ui_side;
        }
        return 0;
}

static void load_side(int side) {
        wchar_t pattern[PATH_CAP];
        if (!path_join(pattern, PATH_CAP, g_dir[side], L"*")) {
                return;
        }
        WIN32_FIND_DATAW fd;
        HANDLE find = FindFirstFileW(pattern, &fd);
        if (find == INVALID_HANDLE_VALUE) {
                return;
        }
        do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                        continue;
                }
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) {
                        continue;
                }
                Skill *it = items_add();
                if (!it) {
                        break;
                }
                wcsncpy(it->disk_name, fd.cFileName, NAME_CAP - 1);
                it->disk_name[NAME_CAP - 1] = 0;
                wcscpy(it->name, it->disk_name);
                it->disk_side = side;
                it->ui_side = side;
        } while (FindNextFileW(find, &fd));
        FindClose(find);
}

static BOOL has_pending(void) {
        for (size_t i = 0; i < g_count; i++) {
                if (g_items[i].ui_side != g_items[i].disk_side ||
                    wcscmp(g_items[i].name, g_items[i].disk_name) != 0) {
                        return TRUE;
                }
        }
        return FALSE;
}

static void update_buttons(void) {
        BOOL pending = has_pending();
        if (g_btnApply) {
                EnableWindow(g_btnApply, pending);
        }
        if (g_btnCancel) {
                EnableWindow(g_btnCancel, pending);
        }
}

static void rebuild_lists(void) {
        if (!g_listEnabled || !g_listDisabled) {
                return;
        }
        SendMessageW(g_listEnabled, LB_RESETCONTENT, 0, 0);
        SendMessageW(g_listDisabled, LB_RESETCONTENT, 0, 0);
        if (g_count == 0) {
                InvalidateRect(g_listEnabled, NULL, FALSE);
                InvalidateRect(g_listDisabled, NULL, FALSE);
                return;
        }
        size_t *indices = (size_t *)malloc(g_count * sizeof(size_t));
        if (!indices) {
                return;
        }
        for (int side = 0; side < 2; side++) {
                size_t n = 0;
                for (size_t i = 0; i < g_count; i++) {
                        if (g_items[i].ui_side == side) {
                                indices[n++] = i;
                        }
                }
                qsort(indices, n, sizeof(size_t), cmp_index_by_name);
                HWND list = side == SIDE_ENABLED ? g_listEnabled : g_listDisabled;
                for (size_t k = 0; k < n; k++) {
                        LRESULT pos =
                                SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)(INT_PTR)indices[k]);
                        if (pos >= 0) {
                                SendMessageW(list, LB_SETITEMDATA, (WPARAM)pos,
                                             (LPARAM)(INT_PTR)indices[k]);
                        }
                }
                InvalidateRect(list, NULL, FALSE);
        }
        free(indices);
}

static void reload_items(void) {
        g_count = 0;
        load_side(SIDE_DISABLED);
        load_side(SIDE_ENABLED);
        rebuild_lists();
        update_buttons();
}

static BOOL name_in_side_memory(int side, const wchar_t *name, size_t exclude) {
        for (size_t i = 0; i < g_count; i++) {
                if (i == exclude) {
                        continue;
                }
                if (g_items[i].ui_side == side && ci_same(g_items[i].name, name)) {
                        return TRUE;
                }
        }
        return FALSE;
}

static BOOL disk_conflict_in_side(const Skill *it, int side, const wchar_t *name) {
        wchar_t target[PATH_CAP];
        if (!path_join(target, PATH_CAP, g_dir[side], name)) {
                return FALSE;
        }
        if (!path_exists(target)) {
                return FALSE;
        }
        wchar_t self_path[PATH_CAP];
        if (path_join(self_path, PATH_CAP, g_dir[it->disk_side], it->disk_name) &&
            path_same(target, self_path)) {
                return FALSE;
        }
        return TRUE;
}

static void toggle_item(size_t idx) {
        if (idx >= g_count) {
                return;
        }
        Skill *it = &g_items[idx];
        int target = it->ui_side == SIDE_ENABLED ? SIDE_DISABLED : SIDE_ENABLED;
        if (name_in_side_memory(target, it->name, idx) ||
            disk_conflict_in_side(it, target, it->name)) {
                wchar_t msg[512];
                swprintf(msg, 512, L"\"%ls\" already exists in the other folder.", it->name);
                show_conflict(g_hwnd, msg, g_dir[target]);
                return;
        }
        it->ui_side = target;
        rebuild_lists();
        update_buttons();
}

static BOOL valid_skill_name(const wchar_t *name) {
        size_t len = wcslen(name);
        if (len == 0 || len > 255) {
                return FALSE;
        }
        if (wcscmp(name, L".") == 0 || wcscmp(name, L"..") == 0) {
                return FALSE;
        }
        if (name[len - 1] == L' ' || name[len - 1] == L'.') {
                return FALSE;
        }
        for (size_t i = 0; i < len; i++) {
                wchar_t c = name[i];
                if (c < 0x20) {
                        return FALSE;
                }
                if (wcschr(L"\\/:*?\"<>|", c) != NULL) {
                        return FALSE;
                }
        }
        return TRUE;
}

static void rename_item(size_t idx) {
        if (idx >= g_count) {
                return;
        }
        wchar_t new_name[NAME_CAP];
        wcscpy(new_name, g_items[idx].name);
        if (!prompt_rename(g_hwnd, new_name, NAME_CAP)) {
                return;
        }
        Skill *it = &g_items[idx];
        if (wcscmp(new_name, it->name) == 0) {
                return;
        }
        if (!valid_skill_name(new_name)) {
                show_error(g_hwnd, L"Invalid name.");
                return;
        }
        for (size_t j = 0; j < g_count; j++) {
                if (j == idx) {
                        continue;
                }
                if (g_items[j].ui_side == it->ui_side && ci_same(g_items[j].name, new_name)) {
                        show_error(g_hwnd, L"A skill with this name already exists.");
                        return;
                }
        }
        wchar_t target[PATH_CAP];
        if (!path_join(target, PATH_CAP, g_dir[it->ui_side], new_name)) {
                show_error(g_hwnd, L"Path is too long.");
                return;
        }
        if (path_exists(target)) {
                wchar_t self_path[PATH_CAP];
                BOOL is_self =
                        path_join(self_path, PATH_CAP, g_dir[it->disk_side], it->disk_name) &&
                        path_same(target, self_path);
                if (!is_self) {
                        show_error(g_hwnd, L"A skill with this name already exists.");
                        return;
                }
        }
        int opposite = it->ui_side == SIDE_ENABLED ? SIDE_DISABLED : SIDE_ENABLED;
        if (name_in_side_memory(opposite, new_name, idx) ||
            disk_conflict_in_side(it, opposite, new_name)) {
                wchar_t msg[512];
                swprintf(msg, 512, L"\"%ls\" already exists in the other folder.", new_name);
                show_conflict(g_hwnd, msg, g_dir[opposite]);
                return;
        }
        wcsncpy(it->name, new_name, NAME_CAP - 1);
        it->name[NAME_CAP - 1] = 0;
        rebuild_lists();
        update_buttons();
}

static void apply_changes(void) {
        for (size_t i = 0; i < g_count; i++) {
                Skill *it = &g_items[i];
                BOOL moved = it->ui_side != it->disk_side;
                BOOL renamed = wcscmp(it->name, it->disk_name) != 0;
                if (!moved && !renamed) {
                        continue;
                }
                wchar_t src[PATH_CAP];
                wchar_t dst[PATH_CAP];
                if (!path_join(src, PATH_CAP, g_dir[it->disk_side], it->disk_name) ||
                    !path_join(dst, PATH_CAP, g_dir[it->ui_side], it->name)) {
                        show_error(g_hwnd, L"Path is too long.");
                        continue;
                }
                if (!path_is_dir(src)) {
                        wchar_t msg[512];
                        swprintf(msg, 512, L"\"%ls\" was not found.", it->disk_name);
                        show_error(g_hwnd, msg);
                        continue;
                }
                BOOL same_path = path_same(src, dst);
                if (!same_path && path_exists(dst)) {
                        wchar_t msg[512];
                        swprintf(msg, 512, L"\"%ls\" already exists in the destination folder.",
                                 it->name);
                        show_conflict(g_hwnd, msg, g_dir[it->ui_side]);
                        continue;
                }
                if (!same_path && !ensure_directory(g_dir[it->ui_side])) {
                        show_error(g_hwnd, L"Failed to create folder.");
                        continue;
                }
                DWORD err = move_dir_safe(src, dst);
                if (err != 0) {
                        wchar_t msg[512];
                        swprintf(msg, 512, L"Failed to move \"%ls\" (error %lu).", it->name,
                                 (unsigned long)err);
                        show_error(g_hwnd, msg);
                }
        }
        reload_items();
}

static HWND create_ctl(DWORD exstyle, const wchar_t *cls, const wchar_t *text, DWORD style, int x,
                       int y, int w, int h, HWND parent, int id) {
        HWND ctl = CreateWindowExW(exstyle, cls, text, style, x, y, w, h, parent,
                                   (HMENU)(INT_PTR)id, g_inst, NULL);
        set_font(ctl);
        return ctl;
}

static void layout_controls(HWND hwnd) {
        if (!g_lblEnabled) {
                return;
        }
        RECT rc;
        GetClientRect(hwnd, &rc);
        int pad = S(12);
        int gap = S(8);
        int labelH = S(18);
        int btnH = S(28);
        int refreshW = S(96);
        int cancelW = S(84);
        int applyW = S(84);
        int width = rc.right - rc.left;
        int height = rc.bottom - rc.top;
        int bottomY = height - pad - btnH;
        MoveWindow(g_btnRefresh, pad, bottomY, refreshW, btnH, TRUE);
        int applyX = width - pad - applyW;
        MoveWindow(g_btnApply, applyX, bottomY, applyW, btnH, TRUE);
        int cancelX = applyX - gap - cancelW;
        MoveWindow(g_btnCancel, cancelX, bottomY, cancelW, btnH, TRUE);
        int contentTop = pad;
        int contentBottom = bottomY - gap;
        int totalH = contentBottom - contentTop;
        if (totalH < S(120)) {
                totalH = S(120);
        }
        int panelH = (totalH - gap) / 2;
        int x = pad;
        int w = width - 2 * pad;
        MoveWindow(g_lblEnabled, x, contentTop, w, labelH, TRUE);
        MoveWindow(g_listEnabled, x, contentTop + labelH + S(2), w, panelH - labelH - S(2), TRUE);
        int secondY = contentTop + panelH + gap;
        MoveWindow(g_lblDisabled, x, secondY, w, labelH, TRUE);
        MoveWindow(g_listDisabled, x, secondY + labelH + S(2), w, panelH - labelH - S(2), TRUE);
}

static void draw_list_item(const DRAWITEMSTRUCT *dis) {
        HBRUSH background = GetSysColorBrush(COLOR_WINDOW);
        FillRect(dis->hDC, &dis->rcItem, background);
        size_t idx = (size_t)dis->itemData;
        if (idx >= g_count) {
                return;
        }
        const Skill *it = &g_items[idx];
        HGDIOBJ old = SelectObject(dis->hDC, g_font);
        SetBkMode(dis->hDC, TRANSPARENT);
        SetTextColor(dis->hDC, GetSysColor(COLOR_WINDOWTEXT));
        RECT nameRc = dis->rcItem;
        nameRc.left += S(12);
        nameRc.right -= S(64);
        DrawTextW(dis->hDC, it->name, -1, &nameRc,
                  DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX);
        int box = S(16);
        RECT boxRc;
        boxRc.left = dis->rcItem.right - S(42);
        boxRc.top = dis->rcItem.top + (dis->rcItem.bottom - dis->rcItem.top - box) / 2;
        boxRc.right = boxRc.left + box;
        boxRc.bottom = boxRc.top + box;
        if (g_button_theme) {
                int state = it->ui_side == SIDE_ENABLED ? CBS_CHECKEDNORMAL : CBS_UNCHECKEDNORMAL;
                DrawThemeBackground(g_button_theme, dis->hDC, BP_CHECKBOX, state, &boxRc, NULL);
        } else {
                DrawFrameControl(dis->hDC, &boxRc, DFC_BUTTON,
                                 DFCS_BUTTONCHECK |
                                         (it->ui_side == SIDE_ENABLED ? DFCS_CHECKED : 0));
        }
        SelectObject(dis->hDC, old);
}

static int hit_item(HWND list, LPARAM lp, POINT *pt_out, RECT *rc_out) {
        POINT pt;
        pt.x = GET_X_LPARAM(lp);
        pt.y = GET_Y_LPARAM(lp);
        LRESULT hit = SendMessageW(list, LB_ITEMFROMPOINT, 0, MAKELPARAM(pt.x, pt.y));
        if (HIWORD(hit)) {
                return -1;
        }
        int pos = (int)LOWORD(hit);
        RECT rc;
        rc.left = 0;
        rc.top = 0;
        rc.right = 0;
        rc.bottom = 0;
        if (SendMessageW(list, LB_GETITEMRECT, (WPARAM)pos, (LPARAM)&rc) == LB_ERR) {
                return -1;
        }
        if (!PtInRect(&rc, pt)) {
                return -1;
        }
        if (pt_out) {
                *pt_out = pt;
        }
        if (rc_out) {
                *rc_out = rc;
        }
        return pos;
}

static RECT checkbox_rect(const RECT *item) {
        RECT r;
        r.left = item->right - S(58);
        r.right = item->right - S(10);
        r.top = item->top;
        r.bottom = item->bottom;
        return r;
}

static BOOL hit_name(HWND list, const wchar_t *name, const RECT *item, POINT pt) {
        HDC dc = GetDC(list);
        if (!dc) {
                return FALSE;
        }
        HGDIOBJ old = SelectObject(dc, g_font);
        SIZE sz;
        sz.cx = 0;
        sz.cy = 0;
        GetTextExtentPoint32W(dc, name, (int)wcslen(name), &sz);
        SelectObject(dc, old);
        ReleaseDC(list, dc);
        int right = item->left + S(10) + sz.cx + S(8);
        int limit = item->right - S(58);
        if (right > limit) {
                right = limit;
        }
        return pt.x <= right;
}

static LRESULT CALLBACK ListSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR uid,
                                         DWORD_PTR refdata) {
        (void)refdata;
        if (msg == WM_LBUTTONDOWN) {
                POINT pt;
                RECT rc;
                int pos = hit_item(hwnd, lp, &pt, &rc);
                if (pos >= 0) {
                        RECT cb = checkbox_rect(&rc);
                        if (PtInRect(&cb, pt)) {
                                int idx = (int)SendMessageW(hwnd, LB_GETITEMDATA, (WPARAM)pos, 0);
                                if (idx >= 0 && (size_t)idx < g_count) {
                                        toggle_item((size_t)idx);
                                }
                                return 0;
                        }
                }
                return DefSubclassProc(hwnd, msg, wp, lp);
        }
        if (msg == WM_LBUTTONDBLCLK) {
                POINT pt;
                RECT rc;
                int pos = hit_item(hwnd, lp, &pt, &rc);
                if (pos < 0) {
                        return 0;
                }
                RECT cb = checkbox_rect(&rc);
                if (PtInRect(&cb, pt)) {
                        return 0;
                }
                int idx = (int)SendMessageW(hwnd, LB_GETITEMDATA, (WPARAM)pos, 0);
                if (idx < 0 || (size_t)idx >= g_count) {
                        return 0;
                }
                if (hit_name(hwnd, g_items[idx].name, &rc, pt)) {
                        rename_item((size_t)idx);
                } else {
                        open_item_folder((size_t)idx);
                }
                return 0;
        }
        if (msg == WM_NCDESTROY) {
                RemoveWindowSubclass(hwnd, ListSubclassProc, uid);
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_CREATE: {
                g_hwnd = hwnd;
                NONCLIENTMETRICSW metrics;
                ZeroMemory(&metrics, sizeof(metrics));
                metrics.cbSize = sizeof(metrics);
                if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0)) {
                        g_font = CreateFontIndirectW(&metrics.lfMessageFont);
                        g_font_owned = g_font != NULL;
                }
                if (!g_font) {
                        g_font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
                }
                g_lblEnabled = create_ctl(0, L"STATIC", L"Enabled", WS_CHILD | WS_VISIBLE | SS_LEFT,
                                          0, 0, 10, 10, hwnd, -1);
                g_listEnabled =
                        create_ctl(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                                   WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP |
                                           LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT | LBS_NOSEL,
                                   0, 0, 10, 10, hwnd, IDC_LIST_ENABLED);
                g_lblDisabled = create_ctl(0, L"STATIC", L"Disabled",
                                           WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 10, 10, hwnd, -1);
                g_listDisabled =
                        create_ctl(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                                   WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP |
                                           LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT | LBS_NOSEL,
                                   0, 0, 10, 10, hwnd, IDC_LIST_DISABLED);
                g_btnRefresh = create_ctl(0, L"BUTTON", L"Refresh",
                                          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0,
                                          10, 10, hwnd, IDC_BTN_REFRESH);
                g_btnCancel = create_ctl(0, L"BUTTON", L"Cancel",
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0,
                                         10, 10, hwnd, IDC_BTN_CANCEL);
                g_btnApply = create_ctl(0, L"BUTTON", L"Apply",
                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 0, 0,
                                        10, 10, hwnd, IDC_BTN_APPLY);
                g_button_theme = OpenThemeData(hwnd, L"BUTTON");
                SendMessageW(g_listEnabled, LB_SETITEMHEIGHT, 0, (LPARAM)S(ITEM_HEIGHT));
                SendMessageW(g_listDisabled, LB_SETITEMHEIGHT, 0, (LPARAM)S(ITEM_HEIGHT));
                SetWindowSubclass(g_listEnabled, ListSubclassProc, 1, 0);
                SetWindowSubclass(g_listDisabled, ListSubclassProc, 2, 0);
                layout_controls(hwnd);
                reload_items();
                return 0;
        }
        case WM_SIZE:
                layout_controls(hwnd);
                return 0;
        case WM_GETMINMAXINFO: {
                MINMAXINFO *mmi = (MINMAXINFO *)lp;
                mmi->ptMinTrackSize.x = S(420);
                mmi->ptMinTrackSize.y = S(460);
                return 0;
        }
        case WM_MEASUREITEM: {
                MEASUREITEMSTRUCT *mis = (MEASUREITEMSTRUCT *)lp;
                if (mis && mis->CtlType == ODT_LISTBOX &&
                    (mis->CtlID == IDC_LIST_ENABLED || mis->CtlID == IDC_LIST_DISABLED)) {
                        mis->itemHeight = (UINT)S(ITEM_HEIGHT);
                        return TRUE;
                }
                break;
        }
        case WM_DRAWITEM: {
                DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT *)lp;
                if (dis && (dis->CtlID == IDC_LIST_ENABLED || dis->CtlID == IDC_LIST_DISABLED) &&
                    dis->itemID != (UINT)-1) {
                        draw_list_item(dis);
                        return TRUE;
                }
                break;
        }
        case WM_COMMAND: {
                WORD id = LOWORD(wp);
                if (id == IDC_BTN_REFRESH || id == IDC_BTN_CANCEL) {
                        reload_items();
                        return 0;
                }
                if (id == IDC_BTN_APPLY) {
                        apply_changes();
                        return 0;
                }
                break;
        }
        case WM_DESTROY:
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
}

static BOOL init_paths(void) {
        wchar_t profile[PATH_CAP];
        DWORD len = GetEnvironmentVariableW(L"USERPROFILE", profile, PATH_CAP);
        if (len == 0 || len >= PATH_CAP) {
                return FALSE;
        }
        if (!path_join(g_dir[SIDE_DISABLED], PATH_CAP, profile, L".agents\\disabled-skills")) {
                return FALSE;
        }
        if (!path_join(g_dir[SIDE_ENABLED], PATH_CAP, profile, L".agents\\skills")) {
                return FALSE;
        }
        return TRUE;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmd, int show) {
        (void)prev;
        (void)cmd;
        g_inst = inst;
        SetProcessDPIAware();
        HDC screen = GetDC(NULL);
        g_dpi = screen ? GetDeviceCaps(screen, LOGPIXELSX) : 96;
        if (screen) {
                ReleaseDC(NULL, screen);
        }
        if (g_dpi <= 0) {
                g_dpi = 96;
        }
        if (!init_paths()) {
                show_error(NULL, L"USERPROFILE is not set.");
                return 1;
        }
        WNDCLASSEXW wc;
        ZeroMemory(&wc, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = MainWndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = WINDOW_CLASS;
        if (!RegisterClassExW(&wc)) {
                show_error(NULL, L"Failed to register window class.");
                return 1;
        }
        DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
        RECT rc;
        rc.left = 0;
        rc.top = 0;
        rc.right = S(480);
        rc.bottom = S(600);
        AdjustWindowRectEx(&rc, style, FALSE, 0);
        HWND hwnd = CreateWindowExW(0, WINDOW_CLASS, APP_TITLE, style, CW_USEDEFAULT, CW_USEDEFAULT,
                                    rc.right - rc.left, rc.bottom - rc.top, NULL, NULL, inst, NULL);
        if (!hwnd) {
                show_error(NULL, L"Failed to create window.");
                return 1;
        }
        ShowWindow(hwnd, show);
        UpdateWindow(hwnd);
        ACCEL accel;
        accel.fVirt = FVIRTKEY;
        accel.key = VK_F5;
        accel.cmd = IDC_BTN_REFRESH;
        HACCEL haccel = CreateAcceleratorTableW(&accel, 1);
        MSG msg;
        while (GetMessageW(&msg, NULL, 0, 0) > 0) {
                if (!haccel || !TranslateAcceleratorW(hwnd, haccel, &msg)) {
                        TranslateMessage(&msg);
                        DispatchMessageW(&msg);
                }
        }
        if (haccel) {
                DestroyAcceleratorTable(haccel);
        }
        if (g_button_theme) {
                CloseThemeData(g_button_theme);
        }
        if (g_font_owned) {
                DeleteObject(g_font);
        }
        free(g_items);
        return (int)msg.wParam;
}
