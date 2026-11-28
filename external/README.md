# Build inputs kept outside the firmware tree

The Foundation build uses two sibling checkouts. The root README shows how to get the exact revisions.

- **libhmk** at 1d2b2e2101fa4509700a24152d33335ddfda8240 supplies the keyboard application. Apply [libhmk.patch](libhmk.patch) to that revision. It includes the HE36 integration used by the application and host tests. The patch retains libhmk's [GPL licence](libhmk.LICENSE).
- **TinyUSB** at 3af1bec1a9161ee8dec29487831f7ac7ade9e189 supplies the USB stack. It is fetched upstream under its MIT licence.
- **WCH EVT** is a register and startup reference. The build uses the project's own platform files.

[deps.lock](../deps.lock) records the pins. [Licences and attribution](../docs/LICENSES.md) covers the components and the status of this project's own files.
