# SPDX-License-Identifier: GPL-2.0
tegra-vde-y := vde.o iommu.o dmabuf-cache.o h264.o v4l2.o tegra124-layout-arm.o
tegra-vde-$(CONFIG_KERNEL_MODE_NEON) += tegra124-layout-neon.o
obj-$(CONFIG_VIDEO_TEGRA_VDE)	+= tegra-vde.o
