#!/usr/bin/env python3
"""Emit libhmk default keymap and metadata headers for HE36.

Reads the measured key table in bsp/he36/sensor_map.c (the single source of
truth for which key sits at which bank/slot and which HID usage it carries) and
writes the two headers libhmk expects to be generated from keyboard.json:

  port/libhmk/include/he36_keymap.h   DEFAULT_KEYMAPS
  port/libhmk/include/metadata.h      MS_OS_20_GUID, KEYBOARD_METADATA

Nothing here guesses a hardware fact: names, usages and the bank/slot order all
come from sensor_map.c. Run tools/gen_he36_libhmk.py after touching that table.
"""

import argparse
import gzip
import json
import pathlib
import re

ROOT = pathlib.Path(__file__).resolve().parent.parent
MAP_C = ROOT / "bsp" / "he36" / "sensor_map.c"
OUT = ROOT / "port" / "libhmk" / "include"

# Fixed, not random: the Microsoft OS 2.0 descriptor GUID identifies this
# firmware image, so it must be stable across builds.
GUID = "{6F1B2A94-3C7E-4E0D-9A51-8B2E5C0F4D73}"

# key legend -> libhmk keycode
NAMED = {
    "ESC": ("KC_ESCAPE", 0x29),
    "TAB": ("KC_TAB", 0x2B),
    "CAPS": ("KC_CAPS_LOCK", 0x39),
    "LSHIFT": ("KC_LEFT_SHIFT", 0xE1),
    "LCTRL": ("KC_LEFT_CTRL", 0xE0),
    "LALT": ("KC_LEFT_ALT", 0xE2),
    "SPACE": ("KC_SPACE", 0x2C),
    "GRAVE": ("KC_GRAVE", 0x35),
    "FN": ("MO(1)", 0xFFFF),
}


def parse_table():
    text = MAP_C.read_text(encoding="utf-8")
    names = re.search(r"he36_key_name\[HE36_KEY_COUNT\] = \{(.*?)\};", text, re.S)
    hids = re.search(r"he36_key_hid\[HE36_KEY_COUNT\] = \{(.*?)\};", text, re.S)
    if not names or not hids:
        raise SystemExit("cannot find the key tables in %s" % MAP_C)
    name_list = re.findall(r'"([^"]+)"', names.group(1))
    hid_list = [int(v, 16) for v in re.findall(r"0x([0-9A-Fa-f]+)u", hids.group(1))]
    if len(name_list) != 36 or len(hid_list) != 36:
        raise SystemExit("both tables must have 36 entries, got %d and %d"
                         % (len(name_list), len(hid_list)))

    table = list(zip(name_list, hid_list))
    if len(set(name_list)) != len(name_list):
        raise SystemExit("key names must be unique")
    if len(set(hid_list)) != len(hid_list):
        raise SystemExit("HID usages must be unique")
    for name, hid in table:
        keycode(name, hid)
    return table


def keycode(name, hid):
    """Return the libhmk code, refusing a legend/HID table disagreement."""
    expected_hid = None
    if name in NAMED:
        code, expected_hid = NAMED[name]
    elif len(name) == 1 and name.isalpha():
        code = "KC_" + name.upper()
        expected_hid = 0x04 + ord(name.upper()) - ord("A")
    elif len(name) == 1 and name.isdigit():
        code = "KC_" + name
        digit = int(name)
        expected_hid = 0x27 if digit == 0 else 0x1D + digit
    else:
        function = re.fullmatch(r"F([0-9]{1,2})", name)
        if function and 1 <= int(function.group(1)) <= 12:
            number = int(function.group(1))
            code = "KC_" + name
            expected_hid = 0x39 + number
        else:
            raise SystemExit("no libhmk keycode for legend %r" % name)

    if hid != expected_hid:
        raise SystemExit(
            "legend %r maps to HID 0x%04X, but the key table says 0x%04X"
            % (name, expected_hid, hid))
    return code


def render(values, indent):
    """Render a nested initialiser, six atoms per line."""
    out = [indent + "{"]
    atoms = []
    for value in values:
        if isinstance(value, list):
            if atoms:
                out += [indent + "  " + " ".join(atoms[i:i + 6])
                        for i in range(0, len(atoms), 6)]
                atoms = []
            out += render(value, indent + "  ")
        else:
            atoms.append(value + ",")
    if atoms:
        out += [indent + "  " + " ".join(atoms[i:i + 6])
                for i in range(0, len(atoms), 6)]
    out.append(indent + "},")
    return out


def default_keymaps(table):
    base = [keycode(n, hid) for n, hid in table]
    blank = ["KC_TRANSPARENT"] * len(base)

    # Fn1 and Fn2 are independent momentary layer keycodes (MO(1), MO(2)).
    # The dedicated FN position is Fn1; left Ctrl is the default Fn2 bind.
    # Keep both bindings in all active layers, so either can still be pressed
    # while the other layer is held. Users can remap either per profile.
    base[25] = "MO(2)"
    base[26] = "MO(1)"

    fn1 = blank.copy()
    fn1[1:7] = ["KC_F1", "KC_F2", "KC_F3", "KC_F4", "KC_F5", "KC_F6"]
    fn1[9] = "KC_UP"
    fn1[14] = "KC_LEFT"
    fn1[15] = "KC_DOWN"
    fn1[16] = "KC_RIGHT"
    fn1[25] = "MO(2)"
    fn1[26] = "MO(1)"
    fn1[30:36] = ["KC_F7", "KC_F8", "KC_F9", "KC_F10", "KC_F11", "KC_F12"]

    fn2 = blank.copy()
    fn2[7] = "KC_PRINT_SCREEN"
    fn2[8] = "KC_HOME"
    fn2[9] = "KC_UP"
    fn2[10] = "KC_END"
    fn2[11] = "KC_PAGE_UP"
    fn2[12] = "KC_DELETE"
    fn2[14] = "KC_LEFT"
    fn2[15] = "KC_DOWN"
    fn2[16] = "KC_RIGHT"
    fn2[17] = "KC_PAGE_DOWN"
    fn2[18] = "KC_INSERT"
    fn2[21] = "KC_MEDIA_PREV_TRACK"
    fn2[22] = "KC_MEDIA_PLAY_PAUSE"
    fn2[23] = "KC_MEDIA_NEXT_TRACK"
    fn2[25] = "MO(2)"
    fn2[26] = "MO(1)"
    fn2[30] = "KC_AUDIO_MUTE"
    fn2[31] = "KC_AUDIO_VOL_DOWN"
    fn2[32] = "KC_AUDIO_VOL_UP"

    return [base, fn1, fn2, blank]


def render_keymap(table):
    body = render(default_keymaps(table), "  ")
    body[-1] = body[-1].rstrip(",")
    macro = ["#define HE36_DEFAULT_KEYMAP \\"]
    macro += [line + " \\" for line in body[:-1]]
    macro.append(body[-1])
    text = "\n".join([
        "/*",
        " * HE36 Reloaded - libhmk default keymap.",
        " *",
        " * GENERATED by tools/gen_he36_libhmk.py from bsp/he36/sensor_map.c.",
        " * Do not edit: change the table and re-run the generator.",
        " *",
        " * Shape: [profile][layer][key] in sensor index order. Fn1=MO(1) is",
        " * bound to the dedicated FN key; Fn2=MO(2) defaults to left Ctrl.",
        " * Hold either key for its layer; both bindings are remappable per profile.",
        " */",
        "#ifndef HE36_LIBHMK_KEYMAP_H",
        "#define HE36_LIBHMK_KEYMAP_H",
        "",
        "#include \"keycodes.h\"",
        "",
    ] + macro + [
        "",
        "#ifdef HE36_SEVEN_PROFILES",
        "#define DEFAULT_KEYMAPS {" + ", ".join(["HE36_DEFAULT_KEYMAP"] * 7) + "}",
        "#elif defined(HE36_RGB_EFFECTS)",
        "#define DEFAULT_KEYMAPS {HE36_DEFAULT_KEYMAP, HE36_DEFAULT_KEYMAP, HE36_DEFAULT_KEYMAP, HE36_DEFAULT_KEYMAP, HE36_DEFAULT_KEYMAP}",
        "#else",
        "#define DEFAULT_KEYMAPS {HE36_DEFAULT_KEYMAP, HE36_DEFAULT_KEYMAP, HE36_DEFAULT_KEYMAP, HE36_DEFAULT_KEYMAP}",
        "#endif",
        "",
        "#endif /* HE36_LIBHMK_KEYMAP_H */",
        "",
    ])
    return text


def render_metadata(table, persistent=False, foundation=False, rgb_effects=False,
                    rgb_brightness_experiment=False, transport_diagnostics=False,
                    usb_status_pages=False, lighting_policy=False):
    profiles = [default_keymaps(table)[:3] for _ in range(7 if rgb_effects else 4)]
    metadata = {
        "name": "HE36",
        "vendorId": 0x1209,
        "productId": 0x0001,
        "usbHighSpeed": True,
        "he36LedConfig": True,
        "he36LayerRgb": True,
        "he36MouseMotion": True,
        "he36ScanStats": True,
        "adcResolution": 12,
        "numProfiles": len(profiles),
        "numLayers": 3,
        "numKeys": 36,
        "numAdvancedKeys": 32,
        "numDynamicKeystrokeMaxBindings": 8,
        "numMacroNodes": 64,
        # hmkconf's metadata schema requires a keymap array. Keep it empty:
        # physical geometry is unmeasured and must not be fabricated.
        "layout": {"keymap": []},
        "defaultKeymaps": profiles,
    }
    if persistent:
        metadata["he36PersistentSettings"] = True
        metadata["he36UsbPolling"] = True
    if persistent and foundation and rgb_effects:
        metadata["he36AdcTuning"] = True
    if foundation:
        metadata["he36Foundation"] = True
    if rgb_effects:
        metadata["he36RgbEffects"] = True
        metadata["he36ProfileNames"] = True
        metadata["he36LightbarHalfSpeed"] = True
        if usb_status_pages:
            metadata["he36UsbStatusPages"] = True
        if lighting_policy:
            metadata["he36LightingPolicy"] = True
        if transport_diagnostics:
            metadata["he36TransportDiagnostics"] = True
        if rgb_brightness_experiment:
            metadata["he36RgbBrightnessExperiment"] = True
            metadata["he36RgbBrightnessPersistent"] = True
        metadata["he36InputSuppression"] = True
        metadata["he36RainbowEffects"] = True
        metadata["he36RgbFx"] = True
    raw = json.dumps(metadata).encode("utf-8")
    blob = gzip.compress(raw, mtime=0)
    units = ", ".join("U16_TO_U8S_LE('%s')" % ch for ch in GUID)
    units += ", U16_TO_U8S_LE('\\0'), U16_TO_U8S_LE('\\0')"
    words = []
    for i in range(0, len(blob), 16):
        words.append("  " + ", ".join("0x%02X" % b for b in blob[i:i + 16]) + ",")
    words[-1] = words[-1].rstrip(",")
    macro = ["#define KEYBOARD_METADATA \\"]
    macro += [line + " \\" for line in words[:-1]]
    macro.append(words[-1])
    text = "\n".join([
        "/*",
        " * HE36 Reloaded - libhmk metadata for the web configurator.",
        " *",
        " * GENERATED by tools/gen_he36_libhmk.py. The blob is the gzip-compressed",
        " * JSON that libhmk's configurator fetches over the vendor command channel.",
        " * The layout is empty: physical key geometry has not been measured,",
        " * and this project does not invent hardware facts.",
        " */",
        "#ifndef HE36_LIBHMK_METADATA_H",
        "#define HE36_LIBHMK_METADATA_H",
        "",
        "#include \"common.h\"",
        "",
        "#define MS_OS_20_GUID \\",
        "  " + units,
        "",
    ] + macro + [
        "",
        "#endif /* HE36_LIBHMK_METADATA_H */",
        "",
    ])
    return text, len(raw), len(blob)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true",
                        help="fail if generated headers are stale; do not write")
    parser.add_argument("--persistent-metadata", type=pathlib.Path,
                        help="generate metadata for the opt-in persistent build")
    parser.add_argument("--foundation", action="store_true")
    parser.add_argument("--rgb-effects", action="store_true")
    parser.add_argument("--rgb-brightness-experiment", action="store_true")
    parser.add_argument("--transport-diagnostics", action="store_true")
    parser.add_argument("--usb-status-pages", action="store_true")
    parser.add_argument("--lighting-policy", action="store_true")
    args = parser.parse_args()

    table = parse_table()
    if args.persistent_metadata:
        text, _, _ = render_metadata(table, persistent=True, foundation=args.foundation,
                                     rgb_effects=args.rgb_effects,
                                     rgb_brightness_experiment=args.rgb_brightness_experiment,
                                     transport_diagnostics=args.transport_diagnostics,
                                     usb_status_pages=args.usb_status_pages,
                                     lighting_policy=args.lighting_policy)
        args.persistent_metadata.parent.mkdir(parents=True, exist_ok=True)
        args.persistent_metadata.write_text(text, encoding="utf-8")
        return
    metadata_text, raw_size, compressed_size = render_metadata(table)
    generated = {
        "he36_keymap.h": render_keymap(table),
        "metadata.h": metadata_text,
    }
    if args.check:
        stale = [name for name, text in generated.items()
                 if not (OUT / name).is_file()
                 or (OUT / name).read_text(encoding="utf-8") != text]
        if stale:
            raise SystemExit("generated headers are stale: %s"
                             % ", ".join(stale))
        print("generated headers are up to date")
    else:
        OUT.mkdir(parents=True, exist_ok=True)
        for name, text in generated.items():
            (OUT / name).write_text(text, encoding="utf-8")
        print("metadata: %d bytes JSON, %d bytes compressed"
              % (raw_size, compressed_size))
    for i, (name, hid) in enumerate(table):
        print("key %2d  %-7s usage 0x%04X -> %s"
              % (i, name, hid, keycode(name, hid)))


if __name__ == "__main__":
    main()
