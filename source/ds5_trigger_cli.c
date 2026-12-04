#include "ds5_controller.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static void set_effect(DS5Controller *c, int right, int enabled, float force)
{
    uint8_t e[11] = {0};
    if (enabled) {
        e[0] = 0x01;
        e[1] = 0;
        e[2] = (uint8_t)(force * 255.0f);
    }
    ds5_controller_set_trigger_override(c, right, enabled ? e : NULL);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fputs("usage: ds5_trigger_test <l2|r2|both|clear-l2|clear-r2|clear-all> [seconds] [force]\n",
              stderr);
        return 2;
    }
    double seconds = argc > 2 ? strtod(argv[2], NULL) : 10.0;
    if (seconds <= 0 || seconds > 60)
        seconds = 10.0;
    float force = argc > 3 ? (float)strtod(argv[3], NULL) : 0.42f;
    if (force < 0.05f || force > 1.0f)
        force = 0.42f;

    DS5Controller *controller = ds5_controller_create();
    if (!controller) {
        fputs("controller worker unavailable\n", stderr);
        return 1;
    }
    Sleep(900);
    DS5Status status;
    ds5_controller_get_status(controller, &status);
    if (!status.connected) {
        fputs("DualSense not connected\n", stderr);
        ds5_controller_destroy(controller);
        return 1;
    }
    if (!strcmp(argv[1], "l2"))
        set_effect(controller, 0, 1, force);
    else if (!strcmp(argv[1], "r2"))
        set_effect(controller, 1, 1, force);
    else if (!strcmp(argv[1], "both")) {
        set_effect(controller, 0, 1, force);
        set_effect(controller, 1, 1, force);
    } else if (!strcmp(argv[1], "clear-l2"))
        set_effect(controller, 0, 0, 0);
    else if (!strcmp(argv[1], "clear-r2"))
        set_effect(controller, 1, 0, 0);
    else if (!strcmp(argv[1], "clear-all")) {
        set_effect(controller, 0, 0, 0);
        set_effect(controller, 1, 0, 0);
    } else {
        fputs("unknown command\n", stderr);
        ds5_controller_destroy(controller);
        return 2;
    }
    printf("%s applied at %.0f%% force; %.1f s\n", argv[1], force * 100.0f, seconds);
    Sleep((DWORD)(seconds * 1000.0));
    set_effect(controller, 0, 0, 0);
    set_effect(controller, 1, 0, 0);
    Sleep(150);
    ds5_controller_destroy(controller);
    return 0;
}
