#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "ds5_ipc.h"
#include "ds5_paths.h"

static int inject_dll(DWORD pid, const wchar_t *dll_path)
{
    HANDLE process = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                                 PROCESS_VM_OPERATION | PROCESS_VM_WRITE |
                                 PROCESS_VM_READ,
                                 FALSE, pid);
    if (!process) {
        wprintf(L"Cannot open totk.exe (PID %lu): Win32 %lu\n", pid, GetLastError());
        return 0;
    }
    SIZE_T bytes = (wcslen(dll_path) + 1) * sizeof(wchar_t);
    void *remote = VirtualAllocEx(process, NULL, bytes, MEM_COMMIT | MEM_RESERVE,
                                  PAGE_READWRITE);
    if (!remote) {
        wprintf(L"VirtualAllocEx failed: Win32 %lu\n", GetLastError());
        CloseHandle(process);
        return 0;
    }
    int ok = 0;
    if (WriteProcessMemory(process, remote, dll_path, bytes, NULL)) {
        HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
        FARPROC load = GetProcAddress(kernel, "LoadLibraryW");
        HANDLE thread = CreateRemoteThread(
            process, NULL, 0, (LPTHREAD_START_ROUTINE)load, remote, 0, NULL);
        if (thread) {
            DWORD wait = WaitForSingleObject(thread, 15000);
            DWORD module = 0;
            if (wait == WAIT_OBJECT_0 && GetExitCodeThread(thread, &module))
                ok = module != 0;
            if (!ok)
                wprintf(L"LoadLibraryW in totk.exe failed (%lu).\n", module);
            if (wait != WAIT_OBJECT_0)
                remote = NULL;
            CloseHandle(thread);
        } else {
            wprintf(L"CreateRemoteThread failed: Win32 %lu\n", GetLastError());
        }
    } else {
        wprintf(L"WriteProcessMemory failed: Win32 %lu\n", GetLastError());
    }
    if (remote)
        VirtualFreeEx(process, remote, 0, MEM_RELEASE);
    CloseHandle(process);
    return ok;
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

static void start_gui(const wchar_t *gui)
{
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    wchar_t command[MAX_PATH + 4];
    swprintf(command, MAX_PATH + 4, L"\"%ls\"", gui);
    if (CreateProcessW(gui, command, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        wprintf(L"Control panel started.\n");
    } else {
        wprintf(L"Cannot start control panel: Win32 %lu\n", GetLastError());
    }
}

int wmain(int argc, wchar_t **argv)
{
    SetConsoleOutputCP(CP_UTF8);
    wchar_t directory[MAX_PATH], dll[MAX_PATH], gui[MAX_PATH], exe[MAX_PATH] = {0};
    if (!ds5_module_directory(directory, MAX_PATH, NULL) || wcslen(directory) >= MAX_PATH - 32) {
        fputs("Invalid launcher path.\n", stderr);
        return 1;
    }
    swprintf(dll, MAX_PATH, L"%lsds5_bridge.dll", directory);
    swprintf(gui, MAX_PATH, L"%lsTotKDualSenseHaptics.exe", directory);

    int attach = 0, start_ui = 1;
    for (int i = 1; i < argc; i++) {
        if (!wcscmp(argv[i], L"--attach"))
            attach = 1;
        else if (!wcscmp(argv[i], L"--no-gui"))
            start_ui = 0;
        else if (!wcscmp(argv[i], L"--game") && i + 1 < argc) {
            wchar_t requested[MAX_PATH];
            DWORD count = GetFullPathNameW(argv[++i], MAX_PATH, requested, NULL);
            if (!count || count >= MAX_PATH)
                return 1;
            if (ds5_game_path_valid(requested))
                wcscpy(exe, requested);
            else if (swprintf(exe, MAX_PATH, L"%ls\\totk.exe", requested) <= 0 ||
                     !ds5_game_path_valid(exe)) {
                fputs("Select the 64-bit TotK Recomp totk.exe.\n", stderr);
                return 1;
            }
        } else {
            fputs("Usage: TotKDualSenseLauncher [--game DIRECTORY_OR_EXE] [--attach] [--no-gui]\n", stderr);
            return 1;
        }
    }

    if (!exe[0] && !ds5_game_path_load(exe, MAX_PATH)) {
        fputs("Choose totk.exe in TotKDualSenseGame first, or pass --game.\n", stderr);
        return 2;
    }
    DWORD pid = find_totk(exe);
    if (attach && !pid) {
        fputs("totk.exe is not running.\n", stderr);
        return 2;
    }

    if (!pid) {
        wchar_t work[MAX_PATH], command[MAX_PATH + 8];
        wcscpy(work, exe);
        wcsrchr(work, L'\\')[1] = 0;
        swprintf(command, MAX_PATH + 8, L"\"%ls\"", exe);
        STARTUPINFOW si = {.cb = sizeof si};
        PROCESS_INFORMATION pi;
        if (!CreateProcessW(exe, command, NULL, NULL, FALSE, 0, NULL, work, &si, &pi)) {
            wprintf(L"Cannot start %ls: Win32 %lu\n", exe, GetLastError());
            return 3;
        }
        pid = pi.dwProcessId;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        wprintf(L"totk.exe started (PID %lu), injecting after startup...\n", pid);
        Sleep(1500);
    }

    if (!ds5_ipc_wait_ready(0)) {
        if (!inject_dll(pid, dll)) {
            fputs("DLL injection failed; the game continues with its original SDL output.\n", stderr);
            return 4;
        }
        if (!ds5_ipc_wait_ready(4000)) {
            fputs("Bridge DLL loaded but its IPC heartbeat did not appear.\n", stderr);
            return 5;
        }
    }
    wprintf(L"DualSense bridge ready (PID %lu).\n", pid);
    if (start_ui)
        start_gui(gui);
    return 0;
}
