#include <windows.h>

#include <cstdint>
#include <cstring>
#include <cwchar>

#define WINCAP_API extern "C" __declspec(dllexport)
#define WINCAP_ARRAY_COUNT(value) (sizeof(value) / sizeof((value)[0]))

constexpr DWORD kProcessQueryLimitedInformation = 0x1000;
constexpr wchar_t kEventHookReady[] = L"CaptureHook_HookReady";
constexpr wchar_t kShmemHookInfo[] = L"CaptureHook_HookInfo";
constexpr DWORD kGcMappingFlags = FILE_MAP_READ | FILE_MAP_WRITE;

enum class CaptureType : int {
    Memory = 0,
    Texture = 1,
};

#pragma pack(push, 8)
struct D3D8Offsets {
    uint32_t present;
};

struct D3D9Offsets {
    uint32_t present;
    uint32_t present_ex;
    uint32_t present_swap;
    uint32_t d3d9_clsoff;
    uint32_t is_d3d9ex_clsoff;
};

struct D3D12Offsets {
    uint32_t execute_command_lists;
};

struct DXGIOffsets {
    uint32_t present;
    uint32_t resize;
    uint32_t present1;
};

struct DXGIOffsets2 {
    uint32_t release;
};

struct DDrawOffsets {
    uint32_t surface_create;
    uint32_t surface_restore;
    uint32_t surface_release;
    uint32_t surface_unlock;
    uint32_t surface_blt;
    uint32_t surface_flip;
    uint32_t surface_set_palette;
    uint32_t palette_set_entries;
};

struct GraphicsOffsets {
    D3D8Offsets d3d8;
    D3D9Offsets d3d9;
    DXGIOffsets dxgi;
    DDrawOffsets ddraw;
    DXGIOffsets2 dxgi2;
    D3D12Offsets d3d12;
};

struct HookInfo {
    uint32_t hook_ver_major;
    uint32_t hook_ver_minor;
    CaptureType type;
    uint32_t window;
    uint32_t format;
    uint32_t cx;
    uint32_t cy;
    uint32_t unused_base_cx;
    uint32_t unused_base_cy;
    uint32_t pitch;
    uint32_t map_id;
    uint32_t map_size;
    bool flip;
    uint64_t frame_interval;
    bool unused_use_scale;
    bool force_shmem;
    bool capture_overlay;
    bool allow_srgb_alias;
    GraphicsOffsets offsets;
    uint32_t reserved[126];
};
#pragma pack(pop)

static_assert(sizeof(HookInfo) == 648, "OBS hook_info ABI changed");

struct WinCapWindowInfo {
    uintptr_t hwnd;
    uint32_t pid;
    uint32_t thread_id;
    int is_64_bit;
    wchar_t title[512];
};

struct WinCapHookStatus {
    int hook_info_found;
    int ready;
    int capture_type;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t format;
    uint32_t map_id;
    uint32_t map_size;
    int flip;
    int force_shmem;
};

struct WinCapFrameInfo {
    uint32_t width;
    uint32_t height;
    uint32_t stride;
};

static void named_object(wchar_t *buffer, size_t count, const wchar_t *prefix, uint32_t pid)
{
    _snwprintf_s(buffer, count, _TRUNCATE, L"%s%lu", prefix, static_cast<unsigned long>(pid));
}

static bool process_is_64_bit(uint32_t pid)
{
    HANDLE process = OpenProcess(kProcessQueryLimitedInformation, FALSE, pid);
    if (!process)
        return sizeof(void *) == 8;

    BOOL wow64 = FALSE;
    BOOL ok = IsWow64Process(process, &wow64);
    CloseHandle(process);
    return ok ? !wow64 : sizeof(void *) == 8;
}

WINCAP_API int wc_get_window_info(uintptr_t hwnd_value, WinCapWindowInfo *out)
{
    if (!out)
        return ERROR_INVALID_PARAMETER;

    HWND hwnd = reinterpret_cast<HWND>(hwnd_value);
    DWORD pid = 0;
    DWORD tid = GetWindowThreadProcessId(hwnd, &pid);
    if (!tid || !pid)
        return static_cast<int>(GetLastError());

    ZeroMemory(out, sizeof(*out));
    out->hwnd = hwnd_value;
    out->pid = pid;
    out->thread_id = tid;
    out->is_64_bit = process_is_64_bit(pid) ? 1 : 0;
    GetWindowTextW(hwnd, out->title, static_cast<int>(WINCAP_ARRAY_COUNT(out->title)));
    return 0;
}

struct FindContext {
    const wchar_t *needle;
    uintptr_t hwnd;
};

static BOOL CALLBACK enum_windows_proc(HWND hwnd, LPARAM lparam)
{
    auto *ctx = reinterpret_cast<FindContext *>(lparam);
    if (!IsWindowVisible(hwnd))
        return TRUE;

    wchar_t title[512] = {};
    GetWindowTextW(hwnd, title, static_cast<int>(WINCAP_ARRAY_COUNT(title)));
    if (wcsstr(title, ctx->needle)) {
        ctx->hwnd = reinterpret_cast<uintptr_t>(hwnd);
        return FALSE;
    }
    return TRUE;
}

WINCAP_API int wc_find_window_by_title(const wchar_t *title_contains, uintptr_t *hwnd_out)
{
    if (!title_contains || !hwnd_out)
        return ERROR_INVALID_PARAMETER;

    FindContext ctx{title_contains, 0};
    EnumWindows(enum_windows_proc, reinterpret_cast<LPARAM>(&ctx));
    *hwnd_out = ctx.hwnd;
    return ctx.hwnd ? 0 : ERROR_NOT_FOUND;
}

WINCAP_API int wc_probe_hook(uint32_t pid, WinCapHookStatus *out)
{
    if (!out)
        return ERROR_INVALID_PARAMETER;
    ZeroMemory(out, sizeof(*out));

    wchar_t name[64] = {};
    named_object(name, WINCAP_ARRAY_COUNT(name), kShmemHookInfo, pid);

    HANDLE mapping = OpenFileMappingW(kGcMappingFlags, FALSE, name);
    if (!mapping)
        return 0;

    out->hook_info_found = 1;
    auto *info = static_cast<HookInfo *>(
        MapViewOfFile(mapping, kGcMappingFlags, 0, 0, sizeof(HookInfo)));
    if (!info) {
        CloseHandle(mapping);
        return static_cast<int>(GetLastError());
    }

    out->capture_type = static_cast<int>(info->type);
    out->width = info->cx;
    out->height = info->cy;
    out->pitch = info->pitch;
    out->format = info->format;
    out->map_id = info->map_id;
    out->map_size = info->map_size;
    out->flip = info->flip ? 1 : 0;
    out->force_shmem = info->force_shmem ? 1 : 0;

    UnmapViewOfFile(info);
    CloseHandle(mapping);

    named_object(name, WINCAP_ARRAY_COUNT(name), kEventHookReady, pid);
    HANDLE ready = OpenEventW(SYNCHRONIZE, FALSE, name);
    if (ready) {
        out->ready = WaitForSingleObject(ready, 0) == WAIT_OBJECT_0 ? 1 : 0;
        CloseHandle(ready);
    }
    return 0;
}

WINCAP_API int wc_capture_window_bgra(uintptr_t hwnd_value, uint8_t *buffer, uint32_t buffer_size, WinCapFrameInfo *out)
{
    if (!buffer || !out)
        return ERROR_INVALID_PARAMETER;

    HWND hwnd = reinterpret_cast<HWND>(hwnd_value);
    RECT rect = {};
    if (!GetClientRect(hwnd, &rect))
        return static_cast<int>(GetLastError());

    uint32_t width = static_cast<uint32_t>(rect.right - rect.left);
    uint32_t height = static_cast<uint32_t>(rect.bottom - rect.top);
    if (!width || !height)
        return ERROR_INVALID_WINDOW_HANDLE;

    uint32_t stride = width * 4;
    uint32_t required = stride * height;
    out->width = width;
    out->height = height;
    out->stride = stride;
    if (buffer_size < required)
        return ERROR_INSUFFICIENT_BUFFER;

    HDC window_dc = GetDC(hwnd);
    if (!window_dc)
        return static_cast<int>(GetLastError());

    HDC memory_dc = CreateCompatibleDC(window_dc);
    if (!memory_dc) {
        ReleaseDC(hwnd, window_dc);
        return static_cast<int>(GetLastError());
    }

    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = static_cast<LONG>(width);
    bi.bmiHeader.biHeight = -static_cast<LONG>(height);
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void *bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(memory_dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap || !bits) {
        DeleteDC(memory_dc);
        ReleaseDC(hwnd, window_dc);
        return static_cast<int>(GetLastError());
    }

    HGDIOBJ old_bitmap = SelectObject(memory_dc, bitmap);
    BOOL captured = PrintWindow(hwnd, memory_dc, PW_RENDERFULLCONTENT);
    if (!captured) {
        POINT origin = {0, 0};
        ClientToScreen(hwnd, &origin);
        captured = BitBlt(memory_dc, 0, 0, static_cast<int>(width), static_cast<int>(height), window_dc, 0, 0,
                          SRCCOPY | CAPTUREBLT);
        (void)origin;
    }

    int result = 0;
    if (captured) {
        memcpy(buffer, bits, required);
    } else {
        result = static_cast<int>(GetLastError());
        if (!result)
            result = ERROR_CAN_NOT_COMPLETE;
    }

    SelectObject(memory_dc, old_bitmap);
    DeleteObject(bitmap);
    DeleteDC(memory_dc);
    ReleaseDC(hwnd, window_dc);
    return result;
}
