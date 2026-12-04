#pragma once

#include <stddef.h>
#include <stdint.h>

#define DS5_USB_EFFECT_SIZE 48
#define DS5_BT_EFFECT_SIZE 78

void ds5_bt_effect_report(uint8_t report[DS5_BT_EFFECT_SIZE],
                          const uint8_t usb[DS5_USB_EFFECT_SIZE], unsigned sequence);
