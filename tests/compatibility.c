#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "ds5_controller.h"
#include "ds5_hid_output.h"
#include "ds5_paths.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_bluetooth_report(void)
{
    const uint8_t usb[DS5_USB_EFFECT_SIZE] = {0x02, 0x0e, 0x40, 0x12, 0x34};
    uint8_t report[DS5_BT_EFFECT_SIZE];
    ds5_bt_effect_report(report, usb, 31);
    assert(report[0] == 0x31 && report[1] == 0xf0 && report[2] == 0x10);
    assert(memcmp(report + 3, usb + 1, sizeof usb - 1) == 0);
    const uint8_t expected_crc[] = {0x1c, 0xda, 0xef, 0xcf};
    assert(memcmp(report + sizeof report - sizeof expected_crc, expected_crc, sizeof expected_crc) == 0);
}

static void test_game_selection(const wchar_t *fixture)
{
    wchar_t saved[MAX_PATH];
    assert(!ds5_game_path_load(saved, MAX_PATH));
    assert(!ds5_game_path_save(L"totk.exe"));
    assert(ds5_game_path_valid(fixture));
    assert(ds5_game_path_save(fixture));
    assert(ds5_game_path_load(saved, MAX_PATH));
    assert(wcscmp(saved, fixture) == 0);
}

static void test_config(void)
{
    wchar_t path[MAX_PATH];
    assert(ds5_controller_config_path(path, MAX_PATH));
    DS5Config config;
    assert(ds5_controller_config_read(path, &config) == -1);
    assert(config.version == DS5_CONFIG_VERSION);
    assert(ds5_controller_config_write(path, &config));
    config.master = 0.73f;
    assert(ds5_controller_config_write(path, &config));
    DS5Config reloaded;
    assert(ds5_controller_config_read(path, &reloaded) == 1);
    assert(reloaded.master == config.master);
}

int wmain(int argc, wchar_t **argv)
{
    assert(argc == 2);
    test_bluetooth_report();
    test_game_selection(argv[1]);
    test_config();
    puts("Bluetooth CRC, Unicode game path, profile creation and profile persistence passed.");
    return 0;
}
