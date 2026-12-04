#include "ds5_hid_output.h"

#include <string.h>

static uint32_t crc32_byte(uint32_t crc, uint8_t byte)
{
    crc ^= byte;
    for (int bit = 0; bit < 8; ++bit)
        crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0);
    return crc;
}

void ds5_bt_effect_report(uint8_t report[DS5_BT_EFFECT_SIZE],
                          const uint8_t usb[DS5_USB_EFFECT_SIZE], unsigned sequence)
{
    memset(report, 0, DS5_BT_EFFECT_SIZE);
    report[0] = 0x31;
    report[1] = (uint8_t)((sequence & 0xfu) << 4);
    report[2] = 0x10;
    memcpy(report + 3, usb + 1, DS5_USB_EFFECT_SIZE - 1);

    const size_t crc_offset = DS5_BT_EFFECT_SIZE - 4;
    uint32_t crc = crc32_byte(UINT32_MAX, 0xa2);
    for (size_t index = 0; index < crc_offset; ++index)
        crc = crc32_byte(crc, report[index]);
    crc = ~crc;
    for (size_t byte = 0; byte < 4; ++byte)
        report[crc_offset + byte] = (uint8_t)(crc >> (8 * byte));
}
