// Windows shell helpers for Disk Analyzer: Recycle Bin / permanent delete, open,
// reveal with selection, and drive information. All paths arrive as UTF-8 slices.
#define COBJMACROS
#include <windows.h>
#include <shobjidl_core.h>
#include <shlobj.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWA_CAPTION_COLOR
#define DWMWA_CAPTION_COLOR 35
#endif
#ifndef DWMWA_TEXT_COLOR
#define DWMWA_TEXT_COLOR 36
#endif

typedef struct DaDriveInfo {
    uint32_t kind;
    uint32_t label_len;
    uint64_t total;
    uint64_t free_bytes;
    uint8_t label[256];
} DaDriveInfo;

enum {
    DA_OK = 0,
    DA_CANCELLED = 1,
    DA_DENIED = 2,
    DA_BUSY = 3,
    DA_NOT_FOUND = 4,
    DA_BAD_PATH = 5,
    DA_FAILED = 7
};

static int da_utf8_to_wide(const uint8_t *src, size_t len, wchar_t *dst, size_t cap) {
    if (src == NULL || dst == NULL || len == 0 || cap < 8 || len > 28000) return 0;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)src, (int)len, dst, (int)(cap - 1));
    if (n <= 0) return 0;
    dst[n] = 0;
    return n;
}

static int da_make_extended(const wchar_t *plain, int n, wchar_t *dst, size_t cap) {
    if (n >= 2 && plain[0] == L'\\' && plain[1] == L'\\') {
        if (n >= 4 && plain[2] == L'?' && plain[3] == L'\\') {
            if ((size_t)n + 1 > cap) return 0;
            memcpy(dst, plain, ((size_t)n + 1) * sizeof(wchar_t));
            return 1;
        }
        static const wchar_t prefix[] = L"\\\\?\\UNC\\";
        size_t plen = 8;
        if ((size_t)n + plen + 1 > cap) return 0;
        memcpy(dst, prefix, plen * sizeof(wchar_t));
        memcpy(dst + plen, plain + 2, ((size_t)n - 1) * sizeof(wchar_t));
        return 1;
    }
    if (n >= 240) {
        static const wchar_t prefix[] = L"\\\\?\\";
        if ((size_t)n + 5 > cap) return 0;
        memcpy(dst, prefix, 4 * sizeof(wchar_t));
        memcpy(dst + 4, plain, ((size_t)n + 1) * sizeof(wchar_t));
        return 1;
    }
    if ((size_t)n + 1 > cap) return 0;
    memcpy(dst, plain, ((size_t)n + 1) * sizeof(wchar_t));
    return 1;
}

static int32_t da_hr_code(HRESULT hr) {
    if (SUCCEEDED(hr)) return DA_OK;
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return DA_CANCELLED;
    if (hr == E_ACCESSDENIED) return DA_DENIED;
    if (HRESULT_FACILITY(hr) == FACILITY_WIN32) {
        DWORD w = (DWORD)HRESULT_CODE(hr);
        if (w == ERROR_ACCESS_DENIED) return DA_DENIED;
        if (w == ERROR_SHARING_VIOLATION || w == ERROR_LOCK_VIOLATION) return DA_BUSY;
        if (w == ERROR_FILE_NOT_FOUND || w == ERROR_PATH_NOT_FOUND) return DA_NOT_FOUND;
        if (w == ERROR_INVALID_NAME || w == ERROR_INVALID_PARAMETER || w == ERROR_BAD_PATHNAME || w == ERROR_DIRECTORY) return DA_BAD_PATH;
    }
    if (hr == E_INVALIDARG || hr == E_POINTER) return DA_BAD_PATH;
    return DA_FAILED;
}

static int32_t da_delete_impl(const uint8_t *path, size_t len, int recycle) {
    wchar_t plain[16384];
    wchar_t ext[16400];
    int n = da_utf8_to_wide(path, len, plain, 16384);
    if (n <= 0) return DA_BAD_PATH;
    if (!da_make_extended(plain, n, ext, 16400)) return DA_BAD_PATH;

    const HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const int uninit = (co == S_OK || co == S_FALSE);

    IShellItem *item = NULL;
    IFileOperation *op = NULL;
    HRESULT hr = SHCreateItemFromParsingName(ext, NULL, &IID_IShellItem, (void **)&item);
    if (SUCCEEDED(hr)) {
        hr = CoCreateInstance(&CLSID_FileOperation, NULL, CLSCTX_ALL, &IID_IFileOperation, (void **)&op);
    }
    if (SUCCEEDED(hr)) {
        DWORD flags = FOF_NOCONFIRMATION | FOF_NOERRORUI;
        if (recycle) flags |= FOF_ALLOWUNDO | FOF_WANTNUKEWARNING;
        hr = IFileOperation_SetOperationFlags(op, flags);
    }
    if (SUCCEEDED(hr)) hr = IFileOperation_DeleteItem(op, item, NULL);
    if (SUCCEEDED(hr)) hr = IFileOperation_PerformOperations(op);
    if (SUCCEEDED(hr)) {
        BOOL aborted = FALSE;
        if (SUCCEEDED(IFileOperation_GetAnyOperationsAborted(op, &aborted)) && aborted) {
            hr = HRESULT_FROM_WIN32(ERROR_CANCELLED);
        }
    }
    if (op != NULL) IFileOperation_Release(op);
    if (item != NULL) IShellItem_Release(item);
    if (uninit) CoUninitialize();
    return da_hr_code(hr);
}

__declspec(dllexport) int32_t da_fileops_recycle(const uint8_t *path, size_t len) {
    return da_delete_impl(path, len, 1);
}

__declspec(dllexport) int32_t da_fileops_delete_permanent(const uint8_t *path, size_t len) {
    return da_delete_impl(path, len, 0);
}

__declspec(dllexport) int32_t da_fileops_open_path(const uint8_t *path, size_t len) {
    wchar_t wpath[16384];
    int n = da_utf8_to_wide(path, len, wpath, 16384);
    if (n <= 0) return DA_BAD_PATH;
    const HINSTANCE r = ShellExecuteW(NULL, L"open", wpath, NULL, NULL, SW_SHOWNORMAL);
    if ((INT_PTR)r > 32) return DA_OK;
    return (INT_PTR)r == SE_ERR_ACCESSDENIED ? DA_DENIED : DA_FAILED;
}

__declspec(dllexport) int32_t da_fileops_reveal(const uint8_t *path, size_t len) {
    wchar_t wpath[16384];
    int n = da_utf8_to_wide(path, len, wpath, 16384);
    if (n <= 0) return DA_BAD_PATH;
    const HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const int uninit = (co == S_OK || co == S_FALSE);
    PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(wpath);
    int32_t rc = DA_FAILED;
    if (pidl != NULL) {
        HRESULT hr = SHOpenFolderAndSelectItems(pidl, 0, NULL, 0);
        rc = da_hr_code(hr);
        ILFree(pidl);
    } else {
        rc = DA_BAD_PATH;
    }
    if (uninit) CoUninitialize();
    return rc;
}

#define DA_MAX_BATCH 1024u

static int32_t da_delete_many_impl(const uint8_t *blob, size_t len, int recycle) {
    if (blob == NULL || len == 0u) return DA_BAD_PATH;
    const HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const int uninit = (co == S_OK || co == S_FALSE);
    IFileOperation *op = NULL;
    IShellItem *items[DA_MAX_BATCH];
    size_t count = 0u;
    HRESULT hr = S_OK;
    memset(items, 0, sizeof items);

    size_t pos = 0u;
    while (pos < len && SUCCEEDED(hr)) {
        size_t start = pos;
        while (pos < len && blob[pos] != 0u) pos++;
        size_t seg = pos - start;
        if (pos < len) pos++;
        if (seg == 0u) continue;
        if (count >= DA_MAX_BATCH) { hr = E_INVALIDARG; break; }
        wchar_t plain[16384];
        wchar_t ext[16400];
        int n = da_utf8_to_wide(blob + start, seg, plain, 16384);
        if (n <= 0 || !da_make_extended(plain, n, ext, 16400)) { hr = E_INVALIDARG; break; }
        hr = SHCreateItemFromParsingName(ext, NULL, &IID_IShellItem, (void **)&items[count]);
        if (SUCCEEDED(hr)) count++;
    }
    if (SUCCEEDED(hr) && count == 0u) hr = E_INVALIDARG;
    if (SUCCEEDED(hr)) {
        hr = CoCreateInstance(&CLSID_FileOperation, NULL, CLSCTX_ALL, &IID_IFileOperation, (void **)&op);
    }
    if (SUCCEEDED(hr)) {
        DWORD flags = FOF_NOCONFIRMATION | FOF_NOERRORUI;
        if (recycle) flags |= FOF_ALLOWUNDO | FOF_WANTNUKEWARNING;
        hr = IFileOperation_SetOperationFlags(op, flags);
    }
    size_t i;
    for (i = 0u; i < count && SUCCEEDED(hr); i++) {
        hr = IFileOperation_DeleteItem(op, items[i], NULL);
    }
    if (SUCCEEDED(hr)) hr = IFileOperation_PerformOperations(op);
    if (SUCCEEDED(hr)) {
        BOOL aborted = FALSE;
        if (SUCCEEDED(IFileOperation_GetAnyOperationsAborted(op, &aborted)) && aborted) {
            hr = HRESULT_FROM_WIN32(ERROR_CANCELLED);
        }
    }
    if (op != NULL) IFileOperation_Release(op);
    for (i = 0u; i < count; i++) {
        if (items[i] != NULL) IShellItem_Release(items[i]);
    }
    if (uninit) CoUninitialize();
    return da_hr_code(hr);
}

__declspec(dllexport) int32_t da_fileops_delete_many(const uint8_t *blob, size_t len, int32_t recycle) {
    return da_delete_many_impl(blob, len, recycle ? 1 : 0);
}

__declspec(dllexport) int32_t da_fileops_reveal_many(const uint8_t *folder, size_t folder_len, const uint8_t *blob, size_t blob_len) {
    if (folder == NULL || folder_len == 0u || blob == NULL || blob_len == 0u) return DA_BAD_PATH;
    wchar_t wfolder[16384];
    int fn = da_utf8_to_wide(folder, folder_len, wfolder, 16384);
    if (fn <= 0) return DA_BAD_PATH;
    const HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const int uninit = (co == S_OK || co == S_FALSE);
    PIDLIST_ABSOLUTE folder_pidl = ILCreateFromPathW(wfolder);
    PIDLIST_ABSOLUTE items[DA_MAX_BATCH];
    PCUITEMID_CHILD children[DA_MAX_BATCH];
    size_t count = 0u;
    int32_t rc = DA_BAD_PATH;
    memset(items, 0, sizeof items);
    if (folder_pidl != NULL) {
        size_t pos = 0u;
        int ok = 1;
        while (pos < blob_len) {
            size_t start = pos;
            while (pos < blob_len && blob[pos] != 0u) pos++;
            size_t seg = pos - start;
            if (pos < blob_len) pos++;
            if (seg == 0u) continue;
            if (count >= DA_MAX_BATCH) { ok = 0; break; }
            wchar_t wpath[16384];
            int n = da_utf8_to_wide(blob + start, seg, wpath, 16384);
            if (n <= 0) { ok = 0; break; }
            PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(wpath);
            if (pidl == NULL) { ok = 0; break; }
            items[count] = pidl;
            children[count] = ILFindLastID((PCUIDLIST_RELATIVE)pidl);
            count++;
        }
        if (ok && count > 0u) {
            HRESULT hr = SHOpenFolderAndSelectItems(folder_pidl, (UINT)count, (PCUITEMID_CHILD_ARRAY)(void *)children, 0u);
            rc = da_hr_code(hr);
        }
    }
    size_t i;
    for (i = 0u; i < count; i++) {
        if (items[i] != NULL) ILFree(items[i]);
    }
    if (folder_pidl != NULL) ILFree(folder_pidl);
    if (uninit) CoUninitialize();
    return rc;
}

__declspec(dllexport) int32_t da_fileops_is_elevated(void) {
    HANDLE token = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return 0;
    TOKEN_ELEVATION elevation;
    DWORD returned = 0u;
    BOOL ok = GetTokenInformation(token, TokenElevation, &elevation, (DWORD)sizeof elevation, &returned);
    CloseHandle(token);
    return (ok && elevation.TokenIsElevated != 0u) ? 1 : 0;
}

__declspec(dllexport) int32_t da_fileops_relaunch_elevated(void) {
    wchar_t exe[4096];
    DWORD n = GetModuleFileNameW(NULL, exe, 4096u);
    if (n == 0u || n >= 4096u) return 0;
    const HINSTANCE r = ShellExecuteW(NULL, L"runas", exe, NULL, NULL, SW_SHOWNORMAL);
    return ((INT_PTR)r > 32) ? 1 : 0;
}

__declspec(dllexport) int32_t da_fileops_drive_info(const uint8_t *root, size_t len, DaDriveInfo *out) {
    if (out == NULL) return DA_BAD_PATH;
    memset(out, 0, sizeof(*out));
    wchar_t wroot[1024];
    int n = da_utf8_to_wide(root, len, wroot, 1024);
    if (n <= 0) return DA_BAD_PATH;
    UINT type = GetDriveTypeW(wroot);
    out->kind = (type == DRIVE_REMOVABLE) ? 2u : (type == DRIVE_FIXED) ? 3u : (type == DRIVE_REMOTE) ? 4u : (type == DRIVE_CDROM) ? 5u : (type == DRIVE_RAMDISK) ? 6u : 0u;
    ULARGE_INTEGER avail, total, total_free;
    if (!GetDiskFreeSpaceExW(wroot, &avail, &total, &total_free)) {
        return da_hr_code(HRESULT_FROM_WIN32(GetLastError()));
    }
    out->total = total.QuadPart;
    out->free_bytes = avail.QuadPart;
    wchar_t vol[128];
    vol[0] = 0;
    if (GetVolumeInformationW(wroot, vol, 128, NULL, NULL, NULL, NULL, 0)) {
        int m = WideCharToMultiByte(CP_UTF8, 0, vol, -1, (char *)out->label, 256, NULL, NULL);
        if (m > 1) out->label_len = (uint32_t)(m - 1);
    }
    return DA_OK;
}

// ---------------------------------------------------------------------------
// GUI chrome helpers: hide the app's own console, colour the native title bar
// to match the Obsidian / Paper palette, hide the title-bar icon and install a
// Blood-red diamond as the taskbar / Alt-Tab icon.
// ---------------------------------------------------------------------------

__declspec(dllexport) int32_t da_fileops_init_app_id(void) {
    return SUCCEEDED(SetCurrentProcessExplicitAppUserModelID(L"UglyRacoon.DiskAnalyzer.BloodInstrument")) ? 1 : 0;
}

__declspec(dllexport) int32_t da_fileops_hide_console(void) {
    HWND hwnd = GetConsoleWindow();
    if (hwnd == NULL) return 0;
    DWORD pids[4];
    DWORD count = GetConsoleProcessList(pids, 4u);
    // Only hide a console that was created solely for this process (double-click,
    // Explorer shortcut, separate console). A terminal shared with the shell stays.
    if (count != 1u) return 0;
    ShowWindow(hwnd, SW_HIDE);
    FreeConsole();
    return 1;
}

typedef struct DaFindWindow {
    DWORD pid;
    HWND best;
    LONG best_area;
} DaFindWindow;

static BOOL CALLBACK da_find_main_proc(HWND hwnd, LPARAM lp) {
    DaFindWindow *ctx = (DaFindWindow *)(void *)lp;
    DWORD pid = 0u;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid) return TRUE;
    if (GetWindow(hwnd, GW_OWNER) != NULL) return TRUE;
    WCHAR title[64];
    title[0] = 0;
    GetWindowTextW(hwnd, title, 64);
    if (title[0] == 0) return TRUE;
    RECT r;
    if (!GetWindowRect(hwnd, &r)) return TRUE;
    LONG w = r.right - r.left;
    LONG h = r.bottom - r.top;
    LONG area = (w > 0 && h > 0) ? w * h : 0;
    if (area > ctx->best_area) {
        ctx->best_area = area;
        ctx->best = hwnd;
    }
    return TRUE;
}

static HWND da_find_main_window(void) {
    DaFindWindow ctx;
    ctx.pid = GetCurrentProcessId();
    ctx.best = NULL;
    ctx.best_area = 0;
    EnumWindows(da_find_main_proc, (LPARAM)(void *)&ctx);
    return ctx.best;
}

static HICON da_make_diamond_icon(int size, int draw_diamond) {
    if (size < 8 || size > 256) return NULL;
    BITMAPV5HEADER bi;
    memset(&bi, 0, sizeof bi);
    bi.bV5Size = (DWORD)sizeof(BITMAPV5HEADER);
    bi.bV5Width = size;
    bi.bV5Height = -size;
    bi.bV5Planes = 1u;
    bi.bV5BitCount = 32u;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000u;
    bi.bV5GreenMask = 0x0000FF00u;
    bi.bV5BlueMask = 0x000000FFu;
    bi.bV5AlphaMask = 0xFF000000u;
    HDC hdc = CreateCompatibleDC(NULL);
    if (hdc == NULL) return NULL;
    void *bits = NULL;
    HBITMAP color = CreateDIBSection(hdc, (BITMAPINFO *)(void *)&bi, DIB_RGB_COLORS, &bits, NULL, 0u);
    if (color == NULL || bits == NULL) {
        if (color != NULL) DeleteObject(color);
        DeleteDC(hdc);
        return NULL;
    }
    memset(bits, 0, (size_t)size * (size_t)size * 4u);
    if (draw_diamond) {
        uint8_t *px = (uint8_t *)bits;
        double center = (double)size * 0.5;
        double radius = (double)size * 0.42;
        int y;
        for (y = 0; y < size; y++) {
            int x;
            for (x = 0; x < size; x++) {
                double dx0 = (double)x + 0.5 - center;
                double dy0 = (double)y + 0.5 - center;
                double dx = dx0 < 0.0 ? -dx0 : dx0;
                double dy = dy0 < 0.0 ? -dy0 : dy0;
                double cov = radius + 0.65 - (dx + dy);
                if (cov <= 0.0) continue;
                if (cov > 1.0) cov = 1.0;
                double t = ((double)y + 0.5) / (double)size;
                double r = 255.0 + (220.0 - 255.0) * t;
                double g = 66.0 + (31.0 - 66.0) * t;
                double b = 88.0 + (58.0 - 88.0) * t;
                size_t off = ((size_t)y * (size_t)size + (size_t)x) * 4u;
                px[off + 0u] = (uint8_t)(b * cov + 0.5);
                px[off + 1u] = (uint8_t)(g * cov + 0.5);
                px[off + 2u] = (uint8_t)(r * cov + 0.5);
                px[off + 3u] = (uint8_t)(255.0 * cov + 0.5);
            }
        }
    }
    size_t stride = (((size_t)size + 15u) / 16u) * 2u;
    uint8_t *zero_bits = (uint8_t *)calloc(1u, stride * (size_t)size);
    HBITMAP mask = zero_bits != NULL ? CreateBitmap(size, size, 1u, 1u, zero_bits) : NULL;
    free(zero_bits);
    HICON icon = NULL;
    if (mask != NULL) {
        ICONINFO ii;
        memset(&ii, 0, sizeof ii);
        ii.fIcon = TRUE;
        ii.hbmMask = mask;
        ii.hbmColor = color;
        icon = CreateIconIndirect(&ii);
        DeleteObject(mask);
    }
    DeleteObject(color);
    DeleteDC(hdc);
    return icon;
}

static HICON da_make_solid_icon(int size, uint8_t r, uint8_t g, uint8_t b) {
    if (size < 8 || size > 64) return NULL;
    BITMAPV5HEADER bi;
    memset(&bi, 0, sizeof bi);
    bi.bV5Size = (DWORD)sizeof(BITMAPV5HEADER);
    bi.bV5Width = size;
    bi.bV5Height = -size;
    bi.bV5Planes = 1u;
    bi.bV5BitCount = 32u;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000u;
    bi.bV5GreenMask = 0x0000FF00u;
    bi.bV5BlueMask = 0x000000FFu;
    bi.bV5AlphaMask = 0xFF000000u;
    HDC hdc = CreateCompatibleDC(NULL);
    if (hdc == NULL) return NULL;
    void *bits = NULL;
    HBITMAP color = CreateDIBSection(hdc, (BITMAPINFO *)(void *)&bi, DIB_RGB_COLORS, &bits, NULL, 0u);
    if (color == NULL || bits == NULL) {
        if (color != NULL) DeleteObject(color);
        DeleteDC(hdc);
        return NULL;
    }
    uint8_t *px = (uint8_t *)bits;
    size_t count = (size_t)size * (size_t)size;
    size_t i;
    for (i = 0; i < count; i++) {
        px[i * 4u + 0u] = b;
        px[i * 4u + 1u] = g;
        px[i * 4u + 2u] = r;
        px[i * 4u + 3u] = 255u;
    }
    size_t stride = (((size_t)size + 15u) / 16u) * 2u;
    uint8_t *zero_bits = (uint8_t *)calloc(1u, stride * (size_t)size);
    HBITMAP mask = zero_bits != NULL ? CreateBitmap(size, size, 1u, 1u, zero_bits) : NULL;
    free(zero_bits);
    HICON icon = NULL;
    if (mask != NULL) {
        ICONINFO ii;
        memset(&ii, 0, sizeof ii);
        ii.fIcon = TRUE;
        ii.hbmMask = mask;
        ii.hbmColor = color;
        icon = CreateIconIndirect(&ii);
        DeleteObject(mask);
    }
    DeleteObject(color);
    DeleteDC(hdc);
    return icon;
}

static HWND g_chrome_hwnd = NULL;
static int32_t g_chrome_theme = -1;
static HICON g_icon_big = NULL;
static HICON g_icon_blank_dark = NULL;
static HICON g_icon_blank_light = NULL;

static void da_ensure_icons(void) {
    if (g_icon_big == NULL) g_icon_big = da_make_diamond_icon(48, 1);
    if (g_icon_blank_dark == NULL) g_icon_blank_dark = da_make_solid_icon(16, 0x09, 0x09, 0x0B);
    if (g_icon_blank_light == NULL) g_icon_blank_light = da_make_solid_icon(16, 0xF4, 0xEE, 0xE8);
}

__declspec(dllexport) int32_t da_fileops_window_chrome(int32_t dark) {
    HWND hwnd = g_chrome_hwnd;
    if (hwnd == NULL || !IsWindow(hwnd)) {
        hwnd = da_find_main_window();
        if (hwnd == NULL) return 0;
        g_chrome_hwnd = hwnd;
        g_chrome_theme = -1;
    }
    if (g_chrome_theme == dark) return 1;

    da_ensure_icons();
    const BOOL use_dark = dark ? TRUE : FALSE;
    const COLORREF caption = dark ? RGB(0x09, 0x09, 0x0B) : RGB(0xF4, 0xEE, 0xE8);
    const COLORREF text = dark ? RGB(0xF4, 0xF4, 0xF5) : RGB(0x1A, 0x11, 0x18);
    const COLORREF edge = dark ? RGB(0x09, 0x09, 0x0B) : RGB(0xF4, 0xEE, 0xE8);

    // Windows 11: exact caption/text/border colours. Windows 10: dark/light
    // immersive title bar fallback through the legacy attribute id 19.
    HRESULT hr = DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &use_dark, sizeof use_dark);
    if (FAILED(hr)) hr = DwmSetWindowAttribute(hwnd, 19u, &use_dark, sizeof use_dark);
    const HRESULT cap_hr = DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &caption, sizeof caption);
    (void)hr;
    if (SUCCEEDED(cap_hr)) {
        (void)DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR, &text, sizeof text);
        (void)DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &edge, sizeof edge);
    }

    // No application icon in the native title bar: WS_EX_DLGMODALFRAME drops
    // the small caption icon while keeping the system minimize/maximize/close
    // buttons, and a solid small icon matching the caption is a fallback for
    // Windows builds that still reserve and draw the 16px slot.
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if ((ex & WS_EX_DLGMODALFRAME) == 0) {
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex | WS_EX_DLGMODALFRAME);
    }
    if (g_icon_big != NULL) {
        SendMessageW(hwnd, WM_SETICON, (WPARAM)ICON_BIG, (LPARAM)g_icon_big);
        SetClassLongPtrW(hwnd, GCLP_HICON, (LONG_PTR)g_icon_big);
    }
    HICON blank = dark ? g_icon_blank_dark : g_icon_blank_light;
    if (blank != NULL) {
        SendMessageW(hwnd, WM_SETICON, (WPARAM)ICON_SMALL, (LPARAM)blank);
        SetClassLongPtrW(hwnd, GCLP_HICONSM, (LONG_PTR)blank);
    }
    // Nudge the non-client frame to repaint after attribute/icon changes.
    SetWindowPos(hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    g_chrome_theme = dark;
    return 1;
}
