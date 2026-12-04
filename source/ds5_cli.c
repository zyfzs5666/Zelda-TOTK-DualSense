#include "ds5_controller.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static void wait_connected(DS5Controller *c, int millis)
{
    DS5Status status;
    for (int waited = 0; waited < millis; waited += 50) {
        ds5_controller_get_status(c, &status);
        if (status.connected)
            return;
        Sleep(50);
    }
}

static void print_status(DS5Controller *c)
{
    DS5Status status;
    ds5_controller_get_status(c, &status);
    printf("connected: %s\n", status.connected ? "yes" : "no");
    if (!status.connected) {
        if (status.last_error[0])
            printf("last error: %s (Win32 %lu)\n", status.last_error,
                   (unsigned long)status.last_win32_error);
        return;
    }
    printf("product: %ls\n", status.product);
    printf("manufacturer: %ls\n", status.manufacturer);
    printf("connection: %s\n", status.usb ? "USB" : "Bluetooth or unknown");
    printf("haptics: %s\n", status.pcm_output ? "48 kHz USB PCM" : "HID compatibility");
    printf("firmware: 0x%04X\n", status.firmware_version);
    printf("reports: input=%d output=%d feature=%d\n",
           status.input_report_size, status.output_report_size,
           status.feature_report_size);
    printf("vibration mode: %s\n", status.improved_vibration ? "improved" : "legacy");
    printf("reports sent: %llu\n", (unsigned long long)status.reports_sent);
    printf("reconnects: %d\n", status.reconnect_count);
    printf("path: %ls\n", status.path);
    if (status.last_error[0])
        printf("last error: %s (Win32 %lu)\n", status.last_error,
               (unsigned long)status.last_win32_error);
}

static int parse_test(const char *name)
{
    if (!strcmp(name, "left")) return DS5_TEST_LEFT;
    if (!strcmp(name, "right")) return DS5_TEST_RIGHT;
    if (!strcmp(name, "both")) return DS5_TEST_BOTH;
    if (!strcmp(name, "low")) return DS5_TEST_LOW_PULSES;
    if (!strcmp(name, "high")) return DS5_TEST_HIGH_DETAIL;
    if (!strcmp(name, "rain")) return DS5_TEST_RAIN;
    if (!strcmp(name, "horse")) return DS5_TEST_HORSE;
    if (!strcmp(name, "explosion")) return DS5_TEST_EXPLOSION;
    return -1;
}

int main(int argc, char **argv)
{
    SetConsoleOutputCP(CP_UTF8);
    DS5Controller *controller = ds5_controller_create();
    if (!controller) {
        fputs("Cannot start controller worker.\n", stderr);
        return 1;
    }
    wait_connected(controller, 3000);
    Sleep(350);
    print_status(controller);
    if (argc < 2) {
        ds5_controller_destroy(controller);
        return 0;
    }

    if (!strcmp(argv[1], "--test") && argc >= 3) {
        int test = parse_test(argv[2]);
        if (test < 0) {
            fputs("Unknown test. Use left, right, both, low, high, rain, horse or explosion.\n", stderr);
            ds5_controller_destroy(controller);
            return 2;
        }
        ds5_controller_play_test(controller, test);
        Sleep(5200);
    } else if (!strcmp(argv[1], "--native") && argc >= 5) {
        unsigned long low = strtoul(argv[2], NULL, 0);
        unsigned long high = strtoul(argv[3], NULL, 0);
        unsigned long duration = strtoul(argv[4], NULL, 0);
        ds5_controller_native_rumble(controller, (uint16_t)low, (uint16_t)high,
                                     (uint32_t)duration);
        Sleep(duration + 100);
    } else if (!strcmp(argv[1], "--stop")) {
        ds5_controller_stop(controller);
        Sleep(200);
    } else if (!strcmp(argv[1], "--triggers") && argc >= 3) {
        DS5Config config;
        ds5_controller_get_config(controller, &config);
        int mode = !strcmp(argv[2], "off") ? DS5_TRIGGER_OFF :
                   !strcmp(argv[2], "section") ? DS5_TRIGGER_SECTION_EXPERIMENTAL :
                   DS5_TRIGGER_CONTINUOUS;
        config.left_trigger.enabled = mode != DS5_TRIGGER_OFF;
        config.right_trigger.enabled = mode != DS5_TRIGGER_OFF;
        config.left_trigger.mode = (uint8_t)mode;
        config.right_trigger.mode = (uint8_t)mode;
        config.left_trigger.force = config.right_trigger.force = 0.55f;
        config.left_trigger.start = config.right_trigger.start = 0.16f;
        config.left_trigger.end = config.right_trigger.end = 0.72f;
        ds5_controller_set_config(controller, &config);
        printf("trigger mode: %s. Hold L2 and R2; resetting in 6 seconds.\n", argv[2]);
        Sleep(6000);
        config.left_trigger.enabled = 0;
        config.right_trigger.enabled = 0;
        config.left_trigger.mode = config.right_trigger.mode = DS5_TRIGGER_OFF;
        ds5_controller_set_config(controller, &config);
        Sleep(120);
    } else if (!strcmp(argv[1], "--save")) {
        printf("save config: %s\n",
               ds5_controller_config_save(controller) ? "ok" : "failed");
    } else if (!strcmp(argv[1], "--load")) {
        printf("load config: %s\n",
               ds5_controller_config_load(controller) ? "ok" : "failed");
    } else if (!strcmp(argv[1], "--reset-triggers")) {
        uint8_t off[11] = {0};
        ds5_controller_set_trigger_override(controller, 0, off);
        ds5_controller_set_trigger_override(controller, 1, off);
        Sleep(100);
    } else {
        fputs("Commands: --test <name>, --native <left> <right> <ms>, --triggers <continuous|section|off>, --stop, --save, --load, --reset-triggers\n", stderr);
        ds5_controller_destroy(controller);
        return 2;
    }
    ds5_controller_destroy(controller);
    return 0;
}
