#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>

#define WINCAP_API extern "C" __declspec(dllexport)
#define WINCAP_ARRAY_COUNT(value) (sizeof(value) / sizeof((value)[0]))

constexpr DWORD kProcessQueryLimitedInformation = 0x1000;
constexpr wchar_t kEventHookReady[] = L"CaptureHook_HookReady";
constexpr wchar_t kEventHookInit[] = L"CaptureHook_Initialize";
constexpr wchar_t kEventHookStop[] = L"CaptureHook_Stop";
constexpr wchar_t kEventHookRestart[] = L"CaptureHook_Restart";
constexpr wchar_t kEventHookExit[] = L"CaptureHook_Exit";
constexpr wchar_t kHookKeepAlive[] = L"CaptureHook_KeepAlive";
constexpr wchar_t kShmemHookInfo[] = L"CaptureHook_HookInfo";
constexpr wchar_t kShmemTexture[] = L"CaptureHook_Texture";
constexpr wchar_t kMutexTexture1[] = L"CaptureHook_TextureMutex1";
constexpr wchar_t kMutexTexture2[] = L"CaptureHook_TextureMutex2";
constexpr DWORD kGcMappingFlags = FILE_MAP_READ | FILE_MAP_WRITE;
constexpr wchar_t kDefaultObsCaptureDir[] = L"C:\\Program Files\\obs-studio\\data\\obs-plugins\\win-capture";
static wchar_t g_last_error_stage[128] = L"";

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

struct ShmemData {
    volatile int last_tex;
    uint32_t tex1_offset;
    uint32_t tex2_offset;
};

struct ShtexData {
    uint32_t tex_handle;
};

struct ObsHookSession {
    HWND hwnd = nullptr;
    DWORD pid = 0;
    DWORD thread_id = 0;
    HANDLE injector_process = nullptr;
    HANDLE hook_info_mapping = nullptr;
    HookInfo *hook_info = nullptr;
    HANDLE hook_restart = nullptr;
    HANDLE hook_init = nullptr;
    HANDLE hook_ready = nullptr;
    HANDLE hook_stop = nullptr;
    HANDLE hook_exit = nullptr;
    HANDLE keepalive_mutex = nullptr;
    HANDLE texture_mutexes[2] = {nullptr, nullptr};
    HANDLE texture_mapping = nullptr;
    uint8_t *texture_view = nullptr;
    uint32_t texture_map_id = 0;
    uint32_t texture_map_size = 0;
    ID3D11Device *d3d11_device = nullptr;
    ID3D11DeviceContext *d3d11_context = nullptr;
    ID3D11Texture2D *shared_texture = nullptr;
    ID3D11Texture2D *staging_texture = nullptr;
    uint32_t shared_handle = 0;
    uint32_t staging_width = 0;
    uint32_t staging_height = 0;
};

static void named_object(wchar_t *buffer, size_t count, const wchar_t *prefix, uint32_t pid)
{
    _snwprintf_s(buffer, count, _TRUNCATE, L"%s%lu", prefix, static_cast<unsigned long>(pid));
}

static void texture_object(wchar_t *buffer, size_t count, HWND hwnd, uint32_t map_id)
{
    HWND top = GetAncestor(hwnd, GA_ROOT);
    _snwprintf_s(buffer, count, _TRUNCATE, L"%s_%I64u_%u", kShmemTexture,
                 static_cast<uint64_t>(reinterpret_cast<uintptr_t>(top)), map_id);
}

static void close_handle(HANDLE &handle)
{
    if (handle) {
        CloseHandle(handle);
        handle = nullptr;
    }
}

static void set_stage(const wchar_t *stage)
{
    wcsncpy_s(g_last_error_stage, stage ? stage : L"", _TRUNCATE);
}

static void release_d3d(ObsHookSession *session)
{
    if (!session)
        return;
    if (session->staging_texture) {
        session->staging_texture->Release();
        session->staging_texture = nullptr;
    }
    if (session->shared_texture) {
        session->shared_texture->Release();
        session->shared_texture = nullptr;
    }
    if (session->d3d11_context) {
        session->d3d11_context->Release();
        session->d3d11_context = nullptr;
    }
    if (session->d3d11_device) {
        session->d3d11_device->Release();
        session->d3d11_device = nullptr;
    }
    session->shared_handle = 0;
    session->staging_width = 0;
    session->staging_height = 0;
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

static int run_process_capture_stdout(const wchar_t *command_line, char *buffer, uint32_t buffer_size)
{
    if (!buffer || !buffer_size)
        return ERROR_INVALID_PARAMETER;
    buffer[0] = 0;

    SECURITY_ATTRIBUTES sa = {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (!CreatePipe(&read_pipe, &write_pipe, &sa, 0))
        return static_cast<int>(GetLastError());
    SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

    wchar_t mutable_command[2048] = {};
    wcsncpy_s(mutable_command, command_line, _TRUNCATE);

    STARTUPINFOW si = {};
    PROCESS_INFORMATION pi = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = write_pipe;
    si.hStdError = write_pipe;

    BOOL ok = CreateProcessW(nullptr, mutable_command, nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    close_handle(write_pipe);
    if (!ok) {
        int result = static_cast<int>(GetLastError());
        close_handle(read_pipe);
        return result;
    }

    uint32_t used = 0;
    for (;;) {
        DWORD read = 0;
        char chunk[512];
        BOOL read_ok = ReadFile(read_pipe, chunk, sizeof(chunk), &read, nullptr);
        if (!read_ok || !read)
            break;
        uint32_t copy = read < buffer_size - used - 1 ? read : buffer_size - used - 1;
        if (copy) {
            memcpy(buffer + used, chunk, copy);
            used += copy;
            buffer[used] = 0;
        }
        if (used + 1 >= buffer_size)
            break;
    }

    WaitForSingleObject(pi.hProcess, 10000);
    DWORD exit_code = 0;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    close_handle(pi.hThread);
    close_handle(pi.hProcess);
    close_handle(read_pipe);
    return exit_code == 0 ? 0 : static_cast<int>(exit_code);
}

static uint32_t parse_hex_after(const char *line, const char *key)
{
    const size_t len = strlen(key);
    if (strncmp(line, key, len) != 0 || line[len] != '=')
        return 0;
    return static_cast<uint32_t>(strtoul(line + len + 1, nullptr, 16));
}

static void parse_offsets_output(char *output, GraphicsOffsets &offsets)
{
    char *context = nullptr;
    char *line = strtok_s(output, "\r\n", &context);
    char section[32] = {};
    while (line) {
        while (*line == ' ' || *line == '\t')
            line++;
        if (*line == '[') {
            sscanf_s(line, "[%31[^]]", section, static_cast<unsigned>(sizeof(section)));
        } else if (strcmp(section, "d3d8") == 0) {
            uint32_t value = parse_hex_after(line, "present");
            if (value)
                offsets.d3d8.present = value;
        } else if (strcmp(section, "d3d9") == 0) {
            uint32_t value;
            if ((value = parse_hex_after(line, "present")))
                offsets.d3d9.present = value;
            else if ((value = parse_hex_after(line, "present_ex")))
                offsets.d3d9.present_ex = value;
            else if ((value = parse_hex_after(line, "present_swap")))
                offsets.d3d9.present_swap = value;
            else if ((value = parse_hex_after(line, "d3d9_clsoff")))
                offsets.d3d9.d3d9_clsoff = value;
            else if ((value = parse_hex_after(line, "is_d3d9ex_clsoff")))
                offsets.d3d9.is_d3d9ex_clsoff = value;
        } else if (strcmp(section, "dxgi") == 0) {
            uint32_t value;
            if ((value = parse_hex_after(line, "present")))
                offsets.dxgi.present = value;
            else if ((value = parse_hex_after(line, "present1")))
                offsets.dxgi.present1 = value;
            else if ((value = parse_hex_after(line, "resize")))
                offsets.dxgi.resize = value;
            else if ((value = parse_hex_after(line, "release")))
                offsets.dxgi2.release = value;
        }
        line = strtok_s(nullptr, "\r\n", &context);
    }
}

static int load_obs_offsets(const wchar_t *obs_dir, GraphicsOffsets &offsets)
{
    wchar_t exe[MAX_PATH] = {};
    _snwprintf_s(exe, WINCAP_ARRAY_COUNT(exe), _TRUNCATE, L"%s\\get-graphics-offsets64.exe", obs_dir);
    if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES)
        return ERROR_FILE_NOT_FOUND;

    wchar_t command[2048] = {};
    _snwprintf_s(command, WINCAP_ARRAY_COUNT(command), _TRUNCATE, L"\"%s\"", exe);
    char output[8192] = {};
    int result = run_process_capture_stdout(command, output, sizeof(output));
    if (result)
        return result;
    ZeroMemory(&offsets, sizeof(offsets));
    parse_offsets_output(output, offsets);
    if (!offsets.dxgi.present || !offsets.dxgi.resize)
        return ERROR_INVALID_DATA;
    return 0;
}

static int start_inject_helper(const wchar_t *obs_dir, bool use_safe_inject, DWORD id, HANDLE *process_out)
{
    wchar_t helper[MAX_PATH] = {};
    wchar_t hook[MAX_PATH] = {};
    _snwprintf_s(helper, WINCAP_ARRAY_COUNT(helper), _TRUNCATE, L"%s\\inject-helper64.exe", obs_dir);
    _snwprintf_s(hook, WINCAP_ARRAY_COUNT(hook), _TRUNCATE, L"%s\\graphics-hook64.dll", obs_dir);
    if (GetFileAttributesW(helper) == INVALID_FILE_ATTRIBUTES || GetFileAttributesW(hook) == INVALID_FILE_ATTRIBUTES)
        return ERROR_FILE_NOT_FOUND;

    wchar_t command[4096] = {};
    _snwprintf_s(command, WINCAP_ARRAY_COUNT(command), _TRUNCATE, L"\"%s\" \"%s\" %u %lu", helper, hook,
                 use_safe_inject ? 1U : 0U, static_cast<unsigned long>(id));

    STARTUPINFOW si = {};
    PROCESS_INFORMATION pi = {};
    si.cb = sizeof(si);
    BOOL ok = CreateProcessW(helper, command, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    if (!ok)
        return static_cast<int>(GetLastError());
    close_handle(pi.hThread);
    *process_out = pi.hProcess;
    return 0;
}

static DWORD wait_process_exit(HANDLE process, DWORD timeout_ms)
{
    if (!process)
        return STILL_ACTIVE;
    if (WaitForSingleObject(process, timeout_ms) != WAIT_OBJECT_0)
        return STILL_ACTIVE;
    DWORD exit_code = STILL_ACTIVE;
    GetExitCodeProcess(process, &exit_code);
    return exit_code;
}

static HANDLE wait_open_mapping(const wchar_t *name, DWORD access, DWORD timeout_ms)
{
    const DWORD start = GetTickCount();
    for (;;) {
        HANDLE handle = OpenFileMappingW(access, FALSE, name);
        if (handle)
            return handle;
        if (GetTickCount() - start >= timeout_ms)
            return nullptr;
        Sleep(50);
    }
}

static HANDLE wait_open_event_name(const wchar_t *prefix, DWORD pid, DWORD timeout_ms)
{
    wchar_t name[64] = {};
    named_object(name, WINCAP_ARRAY_COUNT(name), prefix, pid);
    const DWORD start = GetTickCount();
    for (;;) {
        HANDLE handle = OpenEventW(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, name);
        if (handle)
            return handle;
        if (GetTickCount() - start >= timeout_ms)
            return nullptr;
        Sleep(50);
    }
}

static HANDLE create_event_name(const wchar_t *prefix, DWORD pid)
{
    wchar_t name[64] = {};
    named_object(name, WINCAP_ARRAY_COUNT(name), prefix, pid);
    return CreateEventW(nullptr, FALSE, FALSE, name);
}

static HANDLE create_mutex_name(const wchar_t *prefix, DWORD pid)
{
    wchar_t name[64] = {};
    named_object(name, WINCAP_ARRAY_COUNT(name), prefix, pid);
    return CreateMutexW(nullptr, FALSE, name);
}

static HANDLE wait_open_mutex_name(const wchar_t *prefix, DWORD pid, DWORD timeout_ms)
{
    wchar_t name[64] = {};
    named_object(name, WINCAP_ARRAY_COUNT(name), prefix, pid);
    const DWORD start = GetTickCount();
    for (;;) {
        HANDLE handle = OpenMutexW(SYNCHRONIZE, FALSE, name);
        if (handle)
            return handle;
        if (GetTickCount() - start >= timeout_ms)
            return nullptr;
        Sleep(50);
    }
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

WINCAP_API int wc_obs_start_hook(uintptr_t hwnd_value, const wchar_t *obs_dir_value, uintptr_t *session_out)
{
    set_stage(L"start");
    if (!session_out)
        return ERROR_INVALID_PARAMETER;
    *session_out = 0;

    const wchar_t *obs_dir = obs_dir_value && obs_dir_value[0] ? obs_dir_value : kDefaultObsCaptureDir;
    HWND hwnd = reinterpret_cast<HWND>(hwnd_value);
    DWORD pid = 0;
    DWORD tid = GetWindowThreadProcessId(hwnd, &pid);
    if (!tid || !pid)
        return static_cast<int>(GetLastError());
    if (!process_is_64_bit(pid))
        return ERROR_NOT_SUPPORTED;

    auto *session = new ObsHookSession();
    session->hwnd = hwnd;
    session->pid = pid;
    session->thread_id = tid;

    GraphicsOffsets offsets = {};
    set_stage(L"load_offsets");
    int result = load_obs_offsets(obs_dir, offsets);
    if (result)
        goto fail;

    set_stage(L"create_host_objects");
    session->keepalive_mutex = create_mutex_name(kHookKeepAlive, pid);
    session->hook_restart = create_event_name(kEventHookRestart, pid);
    session->hook_stop = create_event_name(kEventHookStop, pid);
    session->hook_init = create_event_name(kEventHookInit, pid);
    session->hook_ready = create_event_name(kEventHookReady, pid);
    session->hook_exit = create_event_name(kEventHookExit, pid);
    session->texture_mutexes[0] = create_mutex_name(kMutexTexture1, pid);
    session->texture_mutexes[1] = create_mutex_name(kMutexTexture2, pid);
    if (!session->keepalive_mutex || !session->hook_restart || !session->hook_stop || !session->hook_init ||
        !session->hook_ready || !session->hook_exit || !session->texture_mutexes[0] || !session->texture_mutexes[1]) {
        result = static_cast<int>(GetLastError());
        goto fail;
    }

    set_stage(L"inject_direct");
    result = start_inject_helper(obs_dir, false, pid, &session->injector_process);
    if (result)
        goto fail;

    wchar_t hook_info_name[64] = {};
    named_object(hook_info_name, WINCAP_ARRAY_COUNT(hook_info_name), kShmemHookInfo, pid);
    set_stage(L"wait_hook_info_direct");
    session->hook_info_mapping = wait_open_mapping(hook_info_name, kGcMappingFlags, 10000);
    if (!session->hook_info_mapping) {
        DWORD direct_exit = wait_process_exit(session->injector_process, 0);
        close_handle(session->injector_process);

        set_stage(L"inject_safe");
        result = start_inject_helper(obs_dir, true, tid, &session->injector_process);
        if (result)
            goto fail;

        PostMessageW(hwnd, WM_NULL, 0, 0);
        SendMessageTimeoutW(hwnd, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 1000, nullptr);
        set_stage(L"wait_hook_info_safe");
        session->hook_info_mapping = wait_open_mapping(hook_info_name, kGcMappingFlags, 10000);
        (void)direct_exit;
    }
    if (!session->hook_info_mapping) {
        result = static_cast<int>(GetLastError() ? GetLastError() : WAIT_TIMEOUT);
        goto fail;
    }

    set_stage(L"map_hook_info");
    session->hook_info = static_cast<HookInfo *>(
        MapViewOfFile(session->hook_info_mapping, kGcMappingFlags, 0, 0, sizeof(HookInfo)));
    if (!session->hook_info) {
        result = static_cast<int>(GetLastError());
        goto fail;
    }

    session->hook_info->offsets = offsets;
    session->hook_info->capture_overlay = false;
    session->hook_info->force_shmem = false;
    session->hook_info->unused_use_scale = false;
    session->hook_info->allow_srgb_alias = true;
    session->hook_info->frame_interval = 0;

    ResetEvent(session->hook_ready);

    set_stage(L"set_restart");
    if (!SetEvent(session->hook_restart)) {
        result = static_cast<int>(GetLastError());
        goto fail;
    }

    set_stage(L"set_init");
    if (!SetEvent(session->hook_init)) {
        result = static_cast<int>(GetLastError());
        goto fail;
    }

    set_stage(L"wait_ready");
    if (WaitForSingleObject(session->hook_ready, 60000) != WAIT_OBJECT_0) {
        result = WAIT_TIMEOUT;
        goto fail;
    }

    set_stage(L"ready");
    *session_out = reinterpret_cast<uintptr_t>(session);
    return 0;

fail:
    if (session) {
        if (session->hook_stop)
            SetEvent(session->hook_stop);
        release_d3d(session);
        if (session->texture_view)
            UnmapViewOfFile(session->texture_view);
        close_handle(session->texture_mapping);
        if (session->hook_info)
            UnmapViewOfFile(session->hook_info);
        close_handle(session->hook_info_mapping);
        close_handle(session->hook_restart);
        close_handle(session->hook_init);
        close_handle(session->hook_ready);
        close_handle(session->hook_stop);
        close_handle(session->hook_exit);
        close_handle(session->keepalive_mutex);
        close_handle(session->texture_mutexes[0]);
        close_handle(session->texture_mutexes[1]);
        close_handle(session->injector_process);
        delete session;
    }
    return result ? result : ERROR_CAN_NOT_COMPLETE;
}

WINCAP_API const wchar_t *wc_last_error_stage(void)
{
    return g_last_error_stage;
}

WINCAP_API void wc_obs_stop_hook(uintptr_t session_value)
{
    auto *session = reinterpret_cast<ObsHookSession *>(session_value);
    if (!session)
        return;
    if (session->hook_stop)
        SetEvent(session->hook_stop);
    release_d3d(session);
    if (session->texture_view)
        UnmapViewOfFile(session->texture_view);
    close_handle(session->texture_mapping);
    if (session->hook_info)
        UnmapViewOfFile(session->hook_info);
    close_handle(session->hook_info_mapping);
    close_handle(session->hook_restart);
    close_handle(session->hook_init);
    close_handle(session->hook_ready);
    close_handle(session->hook_stop);
    close_handle(session->hook_exit);
    close_handle(session->keepalive_mutex);
    close_handle(session->texture_mutexes[0]);
    close_handle(session->texture_mutexes[1]);
    close_handle(session->injector_process);
    delete session;
}

static int ensure_texture_mapping(ObsHookSession *session)
{
    if (!session || !session->hook_info)
        return ERROR_INVALID_PARAMETER;
    if (session->hook_info->type != CaptureType::Memory && session->hook_info->type != CaptureType::Texture)
        return ERROR_NOT_SUPPORTED;

    if (session->texture_view && session->texture_map_id == session->hook_info->map_id &&
        session->texture_map_size == session->hook_info->map_size)
        return 0;

    if (session->texture_view) {
        UnmapViewOfFile(session->texture_view);
        session->texture_view = nullptr;
    }
    close_handle(session->texture_mapping);

    wchar_t texture_name[96] = {};
    texture_object(texture_name, WINCAP_ARRAY_COUNT(texture_name), session->hwnd, session->hook_info->map_id);
    session->texture_mapping = wait_open_mapping(texture_name, kGcMappingFlags, 5000);
    if (!session->texture_mapping)
        return static_cast<int>(GetLastError() ? GetLastError() : WAIT_TIMEOUT);

    session->texture_view = static_cast<uint8_t *>(
        MapViewOfFile(session->texture_mapping, kGcMappingFlags, 0, 0, session->hook_info->map_size));
    if (!session->texture_view)
        return static_cast<int>(GetLastError());

    session->texture_map_id = session->hook_info->map_id;
    session->texture_map_size = session->hook_info->map_size;
    return 0;
}

static int ensure_d3d11(ObsHookSession *session)
{
    if (session->d3d11_device)
        return 0;

    D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0,
    };
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels,
                                   static_cast<UINT>(WINCAP_ARRAY_COUNT(levels)), D3D11_SDK_VERSION,
                                   &session->d3d11_device, &level, &session->d3d11_context);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels,
                               static_cast<UINT>(WINCAP_ARRAY_COUNT(levels)), D3D11_SDK_VERSION,
                               &session->d3d11_device, &level, &session->d3d11_context);
    }
    return SUCCEEDED(hr) ? 0 : static_cast<int>(hr);
}

static int ensure_shared_texture(ObsHookSession *session)
{
    int result = ensure_texture_mapping(session);
    if (result)
        return result;
    result = ensure_d3d11(session);
    if (result)
        return result;

    auto *shtex = reinterpret_cast<ShtexData *>(session->texture_view);
    if (!shtex->tex_handle)
        return ERROR_RETRY;

    if (session->shared_texture && session->shared_handle == shtex->tex_handle &&
        session->staging_width == session->hook_info->cx && session->staging_height == session->hook_info->cy)
        return 0;

    if (session->staging_texture) {
        session->staging_texture->Release();
        session->staging_texture = nullptr;
    }
    if (session->shared_texture) {
        session->shared_texture->Release();
        session->shared_texture = nullptr;
    }

    HRESULT hr = session->d3d11_device->OpenSharedResource(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(shtex->tex_handle)),
                                                          __uuidof(ID3D11Texture2D),
                                                          reinterpret_cast<void **>(&session->shared_texture));
    if (FAILED(hr))
        return static_cast<int>(hr);

    D3D11_TEXTURE2D_DESC desc = {};
    session->shared_texture->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.MiscFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MipLevels = 1;
    desc.ArraySize = 1;

    hr = session->d3d11_device->CreateTexture2D(&desc, nullptr, &session->staging_texture);
    if (FAILED(hr))
        return static_cast<int>(hr);

    session->shared_handle = shtex->tex_handle;
    session->staging_width = session->hook_info->cx;
    session->staging_height = session->hook_info->cy;
    return 0;
}

static int capture_texture_bgra(ObsHookSession *session, uint8_t *buffer, uint32_t buffer_size, WinCapFrameInfo *out)
{
    int result = ensure_shared_texture(session);
    if (result)
        return result;

    HookInfo *info = session->hook_info;
    uint32_t stride = info->cx * 4;
    uint32_t required = stride * info->cy;
    out->width = info->cx;
    out->height = info->cy;
    out->stride = stride;
    if (buffer_size < required)
        return ERROR_INSUFFICIENT_BUFFER;

    session->d3d11_context->CopyResource(session->staging_texture, session->shared_texture);

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    HRESULT hr = session->d3d11_context->Map(session->staging_texture, 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr))
        return static_cast<int>(hr);

    const bool rgba = info->format == DXGI_FORMAT_R8G8B8A8_UNORM || info->format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    for (uint32_t y = 0; y < info->cy; y++) {
        const uint8_t *src = static_cast<const uint8_t *>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch;
        uint8_t *dst = buffer + static_cast<size_t>(y) * stride;
        if (rgba) {
            for (uint32_t x = 0; x < info->cx; x++) {
                dst[x * 4 + 0] = src[x * 4 + 2];
                dst[x * 4 + 1] = src[x * 4 + 1];
                dst[x * 4 + 2] = src[x * 4 + 0];
                dst[x * 4 + 3] = src[x * 4 + 3];
            }
        } else {
            memcpy(dst, src, stride);
        }
    }

    session->d3d11_context->Unmap(session->staging_texture, 0);
    return 0;
}

WINCAP_API int wc_obs_capture_frame_bgra(uintptr_t session_value, uint8_t *buffer, uint32_t buffer_size,
                                         WinCapFrameInfo *out)
{
    auto *session = reinterpret_cast<ObsHookSession *>(session_value);
    if (!session || !buffer || !out)
        return ERROR_INVALID_PARAMETER;

    HookInfo *info = session->hook_info;
    if (info->type == CaptureType::Texture)
        return capture_texture_bgra(session, buffer, buffer_size, out);

    int result = ensure_texture_mapping(session);
    if (result)
        return result;

    if (!info->cx || !info->cy || !info->pitch)
        return ERROR_RETRY;

    uint32_t stride = info->cx * 4;
    uint32_t required = stride * info->cy;
    out->width = info->cx;
    out->height = info->cy;
    out->stride = stride;
    if (buffer_size < required)
        return ERROR_INSUFFICIENT_BUFFER;

    auto *shmem = reinterpret_cast<ShmemData *>(session->texture_view);
    int tex = shmem->last_tex;
    if (tex < 0 || tex > 1)
        return ERROR_RETRY;

    HANDLE mutex = session->texture_mutexes[tex];
    DWORD wait = WaitForSingleObject(mutex, 1000);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED)
        return wait == WAIT_TIMEOUT ? WAIT_TIMEOUT : static_cast<int>(GetLastError());

    uint32_t offset = tex == 0 ? shmem->tex1_offset : shmem->tex2_offset;
    if (offset + static_cast<uint64_t>(info->pitch) * info->cy > session->texture_map_size) {
        ReleaseMutex(mutex);
        return ERROR_INVALID_DATA;
    }

    uint8_t *src = session->texture_view + offset;
    for (uint32_t y = 0; y < info->cy; y++) {
        memcpy(buffer + static_cast<size_t>(y) * stride, src + static_cast<size_t>(y) * info->pitch, stride);
    }
    ReleaseMutex(mutex);
    return 0;
}
