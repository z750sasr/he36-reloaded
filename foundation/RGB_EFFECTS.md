# Writing RGB effects in C for HE36

## How the renderer runs

[`rgb_effects.c`](../port/libhmk/rgb_effects.c) computes one LED color at a
time. It gets a read-only effect configuration, a pixel descriptor, and the
frame time in milliseconds. The renderer returns RGB channel values in
`0..HE36_LED_CHANNEL_CAP` (32 in this build). The scheduler applies the
zone's 0–100% brightness afterward. The LED driver applies its existing
output cap and builds the DMA frame.

Each pixel has approximate normalized coordinates `x` and `y` from 0 to
255. The lightbar has five positions along `x`. `index` is its physical
chain position. The keyboard can also pass `held`, the age of a key's
last press, and the latest press origin. An age of `UINT16_MAX` means no
recent event. Every pixel in a zone frame uses the same frame time.

The scheduler targets one frame per 25 ms for animations. It advances
one pixel per main-loop call, so Hall scanning and USB service can run
between pixels. Keep pixel work bounded and use unsigned arithmetic for
wrapping phases. Use integer math, fixed-size tables, and short helper
functions. Leave delays, flash, GPIO, USB, and DMA out of the renderer.

## A pulse that travels across the keyboard

1. Add an unused, explicit effect ID to
   [`he36_rgb_effects.h`](../port/libhmk/include/he36_rgb_effects.h).
   Keep existing IDs stable because profiles store them.
2. Add a case in `he36_rgb_effect()`. This example uses the precomputed
   `motion` phase, which already accounts for speed and direction.
   `peak()` gives full intensity at its centre and falls to zero at
   the requested width.

   ```c
   case HE36_RGB_SOFT_CHASE: {
       const unsigned phase = (motion - x + 128u) & 255u;
       light = peak(distance(phase, 128u), 48u);
       break;
   }
   ```

   The renderer multiplies the configured tint by `light` on return.
   Use `y` in place of `x` for vertical travel. Use `pixel->index`
   when the effect should follow the physical wiring order.
3. Allow the new ID for the intended zone in `mode_valid()` in
   [`led_config.c`](../port/libhmk/led_config.c). Add it to
   `rgb-effect-controls.svelte` in hmkconf and expose the parameters it uses.
   A still image effect can skip periodic redraws in `render_task()`.
4. Build with the command in the [Foundation README](README.md#rgb-browser-update-build).
   Use the host renderer test to cover direction, brightness bounds and
   representative pixels and times. Check the ELF memory report for
   `.rgb_effects`. Any out-of-line helper used only by effects can use
   `RGB_CODE`. Read-only tables can use `RGB_DATA` to travel with the
   slow-flash code.

## Settings and browser protocol

Each of five profiles keeps its 36-key base, Fn1 and Fn2 colors,
as well as the base and two Fn palettes for the five lightbar segments.
Unassigned Fn colors inherit the zone's saved base color. Both zones
return to their independent base presets when Fn is released. Switching
to a preset preserves the saved palettes. Preset ID, speed, direction,
tint, and brightness are per profile and zone. Brightness applies to
every layer of its zone. **Apply** updates live settings. **Save to keyboard**
commits the journal for use after power-off.

Speed 1 advances phase at one quarter of the old minimum. Rainbow applies a
moving hue to the eligible keyboard presets while retaining their intensity
pattern. Static uses the chosen tint. The LED encoder still enforces the
32/255 per-channel cap.

The lightbar also offers 1.5, which uses 10 quarter-phase units per update
between speed 1 (3) and speed 2 (16). The wire and saved value is 6.
The keyboard's speed choices and existing saved values keep their meanings.

Each keyboard preset also saves its own optional FX. **Press depth** raises
the pressed key's brightness according to calibrated travel. **Infection aura**
adds half-strength brightness to its immediate neighbors in the same physical
row. **Racing gauge** uses the deepest pressed key to fill F1 through F6 from
green to red, with 256 logical fill levels per segment before conversion to
the existing output cap. Esc keeps its base color. FN palettes take precedence
while held. FX defaults to Off, which skips overlay work and its frame updates.

On normal application HID, command `0x9A` accepts `profile, zone, operation`
followed on a write by `mode, speed, reverse, brightness, r, g, b, rainbow`.
Zone is 0 for keys and 1 for the bar. Operation is 0 to read and 1 to
write. The reply echoes the profile, zone and settings after its status
byte, then includes an availability byte for the installed effect code and
the confirmed rainbow flag.
Keyboard writes may include an FX value after `rainbow`. A zero byte preserves
the setting for compatibility, and bytes 1 through 4 set Off, Press depth,
Infection aura, or Racing gauge. The keyboard reply includes all 24 preset FX
values starting at absolute byte 13, with the Off preset in the last slot.
The existing color commands for both zones use the high nibble of the
profile selector for the layer. These commands exchange settings only.
Effect code comes from the validated application BIN.

## Zuoya donor evidence

The supplied `Zuoya-HE30-FD50-V115-20250707.bin` is 155,056 bytes and
has SHA-256 `535cf2b0d2ff5f6e696da48659bbb249a2d7dd74df243eb5ee69baa2efe368d5`.
REA's firmware scanner requires a Linux Binwalk provider, and its native
loader rejected the raw RISC-V format on this host. Local RISC-V
disassembly and byte inspection used execution alias `0x5000`.

The main dispatcher at `0x14870..0x1491E` tests for IDs 0 through 22,
loads the jump table at `0x1883C`, and branches to distinct render
routines. The default handler clears the key colors. The HE30 web driver's
catalog provides the labels used in hmkconf for that range. Representative
dispatch targets include Spectrum at `0x12108`, Breathing at `0x11FC4`,
Waves at `0x11664`, and Ripples at `0x12378`.

The bar dispatcher at `0x1467A..0x146C8` uses the table at `0x18828`.
The handler at `0x14582` uses nine RGB triplets at `0x1880C`, including
one black step. The HE36's Palette Cycle uses those colors scaled to the LED
cap. The handler at `0x14640` forwards zero RGB values to donor outputs
29 and 30. HE36 renders across five segments. hmkconf offers Custom
colors, Spectrum, Static, Breathing, Waves, Palette Cycle, and Off.

The HE36 presets implement the donor catalog with independent C renderers,
HE36 coordinates, and a 25 ms animation target. Donor timing, palette
variation, and visual parity on physical hardware have not been measured.
