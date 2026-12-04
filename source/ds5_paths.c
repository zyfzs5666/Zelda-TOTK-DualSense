#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

#include "ds5_paths.h"

int ds5_data_path(wchar_t *path, int capacity, const wchar_t *name)
{
    wchar_t local[MAX_PATH], directory[MAX_PATH];
    DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (capacity <= 0 || !length || length >= MAX_PATH)
        return 0;
    int count = swprintf(directory, MAX_PATH, L"%ls\\TotKDualSenseHaptics", local);
    if (count <= 0 || count >= MAX_PATH)
        return 0;
    if (!CreateDirectoryW(directory, NULL)) {
        DWORD attributes = GetFileAttributesW(directory);
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY))
            return 0;
    }
    count = swprintf(path, capacity, L"%ls\\%ls", directory, name);
    return count > 0 && count < capacity;
}

int ds5_module_directory(wchar_t *path, int capacity, const void *address)
{
    HMODULE module = NULL;
    if (capacity <= 0 || (address && !GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            (LPCWSTR)address, &module)))
        return 0;
    DWORD length = GetModuleFileNameW(module, path, capacity);
    if (!length || length >= (DWORD)capacity)
        return 0;
    wchar_t *separator = wcsrchr(path, L'\\');
    if (!separator)
        return 0;
    separator[1] = 0;
    return 1;
}

int ds5_game_path_valid(const wchar_t *path)
{
    const wchar_t *file = wcsrchr(path, L'\\');
    if (!file || _wcsicmp(file + 1, L"totk.exe") != 0)
        return 0;
    DWORD attributes = GetFileAttributesW(path);
    DWORD type = 0;
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY) &&
           GetBinaryTypeW(path, &type) && type == SCS_64BIT_BINARY;
}

int ds5_game_path_load(wchar_t *path, int capacity)
{
    wchar_t settings[MAX_PATH];
    if (capacity <= 1 || !ds5_data_path(settings, MAX_PATH, L"launcher.ini"))
        return 0;
    DWORD length = GetPrivateProfileStringW(L"Game", L"Executable", L"", path, capacity, settings);
    return length && length < (DWORD)capacity - 1 && ds5_game_path_valid(path);
}

int ds5_game_path_save(const wchar_t *path)
{
    wchar_t settings[MAX_PATH];
    if (!ds5_game_path_valid(path) || !ds5_data_path(settings, MAX_PATH, L"launcher.ini"))
        return 0;

    /* An INI with a Unicode BOM makes the Windows profile API preserve all paths. */
    HANDLE file = CreateFileW(settings, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                              CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file != INVALID_HANDLE_VALUE) {
        const wchar_t bom = 0xFEFF;
        DWORD written = 0;
        BOOL ok = WriteFile(file, &bom, sizeof bom, &written, NULL) && written == sizeof bom;
        CloseHandle(file);
        if (!ok) {
            DeleteFileW(settings);
            return 0;
        }
    } else if (GetLastError() != ERROR_FILE_EXISTS) {
        return 0;
    }
    return WritePrivateProfileStringW(L"Game", L"Executable", path, settings);
}
