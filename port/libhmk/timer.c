/*
 * HE36 Reloaded - libhmk hardware port for the HE36 (CH32V305RBT6).
 *
 * This program is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include "hardware/hardware.h"

#include "he36_mailbox.h"
#include "he36_platform.h"

void timer_init(void)
{
    he36_tick_init();
    g_he36_mailbox.boot_stage = 2u;
}

uint32_t timer_read(void) { return he36_millis(); }
