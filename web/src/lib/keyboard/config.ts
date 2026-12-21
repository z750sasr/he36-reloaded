/*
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

import { uint8Schema, uint16Schema } from "$lib/integer"
import { hmkActuationSchema } from "$lib/libhmk/actuation"
import { hmkAdvancedKeySchema } from "$lib/libhmk/advanced-keys"
import { hmkGamepadOptionsSchema } from "$lib/libhmk/gamepad"
import { hmkMacroNodeSchema } from "$lib/libhmk/macro"
import z from "zod"

const keyboardConfigMetadataSchema = z.object({
  version: uint16Schema,
  vendorId: uint16Schema,
  productId: uint16Schema,
})

export const keyboardConfigSchema = z.object({
  timestamp: z.iso.datetime(),
  metadata: keyboardConfigMetadataSchema,
  // Older exports can omit features. Reject invalid supplied fields before
  // the first write instead of silently dropping settings from an import.
  profile: z
    .object({
      keymap: z.array(z.array(uint8Schema)),
      actuationMap: z.array(hmkActuationSchema),
      advancedKeys: z.array(hmkAdvancedKeySchema),
      macros: z.array(hmkMacroNodeSchema),
      gamepadButtons: z.array(uint8Schema),
      gamepadOptions: hmkGamepadOptionsSchema,
      tickRate: uint8Schema,
    })
    .partial()
    .refine(
      (profile) => Object.values(profile).some((field) => field !== undefined),
      "The profile has no recognized settings.",
    ),
})
