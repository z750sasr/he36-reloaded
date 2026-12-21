const hmkUsage = { usagePage: 0xffab, usage: 0xab }

export async function selectHMKDevice(
  ids: Pick<HIDDeviceFilter, "vendorId" | "productId"> = {},
) {
  const matches = (device: HIDDevice) =>
    (ids.vendorId === undefined || device.vendorId === ids.vendorId) &&
    (ids.productId === undefined || device.productId === ids.productId) &&
    device.collections.some(
      ({ usagePage, usage }) =>
        usagePage === hmkUsage.usagePage && usage === hmkUsage.usage,
    )

  if (!navigator.hid) {
    throw new Error(
      "Open hmkconf in desktop Chrome or Edge to connect over WebHID.",
    )
  }

  const authorized = (await navigator.hid.getDevices()).filter(matches)
  if (authorized.length === 1) return authorized[0]

  const choices = await navigator.hid.requestDevice({
    filters: [{ ...hmkUsage, ...ids }],
  })
  return choices.find(matches)
}
