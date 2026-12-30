/* Copyright 2025 @ Keychron (https://www.keychron.com)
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

#include <stdbool.h>
#include <stdint.h>

static bool rgb_flash_flag;

bool rgb_flash_flg_get(void)
{
    return rgb_flash_flag;
}

void rgb_flash_flg_set(bool val)
{
    rgb_flash_flag = val;
}

bool factory_mode_get(void)
{
    return false;
}

void factory_mode_set(bool val)
{
    (void)val;
}

uint8_t factory_test_backlight_mode_get(void)
{
    return 0;
}
