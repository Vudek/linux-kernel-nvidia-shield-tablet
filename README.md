# Linux kernel for NVIDIA SHIELD Tablet

Linux 7.2.0 kernel source with support and fixes for the NVIDIA SHIELD Tablet
Wi-Fi (`wx_na_wf` / `tn8`, Tegra124 / Tegra K1, ARMv7).

## Changes in this tree

- Tegra124 / SHIELD Tablet device tree, clock, PMC, memory controller,
  interconnect and regulator integration.
- Tegra124 MC GPU latency allowance fix: program `gpusrd`/`gpuswr` in the
  `GPU_0` register (`0x3ac`) instead of colliding with `displayd` (`0x3c8`).
- Tegra DRM display improvements: HDMI hot-plug and reliable HPD handling, hardware rotation, YUV/block-linear plane
  support, framebuffer validation and scanout handling.
- Tegra VDE H.264 decoding improvements and ARMv7 linearization helpers.
- OPP/interconnect fixes for the Tegra124 power and memory paths.
- Nouveau GK20A fixes for non-coherent memory, fences, channel waits,
  GEM/VM validation, devfreq and PMU handling.
- Tegra UART RX DMA stop race fix.
- Broadcom Bluetooth `HCI_Host_Buffer_Size` initialization for stable A2DP
  playback on BCM43241.
- Backported fixes from Linux 7.3.1 for Nouveau, DRM blend/display plane
  properties, brcmfmac SDIO/P2P, chipidea Tegra USB, and Tegra
  fuse/PMC/MC/EMC drivers.

## Building

A cross toolchain for ARMv7 hard-float (`armv7-unknown-linux-gnueabihf`) is
recommended. The tree includes `arch/arm/configs/shieldtablet_defconfig`.
A typical out-of-tree build is:

```sh
make ARCH=arm LLVM=1 O=../kernel-build shieldtablet_defconfig
make ARCH=arm LLVM=1 O=../kernel-build -j"$(nproc)" zImage modules
```

Adjust `CROSS_COMPILE` or `LLVM=1` / toolchain paths for your environment.
The kernel is configured for the SHIELD Tablet's Tegra124 platform; see the
standard Linux kernel documentation under `Documentation/` for config and
build details.

## Repository notes

- License: `GPL-2.0-only` (see `COPYING` and individual source headers).
- Build outputs, module build files, local backups and editor files are
  ignored via `.gitignore`.
- The repository does not contain locally collected device dumps, firmware
  blobs, calibration data, private keys or credentials, network profiles,
  personal logs or telemetry.

## AI-assisted project

This is an AI-assisted project: the code changes and documentation were
developed with help from AI tools, reviewed and tested by the repository
owner (`Vudek`). AI assistance does not replace human review or hardware
validation.
