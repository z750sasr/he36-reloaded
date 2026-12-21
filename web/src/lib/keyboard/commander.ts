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

import { HMK_Command, HMK_RAW_HID_EP_SIZE } from "$lib/libhmk/commands"
import { TaskQueue } from "$lib/task-queue"

export class Commander {
  hidDevice: HIDDevice
  #taskQueue = new TaskQueue()
  #receiveResponse?: (response: DataView) => void
  #closed = false

  constructor(hidDevice: HIDDevice) {
    this.hidDevice = hidDevice
    this.hidDevice.oninputreport = (e) => {
      if (e.reportId === 0 && e.data.byteLength === HMK_RAW_HID_EP_SIZE) {
        this.#receiveResponse?.(e.data)
      }
    }
  }

  async clear() {
    this.#closed = true
    this.hidDevice.oninputreport = null
    await this.#taskQueue.clear()
  }

  sendCommand(options: {
    command: HMK_Command
    payload?: number[]
    timeout?: number
  }) {
    const { command, payload = [], timeout = 4000 } = options

    if (this.#closed) return Promise.reject(new Error("Keyboard disconnected."))

    if (payload.length > HMK_RAW_HID_EP_SIZE - 1) {
      throw new Error(
        `Payload size exceeds maximum limit of ${HMK_RAW_HID_EP_SIZE - 1} bytes.`,
      )
    }

    const commandBuffer = [
      command,
      ...payload,
      ...Array(HMK_RAW_HID_EP_SIZE - payload.length - 1).fill(0),
    ]

    return this.#taskQueue.enqueue(
      (abortController) =>
        new Promise<DataView>((resolve, reject) => {
          const cleanup = () => {
            clearTimeout(timer)
            abortController.signal.removeEventListener("abort", abort)
            this.#receiveResponse = undefined
          }
          const fail = (error: unknown) => {
            if (this.#receiveResponse !== receive) return
            cleanup()
            reject(error)
          }
          const abort = () => fail(new Error("Command was cancelled."))
          const receive = (response: DataView) => {
            if (response.getUint8(0) === HMK_Command.UNKNOWN) {
              if (
                response.getUint8(1) === command &&
                response.getUint8(2) === 1
              ) {
                fail(
                  new Error(
                    "The keyboard edit cache is full. Review changes already applied, use Save to keyboard, then retry.",
                  ),
                )
              } else {
                fail(new Error("The keyboard rejected the command."))
              }
              return
            }
            if (response.getUint8(0) !== command) return
            cleanup()
            resolve(
              new DataView(
                response.buffer.slice(
                  response.byteOffset + 1,
                  response.byteOffset + response.byteLength,
                ),
              ),
            )
          }
          const timer = setTimeout(
            () => fail(new Error("Command timed out.")),
            timeout,
          )

          this.#receiveResponse = receive
          abortController.signal.addEventListener("abort", abort)
          this.hidDevice
            .sendReport(0, new Uint8Array(commandBuffer))
            .catch(fail)
        }),
    )
  }
}
