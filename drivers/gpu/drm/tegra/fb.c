// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2012-2013 Avionic Design GmbH
 * Copyright (C) 2012 NVIDIA CORPORATION.  All rights reserved.
 *
 * Based on the KMS/FB DMA helpers
 *   Copyright (C) 2012 Analog Devices Inc.
 */

#include <linux/console.h>
#include <linux/overflow.h>

#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_gem_framebuffer_helper.h>
#include <drm/drm_modeset_helper.h>
#include <drm/drm_print.h>

#include "drm.h"
#include "gem.h"

struct tegra_bo *tegra_fb_get_plane(struct drm_framebuffer *framebuffer,
				    unsigned int index)
{
	return to_tegra_bo(drm_gem_fb_get_obj(framebuffer, index));
}

bool tegra_fb_is_bottom_up(struct drm_framebuffer *framebuffer)
{
	struct tegra_bo *bo = tegra_fb_get_plane(framebuffer, 0);

	if (bo->flags & TEGRA_BO_BOTTOM_UP)
		return true;

	return false;
}

static int tegra_fb_tiling_from_modifier(uint64_t modifier,
					 struct tegra_bo_tiling *tiling)
{
	if (fourcc_mod_is_vendor(modifier, NVIDIA)) {
		if ((modifier & DRM_FORMAT_MOD_NVIDIA_SECTOR_LAYOUT) == 0)
			tiling->sector_layout = TEGRA_BO_SECTOR_LAYOUT_TEGRA;
		else
			tiling->sector_layout = TEGRA_BO_SECTOR_LAYOUT_GPU;

		modifier &= ~DRM_FORMAT_MOD_NVIDIA_SECTOR_LAYOUT;
	}

	/*
	 * The canonical block-linear modifier produced by the GPU stack
	 * (nouveau, NVK) uses the "generic" page kind 0xfe and stores
	 * log2(block height in GOBs) in bits 3:0. The display controller
	 * describes the same memory layout as 16BX2_BLOCK(height) with page
	 * kind 0, so accept the canonical form and map it to the same tiling.
	 */
	if (fourcc_mod_is_vendor(modifier, NVIDIA) && (modifier & 0x10)) {
		uint64_t base = modifier & ~0xfULL;
		unsigned int height = modifier & 0xf;

		if (base == (DRM_FORMAT_MOD_NVIDIA_BLOCK_LINEAR_2D(0, 0, 0, 0xfe, 0) &
			     ~0xfULL)) {
			if (height > 5) {
				DRM_DEBUG_KMS("unsupported block height: %u\n",
					      height);
				return -EINVAL;
			}

			tiling->mode = TEGRA_BO_TILING_MODE_BLOCK;
			tiling->value = height;
			return 0;
		}
	}

	switch (modifier) {
	case DRM_FORMAT_MOD_LINEAR:
		tiling->mode = TEGRA_BO_TILING_MODE_PITCH;
		tiling->value = 0;
		break;

	case DRM_FORMAT_MOD_NVIDIA_TEGRA_TILED:
		tiling->mode = TEGRA_BO_TILING_MODE_TILED;
		tiling->value = 0;
		break;

	case DRM_FORMAT_MOD_NVIDIA_16BX2_BLOCK(0):
		tiling->mode = TEGRA_BO_TILING_MODE_BLOCK;
		tiling->value = 0;
		break;

	case DRM_FORMAT_MOD_NVIDIA_16BX2_BLOCK(1):
		tiling->mode = TEGRA_BO_TILING_MODE_BLOCK;
		tiling->value = 1;
		break;

	case DRM_FORMAT_MOD_NVIDIA_16BX2_BLOCK(2):
		tiling->mode = TEGRA_BO_TILING_MODE_BLOCK;
		tiling->value = 2;
		break;

	case DRM_FORMAT_MOD_NVIDIA_16BX2_BLOCK(3):
		tiling->mode = TEGRA_BO_TILING_MODE_BLOCK;
		tiling->value = 3;
		break;

	case DRM_FORMAT_MOD_NVIDIA_16BX2_BLOCK(4):
		tiling->mode = TEGRA_BO_TILING_MODE_BLOCK;
		tiling->value = 4;
		break;

	case DRM_FORMAT_MOD_NVIDIA_16BX2_BLOCK(5):
		tiling->mode = TEGRA_BO_TILING_MODE_BLOCK;
		tiling->value = 5;
		break;

	default:
		DRM_DEBUG_KMS("unknown format modifier: %llx\n", modifier);
		return -EINVAL;
	}

	return 0;
}

int tegra_fb_get_tiling(struct drm_framebuffer *framebuffer,
			struct tegra_bo_tiling *tiling)
{
	return tegra_fb_tiling_from_modifier(framebuffer->modifier, tiling);
}

static const struct drm_framebuffer_funcs tegra_fb_funcs = {
	.destroy = drm_gem_fb_destroy,
	.create_handle = drm_gem_fb_create_handle,
};

static
struct drm_framebuffer *tegra_fb_alloc(struct drm_device *drm,
				       const struct drm_format_info *info,
				       const struct drm_mode_fb_cmd2 *mode_cmd,
				       struct tegra_bo **planes,
				       unsigned int num_planes)
{
	struct drm_framebuffer *fb;
	unsigned int i;
	int err;

	fb = kzalloc_obj(*fb);
	if (!fb)
		return ERR_PTR(-ENOMEM);

	drm_helper_mode_fill_fb_struct(drm, fb, info, mode_cmd);

	for (i = 0; i < fb->format->num_planes; i++)
		fb->obj[i] = &planes[i]->gem;

	err = drm_framebuffer_init(drm, fb, &tegra_fb_funcs);
	if (err < 0) {
		dev_err(drm->dev, "failed to initialize framebuffer: %d\n",
			err);
		kfree(fb);
		return ERR_PTR(err);
	}

	return fb;
}

static int tegra_fb_plane_size(const struct drm_format_info *info,
			       const struct drm_mode_fb_cmd2 *cmd,
			       unsigned int plane,
			       const struct tegra_bo_tiling *tiling,
			       u64 *size)
{
	u64 width = cmd->width;
	u64 height = cmd->height;
	u64 pitch = cmd->pitches[plane];
	u64 offset = cmd->offsets[plane];
	u64 lines, line;

	if (plane) {
		width = cmd->width / info->hsub;
		if (cmd->width % info->hsub)
			width++;
		height = cmd->height / info->vsub;
		if (cmd->height % info->vsub)
			height++;
	}

	if (!width || !height || !pitch)
		return -EINVAL;

	/*
	 * TRM 21.4.1: B_LINE_STRIDE must be aligned to 64B for both
	 * pitch-linear and block-linear surfaces, including planar YUV.
	 */
	if (pitch & 63) {
		DRM_DEBUG_KMS("plane %u pitch %llu is not 64B aligned\n",
			      plane, pitch);
		return -EINVAL;
	}

	/*
	 * TRM 21.4.1: start address is 64B aligned for pitch-linear and
	 * 512B for block-linear.  B_START_ADDR itself documents 256B and the
	 * window programming restrictions require 256B for tiled mode;
	 * accept that weaker requirement to avoid rejecting valid external
	 * importers while still catching misaligned planes.
	 */
	if (offset & 63 ||
	    (tiling->mode == TEGRA_BO_TILING_MODE_BLOCK && (offset & 255))) {
		DRM_DEBUG_KMS("plane %u offset %llu is misaligned\n",
			      plane, offset);
		return -EINVAL;
	}

	if (check_mul_overflow(height - 1, pitch, &lines) ||
	    check_mul_overflow(width, (u64)info->cpp[plane], &line) ||
	    check_add_overflow(lines, line, &lines) ||
	    check_add_overflow(lines, offset, size))
		return -EOVERFLOW;

	return 0;
}

struct drm_framebuffer *tegra_fb_create(struct drm_device *drm,
					struct drm_file *file,
					const struct drm_format_info *info,
					const struct drm_mode_fb_cmd2 *cmd)
{
	struct tegra_bo *planes[DRM_FORMAT_MAX_PLANES];
	struct drm_gem_object *gem;
	struct tegra_bo_tiling tiling = { 0 };
	struct drm_framebuffer *fb;
	u64 sizes[DRM_FORMAT_MAX_PLANES];
	unsigned int i;
	int err;

	if (!info->num_planes || info->num_planes > DRM_FORMAT_MAX_PLANES ||
	    !cmd->width || !cmd->height)
		return ERR_PTR(-EINVAL);

	err = tegra_fb_tiling_from_modifier(cmd->modifier[0], &tiling);
	if (err < 0)
		return ERR_PTR(err);

	for (i = 0; i < info->num_planes; i++) {
		err = tegra_fb_plane_size(info, cmd, i, &tiling, &sizes[i]);
		if (err < 0)
			return ERR_PTR(err);
	}

	for (i = 0; i < info->num_planes; i++) {
		gem = drm_gem_object_lookup(file, cmd->handles[i]);
		if (!gem) {
			err = -ENXIO;
			goto unreference;
		}

		if (gem->size < sizes[i]) {
			err = -EINVAL;
			drm_gem_object_put(gem);
			goto unreference;
		}

		planes[i] = to_tegra_bo(gem);
	}

	fb = tegra_fb_alloc(drm, info, cmd, planes, i);
	if (IS_ERR(fb)) {
		err = PTR_ERR(fb);
		goto unreference;
	}

	return fb;

unreference:
	while (i--)
		drm_gem_object_put(&planes[i]->gem);

	return ERR_PTR(err);
}
