#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <hidsdi.h>
#include <hidpi.h>

#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "ds5_hid_output.h"
#include "ds5_paths.h"

static wchar_t g_log_path[MAX_PATH];

static void watchdog_log(const char *fmt, ...)
{
    HANDLE file = CreateFileW(g_log_path, FILE_APPEND_DATA,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return;
    char line[512];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(line, sizeof line - 2, fmt, args);
    va_end(args);
    if (n < 0)
        n = 0;
    if (n > (int)sizeof line - 2)
        n = (int)sizeof line - 2;
    line[n++] = '\r';
    line[n++] = '\n';
    DWORD written = 0;
    WriteFile(file, line, (DWORD)n, &written, NULL);
    CloseHandle(file);
}

static int send_quiet(HANDLE handle, const HIDP_CAPS *caps, int improved, unsigned sequence)
{
    uint8_t report[128] = {0};
    DWORD length = caps->OutputReportByteLength;
    if (length < 48 || length > sizeof report)
        length = 48;
    report[0] = 0x02;
    report[1] = improved ? 0x0E : 0x0D;
    report[2] = 0x40;
    if (improved)
        report[39] = 0x04;
    uint8_t bluetooth[DS5_BT_EFFECT_SIZE];
    uint8_t *output = report;
    if (caps->InputReportByteLength != 64 && length == sizeof bluetooth) {
        ds5_bt_effect_report(bluetooth, report, sequence);
        output = bluetooth;
    } else if (HidD_SetOutputReport(handle, report, length)) {
        return 1;
    }
    DWORD written = 0;
    return WriteFile(handle, output, length, &written, NULL) &&
           written == length;
}

static int release_dualsense(void)
{
    GUID guid;
    HidD_GetHidGuid(&guid);
    HDEVINFO set = SetupDiGetClassDevsW(&guid, NULL, NULL,
                                       DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE)
        return 0;
    int released = 0;
    for (DWORD index = 0; !released; index++) {
        SP_DEVICE_INTERFACE_DATA ifd = {.cbSize = sizeof ifd};
        if (!SetupDiEnumDeviceInterfaces(set, NULL, &guid, index, &ifd))
            break;
        DWORD needed = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &ifd, NULL, 0, &needed, NULL);
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER)
            continue;
        SP_DEVICE_INTERFACE_DETAIL_DATA_W *detail = calloc(1, needed);
        if (!detail)
            break;
        detail->cbSize = sizeof *detail;
        if (!SetupDiGetDeviceInterfaceDetailW(set, &ifd, detail, needed, NULL,
                                             NULL)) {
            free(detail);
            continue;
        }
        HANDLE h = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                               OPEN_EXISTING, 0, NULL);
        HIDD_ATTRIBUTES attributes = {.Size = sizeof attributes};
        PHIDP_PREPARSED_DATA preparsed = NULL;
        HIDP_CAPS caps = {0};
        if (h != INVALID_HANDLE_VALUE &&
            HidD_GetAttributes(h, &attributes) &&
            attributes.VendorID == 0x054C &&
            (attributes.ProductID == 0x0CE6 ||
             attributes.ProductID == 0x0DF2) &&
            HidD_GetPreparsedData(h, &preparsed) && preparsed &&
            HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS &&
            caps.OutputReportByteLength >= 48) {
            int improved = 1;
            uint8_t fw[64] = {0};
            fw[0] = 0x20;
            if (HidD_GetFeature(h, fw, sizeof fw))
                improved = ((fw[44] | fw[45] << 8) >= 0x0224);
            for (int i = 0; i < 3; i++) {
                released |= send_quiet(h, &caps, improved, (unsigned)i);
                Sleep(40);
            }
        }
        if (preparsed)
            HidD_FreePreparsedData(preparsed);
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
        free(detail);
    }
    SetupDiDestroyDeviceInfoList(set);
    return released;
}

int main(int argc, char **argv)
{
    ds5_data_path(g_log_path, MAX_PATH, L"ds5_watchdog.log");
    DWORD pid = argc > 1 ? (DWORD)strtoul(argv[1], NULL, 10) : 0;
    wchar_t owner_name[64];
    swprintf(owner_name, 64, L"Local\\TotKDualSenseWatchdog-%lu", (unsigned long)pid);
    HANDLE owner = CreateMutexW(NULL, FALSE, owner_name);
    if (!owner)
        return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(owner);
        return 0;
    }
    watchdog_log("watching pid %lu", pid);
    HANDLE process = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : NULL;
    if (process) {
        WaitForSingleObject(process, INFINITE);
        CloseHandle(process);
    } else {
        Sleep(1500);
    }
    Sleep(100);
    int released = 0;
    for (int i = 0; i < 10 && !(released = release_dualsense()); i++)
        Sleep(200);
    watchdog_log("process ended; trigger release %s", released ? "sent" : "failed");
    CloseHandle(owner);
    return 0;
}
