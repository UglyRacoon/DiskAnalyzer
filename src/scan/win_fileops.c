// Windows shell helpers for Disk Analyzer: Recycle Bin / permanent delete, open,
// reveal with selection, and drive information. All paths arrive as UTF-8 slices.
#define COBJMACROS
#include <windows.h>
#include <shobjidl_core.h>
#include <shlobj.h>
#include <shellapi.h>
#include <stdint.h>
#include <string.h>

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
