/*
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 *
 * based in part on anv driver which is:
 * Copyright © 2015 Intel Corporation
 *
 * SPDX-License-Identifier: MIT
 */

/* What is needed of Mesa 25.3.1's src/amd/vulkan/radv_device.h to compile shaders without the Vulkan driver. */

#ifndef RADV_DEVICE_H
#define RADV_DEVICE_H

#include "radv_physical_device.h"

struct radv_device_cache_key {
   uint32_t image_2d_view_of_3d : 1;
   uint32_t mesh_shader_queries : 1;
   uint32_t primitives_generated_query : 1;
};

struct radv_device {
   struct radv_physical_device pdev;
   struct radv_device_cache_key cache_key;
   bool load_grid_size_from_user_sgpr;

   /* (not the driver's: what the request asks of every stage) */
   bool emulated_gpu;
   int spec_constant_set;

   /* (not the driver's: what went wrong, for the request's result) */
   char *error;
};

static inline const struct radv_physical_device *
radv_device_physical(const struct radv_device *dev)
{
   return &dev->pdev;
}

#endif /* RADV_DEVICE_H */
