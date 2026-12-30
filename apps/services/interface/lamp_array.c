/* Copyright 2026 @ Keychron (https://www.keychron.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "config.h"

#ifdef LAMPARRAY_ENABLE

#include <string.h>
#include "lamp_array.h"
#include "dynamic_keymap.h"
#include "keycode.h"
#include "rgb_matrix.h"

/* HID LampArray (Usage Page 0x59) feature report IDs, matching the report
 * descriptor in apps/configs/usb_descriptor.c. */
enum {
    LAMP_REPORT_ATTRIBUTES         = 1,
    LAMP_REPORT_REQUEST            = 2,
    LAMP_REPORT_RESPONSE           = 3,
    LAMP_REPORT_MULTI_UPDATE       = 4,
    LAMP_REPORT_RANGE_UPDATE       = 5,
    LAMP_REPORT_CONTROL            = 6,
};

#define LAMP_REPORT_TYPE_FEATURE 3U
#define LAMP_COUNT               RGB_MATRIX_LED_COUNT
#define LAMP_MULTI_SLOTS         8U
#define LAMP_UPDATE_FLAG_COMPLETE 0x01U

#define LAMP_ATTRIBUTES_PAYLOAD_SIZE 22U
#define LAMP_REQUEST_PAYLOAD_SIZE    2U
#define LAMP_RESPONSE_PAYLOAD_SIZE   28U
#define LAMP_MULTI_PAYLOAD_SIZE      (2U + LAMP_MULTI_SLOTS * 2U + LAMP_MULTI_SLOTS * 4U)
#define LAMP_RANGE_PAYLOAD_SIZE      9U
#define LAMP_CONTROL_PAYLOAD_SIZE    1U

/* Geometry derived from the QMK LED grid. 1600 um per grid unit gives a
 * sensible key pitch for the 12-unit row spacing. */
#define LAMP_POSITION_SCALE_UM     1600U
#define LAMP_BOUNDING_BOX_DEPTH_UM 20000U
#define LAMP_ARRAY_KIND_KEYBOARD   1U
#define LAMP_MIN_UPDATE_INTERVAL   5000U
#define LAMP_UPDATE_LATENCY        8000U
#define LAMP_LEVEL_COUNT           255U

#define LAMP_PURPOSE_CONTROL 0x01U
#define LAMP_PURPOSE_ACCENT  0x02U

#define LAMP_RGBI_PACK(r, g, b, i) \
    ((uint32_t)(r) | ((uint32_t)(g) << 8) | ((uint32_t)(b) << 16) | ((uint32_t)(i) << 24))

_Static_assert(LAMP_COUNT <= 0xFFFFU, "LampCount does not fit the attributes report");

static volatile bool lamp_autonomous_mode = true;
static uint16_t      lamp_requested_id;
/* Two packed R,G,B,I buffers per lamp. Update reports accumulate in the
 * inactive buffer and become visible only when LampUpdateComplete arrives,
 * so a host batch is applied to the LEDs as one frame. Aligned 32-bit stores
 * keep individual colors atomic against the RGB task. */
static volatile uint32_t lamp_host_colors[2][LAMP_COUNT];
static volatile uint8_t  lamp_active_buffer;
static bool              lamp_stage_synced = true;

static void put_u16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)(value & 0xFFU);
    p[1] = (uint8_t)(value >> 8);
}

static void put_u32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)(value & 0xFFU);
    p[1] = (uint8_t)((value >> 8) & 0xFFU);
    p[2] = (uint8_t)((value >> 16) & 0xFFU);
    p[3] = (uint8_t)((value >> 24) & 0xFFU);
}

static uint16_t get_u16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static bool lamp_led_has_matrix_position(uint16_t lamp_id, uint8_t *row, uint8_t *col)
{
    for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
        for (uint8_t c = 0; c < MATRIX_COLS; c++) {
            if (g_led_config.matrix_co[r][c] == (uint8_t)lamp_id) {
                if (row) {
                    *row = r;
                }
                if (col) {
                    *col = c;
                }
                return true;
            }
        }
    }
    return false;
}

static uint8_t lamp_input_binding(uint16_t lamp_id)
{
    uint8_t row;
    uint8_t col;

    if (lamp_id > 0xFFU || !lamp_led_has_matrix_position(lamp_id, &row, &col)) {
        return 0;
    }

    uint16_t keycode = dynamic_keymap_get_keycode(0, row, col);
    if (IS_BASIC_KEYCODE(keycode) || IS_MODIFIER_KEYCODE(keycode)) {
        return (uint8_t)keycode;
    }
    return 0;
}

static uint32_t lamp_purposes(uint16_t lamp_id)
{
    if (lamp_led_has_matrix_position(lamp_id, NULL, NULL)) {
        return LAMP_PURPOSE_CONTROL;
    }
    return LAMP_PURPOSE_ACCENT;
}

static void lamp_fill_attributes(uint8_t *p)
{
    uint32_t max_x = 0;
    uint32_t max_y = 0;

    for (uint16_t i = 0; i < LAMP_COUNT; i++) {
        if (g_led_config.point[i].x > max_x) {
            max_x = g_led_config.point[i].x;
        }
        if (g_led_config.point[i].y > max_y) {
            max_y = g_led_config.point[i].y;
        }
    }

    put_u16(p + 0, (uint16_t)LAMP_COUNT);
    put_u32(p + 2, (max_x + 1U) * LAMP_POSITION_SCALE_UM);
    put_u32(p + 6, (max_y + 1U) * LAMP_POSITION_SCALE_UM);
    put_u32(p + 10, LAMP_BOUNDING_BOX_DEPTH_UM);
    put_u32(p + 14, LAMP_ARRAY_KIND_KEYBOARD);
    put_u32(p + 18, LAMP_MIN_UPDATE_INTERVAL);
}

static void lamp_fill_response(uint8_t *p, uint16_t lamp_id)
{
    const led_point_t *point = &g_led_config.point[lamp_id];

    put_u16(p + 0, lamp_id);
    put_u32(p + 2, (uint32_t)point->x * LAMP_POSITION_SCALE_UM);
    put_u32(p + 6, (uint32_t)point->y * LAMP_POSITION_SCALE_UM);
    put_u32(p + 10, 0U);
    put_u32(p + 14, LAMP_UPDATE_LATENCY);
    put_u32(p + 18, lamp_purposes(lamp_id));
    p[22] = (uint8_t)LAMP_LEVEL_COUNT;
    p[23] = (uint8_t)LAMP_LEVEL_COUNT;
    p[24] = (uint8_t)LAMP_LEVEL_COUNT;
    p[25] = (uint8_t)LAMP_LEVEL_COUNT;
    p[26] = 1U;
    p[27] = lamp_input_binding(lamp_id);
}

static const uint8_t *lamp_report_payload(uint8_t report_id, const uint8_t *report, uint32_t report_len, uint32_t expected_len)
{
    if (report_len == expected_len + 1U && report[0] == report_id) {
        return report + 1;
    }
    if (report_len == expected_len) {
        return report;
    }
    return NULL;
}

void lamp_array_reset(void)
{
    lamp_autonomous_mode = true;
    lamp_requested_id = 0;
    for (uint8_t b = 0; b < 2U; b++) {
        for (uint16_t i = 0; i < LAMP_COUNT; i++) {
            lamp_host_colors[b][i] = 0U;
        }
    }
    lamp_active_buffer = 0U;
    lamp_stage_synced = true;
}

bool lamp_array_is_host_mode(void)
{
    return !lamp_autonomous_mode;
}

static uint8_t lamp_stage_prepare(void)
{
    uint8_t active = lamp_active_buffer;
    uint8_t stage = active ^ 1U;

    if (!lamp_stage_synced) {
        for (uint16_t i = 0; i < LAMP_COUNT; i++) {
            lamp_host_colors[stage][i] = lamp_host_colors[active][i];
        }
        lamp_stage_synced = true;
    }
    return stage;
}

static void lamp_stage_commit(uint8_t flags)
{
    if (flags & LAMP_UPDATE_FLAG_COMPLETE) {
        lamp_active_buffer ^= 1U;
        lamp_stage_synced = false;
    }
}

void lamp_array_get_report(uint8_t report_id, uint8_t report_type, uint8_t **data, uint32_t *len)
{
    if (!len) {
        return;
    }
    if (!data || !*data || report_type != LAMP_REPORT_TYPE_FEATURE) {
        *len = 0;
        return;
    }

    uint8_t *buf = *data;

    switch (report_id) {
        case LAMP_REPORT_ATTRIBUTES:
            buf[0] = LAMP_REPORT_ATTRIBUTES;
            lamp_fill_attributes(buf + 1);
            *len = 1U + LAMP_ATTRIBUTES_PAYLOAD_SIZE;
            break;
        case LAMP_REPORT_REQUEST:
            buf[0] = LAMP_REPORT_REQUEST;
            put_u16(buf + 1, lamp_requested_id);
            *len = 1U + LAMP_REQUEST_PAYLOAD_SIZE;
            break;
        case LAMP_REPORT_RESPONSE: {
            uint16_t lamp_id = lamp_requested_id;
            if (lamp_id >= LAMP_COUNT) {
                lamp_id = 0;
            }
            buf[0] = LAMP_REPORT_RESPONSE;
            lamp_fill_response(buf + 1, lamp_id);
            lamp_requested_id = (lamp_id + 1U < LAMP_COUNT) ? (uint16_t)(lamp_id + 1U) : 0U;
            *len = 1U + LAMP_RESPONSE_PAYLOAD_SIZE;
            break;
        }
        case LAMP_REPORT_MULTI_UPDATE:
            memset(buf, 0, 1U + LAMP_MULTI_PAYLOAD_SIZE);
            buf[0] = LAMP_REPORT_MULTI_UPDATE;
            *len = 1U + LAMP_MULTI_PAYLOAD_SIZE;
            break;
        case LAMP_REPORT_RANGE_UPDATE:
            memset(buf, 0, 1U + LAMP_RANGE_PAYLOAD_SIZE);
            buf[0] = LAMP_REPORT_RANGE_UPDATE;
            *len = 1U + LAMP_RANGE_PAYLOAD_SIZE;
            break;
        case LAMP_REPORT_CONTROL:
            buf[0] = LAMP_REPORT_CONTROL;
            buf[1] = lamp_autonomous_mode ? 1U : 0U;
            *len = 1U + LAMP_CONTROL_PAYLOAD_SIZE;
            break;
        default:
            *len = 0;
            break;
    }
}

void lamp_array_set_report(uint8_t report_id, uint8_t report_type, const uint8_t *report, uint32_t report_len)
{
    if (!report || report_type != LAMP_REPORT_TYPE_FEATURE) {
        return;
    }

    switch (report_id) {
        case LAMP_REPORT_REQUEST: {
            const uint8_t *p = lamp_report_payload(report_id, report, report_len, LAMP_REQUEST_PAYLOAD_SIZE);
            if (!p) {
                return;
            }
            uint16_t requested = get_u16(p);
            lamp_requested_id = (requested < LAMP_COUNT) ? requested : 0U;
            break;
        }
        case LAMP_REPORT_MULTI_UPDATE: {
            const uint8_t *p = lamp_report_payload(report_id, report, report_len, LAMP_MULTI_PAYLOAD_SIZE);
            if (!p || lamp_autonomous_mode) {
                return;
            }
            uint8_t count = p[0];
            uint8_t flags = p[1];
            if (count == 0 || count > LAMP_MULTI_SLOTS) {
                return;
            }
            for (uint8_t i = 0; i < count; i++) {
                uint16_t lamp_id = get_u16(p + 2U + (uint32_t)i * 2U);
                if (lamp_id >= LAMP_COUNT) {
                    return;
                }
                for (uint8_t j = 0; j < i; j++) {
                    if (get_u16(p + 2U + (uint32_t)j * 2U) == lamp_id) {
                        return;
                    }
                }
            }
            uint8_t stage = lamp_stage_prepare();
            for (uint8_t i = 0; i < count; i++) {
                uint16_t lamp_id = get_u16(p + 2U + (uint32_t)i * 2U);
                const uint8_t *rgbi = p + 2U + LAMP_MULTI_SLOTS * 2U + (uint32_t)i * 4U;
                lamp_host_colors[stage][lamp_id] = LAMP_RGBI_PACK(rgbi[0], rgbi[1], rgbi[2], rgbi[3]);
            }
            lamp_stage_commit(flags);
            break;
        }
        case LAMP_REPORT_RANGE_UPDATE: {
            const uint8_t *p = lamp_report_payload(report_id, report, report_len, LAMP_RANGE_PAYLOAD_SIZE);
            if (!p || lamp_autonomous_mode) {
                return;
            }
            uint8_t  flags = p[0];
            uint16_t start = get_u16(p + 1);
            uint16_t end = get_u16(p + 3);
            if (start > end || start >= LAMP_COUNT || end >= LAMP_COUNT) {
                return;
            }
            const uint8_t *rgbi = p + 5;
            uint32_t       packed = LAMP_RGBI_PACK(rgbi[0], rgbi[1], rgbi[2], rgbi[3]);
            uint8_t        stage = lamp_stage_prepare();
            for (uint16_t lamp_id = start; lamp_id <= end; lamp_id++) {
                lamp_host_colors[stage][lamp_id] = packed;
            }
            lamp_stage_commit(flags);
            break;
        }
        case LAMP_REPORT_CONTROL: {
            const uint8_t *p = lamp_report_payload(report_id, report, report_len, LAMP_CONTROL_PAYLOAD_SIZE);
            if (!p) {
                return;
            }
            bool new_autonomous = p[0] != 0;
            if (new_autonomous == lamp_autonomous_mode) {
                return;
            }
            if (!new_autonomous) {
                uint8_t active = lamp_active_buffer;
                for (uint16_t i = 0; i < LAMP_COUNT; i++) {
                    uint8_t red;
                    uint8_t green;
                    uint8_t blue;
                    rgb_matrix_get_rendered_color((int)i, &red, &green, &blue);
                    lamp_host_colors[active][i] = LAMP_RGBI_PACK(red, green, blue, 255U);
                }
                lamp_stage_synced = false;
            }
            /* Publish the completed snapshot before switching modes. */
            lamp_autonomous_mode = new_autonomous;
            break;
        }
        default:
            break;
    }
}

uint8_t lamp_array_get_active_buffer(void)
{
    return lamp_active_buffer;
}

void lamp_array_get_host_color(uint8_t buffer, uint16_t lamp_id, uint8_t *red, uint8_t *green, uint8_t *blue)
{
    if (buffer > 1U || lamp_id >= LAMP_COUNT || !red || !green || !blue) {
        if (red) {
            *red = 0;
        }
        if (green) {
            *green = 0;
        }
        if (blue) {
            *blue = 0;
        }
        return;
    }

    uint32_t packed = lamp_host_colors[buffer][lamp_id];
    uint16_t intensity = (uint16_t)(packed >> 24);
    *red = (uint8_t)(((uint16_t)(packed & 0xFFU) * intensity) / LAMP_LEVEL_COUNT);
    *green = (uint8_t)(((uint16_t)((packed >> 8) & 0xFFU) * intensity) / LAMP_LEVEL_COUNT);
    *blue = (uint8_t)(((uint16_t)((packed >> 16) & 0xFFU) * intensity) / LAMP_LEVEL_COUNT);
}

#endif /* LAMPARRAY_ENABLE */
