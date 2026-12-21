import type { KeyboardLayout, KeyboardMetadata } from "./metadata"

type Keycap = [sensor: number, legend: string, width?: number]

// Use the HE30 Pro editor's six-row geometry as an illustration. HE36 sensor
// indices are preserved; this is not a measured HE36 physical layout.
const rows: Keycap[][] = [
  [
    [0, "Esc"],
    [30, "F1"],
    [31, "F2"],
    [32, "F3"],
    [33, "F4"],
    [34, "F5"],
    [35, "F6"],
  ],
  [
    [29, "`"],
    [1, "1"],
    [2, "2"],
    [3, "3"],
    [4, "4"],
    [5, "5"],
    [6, "6"],
  ],
  [
    [7, "Tab", 1.5],
    [8, "Q"],
    [9, "W"],
    [10, "E"],
    [11, "R"],
    [12, "T"],
  ],
  [
    [13, "Caps", 1.75],
    [14, "A"],
    [15, "S"],
    [16, "D"],
    [17, "F"],
    [18, "G"],
  ],
  [
    [19, "Shift", 2.25],
    [20, "Z"],
    [21, "X"],
    [22, "C"],
    [23, "V"],
    [24, "B"],
  ],
  [
    [25, "Ctrl", 1.25],
    [26, "Fn", 1.25],
    [27, "Alt", 1.25],
    [28, "Space", 2.75],
  ],
]

export const he36ReferenceLayout: KeyboardLayout = {
  labels: [],
  keymap: rows.map((row) =>
    row.map(([key, , w = 1]) => ({ key, w, h: 1, x: 0, y: 0 })),
  ),
}

export const he36KeyLegends = new Map(
  rows.flat().map(([key, legend]) => [key, legend]),
)

export function usesHE36ReferenceLayout(metadata: KeyboardMetadata) {
  return (
    metadata.he36LedConfig &&
    metadata.numKeys === he36KeyLegends.size &&
    metadata.layout.keymap.length === 0
  )
}
