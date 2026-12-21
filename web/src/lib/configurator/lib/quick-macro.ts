import { Keycode } from "$lib/libhmk/keycodes"
import {
  HMK_MACRO_NODE_NONE,
  HMK_MacroAction,
  HMK_MAX_MACRO_DELAY,
  type HMK_MacroNode,
} from "$lib/libhmk/macro"

const keys = [
  ...Array.from({ length: 26 }, (_, i) => Keycode.KC_A + i),
  ...Array.from({ length: 10 }, (_, i) => Keycode.KC_1 + i),
  Keycode.KC_GRAVE,
  Keycode.KC_MINUS,
  Keycode.KC_EQUAL,
  Keycode.KC_LEFT_BRACKET,
  Keycode.KC_RIGHT_BRACKET,
  Keycode.KC_BACKSLASH,
  Keycode.KC_SEMICOLON,
  Keycode.KC_QUOTE,
  Keycode.KC_COMMA,
  Keycode.KC_DOT,
  Keycode.KC_SLASH,
]
const whitespace: Record<string, number> = {
  " ": Keycode.KC_SPACE,
  "\t": Keycode.KC_TAB,
  "\n": Keycode.KC_ENTER,
}
const plain = "abcdefghijklmnopqrstuvwxyz1234567890`-=[]\\;',./"
const shifted = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()~_+{}|:"<>?'

export function textToMacro(
  text: string,
  delay: number,
  prefix: HMK_MacroNode[] = [],
): HMK_MacroNode[] {
  if (!Number.isInteger(delay) || delay < 0 || delay > HMK_MAX_MACRO_DELAY) {
    throw new Error(`Enter a whole delay from 0 to ${HMK_MAX_MACRO_DELAY} ms.`)
  }
  const nodes: HMK_MacroNode[] = []
  const add = (keycode: number, action: HMK_MacroAction, delay = 0) =>
    nodes.push({ keycode, action, delay, next: HMK_MACRO_NODE_NONE })
  const inheritedShift = new Set<number>()
  for (const node of prefix) {
    if (
      node.keycode !== Keycode.KC_LEFT_SHIFT &&
      node.keycode !== Keycode.KC_RIGHT_SHIFT
    )
      continue
    if (node.action === HMK_MacroAction.PRESS) inheritedShift.add(node.keycode)
    else if (node.action !== HMK_MacroAction.NONE)
      inheritedShift.delete(node.keycode)
  }
  const shiftHeld = new Set(inheritedShift)
  for (const character of text.replace(/\r\n?/g, "\n")) {
    const shiftedIndex = shifted.indexOf(character)
    const needsShift = shiftedIndex >= 0
    const key = needsShift
      ? keys[shiftedIndex]
      : (keys[plain.indexOf(character)] ?? whitespace[character])
    if (key === undefined) {
      throw new Error(
        `The US keyboard layout cannot type ${JSON.stringify(character)}.`,
      )
    }
    if (needsShift && !shiftHeld.size) {
      const modifier = [...inheritedShift][0] ?? Keycode.KC_LEFT_SHIFT
      add(modifier, HMK_MacroAction.PRESS)
      shiftHeld.add(modifier)
    } else if (!needsShift) {
      for (const modifier of shiftHeld) add(modifier, HMK_MacroAction.RELEASE)
      shiftHeld.clear()
    }
    add(key, HMK_MacroAction.TAP, delay)
  }
  for (const modifier of shiftHeld) {
    if (!inheritedShift.has(modifier)) add(modifier, HMK_MacroAction.RELEASE)
  }
  for (const modifier of inheritedShift) {
    if (!shiftHeld.has(modifier)) add(modifier, HMK_MacroAction.PRESS)
  }
  return nodes
}
