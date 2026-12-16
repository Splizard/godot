/*
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 *
 * based in part on anv driver which is:
 * Copyright © 2015 Intel Corporation
 *
 * SPDX-License-Identifier: MIT
 */

/* What is needed of Mesa 25.3.1's src/amd/vulkan/radv_physical_device.h and radv_instance.h to compile shaders without
 * the Vulkan driver. */

#ifndef RADV_PHYSICAL_DEVICE_H
#define RADV_PHYSICAL_DEVICE_H

#include "util/u_math.h"
#include "ac_gpu_info.h"
#include "nir.h"
#include "radv_constants.h"
#include "radv_shader_args.h"

struct radv_instance {
   struct {
      struct {
         bool disable_aniso_single_level;
         bool disable_trunc_coord;
      } debug;
   } drirc;
};

struct radv_physical_device {
   struct radeon_info info;
   struct radv_instance instance;

   bool use_fmask;
   bool use_ngg_streamout;
   bool emulate_ngg_gs_query_pipeline_stat;

   uint8_t ps_wave_size;
   uint8_t cs_wave_size;
   uint8_t ge_wave_size;

   struct {
      uint32_t num_entries;
      uint32_t payload_entry_size;
   } task_info;

   nir_shader_compiler_options nir_options[MESA_VULKAN_SHADER_STAGES];
};

static inline const struct radv_instance *
radv_physical_device_instance(const struct radv_physical_device *pdev)
{
   return &pdev->instance;
}

static inline bool
radv_use_llvm_for_stage(const struct radv_physical_device *pdev, UNUSED mesa_shader_stage stage)
{
   return false;
}

static inline uint32_t
radv_get_sampled_image_desc_size(const struct radv_physical_device *pdev)
{
   /* Main descriptor + FMASK desccriptor if needed. */
   return 32 + (pdev->use_fmask ? 32 : 0);
}

static inline uint32_t
radv_get_combined_image_sampler_desc_size(const struct radv_physical_device *pdev)
{
   const uint32_t image_desc_size = radv_get_sampled_image_desc_size(pdev);

   return align(image_desc_size + RADV_SAMPLER_DESC_SIZE, 32);
}

static inline uint32_t
radv_get_combined_image_sampler_offset(const struct radv_physical_device *pdev)
{
   return radv_get_combined_image_sampler_desc_size(pdev) - RADV_SAMPLER_DESC_SIZE;
}

#endif /* RADV_PHYSICAL_DEVICE_H */
