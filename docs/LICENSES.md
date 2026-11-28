# Licences and attribution

## 1. Status of this repository's own licence

**Not decided yet.** Per the specification this is a decision for the project
owner, not something to assume, and adding a licence file is a legal statement
that a machine should not make on someone's behalf.

Recommendation, with reasoning:

- The application layer will be **libhmk, which is GPL-3.0**. Linking it into
  this firmware makes the combined work GPL-3.0-compatible at minimum.
- TinyUSB (MIT) and the xPack toolchain (GCC runtime exception) are compatible
  with that.
- Therefore the practical choice is **GPL-3.0-or-later** for the whole firmware,
  unless the plan is to keep libhmk as a separate optional component, in which
  case a permissive licence for the platform layer alone would also work.

Until that decision is recorded in [DECISIONS.md](DECISIONS.md), **no licence
file exists** and the code should be treated as all-rights-reserved by default.

## 2. Third-party components

| Component | Version / commit | Licence | How it is used | Obligations |
| --- | --- | --- | --- | --- |
| libhmk | 1d2b2e2 | GPL-3.0 | application layer with the HE36 patch in `external/` | full GPL: source availability, notice, no extra restrictions |
| TinyUSB | 0.20.0 (3af1bec) | MIT | USB stack built from the pinned upstream checkout | keep copyright and permission notice when distributing |
| xPack RISC-V GCC | 15.2.0-1 | GPL-3.0 with GCC runtime library exception | compiler, not linked into the image | none for generated binaries |
| CMake / Ninja / Zig | see deps.lock | Apache-2.0 / MIT | build and test tooling | none for the image |
| WCH CH32V305 datasheet, QingKe manual | V3.9 / V1.3 | vendor documentation | source of register facts | attribution in docs, no code copied |
| WCH EVT (ch32v307) | 8b3699d | per-file WCH notices, no repository licence file | **reference only** | none: nothing copied, no file redistributed |

## 3. What was written from scratch

Everything compiled into `he36_firmware` today:

- `platform/ch32v305/*` — startup, vector table, clock, tick, CRC, mailbox,
  fault handler, self-test, console, minimal libc;
- `bsp/he36/*`, `src/app/*`;
- `linker/ch32v305rb.ld`, `cmake/*`, `tools/*`, `tests/*`.

The tree publishes the HE36 changes to libhmk as a [patch](../external/libhmk.patch)
with the [upstream licence](../external/libhmk.LICENSE). The complete upstream
checkouts are obtained separately from the pins in `deps.lock`. No WCH SDK
source is distributed here.

## 4. Attribution obligations to satisfy before shipping

Before distributing a combined binary, decide the top-level licence, provide
the corresponding source, and include libhmk and TinyUSB licence notices.
Keep each WCH notice intact if its files are ever vendored.

## 5. Trademarks

"Corsair" and any other brand names belong to their owners. This is an
independent, unofficial firmware; the documentation avoids implying endorsement.
WCH and CH32 are trademarks of Nanjing Qinheng Microelectronics.
