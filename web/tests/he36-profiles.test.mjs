import assert from "node:assert/strict"
import { createHash } from "node:crypto"
import { readdirSync, readFileSync } from "node:fs"
import { resolve } from "node:path"
import { after, test } from "node:test"
import { inflateRawSync } from "node:zlib"
import { createServer } from "vite"

// Load the same TypeScript and $lib imports as the configurator, without a HID device.
const server = await createServer({
  configFile: false,
  resolve: { alias: { $lib: resolve("src/lib") } },
  server: { middlewareMode: true, hmr: false, watch: null },
  optimizeDeps: { noDiscovery: true },
})
after(() => server.close())
const load = (path) => server.ssrLoadModule("/src/lib/" + path + ".ts")
const led = await load("libhmk/commands/he36-led")
const { HMK_Command: cmd } = await load("libhmk/commands/index")
const { keyboardMetadataSchema } = await load("keyboard/metadata")
const { keyboardConfigSchema } = await load("keyboard/config")
const { getProfilesKeycodes } = await load("keycodes/profiles")
const { setKeymap } = await load("libhmk/commands/keymap")

test("bedside lamp uses the advertised policy extension and preserves old firmware", async () => {
  const reply = new Uint8Array(63)
  reply[1] = 1
  reply[9] = 0x10
  reply.set([4, 7, 12], 10)
  let sent
  const device = {
    async sendCommand({ command, payload }) {
      assert.equal(command, cmd.HE36_LIGHTING_POLICY)
      sent = payload
      return new DataView(reply.buffer)
    },
  }
  const policy = () => led.he36LightingPolicy(device)
  const old = await policy()
  assert.equal(old.bedsideLamp, undefined)
  await led.he36LightingPolicy(device, old)
  assert.equal(sent[0], 2)
  reply[9] |= 0x20
  assert.equal((await policy()).bedsideLamp, false)
  const edit = {
    ...old,
    bedsideLamp: true,
    blankBoth: true,
    timeoutSeconds: 3600,
  }
  await assert.rejects(led.he36LightingPolicy(device, edit), /did not apply/)
  reply[13] = 1
  assert.equal((await led.he36LightingPolicy(device, edit)).bedsideLamp, true)
  assert.deepEqual(sent, [3, 1, 0, 1, 16, 14, 0, 0, 4, 7, 12, 1])
  reply[13] = 2
  await assert.rejects(policy(), /Invalid bedside lamp/)
})

for (const numProfiles of [4, 5, 7]) {
  test(`HE36 with ${numProfiles} profiles uses only advertised slots`, async () => {
    const keymap = Array.from({ length: 3 }, () => Array(36).fill(2))
    const metadata = keyboardMetadataSchema.parse({
      name: "HE36",
      vendorId: 0x1209,
      productId: 1,
      numKeys: 36,
      numLayers: 3,
      adcResolution: 12,
      numProfiles,
      numAdvancedKeys: 32,
      layout: { keymap: [] },
      defaultKeymap: keymap,
    })
    assert.equal(metadata.defaultKeymaps.length, numProfiles)
    const profile = numProfiles - 1
    assert.equal(getProfilesKeycodes(numProfiles)[profile], 0xc8 + profile)
    const calls = []
    const device = {
      async sendCommand({ command, payload }) {
        calls.push({ command, payload })
        const data = new Uint8Array(63)
        const [selector, second, third] = payload
        data[1] = selector
        if (command === cmd.HE36_MOUSE_SPEED) data[2] = third
        else if (command === cmd.HE36_PROFILE_NAME)
          data.set(payload.slice(2), 2)
        else if (command === cmd.HE36_RGB_EFFECT)
          data.set([second, 0, 2, 0, 100], 2)
        else if (command !== cmd.HE36_SET_ACTIVE_PROFILE)
          data.set([second, third], 2)
        return new DataView(data.buffer)
      },
    }
    assert.equal(
      await led.he36ActivateProfile(device, metadata, profile),
      profile,
    )
    assert.equal(
      await led.he36ProfileName(device, metadata, profile, "Games"),
      "Games",
    )
    assert.equal(await led.he36MouseSpeed(device, metadata, profile, 7), 7)
    for (const [zone, count] of [
      ["keys", 36],
      ["bar", 5],
    ]) {
      await led.he36RgbEffect(device, metadata, profile, zone)
      for (const layer of [0, 1, 2]) {
        const selector = profile | (layer << 4)
        const colors = await led.getHE36LedColors(
          device,
          metadata,
          zone,
          profile,
          layer,
        )
        assert.equal(colors.length, count)
        assert.equal(calls.at(-1).payload[0], selector)
        await led.setHE36LedColors(
          device,
          metadata,
          zone,
          profile,
          0,
          colors,
          layer,
        )
        assert.equal(calls.at(-1).payload[0], selector)
      }
    }
    // Existing exported keymaps carry no profile count. Use the selected destination.
    const backup = keyboardConfigSchema.parse({
      timestamp: "2026-01-01T00:00:00Z",
      metadata: { vendorId: 0x1209, productId: 1, version: 0x108 },
      profile: { keymap },
    })
    await setKeymap(device, {
      profile,
      layer: 2,
      offset: 0,
      data: backup.profile.keymap[2],
    })
    assert.deepEqual(calls.at(-1).payload, [profile, 2, 0, 36, ...keymap[2]])
    const sent = calls.length
    for (const invalid of [-1, numProfiles, 0.5]) {
      await assert.rejects(
        led.he36ActivateProfile(device, metadata, invalid),
        RangeError,
      )
      await assert.rejects(
        led.he36ProfileName(device, metadata, invalid),
        RangeError,
      )
      await assert.rejects(
        led.he36MouseSpeed(device, metadata, invalid),
        RangeError,
      )
      await assert.rejects(
        led.he36RgbEffect(device, metadata, invalid, "keys"),
        RangeError,
      )
      await assert.rejects(
        led.getHE36LedColors(device, metadata, "keys", invalid),
        RangeError,
      )
      await assert.rejects(
        led.setHE36LedColors(device, metadata, "bar", invalid, 0, [[0, 0, 0]]),
        RangeError,
      )
    }
    assert.equal(calls.length, sent)
  })
}

test("profile cache exhaustion stops a multi-packet edit without an implicit save or reset", async () => {
  const { Commander } = await load("keyboard/commander")
  const { setActuationMap } = await load("libhmk/commands/actuation-map")
  const { defaultActuation } = await load("libhmk/actuation")
  const calls = []
  const device = {
    async sendReport(_, request) {
      calls.push(request[0])
      const data = new DataView(new ArrayBuffer(64))
      data.setUint8(0, request[0])
      if (request[0] === cmd.HE36_SETTINGS) {
        new Uint8Array(data.buffer).set(request.subarray(1, 6), 2)
      } else if (calls.length === 2) {
        // Packet one succeeded. Reject the second of three before an explicit save.
        data.setUint8(0, cmd.UNKNOWN)
        data.setUint8(1, request[0])
        data.setUint8(2, 1)
      }
      this.oninputreport({ reportId: 0, data })
    },
  }
  const commander = new Commander(device)
  const edit = { profile: 6, offset: 0, data: Array(36).fill(defaultActuation) }
  await assert.rejects(setActuationMap(commander, edit), /Save to keyboard/)
  const write = cmd.SET_ACTUATION_MAP
  assert.deepEqual(calls, [write, write])
  await led.saveHE36Settings(commander)
  await setActuationMap(commander, edit)
  assert.deepEqual(calls, [
    write,
    write,
    cmd.HE36_SETTINGS,
    write,
    write,
    write,
  ])
  await commander.clear()
})

test("older keymaps remain importable but corrupt fields cannot disappear silently", async () => {
  const { latestFirmwareVersion } = await load("libhmk/index")
  assert.equal(latestFirmwareVersion({ he36Foundation: true }), 0x109)
  assert.equal(latestFirmwareVersion({ he36Foundation: false }), 0x108)
  const backup = {
    timestamp: "2026-01-01T00:00:00Z",
    metadata: { vendorId: 0x1209, productId: 1, version: 0x108 },
    profile: { keymap: [[2, 3]], tickRate: 8 },
  }
  assert.deepEqual(keyboardConfigSchema.parse(backup), backup)
  assert.equal(
    keyboardConfigSchema.safeParse({ ...backup, profile: {} }).success,
    false,
  )
  assert.equal(
    keyboardConfigSchema.safeParse({
      ...backup,
      profile: { ...backup.profile, tickRate: 256 },
    }).success,
    false,
  )
})

const { latestFirmware, downloadFirmware, firmwareLabel, validateImage } =
  await server.ssrLoadModule("/src/routes/recovery/firmware.ts")
const manifest = JSON.parse(readFileSync("static/firmware/latest.json", "utf8"))
const fetchRelease = async (url, options) => {
  assert.equal(options.cache, "no-store")
  assert.ok(url.startsWith("/he36-reloaded/firmware/"))
  return new Response(
    readFileSync("static" + url.slice("/he36-reloaded".length)),
  )
}

test("recovery checks for new releases at the Pages base and local root", async () => {
  const release = await latestFirmware("/he36-reloaded", fetchRelease)
  const bytes = await downloadFirmware("/he36-reloaded", release, fetchRelease)
  assert.equal(bytes.byteLength, release.size)
  validateImage(new Uint8Array(bytes))
  assert.deepEqual(
    readdirSync("static/firmware").filter((name) => name.endsWith(".bin")),
    [release.filename],
  )
  const next = { ...manifest, version: "21.5.30", filename: "he36-21.5.30.bin" }
  assert.deepEqual(
    await latestFirmware("", async (url) => {
      assert.equal(url, "/firmware/latest.json")
      return Response.json(next)
    }),
    next,
  )
})

test("recovery distinguishes early-bank trials from standard releases", async () => {
  const standard = { ...manifest }
  delete standard.experimental
  const trial = { ...standard, experimental: "early-bank-8us" }
  for (const release of [standard, trial]) {
    const loaded = await latestFirmware("", async () => Response.json(release))
    assert.deepEqual(loaded, release)
    assert.equal(
      firmwareLabel(loaded),
      release === trial
        ? "Experimental · early bank · 8 µs minimum"
        : "Latest build",
    )
  }
})

test("recovery rejects invalid release metadata, missing downloads and corrupted images", async () => {
  for (const invalid of [
    { experimental: "unknown" },
    { experimental: true },
    { version: "beta" },
    { filename: "../local.bin" },
    { filename: "he36-999.0.0.bin" },
    { size: 1 },
    { size: 513 },
    { size: 0x1de04 },
    { sha256: "not-a-digest" },
  ]) {
    await assert.rejects(
      latestFirmware("", async () =>
        Response.json({ ...manifest, ...invalid }),
      ),
    )
  }
  const missing = async () => new Response(null, { status: 404 })
  await assert.rejects(latestFirmware("", missing), /manifest/)
  await assert.rejects(downloadFirmware("", manifest, missing), /download/)
  await assert.rejects(
    downloadFirmware(
      "",
      manifest,
      async () => new Response(new Uint8Array(512)),
    ),
    /size/,
  )
  const damaged = readFileSync("static/firmware/" + manifest.filename)
  damaged[12] ^= 1
  await assert.rejects(
    downloadFirmware("", manifest, async () => new Response(damaged)),
    /integrity/,
  )
  assert.throws(() => validateImage(damaged), /Foundation/)
})

test("the recovery download exposes seven profiles through the real metadata decoder", async () => {
  const firmware = await latestFirmware("/he36-reloaded", fetchRelease)
  const image = readFileSync("static/firmware/" + firmware.filename)
  assert.equal(
    createHash("sha256").update(image).digest("hex"),
    firmware.sha256,
  )

  // The embedded metadata uses a gzip stream with a fixed ten-byte header.
  // Extract only that stream, including its eight-byte checksum and size trailer.
  const start = image.indexOf(Buffer.from([31, 139, 8, 0]))
  assert.ok(start >= 0)
  const { engine } = inflateRawSync(image.subarray(start + 10), { info: true })
  const compressed = image.subarray(start, start + 10 + engine.bytesWritten + 8)
  const { getMetadata } = await load("libhmk/commands/metadata")
  const metadata = await getMetadata({
    async sendCommand({ command, payload }) {
      assert.equal(command, cmd.GET_METADATA)
      const offset = Buffer.from(payload).readUInt32LE(0)
      const view = new DataView(new ArrayBuffer(63))
      view.setUint32(0, compressed.length - offset, true)
      new Uint8Array(view.buffer).set(
        compressed.subarray(offset, offset + 59),
        4,
      )
      return view
    },
  })
  assert.equal(metadata.he36Foundation, true)
  assert.equal(metadata.he36PersistentSettings, true)
  assert.equal(metadata.numProfiles, 7)
  assert.equal(metadata.defaultKeymaps.length, metadata.numProfiles)
})

const { KeyboardConfig } = await load("configurator/lib/keyboard-config.svelte")
const { defaultAdvancedKey } = await load("libhmk/advanced-keys")
const { defaultMacroNode } = await load("libhmk/macro")
const { defaultActuation } = await load("libhmk/actuation")

function simulatedKeyboard(count, version) {
  const slots = Array.from({ length: count }, (_, index) => ({
    name: "Custom " + (index + 1),
    keymap: Array.from({ length: 3 }, (_, layer) =>
      Array(36).fill(4 + index + layer),
    ),
    actuationMap: Array(36).fill(defaultActuation),
    advancedKeys: Array(32).fill(defaultAdvancedKey),
    macros: Array(128).fill(defaultMacroNode),
    gamepadButtons: Array(36).fill(0),
    gamepadOptions: {
      analogCurve: [0, 85, 170, 255].map((x) => ({ x, y: x })),
      keyboardEnabled: true,
      gamepadOverride: false,
      squareJoystick: false,
      snappyJoystick: false,
    },
    tickRate: 30 + index,
  }))
  const writes = []
  const keyboard = {
    version,
    metadata: {
      vendorId: 0x1209,
      productId: 1,
      numProfiles: count,
      he36Foundation: true,
      numLayers: 3,
      numKeys: 36,
      numAdvancedKeys: 32,
      numMacroNodes: 128,
      numDynamicKeystrokeMaxBindings: 4,
    },
    async getKeymap({ profile }) {
      return slots[profile].keymap
    },
    async setKeymap({ profile, layer, data }) {
      writes.push(profile)
      slots[profile].keymap[layer] = data
    },
  }
  for (const key of [
    "actuationMap",
    "advancedKeys",
    "macros",
    "gamepadButtons",
    "gamepadOptions",
    "tickRate",
  ]) {
    const method = key[0].toUpperCase() + key.slice(1)
    keyboard["get" + method] = async ({ profile }) => slots[profile][key]
    keyboard["set" + method] = async ({ profile, data }) => {
      writes.push(profile)
      slots[profile][key] = data
    }
  }
  const refreshes = []
  const config = new KeyboardConfig(keyboard, (profile) =>
    refreshes.push(profile),
  )
  return { config, slots, writes, keyboard, refreshes }
}

for (const count of [4, 5]) {
  test(`restoring a ${count}-profile keyboard's backups keeps all seven destination names and extra profiles`, async () => {
    const old = simulatedKeyboard(count, 0x108)
    const current = simulatedKeyboard(7, 0x109)
    const before = structuredClone(current.slots)
    for (let i = 0; i < count; ++i) {
      old.slots[i].name = "Legacy " + i
      old.slots[i].keymap[2][17] = 0xc8 + i
      old.slots[i].actuationMap[12] = {
        ...defaultActuation,
        rtUp: 15,
        rtDown: 7,
      }
      old.slots[i].tickRate = 50 + i
      const backup = JSON.parse(JSON.stringify(await old.config.getConfig(i)))
      await current.config.setConfig(i, backup)
      assert.deepEqual(current.slots[i], {
        ...old.slots[i],
        name: before[i].name,
      })
    }
    assert.deepEqual(current.slots.slice(count), before.slice(count))
    assert.deepEqual(
      [...new Set(current.writes)],
      Array.from({ length: count }, (_, i) => i),
    )
    const newer = await current.config.getConfig(0)
    newer.profile.keymap[1][3] = 0xce
    await assert.rejects(
      old.config.setConfig(0, newer),
      /Unsupported firmware version/,
    )
    newer.metadata.version = old.keyboard.version
    await assert.rejects(old.config.setConfig(0, newer), /binding targets/)
    newer.profile.keymap[1][3] = 4
    newer.profile.macros[5].keycode = 0xcd
    await assert.rejects(old.config.setConfig(0, newer), /binding targets/)
    await assert.rejects(old.config.setConfig(count, newer), /selected profile/)
    assert.deepEqual(old.writes, [])
  })
}

test("a rejected import refreshes the partial result and stops before the next layer", async () => {
  const { config, keyboard, writes, refreshes } = simulatedKeyboard(7, 0x109)
  const backup = await config.getConfig(0)
  const layers = []
  keyboard.setKeymap = async ({ layer }) => {
    layers.push(layer)
    if (layer === 1) throw new Error("edit cache is full")
  }
  await assert.rejects(config.setConfig(6, backup), /edit cache is full/)
  assert.deepEqual(layers, [0, 1])
  assert.deepEqual(writes, [])
  assert.deepEqual(refreshes, [6])
})

test("imports check advanced keys and macro links against the connected keyboard before writing", async () => {
  const { HMK_AKType: type } = await load("libhmk/advanced-keys")
  const { config, writes } = simulatedKeyboard(7, 0x109)
  const backup = await config.getConfig(0)
  const toggle = { type: type.TOGGLE, keycode: 4, tappingTerm: 200 }
  for (const binding of [
    { layer: 7, key: 0, action: toggle },
    { layer: 0, key: 36, action: toggle },
    {
      layer: 0,
      key: 1,
      action: {
        type: type.NULL_BIND,
        secondaryKey: 36,
        behavior: 0,
        bottomOutPoint: 180,
      },
    },
    { layer: 2, key: 35, action: { type: type.MACRO, head: 128 } },
    { layer: 0, key: 5, action: { ...toggle, keycode: 0xcf } },
    { layer: 0, key: 5, action: { ...toggle, keycode: 0xc3 } },
  ]) {
    backup.profile.advancedKeys[0] = binding
    await assert.rejects(config.setConfig(6, backup), /binding targets/)
  }
  backup.profile.advancedKeys[0] = {
    layer: 2,
    key: 35,
    action: { type: type.MACRO, head: 255 },
  }
  backup.profile.macros[0].next = 128
  await assert.rejects(config.setConfig(6, backup), /binding targets/)
  assert.deepEqual(writes, [])
  backup.profile.macros[0].next = 255
  await config.setConfig(6, backup)
  assert.deepEqual([...new Set(writes)], [6])
})
