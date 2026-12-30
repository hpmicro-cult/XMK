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

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "config.h"

#ifdef LAMPARRAY_ENABLE
void lamp_array_reset(void);
bool lamp_array_is_host_mode(void);
void lamp_array_get_report(uint8_t report_id, uint8_t report_type, uint8_t **data, uint32_t *len);
void lamp_array_set_report(uint8_t report_id, uint8_t report_type, const uint8_t *report, uint32_t report_len);
uint8_t lamp_array_get_active_buffer(void);
void lamp_array_get_host_color(uint8_t buffer, uint16_t lamp_id, uint8_t *red, uint8_t *green, uint8_t *blue);
#endif
