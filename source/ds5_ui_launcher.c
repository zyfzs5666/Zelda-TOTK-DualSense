#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <commdlg.h>

#include <stdio.h>
#include <string.h>
#include <wchar.h>

#include "ds5_ipc.h"
#include "ds5_paths.h"

static wchar_t g_log_path[MAX_PATH];

static void log_line(const wchar_t *format, ...)
{
    HANDLE file = CreateFileW(g_log_path, FILE_APPEND_DATA,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return;
    wchar_t line[2048];
    va_list args;
    va_start(args, format);
    int n = vswprintf(line, 2048, format, args);
    va_end(args);
    if (n < 0)
        n = 0;
    if (n > 2046)
        n = 2046;
    line[n++] = L'\r';
    line[n++] = L'\n';
    char utf8[sizeof line * 2];
    int length = WideCharToMultiByte(CP_UTF8, 0, line, n, utf8, sizeof utf8, NULL, NULL);
    DWORD written = 0;
    if (length > 0)
        WriteFile(file, utf8, (DWORD)length, &written, NULL);
    CloseHandle(file);
}

static DWORD find_totk(const wchar_t *selected)
{
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return 0;
    PROCESSENTRY32W entry = {.dwSize = sizeof entry};
    DWORD pid = 0;
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (!_wcsicmp(entry.szExeFile, L"totk.exe")) {
                HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
                if (process) {
                    wchar_t path[MAX_PATH];
                    DWORD length = MAX_PATH;
                    if (QueryFullProcessImageNameW(process, 0, path, &length) &&
                        _wcsicmp(path, selected) == 0)
                        pid = entry.th32ProcessID;
                    CloseHandle(process);
                    if (pid)
                        break;
                }
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return pid;
}

static BOOL CALLBACK close_control_panel_window(HWND window, LPARAM parameter)
{
    (void)parameter;
    wchar_t title[256];
    GetClassNameW(window, title, 256);
    if (wcscmp(title, L"TotKDualSenseHapticsWindow") == 0)
        PostMessageW(window, WM_CLOSE, 0, 0);
    return TRUE;
}

static void release_standalone_hid(void)
{
    EnumWindows(close_control_panel_window, 0);
    for (int i = 0; i < 20; i++) {
        Sleep(50);
        HANDLE owner = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE,
                                  L"Local\\TotKDualSenseHidOwnerV1");
        if (!owner)
            return;
        DWORD wait = WaitForSingleObject(owner, 0);
        if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED)
            ReleaseMutex(owner);
        CloseHandle(owner);
        if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED)
            return;
    }
}

static int inject(DWORD pid, const wchar_t *dll)
{
    HANDLE process = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                                 PROCESS_VM_OPERATION | PROCESS_VM_WRITE |
                                 PROCESS_VM_READ,
                                 FALSE, pid);
    if (!process) {
        log_line(L"OpenProcess failed: %lu", GetLastError());
        return 0;
    }
    SIZE_T bytes = (wcslen(dll) + 1) * sizeof(wchar_t);
    void *remote = VirtualAllocEx(process, NULL, bytes, MEM_COMMIT | MEM_RESERVE,
                                  PAGE_READWRITE);
    if (!remote) {
        log_line(L"VirtualAllocEx failed: %lu", GetLastError());
        CloseHandle(process);
        return 0;
    }
    int ok = 0;
    if (WriteProcessMemory(process, remote, dll, bytes, NULL)) {
        FARPROC load = GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
        HANDLE thread = CreateRemoteThread(process, NULL, 0,
                                           (LPTHREAD_START_ROUTINE)load, remote, 0,
                                           NULL);
        if (thread) {
            DWORD wait = WaitForSingleObject(thread, 15000);
            DWORD module = 0;
            if (wait == WAIT_OBJECT_0 && GetExitCodeThread(thread, &module))
                ok = module != 0;
            if (wait != WAIT_OBJECT_0)
                remote = NULL; /* The game can still be reading the path. */
            log_line(L"LoadLibraryW module result: %lu", module);
            CloseHandle(thread);
        } else {
            log_line(L"CreateRemoteThread failed: %lu", GetLastError());
        }
    } else {
        log_line(L"WriteProcessMemory failed: %lu", GetLastError());
    }
    if (remote)
        VirtualFreeEx(process, remote, 0, MEM_RELEASE);
    CloseHandle(process);
    return ok;
}

static void start_control_panel(const wchar_t *path)
{
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    wchar_t command[MAX_PATH + 4];
    swprintf(command, MAX_PATH + 4, L"\"%ls\"", path);
    if (CreateProcessW(path, command, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else {
        log_line(L"control panel start failed: %lu", GetLastError());
    }
}

static void start_watchdog(const wchar_t *directory, DWORD pid)
{
    wchar_t path[MAX_PATH], command[MAX_PATH + 32];
    swprintf(path, MAX_PATH, L"%lsTotKDualSenseWatchdog.exe", directory);
    swprintf(command, MAX_PATH + 32, L"\"%ls\" %lu", path, pid);
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    if (CreateProcessW(path, command, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL,
                       directory, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        log_line(L"trigger watchdog started for pid=%lu", pid);
    } else {
        log_line(L"trigger watchdog start failed: %lu", GetLastError());
    }
}

static int pick_game(wchar_t *exe)
{
    exe[0] = 0;
    OPENFILENAMEW picker = {
        .lStructSize = sizeof picker,
        .lpstrFilter = L"TotK Recomp (totk.exe)\0totk.exe\0",
        .lpstrFile = exe,
        .nMaxFile = MAX_PATH,
        .lpstrTitle = L"Select TotK Recomp 0.5.0+afae80c9 (totk.exe) / 选择游戏程序",
        .Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT
    };
    if (!GetOpenFileNameW(&picker))
        return 0;
    if (!ds5_game_path_valid(exe)) {
        MessageBoxW(NULL, L"Select the 64-bit TotK Recomp totk.exe.\n请选择 64 位 TotK Recomp 的 totk.exe。",
                    L"TotK DualSense", MB_ICONERROR);
        return 0;
    }
    if (!ds5_game_path_save(exe))
        MessageBoxW(NULL, L"Could not save the game path. Select it again next time.\n无法保存游戏路径，下次启动时需要重新选择。",
                    L"TotK DualSense", MB_ICONWARNING);
    return 1;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR arguments, int show)
{
    (void)instance;
    (void)previous;
    (void)show;

    /* The kernel releases this handle when the launcher exits. */
    HANDLE launcher = CreateMutexW(NULL, FALSE, L"Local\\TotKDualSenseGameLauncherV1");
    if (launcher && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(launcher);
        return 0;
    }

    wchar_t directory[MAX_PATH], dll[MAX_PATH], gui[MAX_PATH], exe[MAX_PATH];
    if (!ds5_module_directory(directory, MAX_PATH, NULL) ||
        wcslen(directory) >= MAX_PATH - 32) {
        MessageBoxW(NULL, L"Move the extracted files to a shorter folder path.\n请将解压后的文件移到路径较短的目录。",
                    L"TotK DualSense", MB_ICONERROR);
        return 1;
    }
    swprintf(dll, MAX_PATH, L"%lsds5_bridge.dll", directory);
    swprintf(gui, MAX_PATH, L"%lsTotKDualSenseHaptics.exe", directory);
    ds5_data_path(g_log_path, MAX_PATH, L"ds5_game_launcher.log");
    if (GetFileAttributesW(dll) == INVALID_FILE_ATTRIBUTES ||
        GetFileAttributesW(gui) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(NULL, L"Extract the whole ZIP before launching.\n请完整解压 ZIP 后再启动。",
                    L"TotK DualSense", MB_ICONERROR);
        return 1;
    }
    if ((!wcscmp(arguments, L"--select-game") || (GetAsyncKeyState(VK_SHIFT) & 0x8000) ||
         !ds5_game_path_load(exe, MAX_PATH)) && !pick_game(exe))
        return 0;
    log_line(L"launcher start");

    if (ds5_ipc_wait_ready(0)) {
        log_line(L"bridge already running");
        DWORD running_pid = find_totk(exe);
        if (!running_pid) {
            MessageBoxW(NULL, L"Close the other TotK Recomp session before starting this game.\n请先退出另一份 TotK Recomp。",
                        L"TotK DualSense", MB_ICONWARNING);
            return 1;
        }
        if (running_pid)
            start_watchdog(directory, running_pid);
        start_control_panel(gui);
        return 0;
    }

    release_standalone_hid();

    DWORD pid = find_totk(exe);
    HANDLE process = NULL;
    if (!pid) {
        wchar_t work[MAX_PATH], command[MAX_PATH + 8];
        wcscpy(work, exe);
        wcsrchr(work, L'\\')[1] = 0;
        swprintf(command, MAX_PATH + 8, L"\"%ls\"", exe);
        STARTUPINFOW si = {.cb = sizeof si};
        PROCESS_INFORMATION pi;
        if (!CreateProcessW(exe, command, NULL, NULL, FALSE, 0, NULL, work, &si, &pi)) {
            log_line(L"game start failed: %lu", GetLastError());
            MessageBoxW(NULL, L"TotK Recomp did not launch. Open totk.exe directly to check its setup.\n游戏未启动，请直接打开 totk.exe 检查游戏安装。",
                        L"TotK DualSense", MB_ICONERROR);
            return 2;
        }
        pid = pi.dwProcessId;
        process = pi.hProcess;
        CloseHandle(pi.hThread);
        log_line(L"game started, pid=%lu", pid);
        Sleep(1800);
    }

    DWORD exit_code = STILL_ACTIVE;
    if (process && (!GetExitCodeProcess(process, &exit_code) || exit_code != STILL_ACTIVE)) {
        CloseHandle(process);
        log_line(L"game exited before injection, code=%lu", exit_code);
        MessageBoxW(NULL,
                    L"The game exited during startup. Check the logs in the game folder.\n游戏在启动时退出，请检查游戏目录中的日志。",
                    L"TotK DualSense", MB_ICONERROR);
        return 3;
    }
    if (process)
        CloseHandle(process);

    if (!inject(pid, dll)) {
        MessageBoxW(NULL,
                    L"The haptic bridge could not load. Run both programs as the same Windows user at the same privilege level.\n"
                    L"无法载入触觉桥接。请使用同一个 Windows 账户和相同权限运行两个程序。",
                    L"TotK DualSense", MB_ICONWARNING);
        return 4;
    }
    if (!ds5_ipc_wait_ready(5000)) {
        MessageBoxW(NULL,
                    L"The bridge did not start. Check TotK Recomp 0.5.0+afae80c9 and game data 1.2.1, then restart the game.\n"
                    L"桥接未启动。请核对 TotK Recomp 0.5.0+afae80c9 和游戏数据 1.2.1，再重启游戏。",
                    L"TotK DualSense", MB_ICONWARNING);
        return 5;
    }
    log_line(L"bridge ready");
    start_watchdog(directory, pid);
    start_control_panel(gui);
    return 0;
}
