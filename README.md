> [!IMPORTANT]
> 
> This kernel was recently moved to support the latest SHIELD Tablet bootloader **instead** of the first one. Keep this in mind if you're updating it or following past instructions.

# Mainline Linux for the NVIDIA SHIELD Tablet

> [!IMPORTANT]
> 
> This kernel is tested exclusively on an NVIDIA SHIELD Tablet K1 with the 5.2.0 image's bootloader.
> However, it should work on all SHIELD Tablet models, as long as they use their latest bootloader (which is identical accross all models).
> If your bootloader (Volume Down + Power) says `4.00.2016.04-8b2413b7`, you're (probably) good to go !
>
> **Use this kernel at your own risk.**
> 
> It is still in a somewhat experimental state. When using this kernel, you agree to the possibility of hardware damage. I've had none so far, but cannot guarantee you won't.

## Compatibility and build notes

- A U-Boot port is in the works, but not yet finished and published.
- This port uses `shieldtablet_defconfig` to store its default kernel configuration.
- **Recommended compiler flags:**

  ```text
  -march=armv7ve -mtune=cortex-a15
  ```

## Current status

### ✅ Fully functional

- **Backlight**
- **Battery fuel gauge:** onsemi LC709203F (custom driver: `lc709203f`)
- **Charger:** TI BQ24192 (driver: `bq24190-charger`)
- **CPUs:** 4× 2.1 GHz Cortex-A15
- **DRM:** `tegradrm` & `simpledrm`
- **eMMC:** SanDisk SDW16G
- **Hardware keys:** "Power", "Volume Up", "Volume Down", and "Lid Switch" function perfectly.
  - Stylus Pen Detection is untested, as the K1 model doesn't have it.
  - "Camera Focus" is configured by downstream, but seems to be an oddity.
- **Magnetometer:** Asahi Kasei AK8963 (driver: `ak8975`)
- **Motion tracking:** Invensense MPU6515 (driver: `inv-mpu6050-i2c`)
- **microSD card slot:** Enabled, but UHS-I support is untested. **At your own risk.**
- **Thermal sensors:** Using `tegra_soctherm` & `generic_adc_thermal`
- **Thermal zones**
- **USB:** Host and device mode (OTG) on the micro-USB port, with role and VBUS switching through the Palmas PMIC's extcon. Uses the ChipIdea EHCI/UDC controller (`ci_hdrc_tegra`), XUSB is not used.
  - Tested with a USB mass-storage stick (host) and a CDC-ACM gadget (device).
- **Voltage monitor:** TI INA3221 (driver: `ina3221`)

### 🟡 Fully functional, with quirks

- **Audio:** Realtek RT5639 Codec
- **Bluetooth:** Broadcom BCM43241B0 (driver: `hci_bcm`)
- **Touchscreen:** Raydium RM31080 (custom driver: `raydium-rm31080-spi-bridge`)
- **Wi-Fi:** Broadcom BCM43241B0 (driver: `brcmfmac`)

### ⚠️ Partially functional

- **Display:**
  - Can on very rare occasion crash on startup with a screen whiteout effect. I suggest quickly emergency rebooting with the power button should this happen.
- **GPU:** Using `nouveau`. Pretty unstable, and works only with a patch to Mesa: [mesa-tegra](https://github.com/JordanViknar/mesa-tegra/tree/tegra-fixes).
  - Xorg seems to have major issues, Wayland works quite better.
  - Personally, I have `MESA_LOADER_DRIVER_OVERRIDE=tegra` in `/etc/environment` and then enable software rendering for applications that are too buggy.
  - Example for GTK apps: `GSK_RENDERER=cairo`
- **HDMI:** Audio is fully functional, but HDMI in general is unstable.
  - It can crash the kernel if connected in some situations (during framebuffer usage, some monitor setups ?).

### Configured, untested

- **Headset connected through jack**
- **HDMI CEC**

### ❌ Non-functional / Not worked on yet

- **GPS**
- **Camera**
- **Suspend**

### Unplanned (excluding external contributions)

- **3G/LTE:** My SHIELD Tablet is a K1, it only has Wi-Fi.
- **Stylus:** I don't have the stylus.

## Custom drivers

Drivers that are unique to this kernel port and not mainlined:

- **Battery fuel gauge - `lc709203f`**
  - Custom driver for the fuel gauge chip, based on the one from Zephyr RTOS.
  - See `drivers/power/supply/lc709203f-fuel-gauge.c`

- **Touchscreen - `raydium-rm31080-spi-bridge`**
  - Reproduces the `/dev/touch` misc-device protocol that the original out-of-tree downstream Raydium kernel driver exposed, so the closed-source Android userspace touch stack can be used unmodified on a mainline kernel.
  - It does not decode touch data itself, and is not intended to be upstreamed.
  - Unlike the L4T port driver, no separate Xorg configuration is required, and this driver has been confirmed to work with Wayland as a result.
  - See `drivers/input/touchscreen/raydium-rm31080-spi-bridge.c`.

## Quirks

### Minor

- **Audio:** Userspace needs custom ALSA UCM and Wireplumber configuration to work properly with the tablet's audio hardware.
  - See [linux-shieldtablet-rootfs](https://github.com/JordanViknar/linux-shieldtablet-rootfs)
- **Wi-Fi & Bluetooth:** Requires firmware files inside initramfs.
  - See [linux-shieldtablet-firmware](https://github.com/JordanViknar/linux-shieldtablet-firmware)
- **GPU:** Requires firmware files inside initramfs.
  - See [linux-shieldtablet-firmware](https://github.com/JordanViknar/linux-shieldtablet-firmware)

### Major

- **Bootloader:**
  - Might be sensitive to kernel/initramfs failures if the image is too large when using the NVIDIA bootloader.
  - Tablet softlocks when rebooting from my mainline-based kernel to a downstream kernel, not the other way around though.
- **Touchscreen:** Requires the closed-source downstream Android userspace touch stack (`ts.default.so` / `librm31080.so`), run with `rm-wrapper`.
  - Check my old [Xubuntu 22.04 rootfs builder](https://github.com/JordanViknar/shieldtablet-l4t-kernel-multirom-builder) for a working example in its code. The current kernel driver alone produces no touch events.

## Implementation notes

### Audio

The SHIELD Tablet does not wire up a dedicated headphone-detect GPIO. Instead, the RT5639 uses its built-in jack detection (`realtek,jack-detect-source`), requiring a small generic addition to `tegra_asoc_machine.c` to support codecs with `.set_jack()` but no HP detect GPIO.

Audio routing (speaker/headphones, microphone selection, etc.) is supposed to be handled entirely in userspace via ALSA UCM + WirePlumber.

Because the RT5639 exposes speaker and headphone outputs through a shared PCM, UCM presents them as separate profiles rather than switchable ports. WirePlumber's `auto-profile` rule provides automatic switching.

This seems to be an upstream rt5640 UCM limitation also affecting other devices.

### Display

After a while under high system load, parallel lines used to appear on parts of the screen. The display controller and DSI reported no underflow, so the problem was in the DSI link itself: with a marginal signal, temperature or electrical noise from CPU load can be enough to cause bit errors.

The DSI pads have a delay trim for each data lane (`DSI_PAD_CONTROL_1`, `OUTADJ0`-`3`, about 40 ps per step) that mainline leaves at 0. NVIDIA's Tegra X1 reference manual says the right values depend on the PCB trace layout and gives no default. The downstream kernel sets them to 4 for this tablet's panel. Setting 2, 4 or 6 at runtime made the lines disappear, and 0 brought them back.

Added optional `nvidia,data-lane-0-tap-delay` to `nvidia,data-lane-3-tap-delay` properties (0-7, default 0) to the Tegra DSI binding, applied when the pads are calibrated. The device tree sets them to 4. I don't know whether other boards or panels need them.

See `drivers/gpu/drm/tegra/dsi.c`.

### HDMI Audio

The HPD GPIO backing the HDMI connector has no hardware debounce, and some sinks briefly pulse HPD low after a mode change/resync.

`tegra_hdmi_connector_detect()` cleared `HDMI_NV_PDISP_SOR_AUDIO_HDA_PRESENSE` on any such blip with no way to restore it short of a full encoder disable/enable, so audio could break until a lucky reconnect (video was unaffected, since it doesn't use this register).

Fixed by corroborating HPD against the DDC bus in `tegra_output_connector_detect()`, since DDC only responds while a sink is genuinely present. `tegra_output_ddc_alive()` waits for consecutive reads to agree, since connector pins don't all make/break contact at once.

A sturdier version would compare sink identity across the debounce window instead, closer to `amdgpu_dm`'s handling of the same problem.

See `drivers/gpu/drm/tegra/output.c`.

### SMP

The 5.2.0 bootloader's firmware implements PSCI 0.2 and powers CPU1-3 on itself, so the generic PSCI SMP operations are used. The one catch is that the firmware ignores the Thumb bit of the CPU_ON entry point and always enters in ARM state, which a Thumb-2 kernel's `secondary_startup` is not. CPU_ON is therefore given `secondary_startup_arm` instead, the same way the newer downstream kernels use their ARM-mode `tegra_secondary_startup` stub.

Alternatively, you may simply set `CONFIG_THUMB2_KERNEL=n`, which doesn't need the workaround but makes the kernel larger.

This kernel port configures both.

See:

- `arch/arm/mach-tegra/platsmp.c`

### Power-off

The 5.2.0 bootloader's firmware advertises PSCI 0.2, but its `SYSTEM_OFF` does not work: calling it never returns. `SYSTEM_RESET` works.

When the kernel finds a PSCI 0.2 firmware it claims the legacy `pm_power_off` hook for `SYSTEM_OFF`, and the Palmas driver only installs its own power-off callback if that hook is still free. The PMIC, which is what actually cuts the power on this tablet, was therefore never reached. The screen turned off, but the tablet stayed powered until the power button was held for ten seconds.

Running the PMIC's handler after PSCI's does not help, since the firmware call never returns. The device tree therefore describes the firmware as PSCI 0.1 (`arm,psci`) with explicit `cpu_on`/`cpu_off` function IDs. PSCI 0.1 neither claims `pm_power_off` nor registers a restart handler, so `SYSTEM_OFF` is never called, the PMIC powers the tablet off, and the PMC restart handler restarts it instead of `SYSTEM_RESET`.

The catch is that PSCI 0.1 has no `AFFINITY_INFO`, so CPU hotplug cannot confirm that a CPU is really off before it is brought back.

See `arch/arm/boot/dts/nvidia/tegra124-nvidia-shieldtablet-vendor.dts`.

### USB Device Mode

VBUS and ID on the micro-USB port are sensed by the Palmas PMIC (reported through its extcon), and ChipIdea switched to device mode correctly, but a PC never saw the tablet.

Presumably the SoC's own VBUS/session-valid inputs do not see VBUS on this board. U-Boot and the downstream `tegra_udc` driver both force those inputs to "valid" in software, which mainline's PHY driver never did.

Added an opt-in `nvidia,pmu-vbus-detection` property that makes the PHY force them while it is powered in device/OTG mode, and release them again on power off so the hardware VBUS wake path is untouched during suspend.

Removing the property again breaks device mode, so it is required on this board. It may also be what keeps device mode from working on other Tegra124 boards with PMIC-sensed VBUS such as the Xiaomi Mi Pad (`xiaomi-mocha`), but I have not tested that.

See `drivers/usb/phy/phy-tegra-usb.c`.

### USB Host Mode

USB mass-storage devices enumerated but never produced a block device: a bogus "Max LUN 117", then repeated port resets as soon as the SCSI scan started, with no errors reported by the controller.

ChipIdea's `CI_HDRC_REQUIRES_ALIGNED_DMA` workaround (used by Tegra) bounces URBs whose length is not a multiple of 4 through a temporary buffer.

`usb-storage` sends its command/status wrappers (31/13 bytes) and the GET_MAX_LUN request through a buffer it already DMA-mapped, so the USB core does not map the temporary one: the controller keeps using the original buffer, but on completion the never-written temporary buffer was copied back over the received data.

Replies came back as uninitialised memory, so the status wrappers failed `usb-storage`'s signature check and triggered its reset recovery.

The fix is simply to not bounce URBs whose buffer is already mapped.

See `drivers/usb/chipidea/host.c`.

## AI Notice

This port is a prototype, and due to time constraints and the complexity of this port, I was helped by LLMs for some of the C code and research.

It has been fully tested on my personal tablet, and I made sure to understand the underlying issues and suggested solutions.

If this is problematic for you, you are free to develop your own port and to use mine as reference. Do note a lot of the code will eventually be rewritten manually to ensure upstream-worthy quality.

## Q&A

### Wasn't this port called "linux-tn8"?

**A:** The NVIDIA SHIELD Tablet's official codename is "Tegra Note 8" (TN8). The device tree name was based on the downstream kernel's naming scheme.

However, considering:

1. The Xiaomi Mi Pad is also a TN8 device technically speaking: [Xiaomi Kernel OpenSource](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/commit/79b4898e25fe3b506ff902e182b47068598c838a)
2. Earlier revisions of the board are also referred to as TN8.
3. Most community projects use "shieldtablet" as codename.

I have switched the kernel's codename to **`shieldtablet`** to avoid confusion.

## Credits

### Previous mainline port attempts

- **Alexandre Courbot** - original basic Linux 3.17 mainline port for the original bootloader, luckily saved from deletion by Andrew Querol:
  - [winsock/linux](https://github.com/winsock/linux/tree/st8)
- **Aaron Kling** - more recent partial device trees for the NVIDIA SHIELD Tablet and Ardbeg:
  - [`tegra124-tn8.dts`](https://gitlab.incom.co/CM-Shield/android_hardware_nvidia_t124_lineage/-/blob/lineage-24.0/tegra124-tn8.dts)
  - [`tegra124-ardbeg.dts`](https://gitlab.incom.co/CM-Shield/android_hardware_nvidia_t124_lineage/-/blob/lineage-24.0/tegra124-ardbeg.dts)

### Other devices' mainline ports

- **`tegra124-xiaomi-mocha.dts`** - the other publicly-released TN8 device, very similar to the SHIELD Tablet and already upstreamed. Used for some comparisons and general structure. Extremely helpful.
- **`tegra30-asus-nexus7-grouper-common.dtsi`** - helped me with audio support, as they use the same RT5640/RT5639 codec.
- **`tegra234-p3737-0000+p3701.dtsi`** and **`tegra234-p3740-0002+p3701-0008.dts`** - helped me tremendously with headphones support, since they also use the RT5640/RT5639 codec's `jack-detect-source` property.

### Downstream kernels

- LineageOS's downstream kernel for the NVIDIA SHIELD Tablet was used as base:
  - [android_kernel_nvidia_shield](https://github.com/LineageOS/android_kernel_nvidia_shield)
- The original Linux4Tegra port's downstream DTS was also used as base:
  - [XDA thread](https://xdaforums.com/t/linux4tegra-r23-1-r24-1-beta-for-the-shield-tablet.2985238/)
  - [STLinux-Kernel](https://github.com/bogsen/STLinux-Kernel)
  - [Decompiled L4T DTS](https://gist.github.com/JordanViknar/8fef373312b60890d718846927095e6b)
