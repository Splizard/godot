/*
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 * Copyright © 2022 Collabora, LTD
 *
 * based in part on anv driver which is:
 * Copyright © 2015 Intel Corporation
 *
 * SPDX-License-Identifier: MIT
 */

/* Compiles SPIR-V to the machine code of a PlayStation 5's GPU with what RADV, Mesa's Vulkan driver for AMD's GPUs, is
 * made of, and without the driver: see agc_compiler.h.
 *
 * What is done, in which order and with which options is what Mesa 25.3.1's RADV does to the stages of a pipeline on a
 * Navi 21 (GFX10.3), and the functions here that begin with radv_ are its own, from src/amd/vulkan, less what is for
 * other GPUs, for other kinds of stages, and for pipelines that are not made here:
 *
 *  - radv_shader.c: radv_get_nir_options, radv_optimize_nir*, radv_shader_choose_subgroup_size (with
 *    vk_set_subgroup_size of src/vulkan/runtime/vk_pipeline.c), radv_shader_spirv_to_nir, radv_lower_ngg,
 *    radv_should_use_wgp_mode, radv_precompute_registers*, radv_postprocess_binary_config,
 *    radv_aco_build_shader_binary, radv_shader_nir_to_asm, radv_compute_spi_ps_input
 *  - radv_pipeline.c: radv_shader_layout_init, radv_postprocess_nir
 *  - radv_pipeline_graphics.c: radv_generate_graphics_state_key, radv_link_shaders, radv_remove_*,
 *    radv_graphics_shaders_link_varyings, radv_graphics_shaders_compile
 *  - radv_pipeline_compute.c: radv_get_compute_resource_limits, radv_compile_cs
 *  - radv_descriptor_set.c: radv_CreateDescriptorSetLayout
 *
 *  - ac_gpu_info.c (src/amd/common): ac_get_compute_resource_limits
 *
 * In this order, so that a newer Mesa's can be compared with it. The emulated_* functions are not Mesa's. */

#include "agc_compiler.h"

#include "nir/nir.h"
#include "nir/nir_builder.h"
#include "nir/radv_nir.h"
#include "spirv/nir_spirv.h"
#include "spirv/spirv_info.h"
#include "util/ralloc.h"
#include "ac_nir.h"
#include "ac_shader_util.h"
#include "aco_interface.h"
#include "radv_device.h"
#include "radv_physical_device.h"
#include "radv_pipeline_graphics.h"
#include "radv_shader.h"
#include "radv_shader_args.h"
#include "sid.h"

#include "aco_shader_info.h"
#include "radv_aco_shader_info.h"

/* The high half of every address that the code is given the low half of. */
#define AGC_ADDRESS32_HI 2

/* The GPU that is compiled for: what RADV's winsys for a device that is not there (winsys/null) says of a Navi 21, as
 * far as the code and the registers depend on it. */
static void
agc_init_device(struct radv_device *device, const AGCCompilerRequest *request)
{
   struct radv_physical_device *pdev = &device->pdev;
   struct radeon_info *info = &pdev->info;

   info->family = CHIP_NAVI21;
   info->gfx_level = GFX10_3;
   info->num_se = 4;
   info->max_se = 4;
   info->has_graphics = true;
   info->has_distributed_tess = true;
   info->has_rbplus = true;
   info->rbplus_allowed = true;
   info->has_packed_math_16bit = true;
   info->has_accelerated_dot_product = true;
   info->has_3d_cube_border_color_mipmap = true;
   info->has_image_opcodes = true;
   info->has_dedicated_vram = true;
   info->has_image_bvh_intersect_ray = true;
   info->address32_hi = AGC_ADDRESS32_HI;
   info->lds_size_per_workgroup = 64 * 1024;
   info->max_render_backends = 16;
   info->max_waves_per_simd = 16;
   info->num_physical_sgprs_per_simd = 128 * info->max_waves_per_simd;
   info->num_physical_wave64_vgprs_per_simd = 512;
   info->num_simd_per_compute_unit = 2;
   info->hs_offchip_workgroup_dw_size = 8192;
   info->ip[AMD_IP_GFX].num_queues = 1;

   pdev->use_fmask = true;
   pdev->emulate_ngg_gs_query_pipeline_stat = true;
   pdev->cs_wave_size = 64;
   pdev->ps_wave_size = 64;
   pdev->ge_wave_size = 64;

   device->load_grid_size_from_user_sgpr = true;
   device->emulated_gpu = request->emulated_gpu;
   device->spec_constant_set = request->constants_set;

   /* (radv_get_nir_options) */
   for (mesa_shader_stage stage = MESA_SHADER_VERTEX; stage <= MESA_SHADER_COMPUTE; stage++) {
      nir_shader_compiler_options *options = &pdev->nir_options[stage];

      ac_nir_set_options(info, false, options);

      options->max_unroll_iterations = 32;
      options->max_unroll_iterations_aggressive = 128;
      options->lower_doubles_options = nir_lower_drcp | nir_lower_dsqrt | nir_lower_drsq | nir_lower_ddiv;
      options->io_options |= nir_io_mediump_is_32bit | nir_io_radv_intrinsic_component_workaround;
      options->varying_expression_max_cost = ac_nir_varying_expression_max_cost;

      if (device->emulated_gpu) {
         /* An emulator of the GPU may lack the multiply that makes zero of zero times anything, which this has a power
          * use so that zero to the power of zero is one. */
         options->has_fmulz = false;
         options->lower_fsign = true;
         /* Nor may it clamp what an add or a subtract of integers makes, which a division by a constant is otherwise
          * compiled to. */
         options->lower_uadd_sat = true;
         options->lower_usub_sat = true;
         options->lower_iadd_sat = true;
      }
   }
}

/* What went wrong, for the result's error: a line for each. */
static void
agc_error(struct radv_device *device, const char *message)
{
   if (device->error)
      ralloc_asprintf_append(&device->error, "\n%s", message);
   else
      device->error = ralloc_strdup(NULL, message);
}

/* (of src/amd/common/ac_gpu_info.c, the rest of which asks a kernel driver what the GPU is) */
unsigned
ac_get_compute_resource_limits(const struct radeon_info *info, unsigned waves_per_threadgroup,
                               unsigned max_waves_per_sh, unsigned threadgroups_per_cu)
{
   unsigned compute_resource_limits = S_00B854_SIMD_DEST_CNTL(waves_per_threadgroup % 4 == 0);

   if (info->gfx_level >= GFX7) {
      unsigned num_cu_per_se = info->num_cu / info->num_se;

      /* Gfx9 should set the limit to max instead of 0 to fix high priority compute. */
      if (info->gfx_level == GFX9 && !max_waves_per_sh) {
         max_waves_per_sh = info->max_good_cu_per_sa * info->num_simd_per_compute_unit *
                            info->max_waves_per_simd;
      }

      /* On GFX12+, WAVES_PER_SH means waves per SE. */
      if (info->gfx_level >= GFX12)
         max_waves_per_sh *= info->max_sa_per_se;

      /* Force even distribution on all SIMDs in CU if the workgroup
       * size is 64. This has shown some good improvements if # of CUs
       * per SE is not a multiple of 4.
       */
      if (num_cu_per_se % 4 && waves_per_threadgroup == 1)
         compute_resource_limits |= S_00B854_FORCE_SIMD_DIST(1);

      assert(threadgroups_per_cu >= 1 && threadgroups_per_cu <= 8);
      compute_resource_limits |=
         S_00B854_WAVES_PER_SH(max_waves_per_sh) | S_00B854_CU_GROUP_COUNT(threadgroups_per_cu - 1);
   } else {
      /* GFX6 */
      if (max_waves_per_sh) {
         unsigned limit_div16 = DIV_ROUND_UP(max_waves_per_sh, 16);
         compute_resource_limits |= S_00B854_WAVES_PER_SH_GFX6(limit_div16);
      }
   }
   return compute_resource_limits;
}

static uint8_t
vectorize_vec2_16bit(const nir_instr *instr, const void *_)
{
   if (instr->type != nir_instr_type_alu)
      return 0;

   const nir_alu_instr *alu = nir_instr_as_alu(instr);
   switch (alu->op) {
   case nir_op_f2e4m3fn:
   case nir_op_f2e4m3fn_sat:
   case nir_op_f2e4m3fn_satfn:
   case nir_op_f2e5m2:
   case nir_op_f2e5m2_sat:
   case nir_op_e4m3fn2f:
   case nir_op_e5m22f:
      return 2;
   default:
      break;
   }

   const unsigned bit_size = alu->def.bit_size;
   if (bit_size == 16)
      return 2;
   else if (bit_size == 8)
      return 4;
   else
      return 1;
}

void
radv_optimize_nir(struct nir_shader *shader, bool optimize_conservatively)
{
   bool progress;

   struct set *skip = _mesa_pointer_set_create(NULL);
   do {
      progress = false;

      NIR_LOOP_PASS(progress, skip, shader, nir_split_array_vars, nir_var_function_temp);
      NIR_LOOP_PASS(progress, skip, shader, nir_shrink_vec_array_vars, nir_var_function_temp | nir_var_mem_shared);

      if (!shader->info.var_copies_lowered) {
         /* Only run this pass if nir_lower_var_copies was not called
          * yet. That would lower away any copy_deref instructions and we
          * don't want to introduce any more.
          */
         NIR_LOOP_PASS(progress, skip, shader, nir_opt_find_array_copies);
      }

      NIR_LOOP_PASS(progress, skip, shader, nir_opt_memcpy);
      NIR_LOOP_PASS(progress, skip, shader, nir_opt_copy_prop_vars);
      NIR_LOOP_PASS(progress, skip, shader, nir_opt_dead_write_vars);
      NIR_LOOP_PASS(_, skip, shader, nir_lower_vars_to_ssa);

      NIR_LOOP_PASS(_, skip, shader, nir_lower_alu_width, vectorize_vec2_16bit, NULL);
      NIR_LOOP_PASS(_, skip, shader, nir_lower_phis_to_scalar, ac_nir_lower_phis_to_scalar_cb, NULL);

      NIR_LOOP_PASS(progress, skip, shader, nir_copy_prop);
      NIR_LOOP_PASS(progress, skip, shader, nir_opt_remove_phis);
      NIR_LOOP_PASS(progress, skip, shader, nir_opt_dce);
      NIR_LOOP_PASS(progress, skip, shader, nir_opt_dead_cf);
      bool opt_loop_progress = false;
      NIR_LOOP_PASS_NOT_IDEMPOTENT(opt_loop_progress, skip, shader, nir_opt_loop);
      if (opt_loop_progress) {
         progress = true;
         NIR_LOOP_PASS(progress, skip, shader, nir_copy_prop);
         NIR_LOOP_PASS(progress, skip, shader, nir_opt_remove_phis);
         NIR_LOOP_PASS(progress, skip, shader, nir_opt_dce);
      }
      NIR_LOOP_PASS_NOT_IDEMPOTENT(progress, skip, shader, nir_opt_if, nir_opt_if_optimize_phi_true_false);
      NIR_LOOP_PASS(progress, skip, shader, nir_opt_cse);

      nir_opt_peephole_select_options peephole_select_options = {
         .limit = 8,
         .indirect_load_ok = true,
         .expensive_alu_ok = true,
         .discard_ok = true,
      };
      NIR_LOOP_PASS(progress, skip, shader, nir_opt_peephole_select, &peephole_select_options);
      NIR_LOOP_PASS(progress, skip, shader, nir_opt_constant_folding);
      NIR_LOOP_PASS(progress, skip, shader, nir_opt_intrinsics);
      NIR_LOOP_PASS_NOT_IDEMPOTENT(progress, skip, shader, nir_opt_algebraic);
      NIR_LOOP_PASS(progress, skip, shader, nir_opt_phi_to_bool);

      NIR_LOOP_PASS(progress, skip, shader, nir_opt_undef);

      if (shader->options->max_unroll_iterations) {
         NIR_LOOP_PASS_NOT_IDEMPOTENT(progress, skip, shader, nir_opt_loop_unroll);
      }
   } while (progress && !optimize_conservatively);
   _mesa_set_destroy(skip, NULL);

   NIR_PASS(progress, shader, nir_opt_shrink_vectors, true);
   NIR_PASS(progress, shader, nir_remove_dead_variables,
            nir_var_function_temp | nir_var_shader_in | nir_var_shader_out | nir_var_mem_shared, NULL);

   if (shader->info.stage == MESA_SHADER_FRAGMENT && shader->info.fs.uses_discard)
      NIR_PASS(progress, shader, nir_opt_move_discards_to_top);

   NIR_PASS(progress, shader, nir_opt_move, nir_move_load_ubo);

   nir_shader_gather_info(shader, nir_shader_get_entrypoint(shader));
}

void
radv_optimize_nir_algebraic_early(nir_shader *nir)
{
   bool more_algebraic = true;
   while (more_algebraic) {
      more_algebraic = false;
      NIR_PASS(_, nir, nir_copy_prop);
      NIR_PASS(_, nir, nir_opt_dce);
      NIR_PASS(_, nir, nir_opt_constant_folding);
      NIR_PASS(_, nir, nir_opt_cse);

      nir_opt_peephole_select_options peephole_select_options = {
         .limit = 3,
         .indirect_load_ok = true,
         .expensive_alu_ok = true,
         .discard_ok = true,
      };
      NIR_PASS(_, nir, nir_opt_peephole_select, &peephole_select_options);
      NIR_PASS(_, nir, nir_opt_undef);
      NIR_PASS(_, nir, nir_opt_phi_to_bool);
      NIR_PASS(more_algebraic, nir, nir_opt_algebraic);
      NIR_PASS(_, nir, nir_opt_generate_bfi);
      NIR_PASS(_, nir, nir_opt_remove_phis);
      NIR_PASS(_, nir, nir_opt_dead_cf);
   }
}

void
radv_optimize_nir_algebraic_late(nir_shader *nir)
{
   /* Do late algebraic optimization to turn add(a,
    * neg(b)) back into subs, then the mandatory cleanup
    * after algebraic.  Note that it may produce fnegs,
    * and if so then we need to keep running to squash
    * fneg(fneg(a)).
    */
   bool more_late_algebraic = true;
   struct set *skip = _mesa_pointer_set_create(NULL);
   while (more_late_algebraic) {
      more_late_algebraic = false;
      NIR_LOOP_PASS_NOT_IDEMPOTENT(more_late_algebraic, skip, nir, nir_opt_algebraic_late);
      NIR_LOOP_PASS(_, skip, nir, nir_opt_constant_folding);
      NIR_LOOP_PASS(_, skip, nir, nir_copy_prop);
      NIR_LOOP_PASS(_, skip, nir, nir_opt_dce);
      NIR_LOOP_PASS(_, skip, nir, nir_opt_cse);
   }
   _mesa_set_destroy(skip, NULL);
}

void
radv_optimize_nir_algebraic(nir_shader *nir, bool opt_offsets, bool opt_mqsad, enum amd_gfx_level gfx_level)
{
   radv_optimize_nir_algebraic_early(nir);

   if (opt_offsets) {
      const nir_opt_offsets_options offset_options = {
         .uniform_max = 0,
         .buffer_max = ~0,
         .shared_max = UINT16_MAX,
         .shared_atomic_max = UINT16_MAX,
         .allow_offset_wrap_cb = ac_nir_allow_offset_wrap_cb,
         .cb_data = &gfx_level,
      };
      NIR_PASS(_, nir, nir_opt_offsets, &offset_options);
   }
   if (opt_mqsad)
      NIR_PASS(_, nir, nir_opt_mqsad);

   radv_optimize_nir_algebraic_late(nir);
}

static void
shared_var_info(const struct glsl_type *type, unsigned *size, unsigned *align)
{
   assert(glsl_type_is_vector_or_scalar(type));

   uint32_t comp_size = glsl_type_is_boolean(type) ? 4 : glsl_get_bit_size(type) / 8;
   unsigned length = glsl_get_vector_elements(type);
   *size = comp_size * length, *align = comp_size;
}

static bool
emulated_indexed_texture(const nir_instr *instr, const void *data)
{
   if (instr->type != nir_instr_type_tex)
      return false;
   const nir_tex_instr *tex = nir_instr_as_tex(instr);
   int at = nir_tex_instr_src_index(tex, nir_tex_src_texture_deref);
   if (at < 0)
      return false;
   nir_deref_instr *deref = nir_src_as_deref(tex->src[at].src);
   if (deref->deref_type != nir_deref_type_array || nir_src_is_const(deref->arr.index))
      return false;
   nir_deref_instr *parent = nir_deref_instr_parent(deref);
   return parent->deref_type == nir_deref_type_var && glsl_array_size(parent->type) > 0;
}

static nir_def *
emulated_indexed_texture_read(nir_builder *b, nir_tex_instr *tex, int at, nir_deref_instr *parent, nir_def *index,
                              unsigned element, unsigned count)
{
   nir_def *rest = NULL;
   if (element + 1 < count)
      nir_push_if(b, nir_ieq_imm(b, index, element));
   nir_tex_instr *copy = nir_instr_as_tex(nir_instr_clone(b->shader, &tex->instr));
   nir_deref_instr *deref = nir_build_deref_array_imm(b, parent, element);
   copy->src[at].src = nir_src_for_ssa(&deref->def);
   nir_builder_instr_insert(b, &copy->instr);
   if (element + 1 < count) {
      nir_push_else(b, NULL);
      rest = emulated_indexed_texture_read(b, tex, at, parent, index, element + 1, count);
      nir_pop_if(b, NULL);
      return nir_if_phi(b, &copy->def, rest);
   }
   return &copy->def;
}

static nir_def *
emulated_indexed_texture_lower(nir_builder *b, nir_instr *instr, void *data)
{
   nir_tex_instr *tex = nir_instr_as_tex(instr);
   int at = nir_tex_instr_src_index(tex, nir_tex_src_texture_deref);
   nir_deref_instr *deref = nir_src_as_deref(tex->src[at].src);
   nir_deref_instr *parent = nir_deref_instr_parent(deref);
   return emulated_indexed_texture_read(b, tex, at, parent, deref->arr.index.ssa, 0, glsl_array_size(parent->type));
}

static void
radv_spirv_nir_debug(void *private_data, enum nir_spirv_debug_level level, size_t spirv_offset, const char *message)
{
   if (level == NIR_SPIRV_DEBUG_LEVEL_ERROR)
      agc_error(private_data, message);
}

static void
radv_compiler_debug(void *private_data, enum aco_compiler_debug_level level, const char *message)
{
   if (level == ACO_COMPILER_DEBUG_LEVEL_ERROR)
      agc_error(private_data, message);
}

static void
radv_shader_choose_subgroup_size(struct radv_device *device, nir_shader *nir, unsigned spirv_version)
{
   const struct radv_physical_device *pdev = radv_device_physical(device);

   /* (vk_set_subgroup_size) */
   if (spirv_version >= 0x10600) {
      /* Starting with SPIR-V 1.6, varying subgroup size is the default */
   } else {
      nir->info.api_subgroup_size = RADV_SUBGROUP_SIZE;
      nir->info.max_subgroup_size = RADV_SUBGROUP_SIZE;
   }

   nir_shader_gather_info(nir, nir_shader_get_entrypoint(nir));

   unsigned wave_size;

   if (nir->info.min_subgroup_size == nir->info.max_subgroup_size) {
      wave_size = nir->info.min_subgroup_size;
   } else if (nir->info.stage == MESA_SHADER_COMPUTE) {
      const unsigned local_size =
         nir->info.workgroup_size[0] * nir->info.workgroup_size[1] * nir->info.workgroup_size[2];

      /* Use wave32 for small workgroups. */
      if (local_size <= 32)
         wave_size = 32;
      else
         wave_size = pdev->cs_wave_size;
   } else if (nir->info.stage == MESA_SHADER_FRAGMENT) {
      wave_size = pdev->ps_wave_size;
   } else {
      wave_size = pdev->ge_wave_size;
   }

   if (nir->info.api_subgroup_size == 0) {
      /* Report real wave_size for allow_varying. */
      nir->info.api_subgroup_size = wave_size;
   }

   nir->info.max_subgroup_size = wave_size;
   nir->info.min_subgroup_size = wave_size;
}

/* What a shader may use: what RADV says of a Navi 21 with every feature of Vulkan 1.3 enabled but the ones that the
 * passes for are not here: ray tracing, cooperative matrices, transform feedback, and stages other than a vertex, a
 * fragment and a compute one. */
static const struct spirv_capabilities agc_spirv_capabilities = {
   .Matrix = true,
   .Shader = true,
   .Geometry = true,
   .Tessellation = true,
   .Float16 = true,
   .Float64 = true,
   .Int64 = true,
   .Int64Atomics = true,
   .Int16 = true,
   .TessellationPointSize = true,
   .GeometryPointSize = true,
   .ImageGatherExtended = true,
   .StorageImageMultisample = true,
   .UniformBufferArrayDynamicIndexing = true,
   .SampledImageArrayDynamicIndexing = true,
   .StorageBufferArrayDynamicIndexing = true,
   .StorageImageArrayDynamicIndexing = true,
   .ClipDistance = true,
   .CullDistance = true,
   .ImageCubeArray = true,
   .SampleRateShading = true,
   .Int8 = true,
   .InputAttachment = true,
   .SparseResidency = true,
   .MinLod = true,
   .Sampled1D = true,
   .Image1D = true,
   .SampledCubeArray = true,
   .SampledBuffer = true,
   .ImageBuffer = true,
   .ImageMSArray = true,
   .StorageImageExtendedFormats = true,
   .ImageQuery = true,
   .DerivativeControl = true,
   .InterpolationFunction = true,
   .StorageImageReadWithoutFormat = true,
   .StorageImageWriteWithoutFormat = true,
   .MultiViewport = true,
   .GroupNonUniform = true,
   .GroupNonUniformVote = true,
   .GroupNonUniformArithmetic = true,
   .GroupNonUniformBallot = true,
   .GroupNonUniformShuffle = true,
   .GroupNonUniformShuffleRelative = true,
   .GroupNonUniformClustered = true,
   .GroupNonUniformQuad = true,
   .ShaderLayer = true,
   .ShaderViewportIndex = true,
   .Float8EXT = true,
   .FragmentShadingRateKHR = true,
   .SubgroupBallotKHR = true,
   .DrawParameters = true,
   .WorkgroupMemoryExplicitLayoutKHR = true,
   .WorkgroupMemoryExplicitLayout8BitAccessKHR = true,
   .WorkgroupMemoryExplicitLayout16BitAccessKHR = true,
   .SubgroupVoteKHR = true,
   .StorageBuffer16BitAccess = true,
   .UniformAndStorageBuffer16BitAccess = true,
   .StoragePushConstant16 = true,
   .StorageInputOutput16 = true,
   .DeviceGroup = true,
   .MultiView = true,
   .VariablePointersStorageBuffer = true,
   .VariablePointers = true,
   .SampleMaskPostDepthCoverage = true,
   .StorageBuffer8BitAccess = true,
   .UniformAndStorageBuffer8BitAccess = true,
   .StoragePushConstant8 = true,
   .DenormPreserve = true,
   .DenormFlushToZero = true,
   .SignedZeroInfNanPreserve = true,
   .RoundingModeRTE = true,
   .RoundingModeRTZ = true,
   .UntypedPointersKHR = true,
   .ImageGatherBiasLodAMD = true,
   .FragmentMaskAMD = true,
   .StencilExportEXT = true,
   .ImageReadWriteLodAMD = true,
   .Int64ImageEXT = true,
   .ShaderClockKHR = true,
   .QuadControlKHR = true,
   .BFloat16TypeKHR = true,
   .BFloat16DotProductKHR = true,
   .ShaderViewportIndexLayerEXT = true,
   .FragmentFullyCoveredEXT = true,
   .FragmentBarycentricKHR = true,
   .ShaderNonUniform = true,
   .RuntimeDescriptorArray = true,
   .InputAttachmentArrayDynamicIndexing = true,
   .UniformTexelBufferArrayDynamicIndexing = true,
   .StorageTexelBufferArrayDynamicIndexing = true,
   .UniformBufferArrayNonUniformIndexing = true,
   .SampledImageArrayNonUniformIndexing = true,
   .StorageBufferArrayNonUniformIndexing = true,
   .StorageImageArrayNonUniformIndexing = true,
   .InputAttachmentArrayNonUniformIndexing = true,
   .UniformTexelBufferArrayNonUniformIndexing = true,
   .StorageTexelBufferArrayNonUniformIndexing = true,
   .VulkanMemoryModel = true,
   .VulkanMemoryModelDeviceScope = true,
   .PhysicalStorageBufferAddresses = true,
   .ComputeDerivativeGroupLinearKHR = true,
   .FragmentShaderSampleInterlockEXT = true,
   .FragmentShaderPixelInterlockEXT = true,
   .DemoteToHelperInvocation = true,
   .IntegerFunctions2INTEL = true,
   .AtomicFloat32MinMaxEXT = true,
   .AtomicFloat64MinMaxEXT = true,
   .ExpectAssumeKHR = true,
   .DotProductInputAll = true,
   .DotProductInput4x8Bit = true,
   .DotProductInput4x8BitPacked = true,
   .DotProduct = true,
   .ReplicatedCompositesEXT = true,
   .GroupNonUniformRotateKHR = true,
   .FloatControls2 = true,
   .AtomicFloat32AddEXT = true,
};

static bool
agc_check_spirv(struct radv_device *device, const uint32_t *words, size_t word_count)
{
   if (word_count < 5 || words[0] != SpvMagicNumber) {
      agc_error(device, "not a SPIR-V module");
      return false;
   }
   for (size_t at = 5; at < word_count;) {
      const uint32_t opcode = words[at] & SpvOpCodeMask, length = words[at] >> SpvWordCountShift;
      if (length == 0 || length > word_count - at) {
         agc_error(device, "SPIR-V module is cut short");
         return false;
      }
      if (opcode == SpvOpCapability && length == 2) {
         /* (The reader warns of one that is not among those it is given, and reads on.) */
         if (!spirv_capabilities_get(&agc_spirv_capabilities, words[at + 1])) {
            char message[128];
            snprintf(message, sizeof(message), "SPIR-V capability %s (%u) is not one that is compiled",
                     spirv_capability_to_string(words[at + 1]), words[at + 1]);
            agc_error(device, message);
            return false;
         }
      }
      at += length;
   }
   return true;
}

/* A resource that the shader uses has to be among the request's bindings: what places them reads the layout of its set
 * and binding without asking whether there is one. */
static bool
agc_check_bindings(struct radv_device *device, const struct radv_shader_layout *layout, nir_shader *nir)
{
   nir_foreach_function_impl (impl, nir) {
      nir_foreach_block (block, impl) {
         nir_foreach_instr (instr, block) {
            unsigned set, binding;

            if (instr->type == nir_instr_type_intrinsic &&
                nir_instr_as_intrinsic(instr)->intrinsic == nir_intrinsic_vulkan_resource_index) {
               set = nir_intrinsic_desc_set(nir_instr_as_intrinsic(instr));
               binding = nir_intrinsic_binding(nir_instr_as_intrinsic(instr));
            } else if (instr->type == nir_instr_type_deref &&
                       nir_instr_as_deref(instr)->deref_type == nir_deref_type_var &&
                       nir_deref_mode_is_one_of(nir_instr_as_deref(instr), nir_var_uniform | nir_var_image)) {
               set = nir_instr_as_deref(instr)->var->data.descriptor_set;
               binding = nir_instr_as_deref(instr)->var->data.binding;
            } else {
               continue;
            }

            if (set >= layout->num_sets || binding >= layout->set[set].layout->binding_count ||
                !layout->set[set].layout->binding[binding].array_size) {
               char message[128];
               snprintf(message, sizeof(message), "the shader uses set %u binding %u, which the request does not have",
                        set, binding);
               agc_error(device, message);
               return false;
            }
         }
      }
   }
   return true;
}

/* NULL, and the device's error, when it cannot be. */
static nir_shader *
radv_shader_spirv_to_nir(struct radv_device *device, const struct radv_shader_stage *stage,
                         bool lower_view_index_to_zero)
{
   const struct radv_physical_device *pdev = radv_device_physical(device);
   nir_shader *nir;
   bool progress;

   if (!agc_check_spirv(device, stage->spirv.data, stage->spirv.size / 4))
      return NULL;

   const struct spirv_to_nir_options spirv_options = {
      .amd_gcn_shader = true,
      .amd_shader_ballot = true,
      .amd_shader_explicit_vertex_parameter = true,
      .amd_trinary_minmax = true,
      .capabilities = &agc_spirv_capabilities,
      .ubo_addr_format = nir_address_format_vec2_index_32bit_offset,
      .ssbo_addr_format = nir_address_format_vec2_index_32bit_offset,
      .phys_ssbo_addr_format = nir_address_format_64bit_global,
      .push_const_addr_format = nir_address_format_logical,
      .shared_addr_format = nir_address_format_32bit_offset,
      .constant_addr_format = nir_address_format_64bit_global,
      .debug =
         {
            .func = radv_spirv_nir_debug,
            .private_data = device,
         },
      .runtime_spec_constants = device->spec_constant_set >= 0,
      .runtime_spec_constant_set = MAX2(device->spec_constant_set, 0),
   };
   nir = spirv_to_nir(stage->spirv.data, stage->spirv.size / 4, NULL, 0, stage->stage, stage->entrypoint,
                      &spirv_options, &pdev->nir_options[stage->stage]);
   if (!nir) {
      if (!device->error)
         agc_error(device, "SPIR-V module cannot be read");
      return NULL;
   }
   assert(nir->info.stage == stage->stage);
   nir_validate_shader(nir, "after spirv_to_nir");

   const struct nir_lower_sysvals_to_varyings_options sysvals_to_varyings = {
      .point_coord = true,
   };
   NIR_PASS(_, nir, nir_lower_sysvals_to_varyings, &sysvals_to_varyings);

   /* We have to lower away local constant initializers right before we
    * inline functions.  That way they get properly initialized at the top
    * of the function and not at the top of its caller.
    */
   NIR_PASS(_, nir, nir_lower_variable_initializers, nir_var_function_temp);
   NIR_PASS(_, nir, nir_lower_returns);

   progress = false;
   NIR_PASS(progress, nir, nir_inline_functions);
   if (progress) {
      NIR_PASS(_, nir, nir_opt_copy_prop_vars);
      NIR_PASS(_, nir, nir_copy_prop);
   }
   NIR_PASS(_, nir, nir_opt_deref);

   /* Pick off the single entrypoint that we want */
   nir_remove_non_entrypoints(nir);

   if (device->emulated_gpu)
      NIR_PASS(_, nir, nir_shader_lower_instructions, emulated_indexed_texture, emulated_indexed_texture_lower, NULL);

   /* Make sure we lower constant initializers on output variables so that
    * nir_remove_dead_variables below sees the corresponding stores
    */
   NIR_PASS(_, nir, nir_lower_variable_initializers, nir_var_shader_out);

   /* Now that we've deleted all but the main function, we can go ahead and
    * lower the rest of the constant initializers.
    */
   NIR_PASS(_, nir, nir_lower_variable_initializers, ~0);

   radv_shader_choose_subgroup_size(device, nir, stage->spirv.data[1]);

   /* Split member structs.  We do this before lower_io_to_temporaries so that
    * it doesn't lower system values to temporaries by accident.
    */
   NIR_PASS(_, nir, nir_split_var_copies);
   NIR_PASS(_, nir, nir_split_per_member_structs);

   if (nir->info.stage == MESA_SHADER_FRAGMENT)
      NIR_PASS(_, nir, nir_opt_vectorize_io_vars, nir_var_shader_out);
   if (nir->info.stage == MESA_SHADER_FRAGMENT)
      NIR_PASS(_, nir, nir_lower_input_attachments,
               &(nir_input_attachment_options){
                  .use_ia_coord_intrin = true,
               });

   NIR_PASS(_, nir, nir_remove_dead_variables,
            nir_var_shader_in | nir_var_shader_out | nir_var_system_value | nir_var_mem_shared, NULL);

   /* Variables can make nir_propagate_invariant more conservative
    * than it needs to be.
    */
   NIR_PASS(_, nir, nir_lower_global_vars_to_local);

   NIR_PASS(_, nir, nir_lower_vars_to_ssa);

   NIR_PASS(_, nir, nir_propagate_invariant, false);

   NIR_PASS(_, nir, nir_lower_clip_cull_distance_array_vars);

   NIR_PASS(_, nir, nir_lower_doubles, NULL, nir->options->lower_doubles_options);

   NIR_PASS(_, nir, ac_nir_lower_sin_cos);

   NIR_PASS(_, nir, nir_lower_system_values);
   nir_lower_compute_system_values_options csv_options = {
      .lower_local_invocation_index = nir->info.stage == MESA_SHADER_COMPUTE &&
                                      ((((nir->info.workgroup_size[0] == 1) + (nir->info.workgroup_size[1] == 1) +
                                         (nir->info.workgroup_size[2] == 1)) == 2) ||
                                       nir->info.derivative_group == DERIVATIVE_GROUP_QUADS),
   };
   NIR_PASS(_, nir, nir_lower_compute_system_values, &csv_options);

   /* Vulkan uses the separate-shader linking model */
   nir->info.separate_shader = true;

   nir_shader_gather_info(nir, nir_shader_get_entrypoint(nir));

   nir_lower_tex_options tex_options = {
      .lower_txp = ~0,
      .lower_txf_offset = true,
      .lower_tg4_offsets = true,
      .lower_txs_cube_array = true,
      .lower_to_fragment_fetch_amd = pdev->use_fmask,
      .lower_lod_zero_width = true,
      .lower_invalid_implicit_lod = true,
   };

   NIR_PASS(_, nir, nir_lower_tex, &tex_options);

   static const nir_lower_image_options image_options = {
      .lower_cube_size = true,
   };

   NIR_PASS(_, nir, nir_lower_image, &image_options);

   NIR_PASS(_, nir, nir_lower_vars_to_ssa);

   if (nir->info.stage == MESA_SHADER_VERTEX || nir->info.stage == MESA_SHADER_FRAGMENT)
      NIR_PASS(_, nir, nir_lower_io_vars_to_temporaries, nir_shader_get_entrypoint(nir), true, true);

   NIR_PASS(_, nir, nir_split_var_copies);

   NIR_PASS(_, nir, nir_lower_global_vars_to_local);
   NIR_PASS(_, nir, nir_remove_dead_variables, nir_var_function_temp, NULL);

   NIR_PASS(_, nir, nir_lower_subgroups,
            &(struct nir_lower_subgroups_options){
               .subgroup_size = nir->info.api_subgroup_size,
               .ballot_bit_size = nir->info.api_subgroup_size,
               .ballot_components = 1,
               .lower_to_scalar = 1,
               .lower_subgroup_masks = 1,
               .lower_relative_shuffle = 1,
               .lower_shuffle_to_32bit = 1,
               .lower_vote_feq = 1,
               .lower_vote_ieq = 1,
               .lower_vote_bool_eq = 1,
               .lower_quad_broadcast_dynamic = 1,
               .lower_shuffle_to_swizzle_amd = 1,
               .lower_ballot_bit_count_to_mbcnt_amd = 1,
               .lower_boolean_reduce = true,
               .lower_boolean_shuffle = true,
            });

   NIR_PASS(_, nir, nir_lower_load_const_to_scalar);
   NIR_PASS(_, nir, nir_opt_shrink_stores, true);
   if (nir->info.stage == MESA_SHADER_FRAGMENT && nir->info.fs.uses_discard)
      NIR_PASS(_, nir, nir_lower_discard_if, nir_move_terminate_out_of_loops);

   const nir_opt_access_options opt_access_options = {
      .is_vulkan = true,
   };
   NIR_PASS(_, nir, nir_opt_access, &opt_access_options);

   radv_optimize_nir(nir, false);

   /* We call nir_lower_var_copies() after the first radv_optimize_nir()
    * to remove any copies introduced by nir_opt_find_array_copies().
    */
   NIR_PASS(_, nir, nir_lower_var_copies);

   NIR_PASS(_, nir, nir_lower_memcpy);

   unsigned lower_flrp = (nir->options->lower_flrp16 ? 16 : 0) | (nir->options->lower_flrp32 ? 32 : 0) |
                         (nir->options->lower_flrp64 ? 64 : 0);
   if (lower_flrp != 0) {
      progress = false;
      NIR_PASS(progress, nir, nir_lower_flrp, lower_flrp, false /* always precise */);
      if (progress)
         NIR_PASS(_, nir, nir_opt_constant_folding);
   }

   NIR_PASS(_, nir, nir_lower_explicit_io, nir_var_mem_push_const, nir_address_format_32bit_offset);

   NIR_PASS(_, nir, nir_lower_explicit_io, nir_var_mem_ubo | nir_var_mem_ssbo,
            nir_address_format_vec2_index_32bit_offset);

   NIR_PASS(_, nir, radv_nir_lower_intrinsics_early, lower_view_index_to_zero);

   /* Lower deref operations for compute shared memory. */
   if (nir->info.stage == MESA_SHADER_COMPUTE) {
      NIR_PASS(_, nir, nir_lower_vars_to_explicit_types, nir_var_mem_shared, shared_var_info);
      NIR_PASS(_, nir, nir_lower_explicit_io, nir_var_mem_shared, nir_address_format_32bit_offset);

      if (nir->info.zero_initialize_shared_memory && nir->info.shared_size > 0) {
         const unsigned chunk_size = 16; /* max single store size */
         const unsigned shared_size = ALIGN(nir->info.shared_size, chunk_size);
         NIR_PASS(_, nir, nir_zero_initialize_shared_memory, shared_size, chunk_size);
      }
   }

   NIR_PASS(_, nir, nir_lower_explicit_io, nir_var_mem_global | nir_var_mem_constant, nir_address_format_64bit_global);

   /* Lower large variables that are always constant with load_constant
    * intrinsics, which get turned into PC-relative loads from a data
    * section next to the shader.
    */
   NIR_PASS(_, nir, nir_opt_large_constants, glsl_get_natural_size_align_bytes, 16);

   /* Lower primitive shading rate to match HW requirements. */
   if (nir->info.stage == MESA_SHADER_VERTEX && nir->info.outputs_written & VARYING_BIT_PRIMITIVE_SHADING_RATE)
      NIR_PASS(_, nir, radv_nir_lower_primitive_shading_rate, pdev->info.gfx_level);

   /* Indirect lowering must be called after the radv_optimize_nir() loop
    * has been called at least once. Otherwise indirect lowering can
    * bloat the instruction count of the loop and cause it to be
    * considered too large for unrolling.
    */
   if (ac_nir_lower_indirect_derefs(nir, pdev->info.gfx_level) && nir->info.stage != MESA_SHADER_COMPUTE) {
      /* Optimize the lowered code before the linking optimizations. */
      radv_optimize_nir(nir, false);
   }

   if (!agc_check_bindings(device, &stage->layout, nir)) {
      ralloc_free(nir);
      return NULL;
   }

   return nir;
}

/* (There is no culling in the vertex program: RADV does not without knowing what a vertex is made of.) */
bool
radv_consider_culling(const struct radv_physical_device *pdev, struct nir_shader *nir, uint64_t ps_inputs_read,
                      unsigned num_vertices_per_primitive, const struct radv_shader_info *info)
{
   return false;
}

void
radv_get_tess_wg_info(const struct radv_physical_device *pdev, const ac_nir_tess_io_info *io_info,
                      unsigned tcs_vertices_out, unsigned tcs_num_input_vertices, unsigned tcs_num_lds_inputs,
                      unsigned *num_patches_per_wg, unsigned *lds_size)
{
   UNREACHABLE("no tessellation");
}

static void
radv_lower_ngg(struct radv_device *device, struct radv_shader_stage *ngg_stage,
               const struct radv_graphics_state_key *gfx_state)
{
   const struct radv_physical_device *pdev = radv_device_physical(device);
   const struct radv_shader_info *info = &ngg_stage->info;
   nir_shader *nir = ngg_stage->nir;

   assert(nir->info.stage == MESA_SHADER_VERTEX);

   /* Manually mark the instance ID used, so the shader can repack it. */
   if (gfx_state->vi.instance_rate_inputs)
      BITSET_SET(nir->info.system_values_read, SYSTEM_VALUE_INSTANCE_ID);

   ac_nir_lower_ngg_options options = {0};
   options.hw_info = &pdev->info;
   options.max_workgroup_size = info->workgroup_size;
   options.wave_size = info->wave_size;
   options.export_clipdist_mask = info->outinfo.clip_dist_mask | info->outinfo.cull_dist_mask;
   options.cull_clipdist_mask = options.export_clipdist_mask;
   options.vs_output_param_offset = info->outinfo.vs_output_param_offset;
   options.has_param_exports = info->outinfo.param_exports || info->outinfo.prim_param_exports;
   options.can_cull = info->has_ngg_culling;
   options.disable_streamout = !pdev->use_ngg_streamout;
   options.has_gen_prim_query = info->has_prim_query;
   options.has_xfb_prim_query = info->has_xfb_query;
   options.has_gs_invocations_query = pdev->info.gfx_level < GFX11;
   options.has_gs_primitives_query = pdev->info.gfx_level < GFX11;
   options.force_vrs = info->force_vrs_per_vertex;
   options.skip_viewport_state_culling = nir->info.outputs_written & (VARYING_BIT_VIEWPORT | VARYING_BIT_VIEWPORT_MASK);
   options.num_vertices_per_primitive = radv_get_num_vertices_per_prim(gfx_state);
   options.early_prim_export = info->has_ngg_early_prim_export;
   options.passthrough = info->is_ngg_passthrough;
   options.export_primitive_id = info->outinfo.export_prim_id;
   options.export_primitive_id_per_prim = info->outinfo.export_prim_id_per_primitive;
   options.instance_rate_inputs = gfx_state->vi.instance_rate_inputs << VERT_ATTRIB_GENERIC0;

   NIR_PASS(_, nir, ac_nir_lower_ngg_nogs, &options, &ngg_stage->info.ngg_lds_vertex_size,
            &ngg_stage->info.ngg_lds_scratch_size);
}

static bool
radv_should_use_wgp_mode(const struct radv_device *device, mesa_shader_stage stage, const struct radv_shader_info *info)
{
   const struct radv_physical_device *pdev = radv_device_physical(device);
   enum amd_gfx_level chip = pdev->info.gfx_level;

   /* Disable the WGP mode on gfx10.3 because it can hang. (it
    * happened on VanGogh) Let's disable it on all chips that
    * disable exactly 1 CU per SA for GS.
    */
   if (info->is_ngg)
      return false;

   if (stage == MESA_SHADER_FRAGMENT)
      return false;

   /* LDS is faster with CU mode. */
   return radv_calculate_lds_size(info, chip) == 0;
}

static unsigned
radv_get_num_pos_exports(struct radv_shader_info *info, unsigned *clip_dist_mask, unsigned *cull_dist_mask)
{
   unsigned num = 1;

   if (info->outinfo.writes_pointsize || info->outinfo.writes_viewport_index || info->outinfo.writes_layer ||
       info->outinfo.writes_primitive_shading_rate)
      num++;

   /* Clip and cull distances are packed by ac_nir_export_position. */
   unsigned num_clip_dist_comps = util_bitcount(info->outinfo.clip_dist_mask);
   /* Cull distances are not exported if the shader culls against them. */
   unsigned num_cull_dist_comps = info->has_ngg_culling ? 0 : util_bitcount(info->outinfo.cull_dist_mask);
   unsigned clip_cull_mask = BITFIELD_MASK(num_clip_dist_comps + num_cull_dist_comps);

   if (clip_cull_mask & 0x0f)
      num++;
   if (clip_cull_mask & 0xf0)
      num++;

   *clip_dist_mask = BITFIELD_MASK(num_clip_dist_comps);
   *cull_dist_mask = BITFIELD_RANGE(num_clip_dist_comps, num_cull_dist_comps);
   return num;
}

static void
radv_precompute_registers_hw_ngg(struct radv_device *device, const struct ac_shader_config *config,
                                 struct radv_shader_info *info)
{
   const struct radv_physical_device *pdev = radv_device_physical(device);

   const bool no_pc_export = info->outinfo.param_exports == 0 && info->outinfo.prim_param_exports == 0;
   const unsigned num_prim_params = info->outinfo.prim_param_exports;
   const unsigned num_params = MAX2(info->outinfo.param_exports, 1);

   info->regs.spi_vs_out_config = S_0286C4_VS_EXPORT_COUNT(num_params - 1) |
                                  S_0286C4_PRIM_EXPORT_COUNT(num_prim_params) | S_0286C4_NO_PC_EXPORT(no_pc_export);

   unsigned late_alloc_wave64, cu_mask;
   ac_compute_late_alloc(&pdev->info, true, info->has_ngg_culling, config->scratch_bytes_per_wave > 0,
                         &late_alloc_wave64, &cu_mask);

   info->regs.spi_shader_pgm_rsrc3_gs =
      ac_apply_cu_en(S_00B21C_CU_EN(cu_mask) | S_00B21C_WAVE_LIMIT(0x3F), C_00B21C_CU_EN, 0, &pdev->info);
   info->regs.spi_shader_pgm_rsrc4_gs =
      ac_apply_cu_en(S_00B204_CU_EN_GFX10(0xffff) | S_00B204_SPI_SHADER_LATE_ALLOC_GS_GFX10(late_alloc_wave64),
                     C_00B204_CU_EN_GFX10, 16, &pdev->info);

   uint32_t oversub_pc_lines = late_alloc_wave64 ? pdev->info.pc_lines / 4 : 0;
   info->regs.ge_pc_alloc = S_030980_OVERSUB_EN(oversub_pc_lines > 0) | S_030980_NUM_PC_LINES(oversub_pc_lines - 1);

   unsigned idx_format = V_028708_SPI_SHADER_1COMP;
   if (info->outinfo.writes_layer_per_primitive || info->outinfo.writes_viewport_index_per_primitive ||
       info->outinfo.writes_primitive_shading_rate_per_primitive)
      idx_format = V_028708_SPI_SHADER_2COMP;
   unsigned clip_dist_mask, cull_dist_mask;
   unsigned num_pos_exports = radv_get_num_pos_exports(info, &clip_dist_mask, &cull_dist_mask);

   info->regs.ngg.spi_shader_idx_format = S_028708_IDX0_EXPORT_FORMAT(idx_format);

   info->regs.spi_shader_pos_format =
      S_02870C_POS0_EXPORT_FORMAT(V_02870C_SPI_SHADER_4COMP) |
      S_02870C_POS1_EXPORT_FORMAT(num_pos_exports > 1 ? V_02870C_SPI_SHADER_4COMP : V_02870C_SPI_SHADER_NONE) |
      S_02870C_POS2_EXPORT_FORMAT(num_pos_exports > 2 ? V_02870C_SPI_SHADER_4COMP : V_02870C_SPI_SHADER_NONE) |
      S_02870C_POS3_EXPORT_FORMAT(num_pos_exports > 3 ? V_02870C_SPI_SHADER_4COMP : V_02870C_SPI_SHADER_NONE);

   const bool misc_vec_ena = info->outinfo.writes_pointsize || info->outinfo.writes_layer ||
                             info->outinfo.writes_viewport_index || info->outinfo.writes_primitive_shading_rate;
   const unsigned total_mask = clip_dist_mask | cull_dist_mask;

   info->regs.pa_cl_vs_out_cntl =
      S_02881C_USE_VTX_POINT_SIZE(info->outinfo.writes_pointsize) |
      S_02881C_USE_VTX_RENDER_TARGET_INDX(info->outinfo.writes_layer) |
      S_02881C_USE_VTX_VIEWPORT_INDX(info->outinfo.writes_viewport_index) |
      S_02881C_USE_VTX_VRS_RATE(info->outinfo.writes_primitive_shading_rate) |
      S_02881C_VS_OUT_MISC_VEC_ENA(misc_vec_ena) |
      S_02881C_VS_OUT_MISC_SIDE_BUS_ENA(misc_vec_ena || (pdev->info.gfx_level >= GFX10_3 && num_pos_exports > 1)) |
      S_02881C_VS_OUT_CCDIST0_VEC_ENA((total_mask & 0x0f) != 0) |
      S_02881C_VS_OUT_CCDIST1_VEC_ENA((total_mask & 0xf0) != 0) | total_mask << 8 | clip_dist_mask;

   info->regs.ngg.vgt_primitiveid_en =
      S_028A84_NGG_DISABLE_PROVOK_REUSE(info->stage == MESA_SHADER_VERTEX && info->outinfo.export_prim_id);

   const uint32_t gs_num_invocations = 1;

   info->regs.ngg.ge_max_output_per_subgroup = S_0287FC_MAX_VERTS_PER_SUBGROUP(info->ngg_info.max_out_verts);

   info->regs.ngg.ge_ngg_subgrp_cntl =
      S_028B4C_PRIM_AMP_FACTOR(info->ngg_info.prim_amp_factor) | S_028B4C_THDS_PER_SUBGRP(0); /* for fast launch */

   info->regs.vgt_gs_instance_cnt =
      S_028B90_CNT(gs_num_invocations) | S_028B90_ENABLE(gs_num_invocations > 1) |
      S_028B90_EN_MAX_VERT_OUT_PER_GS_INSTANCE(info->ngg_info.max_vert_out_per_gs_instance);

   info->regs.ngg.ge_cntl = S_03096C_PRIM_GRP_SIZE_GFX10(info->ngg_info.max_gsprims) |
                            S_03096C_VERT_GRP_SIZE(info->ngg_info.hw_max_esverts);

   info->regs.vgt_gs_onchip_cntl = S_028A44_ES_VERTS_PER_SUBGRP(info->ngg_info.hw_max_esverts) |
                                   S_028A44_GS_PRIMS_PER_SUBGRP(info->ngg_info.max_gsprims) |
                                   S_028A44_GS_INST_PRIMS_IN_SUBGRP(info->ngg_info.max_gsprims * gs_num_invocations);

   info->regs.vgt_gs_max_vert_out = info->gs.vertices_out;
}

static void
radv_precompute_registers_hw_fs(struct radv_device *device, struct radv_shader_binary *binary)
{
   const struct radv_physical_device *pdev = radv_device_physical(device);
   struct radv_shader_info *info = &binary->info;

   unsigned conservative_z_export = V_02880C_EXPORT_ANY_Z;
   if (info->ps.depth_layout == FRAG_DEPTH_LAYOUT_GREATER)
      conservative_z_export = V_02880C_EXPORT_GREATER_THAN_Z;
   else if (info->ps.depth_layout == FRAG_DEPTH_LAYOUT_LESS)
      conservative_z_export = V_02880C_EXPORT_LESS_THAN_Z;

   const unsigned z_order =
      info->ps.early_fragment_test || !info->ps.writes_memory ? V_02880C_EARLY_Z_THEN_LATE_Z : V_02880C_LATE_Z;

   /* It shouldn't be needed to export gl_SampleMask when MSAA is disabled, but this appears to break Project Cars
    * (DXVK). See https://bugs.freedesktop.org/show_bug.cgi?id=109401
    */
   const bool mask_export_enable = info->ps.writes_sample_mask;
   const bool disable_rbplus = pdev->info.has_rbplus && !pdev->info.rbplus_allowed;

   info->regs.ps.db_shader_control =
      S_02880C_Z_EXPORT_ENABLE(info->ps.writes_z) | S_02880C_STENCIL_TEST_VAL_EXPORT_ENABLE(info->ps.writes_stencil) |
      S_02880C_KILL_ENABLE(info->ps.can_discard) | S_02880C_MASK_EXPORT_ENABLE(mask_export_enable) |
      S_02880C_CONSERVATIVE_Z_EXPORT(conservative_z_export) | S_02880C_Z_ORDER(z_order) |
      S_02880C_DEPTH_BEFORE_SHADER(info->ps.early_fragment_test) |
      S_02880C_PRE_SHADER_DEPTH_COVERAGE_ENABLE(info->ps.post_depth_coverage) |
      S_02880C_EXEC_ON_HIER_FAIL(info->ps.writes_memory) | S_02880C_EXEC_ON_NOOP(info->ps.writes_memory) |
      S_02880C_DUAL_QUAD_DISABLE(disable_rbplus) | S_02880C_PRIMITIVE_ORDERED_PIXEL_SHADER(info->ps.pops);

   /* Can't precompute NUM_INTERP on GFX10.3 because per-primititve attributes
    * are tracked separately in NUM_PRIM_INTERP.
    */
   info->regs.ps.spi_ps_in_control = S_0286D8_PS_W32_EN(info->wave_size == 32) | S_0286D8_PARAM_GEN(false);

   info->regs.ps.pa_sc_shader_control = S_028C40_LOAD_COLLISION_WAVEID(info->ps.pops);

   info->regs.ps.spi_shader_z_format = ac_get_spi_shader_z_format(
      info->ps.writes_z, info->ps.writes_stencil, info->ps.writes_sample_mask, info->ps.writes_mrt0_alpha);
}

static uint32_t
radv_get_compute_resource_limits(const struct radv_physical_device *pdev, const struct radv_shader_info *info)
{
   unsigned threads_per_threadgroup;
   unsigned threadgroups_per_cu = 1;
   unsigned waves_per_threadgroup;
   unsigned max_waves_per_sh = 0;

   /* Calculate best compute resource limits. */
   threads_per_threadgroup = info->cs.block_size[0] * info->cs.block_size[1] * info->cs.block_size[2];
   waves_per_threadgroup = DIV_ROUND_UP(threads_per_threadgroup, info->wave_size);

   if (pdev->info.gfx_level >= GFX10 && waves_per_threadgroup == 1)
      threadgroups_per_cu = 2;

   return ac_get_compute_resource_limits(&pdev->info, waves_per_threadgroup, max_waves_per_sh, threadgroups_per_cu);
}

static void
radv_precompute_registers_hw_cs(struct radv_device *device, struct radv_shader_binary *binary)
{
   const struct radv_physical_device *pdev = radv_device_physical(device);
   struct radv_shader_info *info = &binary->info;

   info->regs.cs.compute_resource_limits = radv_get_compute_resource_limits(pdev, info);
   info->regs.cs.compute_num_thread_x = S_00B81C_NUM_THREAD_FULL_GFX6(info->cs.block_size[0]);
   info->regs.cs.compute_num_thread_y = S_00B820_NUM_THREAD_FULL_GFX6(info->cs.block_size[1]);
   info->regs.cs.compute_num_thread_z = S_00B824_NUM_THREAD_FULL(info->cs.block_size[2]);
}

static void
radv_precompute_registers(struct radv_device *device, struct radv_shader_binary *binary)
{
   struct radv_shader_info *info = &binary->info;

   switch (info->stage) {
   case MESA_SHADER_VERTEX:
      info->regs.pgm_lo = R_00B320_SPI_SHADER_PGM_LO_ES;
      info->regs.pgm_rsrc1 = R_00B228_SPI_SHADER_PGM_RSRC1_GS;
      info->regs.pgm_rsrc2 = R_00B22C_SPI_SHADER_PGM_RSRC2_GS;
      radv_precompute_registers_hw_ngg(device, &binary->config, &binary->info);
      break;
   case MESA_SHADER_FRAGMENT:
      info->regs.pgm_lo = R_00B020_SPI_SHADER_PGM_LO_PS;
      info->regs.pgm_rsrc1 = R_00B028_SPI_SHADER_PGM_RSRC1_PS;
      info->regs.pgm_rsrc2 = R_00B02C_SPI_SHADER_PGM_RSRC2_PS;
      radv_precompute_registers_hw_fs(device, binary);
      break;
   case MESA_SHADER_COMPUTE:
      info->regs.pgm_lo = R_00B830_COMPUTE_PGM_LO;
      info->regs.pgm_rsrc1 = R_00B848_COMPUTE_PGM_RSRC1;
      info->regs.pgm_rsrc2 = R_00B84C_COMPUTE_PGM_RSRC2;
      info->regs.pgm_rsrc3 = R_00B8A0_COMPUTE_PGM_RSRC3;
      radv_precompute_registers_hw_cs(device, binary);
      break;
   default:
      UNREACHABLE("invalid stage");
   }
}

static void
radv_postprocess_binary_config(struct radv_device *device, struct radv_shader_binary *binary,
                               const struct radv_shader_args *args)
{
   const struct radv_physical_device *pdev = radv_device_physical(device);
   struct ac_shader_config *config = &binary->config;
   const struct radv_shader_info *info = &binary->info;
   const mesa_shader_stage stage = info->stage;
   bool scratch_enabled = config->scratch_bytes_per_wave > 0;
   unsigned num_input_vgprs = args->ac.num_vgprs_used;

   if (stage == MESA_SHADER_FRAGMENT) {
      num_input_vgprs = ac_get_fs_input_vgpr_cnt(config);
   }

   unsigned num_vgprs = MAX2(config->num_vgprs, num_input_vgprs);
   /* +2 for the ring offsets, +3 for scratch wave offset and VCC */
   unsigned num_sgprs = MAX2(config->num_sgprs, args->ac.num_sgprs_used + 2 + 3);
   unsigned num_shared_vgprs = config->num_shared_vgprs;
   /* shared VGPRs are introduced in Navi and are allocated in blocks of 8 (RDNA ref 3.6.5) */
   assert(num_shared_vgprs % 8 == 0);
   unsigned num_shared_vgpr_blocks = num_shared_vgprs / 8;

   config->num_vgprs = num_vgprs;
   config->num_sgprs = num_sgprs;
   config->num_shared_vgprs = num_shared_vgprs;

   config->rsrc2 = S_00B12C_USER_SGPR(args->num_user_sgprs) | S_00B12C_SCRATCH_EN(scratch_enabled);

   if (!pdev->use_ngg_streamout) {
      config->rsrc2 |= S_00B12C_SO_BASE0_EN(!!info->so.strides[0]) | S_00B12C_SO_BASE1_EN(!!info->so.strides[1]) |
                       S_00B12C_SO_BASE2_EN(!!info->so.strides[2]) | S_00B12C_SO_BASE3_EN(!!info->so.strides[3]) |
                       S_00B12C_SO_EN(!!info->so.enabled_stream_buffers_mask);
   }

   config->rsrc1 = S_00B848_VGPRS((num_vgprs - 1) / (info->wave_size == 32 ? 8 : 4)) | S_00B848_DX10_CLAMP(1) |
                   S_00B848_FLOAT_MODE(config->float_mode);
   config->rsrc2 |= S_00B22C_USER_SGPR_MSB_GFX10(args->num_user_sgprs >> 5);

   assert(config->lds_size <= pdev->info.lds_size_per_workgroup);
   unsigned lds_alloc = ac_shader_encode_lds_size(config->lds_size, pdev->info.gfx_level, stage);

   switch (stage) {
   case MESA_SHADER_VERTEX: {
      assert(info->is_ngg);

      config->rsrc1 |= S_00B228_MEM_ORDERED(1);
      config->rsrc2 |= S_00B12C_SHARED_VGPR_CNT(num_shared_vgpr_blocks);

      unsigned gs_vgpr_comp_cnt, es_vgpr_comp_cnt;

      /* VGPR5-8: (VertexID, UserVGPR0, UserVGPR1, UserVGPR2 / InstanceID) */
      es_vgpr_comp_cnt = info->vs.needs_instance_id ? 3 : 0;

      /* GS vertex offsets in NGG:
       * - in passthrough mode, they are all packed into VGPR0
       * - in the default mode: VGPR0: offsets 0, 1; VGPR1: offsets 2, 3
       *
       * The vertex offset 2 is always needed when NGG isn't in passthrough mode
       * and uses triangle input primitives, including with NGG culling.
       */
      bool need_gs_vtx_offset2 = !info->is_ngg_passthrough || info->gs.vertices_in >= 3;

      if (info->uses_invocation_id) {
         gs_vgpr_comp_cnt = 3; /* VGPR3 contains InvocationID. */
      } else if (info->uses_prim_id || info->outinfo.export_prim_id || info->outinfo.export_prim_id_per_primitive) {
         gs_vgpr_comp_cnt = 2; /* VGPR2 contains PrimitiveID. */
      } else if (need_gs_vtx_offset2) {
         gs_vgpr_comp_cnt = 1; /* VGPR1 contains offsets 2, 3 */
      } else {
         gs_vgpr_comp_cnt = 0; /* VGPR0 contains offsets 0, 1 (or passthrough prim) */
      }

      config->rsrc1 |= S_00B228_GS_VGPR_COMP_CNT(gs_vgpr_comp_cnt) | S_00B228_WGP_MODE(config->wgp_mode);
      config->rsrc2 |= S_00B22C_ES_VGPR_COMP_CNT(es_vgpr_comp_cnt) | S_00B22C_LDS_SIZE(lds_alloc);
      break;
   }
   case MESA_SHADER_FRAGMENT:
      config->rsrc1 |= S_00B028_MEM_ORDERED(1) | S_00B028_LOAD_PROVOKING_VTX(info->ps.load_provoking_vtx);
      config->rsrc2 |=
         S_00B02C_SHARED_VGPR_CNT(num_shared_vgpr_blocks) | S_00B02C_LOAD_COLLISION_WAVEID(info->ps.pops);
      break;
   case MESA_SHADER_COMPUTE:
      config->rsrc1 |= S_00B848_MEM_ORDERED(1) | S_00B848_WGP_MODE(config->wgp_mode);
      config->rsrc2 |= S_00B84C_TGID_X_EN(info->cs.uses_block_id[0]) | S_00B84C_TGID_Y_EN(info->cs.uses_block_id[1]) |
                       S_00B84C_TGID_Z_EN(info->cs.uses_block_id[2]) |
                       S_00B84C_TIDIG_COMP_CNT(info->cs.uses_thread_id[2]   ? 2
                                               : info->cs.uses_thread_id[1] ? 1
                                                                            : 0) |
                       S_00B84C_TG_SIZE_EN(info->cs.uses_local_invocation_idx) | S_00B84C_LDS_SIZE(lds_alloc);
      config->rsrc3 |= S_00B8A0_SHARED_VGPR_CNT(num_shared_vgpr_blocks);
      break;
   default:
      UNREACHABLE("unsupported shader type");
      break;
   }

   /* Precompute register values for faster emission. */
   radv_precompute_registers(device, binary);
}

static void
radv_aco_build_shader_binary(void **bin, const struct ac_shader_config *config, const char *llvm_ir_str,
                             unsigned llvm_ir_size, const char *disasm_str, unsigned disasm_size,
                             struct amd_stats *statistics, uint32_t exec_size, const uint32_t *code, uint32_t code_dw,
                             const struct aco_symbol *symbols, unsigned num_symbols,
                             const struct ac_shader_debug_info *debug_info, unsigned debug_info_count)
{
   struct radv_shader_binary *binary = calloc(1, sizeof(*binary) + code_dw * sizeof(uint32_t));

   binary->config = *config;
   binary->exec_size = exec_size;
   binary->code_size = code_dw * sizeof(uint32_t);
   memcpy(binary->code, code, code_dw * sizeof(uint32_t));

   *bin = binary;
}

/* To be freed by who asks. NULL, and the device's error, when it cannot be compiled. */
static struct radv_shader_binary *
radv_shader_nir_to_asm(struct radv_device *device, struct radv_shader_stage *stage)
{
   const struct radv_physical_device *pdev = radv_device_physical(device);
   struct radv_nir_compiler_options options = {0};
   struct radv_shader_binary *binary = NULL;

   options.wgp_mode = radv_should_use_wgp_mode(device, stage->stage, &stage->info);
   options.info = &pdev->info;
   options.debug.func = radv_compiler_debug;
   options.debug.private_data = device;

   struct aco_shader_info ac_info = {0};
   struct aco_compiler_options ac_opts = {0};
   radv_aco_convert_opts(&ac_opts, &options, &stage->args, &stage->key);
   ac_opts.emulated_gpu = device->emulated_gpu;
   radv_aco_convert_shader_info(&ac_info, &stage->info, &stage->args, &device->cache_key, pdev->info.gfx_level);
   aco_compile_shader(&ac_opts, &ac_info, 1, &stage->nir, &stage->args.ac, &radv_aco_build_shader_binary,
                      (void **)&binary);

   if (device->error) {
      free(binary);
      return NULL;
   }

   binary->info = stage->info;
   radv_postprocess_binary_config(device, binary, &stage->args);

   return binary;
}

unsigned
radv_compute_spi_ps_input(const struct radv_physical_device *pdev, const struct radv_graphics_state_key *gfx_state,
                          const struct radv_shader_info *info)
{
   unsigned spi_ps_input;

   spi_ps_input = S_0286CC_PERSP_CENTER_ENA(info->ps.reads_persp_center) |
                  S_0286CC_PERSP_CENTROID_ENA(info->ps.reads_persp_centroid) |
                  S_0286CC_PERSP_SAMPLE_ENA(info->ps.reads_persp_sample) |
                  S_0286CC_LINEAR_CENTER_ENA(info->ps.reads_linear_center) |
                  S_0286CC_LINEAR_CENTROID_ENA(info->ps.reads_linear_centroid) |
                  S_0286CC_LINEAR_SAMPLE_ENA(info->ps.reads_linear_sample) |
                  S_0286CC_PERSP_PULL_MODEL_ENA(info->ps.reads_barycentric_model) |
                  S_0286CC_FRONT_FACE_ENA(info->ps.reads_front_face) |
                  S_0286CC_POS_FIXED_PT_ENA(info->ps.reads_pixel_coord);

   if (info->ps.reads_frag_coord_mask || info->ps.reads_sample_pos_mask) {
      uint8_t mask = info->ps.reads_frag_coord_mask | info->ps.reads_sample_pos_mask;

      for (unsigned i = 0; i < 4; i++) {
         if (mask & (1 << i))
            spi_ps_input |= S_0286CC_POS_X_FLOAT_ENA(1) << i;
      }

      if (gfx_state->adjust_frag_coord_z && info->ps.reads_frag_coord_mask & (1 << 2)) {
         spi_ps_input |= S_0286CC_ANCILLARY_ENA(1);
      }
   }

   if (info->ps.reads_sample_id || info->ps.reads_frag_shading_rate || info->ps.reads_sample_mask_in ||
       info->ps.reads_layer) {
      spi_ps_input |= S_0286CC_ANCILLARY_ENA(1);
   }

   if (info->ps.reads_sample_mask_in || info->ps.reads_fully_covered) {
      spi_ps_input |= S_0286CC_SAMPLE_COVERAGE_ENA(1) |
                      S_02865C_COVERAGE_TO_SHADER_SELECT(pdev->info.gfx_level >= GFX12 && info->ps.reads_fully_covered);
   }

   if (G_0286CC_POS_W_FLOAT_ENA(spi_ps_input)) {
      /* If POS_W_FLOAT (11) is enabled, at least one of PERSP_* must be enabled too */
      spi_ps_input |= S_0286CC_PERSP_CENTER_ENA(1);
   }

   if (!(spi_ps_input & 0x7F)) {
      /* At least one of PERSP_* (0xF) or LINEAR_* (0x70) must be enabled */
      spi_ps_input |= S_0286CC_PERSP_CENTER_ENA(1);
   }

   return spi_ps_input;
}

static uint8_t
max_alu_src_identity_swizzle(const nir_alu_instr *alu, const nir_alu_src *src)
{
   uint8_t max_vector = 32 / alu->def.bit_size;
   if (nir_src_is_const(src->src))
      return max_vector;

   /* Return the number of correctly swizzled components. */
   for (unsigned i = 1; i < alu->def.num_components; i++) {
      if (src->swizzle[i] != src->swizzle[0] + i)
         /* Ensure that the result is a power of 2. */
         return MAX2(i & 0x6, 1);
   }

   return max_vector;
}

static uint8_t
opt_vectorize_callback(const nir_instr *instr, const void *_)
{
   if (instr->type != nir_instr_type_alu)
      return 0;

   const struct radv_device *device = _;
   const struct radv_physical_device *pdev = radv_device_physical(device);
   enum amd_gfx_level chip = pdev->info.gfx_level;
   if (chip < GFX9)
      return 1;

   const nir_alu_instr *alu = nir_instr_as_alu(instr);

   switch (alu->op) {
   case nir_op_f2e4m3fn:
   case nir_op_f2e4m3fn_sat:
   case nir_op_f2e4m3fn_satfn:
   case nir_op_f2e5m2:
   case nir_op_f2e5m2_sat:
   case nir_op_e4m3fn2f:
   case nir_op_e5m22f:
      return 2;
   default:
      break;
   }

   const unsigned bit_size = alu->def.bit_size;
   if (bit_size == 16 && aco_nir_op_supports_packed_math_16bit(alu))
      return 2;

   if (bit_size != 8 && bit_size != 16)
      return 1;

   /* Keep some opcodes vectorized if the operation can be performed as
    * 32-bit instruction with packed sources. The condition is that the
    * sources must have identity swizzles. */
   uint8_t target_width = 32 / bit_size;
   switch (alu->op) {
   case nir_op_bcsel:
      /* Must have scalar condition. */
      for (unsigned i = 1; i < alu->def.num_components; i++) {
         if (alu->src[0].swizzle[i] != alu->src[0].swizzle[0])
            return 1;
      }
      for (unsigned idx = 1; idx < 3; idx++)
         target_width = MIN2(target_width, max_alu_src_identity_swizzle(alu, &alu->src[idx]));
      break;
   case nir_op_iand:
   case nir_op_ior:
   case nir_op_ixor:
   case nir_op_inot:
   case nir_op_bitfield_select:
      for (unsigned idx = 0; idx < nir_op_infos[alu->op].num_inputs; idx++)
         target_width = MIN2(target_width, max_alu_src_identity_swizzle(alu, &alu->src[idx]));
      break;
   default:
      return 1;
   }

   return target_width;
}

static nir_component_mask_t
non_uniform_access_callback(const nir_src *src, void *_)
{
   if (src->ssa->num_components == 1)
      return 0x1;
   return nir_chase_binding(*src).success ? 0x2 : 0x3;
}

static void
radv_postprocess_nir(struct radv_device *device, const struct radv_graphics_state_key *gfx_state,
                     struct radv_shader_stage *stage)
{
   const struct radv_physical_device *pdev = radv_device_physical(device);
   enum amd_gfx_level gfx_level = pdev->info.gfx_level;
   bool progress;

   /* Wave and workgroup size should already be filled. */
   assert(stage->info.wave_size && stage->info.workgroup_size);

   if (stage->stage == MESA_SHADER_FRAGMENT) {
      if (!stage->key.optimisations_disabled) {
         NIR_PASS(_, stage->nir, nir_opt_cse);
      }
      NIR_PASS(_, stage->nir, radv_nir_lower_fs_intrinsics, stage, gfx_state);
   }

   const bool use_llvm = false;
   radv_nir_opt_tid_function_options tid_options = {
      .use_masked_swizzle_amd = true,
      .use_dpp16_shift_amd = !use_llvm && gfx_level >= GFX8,
      .use_clustered_rotate = !use_llvm,
      .hw_subgroup_size = stage->info.wave_size,
      .hw_ballot_bit_size = stage->info.wave_size,
      .hw_ballot_num_comp = 1,
   };
   NIR_PASS(_, stage->nir, radv_nir_opt_tid_function, &tid_options);

   NIR_PASS(_, stage->nir, ac_nir_flag_smem_for_loads, gfx_level, use_llvm);

   NIR_PASS(_, stage->nir, nir_lower_memory_model);

   nir_load_store_vectorize_options vectorize_opts = {
      .modes = nir_var_mem_ssbo | nir_var_mem_ubo | nir_var_mem_push_const | nir_var_mem_shared | nir_var_mem_global |
               nir_var_shader_temp,
      .callback = ac_nir_mem_vectorize_callback,
      .cb_data = &(struct ac_nir_config){gfx_level, !use_llvm},
      .robust_modes = 0,
      /* Only vectorize shared2 during late optimizations. */
      .has_shared2_amd = false,
   };

   if (stage->key.uniform_robustness2)
      vectorize_opts.robust_modes |= nir_var_mem_ubo;

   if (stage->key.storage_robustness2)
      vectorize_opts.robust_modes |= nir_var_mem_ssbo;

   bool constant_fold_for_push_const = false;
   if (!stage->key.optimisations_disabled) {
      progress = false;
      NIR_PASS(progress, stage->nir, nir_opt_load_store_vectorize, &vectorize_opts);
      if (progress) {
         NIR_PASS(_, stage->nir, nir_copy_prop);
         NIR_PASS(_, stage->nir, nir_opt_shrink_stores, true);

         constant_fold_for_push_const = true;
      }
   }

   enum nir_lower_non_uniform_access_type lower_non_uniform_access_types =
      nir_lower_non_uniform_ubo_access | nir_lower_non_uniform_ssbo_access | nir_lower_non_uniform_texture_access |
      nir_lower_non_uniform_image_access;

   /* In practice, most shaders do not have non-uniform-qualified
    * accesses (see
    * https://gitlab.freedesktop.org/mesa/mesa/-/merge_requests/17558#note_1475069)
    * thus a cheaper and likely to fail check is run first.
    */
   if (nir_has_non_uniform_access(stage->nir, lower_non_uniform_access_types)) {
      if (!stage->key.optimisations_disabled) {
         NIR_PASS(_, stage->nir, nir_opt_non_uniform_access);
      }

      if (!use_llvm) {
         nir_lower_non_uniform_access_options options = {
            .types = lower_non_uniform_access_types,
            .callback = &non_uniform_access_callback,
            .callback_data = NULL,
         };
         NIR_PASS(_, stage->nir, nir_lower_non_uniform_access, &options);
      }
   }

   progress = false;
   NIR_PASS(progress, stage->nir, ac_nir_lower_mem_access_bit_sizes, gfx_level, use_llvm);
   if (progress)
      constant_fold_for_push_const = true;

   NIR_PASS(_, stage->nir, ac_nir_lower_tex,
            &(ac_nir_lower_tex_options){
               .gfx_level = gfx_level,
               .lower_array_layer_round_even =
                  !pdev->info.conformant_trunc_coord,
               .fix_derivs_in_divergent_cf =
                  stage->stage == MESA_SHADER_FRAGMENT && !use_llvm,
               .max_wqm_vgprs = 64, // TODO: improve spiller and RA support for linear VGPRs
            });

   if (stage->nir->info.uses_resource_info_query)
      NIR_PASS(_, stage->nir, ac_nir_lower_resinfo, gfx_level);

   /* Ensure split load_push_constant still have constant offsets, for radv_nir_apply_pipeline_layout. */
   if (constant_fold_for_push_const && stage->args.ac.inline_push_const_mask)
      NIR_PASS(_, stage->nir, nir_opt_constant_folding);

   /* Optimize NIR before NGG culling */
   bool lowered_ngg = stage->info.is_ngg;
   if (lowered_ngg && stage->info.has_ngg_culling)
      radv_optimize_nir_algebraic_early(stage->nir);

   /* This has to be done after nir_opt_algebraic for best descriptor vectorization, but also before
    * NGG culling.
    */
   NIR_PASS(_, stage->nir, radv_nir_apply_pipeline_layout, device, stage);

   NIR_PASS(_, stage->nir, nir_lower_alu_width, opt_vectorize_callback, device);

   nir_move_options sink_opts = nir_move_const_undef | nir_move_copies | nir_dont_move_byte_word_vecs;

   if (!stage->key.optimisations_disabled) {
      NIR_PASS(_, stage->nir, nir_opt_licm);

      if (stage->stage == MESA_SHADER_VERTEX) {
         /* Always load all VS inputs at the top to eliminate needless VMEM->s_wait->VMEM sequences.
          * Each s_wait can cost 1000 cycles, so make sure all VS input loads are grouped.
          */
         NIR_PASS(_, stage->nir, nir_opt_move_to_top, nir_move_to_top_input_loads);
         NIR_PASS(_, stage->nir, nir_opt_sink, sink_opts);
         NIR_PASS(_, stage->nir, nir_opt_move, sink_opts);
      } else {
         sink_opts |= nir_move_load_input | nir_move_load_frag_coord;

         NIR_PASS(_, stage->nir, nir_opt_sink, sink_opts);
         NIR_PASS(_, stage->nir, nir_opt_move, sink_opts | nir_move_load_input | nir_move_load_frag_coord);
      }
   }

   /* Lower VS inputs. We need to do this after nir_opt_sink, because
    * load_input can be reordered, but buffer loads can't.
    */
   if (stage->stage == MESA_SHADER_VERTEX) {
      NIR_PASS(_, stage->nir, radv_nir_lower_vs_inputs, stage, gfx_state, &pdev->info);
   }

   /* Lower I/O intrinsics to memory instructions. */
   bool io_to_mem = radv_nir_lower_io_to_mem(device, stage);
   if (lowered_ngg) {
      radv_lower_ngg(device, stage, gfx_state);
   } else if (stage->stage == MESA_SHADER_FRAGMENT) {
      ac_nir_lower_ps_late_options late_options = {
         .gfx_level = gfx_level,
         .family = pdev->info.family,
         .use_aco = !use_llvm,
         .bc_optimize_for_persp = G_0286CC_PERSP_CENTER_ENA(stage->info.ps.spi_ps_input_ena) &&
                                  G_0286CC_PERSP_CENTROID_ENA(stage->info.ps.spi_ps_input_ena),
         .bc_optimize_for_linear = G_0286CC_LINEAR_CENTER_ENA(stage->info.ps.spi_ps_input_ena) &&
                                   G_0286CC_LINEAR_CENTROID_ENA(stage->info.ps.spi_ps_input_ena),
         .uses_discard = stage->info.ps.can_discard,
         .dcc_decompress_gfx11 = gfx_state->dcc_decompress_gfx11,
         .no_color_export = stage->info.ps.has_epilog,
         .no_depth_export = stage->info.ps.exports_mrtz_via_epilog,

      };

      if (!late_options.no_color_export) {
         late_options.dual_src_blend_swizzle = gfx_state->ps.epilog.mrt0_is_dual_src && gfx_level >= GFX11;
         late_options.color_is_int8 = gfx_state->ps.epilog.color_is_int8;
         late_options.color_is_int10 = gfx_state->ps.epilog.color_is_int10;
         late_options.enable_mrt_output_nan_fixup =
            gfx_state->ps.epilog.enable_mrt_output_nan_fixup && !stage->nir->info.internal;
         /* Need to filter out unwritten color slots. */
         late_options.spi_shader_col_format =
            gfx_state->ps.epilog.spi_shader_col_format & stage->info.ps.colors_written;
         late_options.alpha_to_one = gfx_state->ps.epilog.alpha_to_one;
      }

      if (!late_options.no_depth_export) {
         /* Compared to gfx_state.ps.alpha_to_coverage_via_mrtz,
          * radv_shader_info.ps.writes_mrt0_alpha need any depth/stencil/sample_mask exist.
          * ac_nir_lower_ps() require this field to reflect whether alpha via mrtz is really
          * present.
          */
         late_options.alpha_to_coverage_via_mrtz = stage->info.ps.writes_mrt0_alpha;
      }

      NIR_PASS(_, stage->nir, ac_nir_lower_ps_late, &late_options);
   }

   /* This must be after lowering resources to descriptor loads and before lowering intrinsics
    * to args and lowering int64.
    */
   if (!use_llvm)
      ac_nir_optimize_uniform_atomics(stage->nir);

   NIR_PASS(_, stage->nir, nir_opt_idiv_const, 8);

   NIR_PASS(_, stage->nir, nir_lower_idiv,
            &(nir_lower_idiv_options){
               .allow_fp16 = gfx_level >= GFX9,
            });

   NIR_PASS(_, stage->nir, ac_nir_lower_intrinsics_to_args, gfx_level,
            pdev->info.has_ls_vgpr_init_bug && gfx_state && !gfx_state->vs.has_prolog,
            radv_select_hw_stage(&stage->info, gfx_level), stage->info.wave_size, stage->info.workgroup_size,
            &stage->args.ac);
   NIR_PASS(_, stage->nir, radv_nir_lower_abi, gfx_level, stage, gfx_state, pdev->info.address32_hi);

   if (!stage->key.optimisations_disabled) {
      NIR_PASS(_, stage->nir, nir_opt_dce);

      NIR_PASS(_, stage->nir, nir_copy_prop);
      NIR_PASS(_, stage->nir, nir_opt_constant_folding);
      NIR_PASS(_, stage->nir, nir_opt_cse);
      NIR_PASS(_, stage->nir, nir_opt_shrink_vectors, true);

      NIR_PASS(_, stage->nir, ac_nir_flag_smem_for_loads, gfx_level, use_llvm);
      NIR_PASS(_, stage->nir, ac_nir_lower_mem_access_bit_sizes, gfx_level, use_llvm);

      nir_load_store_vectorize_options late_vectorize_opts = {
         .modes =
            nir_var_mem_global | nir_var_mem_shared | nir_var_shader_out | nir_var_mem_task_payload | nir_var_shader_in,
         .callback = ac_nir_mem_vectorize_callback,
         .cb_data = &(struct ac_nir_config){gfx_level, !use_llvm},
         .robust_modes = 0,
         /* On GFX6, read2/write2 is out-of-bounds if the offset register is negative, even if
          * the final offset is not.
          */
         .has_shared2_amd = gfx_level >= GFX7,
      };
      NIR_PASS(_, stage->nir, nir_opt_load_store_vectorize, &late_vectorize_opts);
   }

   NIR_PASS(_, stage->nir, ac_nir_lower_mem_access_bit_sizes, gfx_level, use_llvm);
   NIR_PASS(_, stage->nir, ac_nir_lower_global_access);
   NIR_PASS(_, stage->nir, nir_lower_int64);

   radv_optimize_nir_algebraic(
      stage->nir, io_to_mem || lowered_ngg || stage->stage == MESA_SHADER_COMPUTE || stage->stage == MESA_SHADER_TASK,
      gfx_level >= GFX8, gfx_level);

   NIR_PASS(_, stage->nir, nir_lower_fp16_casts, nir_lower_fp16_split_fp64);

   if (ac_nir_might_lower_bit_size(stage->nir)) {
      if (gfx_level >= GFX8)
         nir_divergence_analysis(stage->nir);

      if (nir_lower_bit_size(stage->nir, ac_nir_lower_bit_size_callback, &gfx_level)) {
         NIR_PASS(_, stage->nir, nir_opt_constant_folding);
      }
   }
   if (gfx_level >= GFX9) {
      bool separate_g16 = gfx_level >= GFX10;
      struct nir_opt_tex_srcs_options opt_srcs_options[] = {
         {
            .sampler_dims = ~(BITFIELD_BIT(GLSL_SAMPLER_DIM_CUBE) | BITFIELD_BIT(GLSL_SAMPLER_DIM_BUF)),
            .src_types = (1 << nir_tex_src_coord) | (1 << nir_tex_src_lod) | (1 << nir_tex_src_bias) |
                         (1 << nir_tex_src_min_lod) | (1 << nir_tex_src_ms_index) |
                         (separate_g16 ? 0 : (1 << nir_tex_src_ddx) | (1 << nir_tex_src_ddy)),
         },
         {
            .sampler_dims = ~BITFIELD_BIT(GLSL_SAMPLER_DIM_CUBE),
            .src_types = (1 << nir_tex_src_ddx) | (1 << nir_tex_src_ddy),
         },
      };
      struct nir_opt_16bit_tex_image_options opt_16bit_options = {
         .rounding_mode = nir_rounding_mode_undef,
         .opt_tex_dest_types = nir_type_float | nir_type_int | nir_type_uint,
         .opt_image_dest_types = nir_type_float | nir_type_int | nir_type_uint,
         .integer_dest_saturates = true,
         .opt_image_store_data = true,
         .opt_image_srcs = true,
         .opt_srcs_options_count = separate_g16 ? 2 : 1,
         .opt_srcs_options = opt_srcs_options,
      };
      bool run_copy_prop = false;
      NIR_PASS(run_copy_prop, stage->nir, nir_opt_16bit_tex_image, &opt_16bit_options);

      /* Optimizing 16bit texture/image dests leaves scalar moves that stops
       * nir_opt_vectorize from vectorzing the alu uses of them.
       */
      if (run_copy_prop) {
         NIR_PASS(_, stage->nir, nir_copy_prop);
         NIR_PASS(_, stage->nir, nir_opt_dce);
      }

      if (!stage->key.optimisations_disabled) {
         NIR_PASS(_, stage->nir, nir_opt_vectorize, opt_vectorize_callback, device);
      }
   }

   /* cleanup passes */
   NIR_PASS(_, stage->nir, nir_lower_alu_width, opt_vectorize_callback, device);

   /* This pass changes the global float control mode to RTZ, so can't be used
    * with LLVM, which only supports RTNE, or RT, where the mode needs to match
    * across separately compiled stages.
    */
   if (!use_llvm && !mesa_shader_stage_is_rt(stage->stage))
      NIR_PASS(_, stage->nir, ac_nir_opt_pack_half, gfx_level);

   NIR_PASS(_, stage->nir, nir_lower_load_const_to_scalar);
   NIR_PASS(_, stage->nir, nir_copy_prop);
   NIR_PASS(_, stage->nir, nir_opt_dce);

   if (!stage->key.optimisations_disabled) {
      sink_opts |= nir_move_comparisons | nir_move_load_ubo | nir_move_load_ssbo | nir_move_alu;
      NIR_PASS(_, stage->nir, nir_opt_sink, sink_opts);

      nir_move_options move_opts = nir_move_const_undef | nir_move_load_ubo | nir_move_load_input |
                                   nir_move_load_frag_coord | nir_move_comparisons | nir_move_copies |
                                   nir_dont_move_byte_word_vecs | nir_move_alu;
      NIR_PASS(_, stage->nir, nir_opt_move, move_opts);

      /* Run nir_opt_move again to make sure that comparision are as close as possible to the first use to prevent SCC
       * spilling.
       */
      NIR_PASS(_, stage->nir, nir_opt_move, nir_move_comparisons);
   }

   stage->info.nir_shared_size = stage->nir->info.shared_size;
}

static const mesa_shader_stage graphics_shader_order[] = {
   MESA_SHADER_VERTEX,
   MESA_SHADER_FRAGMENT,
};

/* (every colour is written as four floats, by the fragment program itself) */
static struct radv_graphics_state_key
radv_generate_graphics_state_key(const AGCCompilerRequest *request)
{
   struct radv_graphics_state_key key = {0};

   key.lib_flags = VK_GRAPHICS_PIPELINE_LIBRARY_VERTEX_INPUT_INTERFACE_BIT_EXT |
                   VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT |
                   VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT |
                   VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_OUTPUT_INTERFACE_BIT_EXT;
   key.has_multiview_view_index = request->view_count > 0;
   key.unknown_rast_prim = true;
   key.ia.topology = V_008958_DI_PT_TRILIST;
   key.vs.has_prolog = true;
   for (unsigned i = 0; i < MAX_RTS; i++) {
      if (i < request->color_count) {
         key.ps.epilog.spi_shader_col_format |= V_028714_SPI_SHADER_32_ABGR << (4 * i);
         key.ps.epilog.color_map[i] = i;
      } else {
         key.ps.epilog.color_map[i] = MESA_VK_ATTACHMENT_UNUSED;
      }
   }

   return key;
}

static bool
radv_should_export_multiview(const struct radv_shader_stage *stage, const struct radv_graphics_state_key *gfx_state)
{
   /* Export the layer in the last VGT stage if multiview is used.
    * Also checks for NONE stage, which happens when we have depth-only rendering.
    * When the next stage is unknown (with GPL or ESO), the layer is exported unconditionally.
    */
   return gfx_state->has_multiview_view_index && radv_is_last_vgt_stage(stage) &&
          !(stage->nir->info.outputs_written & VARYING_BIT_LAYER);
}

static void
radv_remove_color_exports(const struct radv_graphics_state_key *gfx_state, nir_shader *nir)
{
   uint8_t color_remap[MAX_RTS];
   bool fixup_derefs = false;

   /* Do not remove color exports when a PS epilog is used because the format isn't known and the color write mask can
    * be dynamic. */
   if (gfx_state->ps.has_epilog)
      return;

   /* Shader output locations to color attachment mappings. */
   memset(color_remap, MESA_VK_ATTACHMENT_UNUSED, sizeof(color_remap));
   for (uint32_t i = 0; i < MAX_RTS; i++) {
      if (gfx_state->ps.epilog.color_map[i] != MESA_VK_ATTACHMENT_UNUSED)
         color_remap[gfx_state->ps.epilog.color_map[i]] = i;
   }

   nir_foreach_shader_out_variable (var, nir) {
      int idx = var->data.location;
      idx -= FRAG_RESULT_DATA0;

      if (idx < 0)
         continue;

      const uint8_t cb_idx = color_remap[idx];
      unsigned col_format = cb_idx == MESA_VK_ATTACHMENT_UNUSED
                               ? V_028714_SPI_SHADER_ZERO
                               : (gfx_state->ps.epilog.spi_shader_col_format >> (4 * cb_idx)) & 0xf;

      if (col_format == V_028714_SPI_SHADER_ZERO) {
         /* Remove the color export if it's unused or in presence of holes. */
         nir->info.outputs_written &= ~BITFIELD64_BIT(var->data.location);
         var->data.location = 0;
         var->data.mode = nir_var_shader_temp;
         fixup_derefs = true;
      }
   }

   if (fixup_derefs) {
      NIR_PASS(_, nir, nir_fixup_deref_modes);
      NIR_PASS(_, nir, nir_remove_dead_variables, nir_var_shader_temp, NULL);
      NIR_PASS(_, nir, nir_opt_dce);
   }
}

static void
radv_remove_varyings(nir_shader *nir)
{
   /* We can't demote mesh outputs to nir_var_shader_temp yet, because
    * they don't support array derefs of vectors.
    */
   if (nir->info.stage == MESA_SHADER_MESH)
      return;

   bool fixup_derefs = false;

   nir_foreach_shader_out_variable (var, nir) {
      if (var->data.always_active_io)
         continue;

      if (var->data.location < VARYING_SLOT_VAR0)
         continue;

      nir->info.outputs_written &= ~BITFIELD64_BIT(var->data.location);
      var->data.location = 0;
      var->data.mode = nir_var_shader_temp;
      fixup_derefs = true;
   }

   if (fixup_derefs) {
      NIR_PASS(_, nir, nir_fixup_deref_modes);
      NIR_PASS(_, nir, nir_remove_dead_variables, nir_var_shader_temp, NULL);
      NIR_PASS(_, nir, nir_opt_dce);
   }
}

static void
radv_link_shaders(struct radv_shader_stage *producer_stage, struct radv_shader_stage *consumer_stage)
{
   nir_shader *producer = producer_stage->nir;
   nir_shader *consumer = consumer_stage->nir;

   /* Lower the viewport index to zero when the last vertex stage doesn't export it. */
   if ((consumer->info.inputs_read & VARYING_BIT_VIEWPORT) &&
       !(producer->info.outputs_written & VARYING_BIT_VIEWPORT)) {
      NIR_PASS(_, consumer, radv_nir_lower_viewport_to_zero);
   }

   unsigned array_deref_of_vec_options =
      nir_lower_direct_array_deref_of_vec_load | nir_lower_indirect_array_deref_of_vec_load |
      nir_lower_direct_array_deref_of_vec_store | nir_lower_indirect_array_deref_of_vec_store;

   NIR_PASS(_, producer, nir_lower_array_deref_of_vec, nir_var_shader_out, NULL, array_deref_of_vec_options);
   NIR_PASS(_, consumer, nir_lower_array_deref_of_vec, nir_var_shader_in, NULL, array_deref_of_vec_options);

   nir_lower_io_array_vars_to_elements(producer, consumer);
   nir_validate_shader(producer, "after nir_lower_io_arrays_to_elements");
   nir_validate_shader(consumer, "after nir_lower_io_arrays_to_elements");

   radv_nir_lower_io_vars_to_scalar(producer, nir_var_shader_out);
   radv_nir_lower_io_vars_to_scalar(consumer, nir_var_shader_in);

   if (nir_link_opt_varyings(producer, consumer)) {
      nir_validate_shader(producer, "after nir_link_opt_varyings");
      nir_validate_shader(consumer, "after nir_link_opt_varyings");

      NIR_PASS(_, consumer, nir_opt_constant_folding);
      NIR_PASS(_, consumer, nir_opt_algebraic);
      NIR_PASS(_, consumer, nir_opt_dce);
   }

   NIR_PASS(_, producer, nir_remove_dead_variables, nir_var_shader_out, NULL);
   NIR_PASS(_, consumer, nir_remove_dead_variables, nir_var_shader_in, NULL);

   nir_remove_unused_varyings(producer, consumer);

   nir_compact_varyings(producer, consumer, true);

   nir_validate_shader(producer, "after nir_compact_varyings");
   nir_validate_shader(consumer, "after nir_compact_varyings");
}

static void
radv_graphics_shaders_link(const struct radv_graphics_state_key *gfx_state, struct radv_shader_stage *stages)
{
   struct radv_shader_stage *vs_stage = &stages[MESA_SHADER_VERTEX], *fs_stage = &stages[MESA_SHADER_FRAGMENT];

   if (fs_stage->nir) {
      /* Lower the view index to map on the layer. */
      NIR_PASS(_, fs_stage->nir, radv_nir_lower_view_index);

      radv_remove_color_exports(gfx_state, fs_stage->nir);
   }

   if (radv_should_export_multiview(vs_stage, gfx_state))
      NIR_PASS(_, vs_stage->nir, radv_nir_export_multiview);

   if (fs_stage->nir)
      radv_link_shaders(vs_stage, fs_stage);
}

static void
radv_graphics_shaders_link_varyings(struct radv_shader_stage *stages, enum amd_gfx_level gfx_level)
{
   nir_shader *producer = stages[MESA_SHADER_VERTEX].nir;
   nir_shader *consumer = stages[MESA_SHADER_FRAGMENT].nir;

   if (consumer) {
      /* Prepare shaders before running nir_opt_varyings. */

      /* It is expected by nir_opt_varyings that no undefined stores are present in the shader. */
      NIR_PASS(_, producer, nir_opt_undef);

      /* Update load/store alignments because inter-stage code motion may move instructions used to deduce this info. */
      NIR_PASS(_, consumer, nir_opt_load_store_update_alignments);

      /* Scalarize all I/O, because nir_opt_varyings and nir_opt_vectorize_io expect all I/O to be scalarized. */
      NIR_PASS(_, producer, nir_lower_io_to_scalar, nir_var_shader_out, NULL, NULL);
      NIR_PASS(_, consumer, nir_lower_io_to_scalar, nir_var_shader_in, NULL, NULL);

      /* Eliminate useless vec->mov copies resulting from scalarization. */
      NIR_PASS(_, producer, nir_copy_prop);
      NIR_PASS(_, producer, nir_opt_constant_folding);

      /* Optimize varyings from first to last stage, and, if that changed the first, from last to first. */
      for (unsigned pass = 0; pass < 2; pass++) {
         const nir_opt_varyings_progress p = nir_opt_varyings(producer, consumer, true, 0, 0, false);

         /* Run algebraic optimizations on shaders that changed. */
         if (p & nir_progress_producer) {
            radv_optimize_nir_algebraic(producer, pass > 0, false, gfx_level);
            NIR_PASS(_, producer, nir_opt_undef);
         }
         if (p & nir_progress_consumer) {
            radv_optimize_nir_algebraic(consumer, pass > 0, false, gfx_level);
            NIR_PASS(_, consumer, nir_opt_undef);
         }

         if (!(p & nir_progress_producer))
            break;
      }
   }

   /* Run optimizations and fixups after linking. */
   for (int i = 0; i < ARRAY_SIZE(graphics_shader_order); ++i) {
      const mesa_shader_stage s = graphics_shader_order[i];
      if (!stages[s].nir)
         continue;

      /* Gather shader info; at least the I/O info likely changed
       * and changes to only the I/O info are not reflected in nir_opt_varyings_progress.
       */
      nir_shader_gather_info(stages[s].nir, nir_shader_get_entrypoint(stages[s].nir));

      /* Recompute intrinsic bases of PS inputs in order to remove gaps. */
      if (s == MESA_SHADER_FRAGMENT)
         radv_recompute_fs_input_bases(stages[s].nir);
   }
}

/* Leaves a binary of each stage that there is, to be freed by who asks, or the device's error. */
static void
radv_graphics_shaders_compile(struct radv_device *device, struct radv_shader_stage *stages,
                              const struct radv_graphics_state_key *gfx_state, struct radv_shader_binary **binaries)
{
   const struct radv_physical_device *pdev = radv_device_physical(device);
   struct radv_shader_stage *vs_stage = &stages[MESA_SHADER_VERTEX], *fs_stage = &stages[MESA_SHADER_FRAGMENT];

   for (int i = 0; i < ARRAY_SIZE(graphics_shader_order); ++i) {
      const mesa_shader_stage s = graphics_shader_order[i];
      if (stages[s].stage == MESA_SHADER_NONE)
         continue;

      stages[s].nir = radv_shader_spirv_to_nir(device, &stages[s], !gfx_state->has_multiview_view_index);
      if (!stages[s].nir)
         return;
   }

   radv_nir_shader_info_init(MESA_SHADER_VERTEX, fs_stage->nir ? MESA_SHADER_FRAGMENT : MESA_SHADER_NONE,
                             &vs_stage->info);
   if (fs_stage->nir)
      radv_nir_shader_info_init(MESA_SHADER_FRAGMENT, MESA_SHADER_NONE, &fs_stage->info);

   /* Determine if shaders uses NGG before linking because it's needed for some NIR pass. */
   vs_stage->info.is_ngg = true;

   /* Remove all varyings when the fragment shader is a noop. */
   if (!fs_stage->nir)
      radv_remove_varyings(vs_stage->nir);

   radv_graphics_shaders_link(gfx_state, stages);

   if (fs_stage->nir) {
      /* (what is drawn, triangles or lines or points, is not known) */
      NIR_PASS(_, fs_stage->nir, radv_nir_lower_fs_barycentric, gfx_state, -1);

      NIR_PASS(_, fs_stage->nir, nir_lower_fragcoord_wtrans);

      /* frag_depth = gl_FragCoord.z broadcasts to all samples of the fragment shader invocation,
       * so only optimize it away if we know there is only one sample per invocation.
       * Because we don't know if sample shading is used with factor 1.0f, this means
       * we only optimize single sampled shaders.
       */
      if (!gfx_state->dynamic_rasterization_samples && gfx_state->ms.rasterization_samples == 0)
         NIR_PASS(_, fs_stage->nir, nir_opt_fragdepth);

      NIR_PASS(_, fs_stage->nir, radv_nir_opt_fs_builtins, gfx_state);
   }

   for (int i = 0; i < ARRAY_SIZE(graphics_shader_order); ++i) {
      const mesa_shader_stage s = graphics_shader_order[i];
      if (!stages[s].nir)
         continue;

      radv_optimize_nir(stages[s].nir, false);

      radv_nir_lower_io(device, stages[s].nir);
   }

   if (fs_stage->nir) {
      bool update_info = false;

      radv_nir_remap_color_attachment(fs_stage->nir, gfx_state);

      NIR_PASS(update_info, fs_stage->nir, radv_nir_lower_fs_input_attachment);

      NIR_PASS(update_info, fs_stage->nir, nir_opt_frag_coord_to_pixel_coord);
      if (update_info)
         nir_shader_gather_info(fs_stage->nir, nir_shader_get_entrypoint(fs_stage->nir));
   }

   /* Optimize varyings on lowered shader I/O (more efficient than optimizing I/O derefs). */
   radv_graphics_shaders_link_varyings(stages, pdev->info.gfx_level);

   /* Optimize constant clip/cull distance after linking to operate on scalar io in the last
    * pre raster stage.
    */
   NIR_PASS(_, vs_stage->nir, nir_opt_clip_cull_const);

   for (int i = 0; i < ARRAY_SIZE(graphics_shader_order); ++i) {
      const mesa_shader_stage s = graphics_shader_order[i];
      if (stages[s].nir)
         radv_nir_shader_info_pass(device, stages[s].nir, &stages[s].layout, &stages[s].key, gfx_state,
                                   RADV_PIPELINE_GRAPHICS, false, &stages[s].info);
   }

   radv_nir_shader_info_link(device, gfx_state, stages);

   for (int i = 0; i < ARRAY_SIZE(graphics_shader_order); ++i) {
      const mesa_shader_stage s = graphics_shader_order[i];
      if (!stages[s].nir)
         continue;

      radv_declare_shader_args(device, gfx_state, &stages[s].info, s, MESA_SHADER_NONE, &stages[s].args);
      stages[s].args.ac.emulated_gpu = device->emulated_gpu;
      stages[s].info.user_sgprs_locs = stages[s].args.user_sgprs_locs;
      stages[s].info.inline_push_constant_mask = stages[s].args.ac.inline_push_const_mask;
   }

   for (int i = 0; i < ARRAY_SIZE(graphics_shader_order); ++i) {
      const mesa_shader_stage s = graphics_shader_order[i];
      if (stages[s].nir)
         radv_postprocess_nir(device, gfx_state, &stages[s]);
   }

   gfx10_get_ngg_info(device, &vs_stage->info, NULL, &vs_stage->info.ngg_info);
   vs_stage->info.nir_shared_size = vs_stage->info.ngg_info.lds_size;

   /* Compile NIR shaders to AMD assembly. */
   for (int i = ARRAY_SIZE(graphics_shader_order) - 1; i >= 0; --i) {
      const mesa_shader_stage s = graphics_shader_order[i];
      if (!stages[s].nir)
         continue;

      binaries[s] = radv_shader_nir_to_asm(device, &stages[s]);
      if (!binaries[s])
         return;
   }
}

/* As radv_graphics_shaders_compile, of the one stage. */
static void
radv_compile_cs(struct radv_device *device, struct radv_shader_stage *cs_stage, struct radv_shader_binary **cs_binary)
{
   /* Compile SPIR-V shader to NIR. */
   cs_stage->nir = radv_shader_spirv_to_nir(device, cs_stage, false);
   if (!cs_stage->nir)
      return;

   radv_optimize_nir(cs_stage->nir, false);

   /* Run the shader info pass. */
   radv_nir_shader_info_init(cs_stage->stage, MESA_SHADER_NONE, &cs_stage->info);
   radv_nir_shader_info_pass(device, cs_stage->nir, &cs_stage->layout, &cs_stage->key, NULL, RADV_PIPELINE_COMPUTE,
                             false, &cs_stage->info);

   radv_declare_shader_args(device, NULL, &cs_stage->info, MESA_SHADER_COMPUTE, MESA_SHADER_NONE, &cs_stage->args);
   cs_stage->args.ac.emulated_gpu = device->emulated_gpu;

   cs_stage->info.user_sgprs_locs = cs_stage->args.user_sgprs_locs;
   cs_stage->info.inline_push_constant_mask = cs_stage->args.ac.inline_push_const_mask;

   /* Postprocess NIR. */
   radv_postprocess_nir(device, NULL, cs_stage);

   /* Compile NIR shader to AMD assembly. */
   *cs_binary = radv_shader_nir_to_asm(device, cs_stage);
}

static uint32_t
radv_descriptor_alignment(VkDescriptorType type)
{
   switch (type) {
   case VK_DESCRIPTOR_TYPE_SAMPLER:
   case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
   case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:
   case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
   case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
      return 16;
   case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
   case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
   case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:
   case VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT:
      return 32;
   default:
      return 1;
   }
}

static uint32_t
radv_descriptor_type_buffer_count(VkDescriptorType type)
{
   switch (type) {
   case VK_DESCRIPTOR_TYPE_SAMPLER:
      return 0;
   case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
   case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
   case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:
      return 3;
   default:
      return 1;
   }
}

static bool
radv_descriptor_size(const struct radv_physical_device *pdev, VkDescriptorType type, uint32_t *size)
{
   switch (type) {
   case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
   case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC:
      *size = 0;
      return true;
   case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
   case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
   case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
   case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:
      *size = RADV_BUFFER_DESC_SIZE;
      return true;
   case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:
      *size = RADV_STORAGE_IMAGE_DESC_SIZE;
      return true;
   case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
   case VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT:
      *size = radv_get_sampled_image_desc_size(pdev);
      return true;
   case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
      *size = radv_get_combined_image_sampler_desc_size(pdev);
      return true;
   case VK_DESCRIPTOR_TYPE_SAMPLER:
      *size = RADV_SAMPLER_DESC_SIZE;
      return true;
   default:
      return false;
   }
}

static int
binding_compare(const void *av, const void *bv)
{
   const AGCCompilerBinding *a = av, *b = bv;

   if (a->set != b->set)
      return a->set < b->set ? -1 : 1;
   return (a->binding < b->binding) ? -1 : (a->binding > b->binding) ? 1 : 0;
}

/* Of the bindings of a set, in the order of their numbers. */
static struct radv_descriptor_set_layout *
radv_create_descriptor_set_layout(const struct radv_device *device, void *mem_ctx, const AGCCompilerBinding *bindings,
                                  uint32_t count)
{
   const struct radv_physical_device *pdev = radv_device_physical(device);
   const uint32_t num_bindings = count ? bindings[count - 1].binding + 1 : 0;
   struct radv_descriptor_set_layout *set_layout =
      rzalloc_size(mem_ctx, sizeof(*set_layout) + num_bindings * sizeof(set_layout->binding[0]));

   set_layout->binding_count = num_bindings;

   uint32_t buffer_count = 0;
   uint32_t dynamic_offset_count = 0;

   uint32_t first_alignment = 32;
   if (count > 0)
      first_alignment = radv_descriptor_alignment(bindings[count - 1].descriptor_type) == 32 ? 16 : 32;

   for (unsigned pass = 0; pass < 2; ++pass) {
      for (uint32_t j = 0; j < count; j++) {
         const AGCCompilerBinding *binding = bindings + j;
         struct radv_descriptor_set_binding_layout *layout = &set_layout->binding[binding->binding];
         const uint32_t alignment = radv_descriptor_alignment(binding->descriptor_type);

         if ((pass == 0 && alignment != first_alignment) || (pass == 1 && alignment == first_alignment))
            continue;

         if (binding->descriptor_type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC ||
             binding->descriptor_type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC) {
            layout->dynamic_offset_count = 1;
            set_layout->dynamic_shader_stages |= binding->stage_flags;
         }

         radv_descriptor_size(pdev, binding->descriptor_type, &layout->size);

         set_layout->size = align(set_layout->size, alignment);
         layout->type = binding->descriptor_type;
         layout->array_size = binding->descriptor_count;
         layout->offset = set_layout->size;
         layout->buffer_offset = buffer_count;
         layout->dynamic_offset_offset = dynamic_offset_count;

         set_layout->size += binding->descriptor_count * layout->size;
         buffer_count += binding->descriptor_count * radv_descriptor_type_buffer_count(binding->descriptor_type);
         dynamic_offset_count += binding->descriptor_count * layout->dynamic_offset_count;
      }
   }

   set_layout->dynamic_offset_count = dynamic_offset_count;

   return set_layout;
}

/* What every stage is given of the pipeline's layout (radv_pipeline_layout_*), and the result's text of it. */
static bool
agc_create_layout(struct radv_device *device, void *mem_ctx, const AGCCompilerRequest *request,
                  struct radv_shader_layout *layout, uint32_t *dynamic_shader_stages, char **text)
{
   const struct radv_physical_device *pdev = radv_device_physical(device);
   const bool has_constants = request->constants_set >= 0;
   const uint32_t count = request->binding_count + has_constants;
   AGCCompilerBinding *bindings = ralloc_array(mem_ctx, AGCCompilerBinding, count);
   char message[128];

   if (request->binding_count)
      memcpy(bindings, request->bindings, request->binding_count * sizeof(*bindings));
   if (has_constants) {
      bindings[count - 1] = (AGCCompilerBinding){
         .set = request->constants_set,
         .descriptor_type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
         .descriptor_count = 1,
         .stage_flags = VK_SHADER_STAGE_ALL,
      };
   }
   qsort(bindings, count, sizeof(*bindings), binding_compare);

   for (uint32_t i = 0; i < count; i++) {
      uint32_t size;
      const char *wrong = NULL;

      if (bindings[i].set >= MAX_SETS || bindings[i].binding > UINT16_MAX)
         wrong = "has a number that is too high";
      else if (!radv_descriptor_size(pdev, bindings[i].descriptor_type, &size))
         wrong = "is of a type that is not laid out";
      else if (has_constants && bindings[i].set == request->constants_set &&
               ((i > 0 && bindings[i - 1].set == bindings[i].set) ||
                (i + 1 < count && bindings[i + 1].set == bindings[i].set)))
         wrong = "is of the constants' set, which is to have nothing else";
      else if (i > 0 && binding_compare(&bindings[i - 1], &bindings[i]) == 0)
         wrong = "is there twice";

      if (wrong) {
         snprintf(message, sizeof(message), "set %u binding %u %s", bindings[i].set, bindings[i].binding, wrong);
         agc_error(device, message);
         return false;
      }
   }

   layout->num_sets = count ? bindings[count - 1].set + 1 : 0;
   layout->push_constant_size = request->push_constant_size;
   *dynamic_shader_stages = 0;
   *text = ralloc_strdup(mem_ctx, "");

   /* The driver gives the buffers with a dynamic offset their places in the order of their bindings' numbers, a set
    * after another. */
   for (uint32_t s = 0, at = 0; s < layout->num_sets; s++) {
      uint32_t end = at;
      while (end < count && bindings[end].set == s)
         end++;

      struct radv_descriptor_set_layout *set =
         radv_create_descriptor_set_layout(device, mem_ctx, bindings + at, end - at);

      layout->set[s].layout = set;
      layout->set[s].dynamic_offset_start = layout->dynamic_offset_count;

      ralloc_asprintf_append(text, "set %u size %u\n", s, set->size);

      uint32_t dynamic_count = layout->dynamic_offset_count;
      for (; at < end; at++) {
         const struct radv_descriptor_set_binding_layout *binding = &set->binding[bindings[at].binding];
         int dynamic = -1;

         if (binding->dynamic_offset_count) {
            dynamic = dynamic_count;
            dynamic_count += binding->array_size;
         }
         ralloc_asprintf_append(text, "binding %u %u offset %u type %u count %u stride %u dynamic %d\n", s,
                                bindings[at].binding, binding->offset, binding->type, binding->array_size,
                                binding->size, dynamic);
      }

      layout->dynamic_offset_count += set->dynamic_offset_count;
      *dynamic_shader_stages |= set->dynamic_shader_stages;
   }

   return true;
}

/* What the code expects of whoever runs it, and the values of the registers that go with it, as lines of
 * "key value...". */
static char *
agc_facts(void *mem_ctx, const struct radv_shader_binary *binary)
{
   const struct radv_shader_info *info = &binary->info;
   const struct ac_shader_config *config = &binary->config;
   const bool is_vs = info->stage == MESA_SHADER_VERTEX, is_ps = info->stage == MESA_SHADER_FRAGMENT;
   const bool is_cs = info->stage == MESA_SHADER_COMPUTE;
   static const char *const ud_common[AC_UD_SHADER_START] = {
      "scratch_ring_offsets", "push_constants", "inline_push_constants", "indirect_descriptors", "view_index",
      "streamout_buffers", "streamout_state", "task_state", "nggc_settings", "nggc_viewport", "ngg_lds_layout",
      "ngg_state", "ngg_query_buf_va", "vgt_esgs_ring_itemsize", "force_vrs_rates", "task_ring_entry",
      "next_stage_pc", "epilog_pc", "dynamic_descriptors",
   };
   char *f = ralloc_strdup(mem_ctx, "");

   ralloc_asprintf_append(&f, "code_size %u exec_size %u is_ngg %d passthrough %d culling %d\n", binary->code_size, binary->exec_size,
           info->is_ngg, info->is_ngg_passthrough, info->has_ngg_culling);
   /* (merged: the stage runs as the second half of a hardware stage, so its user registers count from
    * the ninth register and the scratch_ring_offsets entry names the first two of all.) */
   ralloc_asprintf_append(&f, "stage %s type %d merged %d wave_size %u early_prim_export %d\n", _mesa_shader_stage_to_abbrev(info->stage),
           (int)info->type, info->is_ngg && info->stage != MESA_SHADER_GEOMETRY, info->wave_size, info->has_ngg_early_prim_export);
   for (int i = 0; i < AC_UD_MAX_UD; i++) {
      const struct radv_userdata_info *ud = &info->user_sgprs_locs.shader_data[i];
      const char *name = "other";
      if (i < AC_UD_SHADER_START)
         name = ud_common[i];
      else if (is_vs)
         name = i == AC_UD_VS_VERTEX_BUFFERS ? "vs_vertex_buffers" : i == AC_UD_VS_BASE_VERTEX_START_INSTANCE ? "vs_base_vertex_start_instance" : i == AC_UD_VS_PROLOG_INPUTS ? "vs_prolog_inputs" : "other";
      else if (is_ps)
         name = i == AC_UD_PS_STATE ? "ps_state" : "other";
      else if (is_cs)
         name = i == AC_UD_CS_GRID_SIZE ? "cs_grid_size" : "other";
      if (ud->sgpr_idx >= 0 && ud->num_sgprs)
         ralloc_asprintf_append(&f, "userdata %d sgpr %d count %d name %s\n", i, ud->sgpr_idx, ud->num_sgprs, name);
   }
   for (int i = 0; i < MAX_SETS; i++)
      if (info->user_sgprs_locs.descriptor_sets_enabled & (1u << i))
         ralloc_asprintf_append(&f, "descriptor_set %d sgpr %d\n", i, info->user_sgprs_locs.descriptor_sets[i].sgpr_idx);
   /* (inline_mask: bit n is the n-th 32-bit word of the push constants; the words that have a register of
    * their own are the lowest set bits, as many as the inline_push_constants entry has registers.) */
   ralloc_asprintf_append(&f, "push_constants loads %d size %u inline_mask 0x%llx can_inline_all %d\n", info->loads_push_constants,
           info->push_constant_size, (unsigned long long)info->inline_push_constant_mask, info->can_inline_all_push_constants);
   ralloc_asprintf_append(&f, "descriptors used_mask 0x%x loads_dynamic %d\n", info->desc_set_used_mask, info->loads_dynamic_offsets);
   ralloc_asprintf_append(&f, "uses view_index %d prim_id %d invocation_id %d\n", info->uses_view_index, info->uses_prim_id, info->uses_invocation_id);
   ralloc_asprintf_append(&f, "config rsrc1 0x%08x rsrc2 0x%08x\n", config->rsrc1, config->rsrc2);
   ralloc_asprintf_append(&f, "config2 rsrc3 0x%08x num_sgprs %u num_vgprs %u num_shared_vgprs %u lds_size %u scratch_bytes_per_wave %u float_mode %u wgp_mode %d\n",
           config->rsrc3, config->num_sgprs, config->num_vgprs, config->num_shared_vgprs,
           config->lds_size, config->scratch_bytes_per_wave, config->float_mode, config->wgp_mode);
   ralloc_asprintf_append(&f, "pgm_rsrc1 0x%08x\npgm_rsrc2 0x%08x\npgm_rsrc3 0x%08x\n", info->regs.pgm_rsrc1, info->regs.pgm_rsrc2, info->regs.pgm_rsrc3);
   ralloc_asprintf_append(&f, "pgm_lo 0x%08x\n", info->regs.pgm_lo);
   ralloc_asprintf_append(&f, "spi_vs_out_config 0x%08x\nspi_shader_pos_format 0x%08x\npa_cl_vs_out_cntl 0x%08x\n", info->regs.spi_vs_out_config,
           info->regs.spi_shader_pos_format, info->regs.pa_cl_vs_out_cntl);
   ralloc_asprintf_append(&f, "vgt_gs_onchip_cntl 0x%08x\nvgt_gs_max_vert_out 0x%08x\nvgt_gs_instance_cnt 0x%08x\nrsrc3_gs 0x%08x\nrsrc4_gs 0x%08x\nge_pc_alloc 0x%08x\n",
           info->regs.vgt_gs_onchip_cntl, info->regs.vgt_gs_max_vert_out, info->regs.vgt_gs_instance_cnt,
           info->regs.spi_shader_pgm_rsrc3_gs, info->regs.spi_shader_pgm_rsrc4_gs, info->regs.ge_pc_alloc);
   ralloc_asprintf_append(&f, "ngg_ge_cntl 0x%08x\nngg_ge_max_output_per_subgroup 0x%08x\nngg_ge_ngg_subgrp_cntl 0x%08x\nngg_spi_shader_idx_format 0x%08x\nngg_vgt_primitiveid_en 0x%08x\n",
           info->regs.ngg.ge_cntl, info->regs.ngg.ge_max_output_per_subgroup, info->regs.ngg.ge_ngg_subgrp_cntl,
           info->regs.ngg.spi_shader_idx_format, info->regs.ngg.vgt_primitiveid_en);
   if (info->is_ngg)
      ralloc_asprintf_append(&f, "ngg_info esgs_ring_size %u lds_size %u hw_max_esverts %u max_gsprims %u max_out_verts %u prim_amp_factor %u emit_size %u lds_scratch_size %u lds_vertex_size %u esgs_itemsize %u\n",
              info->ngg_info.esgs_ring_size, info->ngg_info.lds_size, info->ngg_info.hw_max_esverts, info->ngg_info.max_gsprims,
              info->ngg_info.max_out_verts, info->ngg_info.prim_amp_factor, info->ngg_info.ngg_emit_size, info->ngg_lds_scratch_size,
              info->ngg_lds_vertex_size, info->esgs_itemsize);
   if (is_vs) {
      ralloc_asprintf_append(&f, "vs needs_draw_id %d needs_instance_id %d needs_base_instance %d vb_desc_usage_mask 0x%x input_slot_usage_mask 0x%x num_attributes %u has_prolog %d dynamic_inputs %d per_attribute_vb_descs %d\n",
              info->vs.needs_draw_id, info->vs.needs_instance_id, info->vs.needs_base_instance, info->vs.vb_desc_usage_mask,
              info->vs.input_slot_usage_mask, info->vs.num_attributes, info->vs.has_prolog, info->vs.dynamic_inputs,
              info->vs.use_per_attribute_vb_descs);
      ralloc_asprintf_append(&f, "vs_regs late_alloc_vs 0x%08x rsrc3_vs 0x%08x vgt_reuse_off 0x%08x\n", info->regs.vs.spi_shader_late_alloc_vs,
              info->regs.vs.spi_shader_pgm_rsrc3_vs, info->regs.vs.vgt_reuse_off);
   }
   if (info->stage == MESA_SHADER_VERTEX || info->stage == MESA_SHADER_GEOMETRY || info->stage == MESA_SHADER_TESS_EVAL) {
      const struct radv_vs_output_info *out = &info->outinfo;
      ralloc_asprintf_append(&f, "out param_exports %u prim_param_exports %u clip_dist_mask 0x%x cull_dist_mask 0x%x writes_pointsize %d writes_layer %d writes_viewport_index %d export_prim_id %d\n",
              out->param_exports, out->prim_param_exports, out->clip_dist_mask, out->cull_dist_mask, out->writes_pointsize,
              out->writes_layer, out->writes_viewport_index, out->export_prim_id);
      /* (out_param: where the stage leaves what it gives the next under each slot, VARYING_SLOT_VAR0 being 32;
       * 0 to 31 is a place among the exported parameters, 64 to 67 a constant, the rest are not written.) */
      for (int i = 0; i < VARYING_SLOT_MAX; i++)
         if (out->vs_output_param_offset[i] != AC_EXP_PARAM_UNDEFINED)
            ralloc_asprintf_append(&f, "out_param %d %u\n", i, out->vs_output_param_offset[i]);
   }
   if (is_ps) {
      ralloc_asprintf_append(&f, "ps_db_shader_control 0x%08x\nps_pa_sc_shader_control 0x%08x\nps_spi_ps_in_control 0x%08x\nps_spi_shader_z_format 0x%08x\nps_spi_ps_input_ena 0x%08x\nps_spi_ps_input_addr 0x%08x\nps_num_inputs %u\nps_input_mask 0x%08x\n",
              info->regs.ps.db_shader_control, info->regs.ps.pa_sc_shader_control, info->regs.ps.spi_ps_in_control,
              info->regs.ps.spi_shader_z_format, info->ps.spi_ps_input_ena, info->ps.spi_ps_input_addr,
              info->ps.num_inputs, info->ps.input_mask);
      ralloc_asprintf_append(&f, "ps_regs spi_gs_out_config_ps 0x%08x pa_sc_hisz_control 0x%08x spi_shader_col_format 0x%08x cb_shader_mask 0x%08x colors_written 0x%x\n",
              info->regs.ps.spi_gs_out_config_ps, info->regs.ps.pa_sc_hisz_control, info->ps.spi_shader_col_format,
              info->ps.cb_shader_mask, info->ps.colors_written);
      /* (the masks but input_mask have a bit for each input in the order the program takes them, not for
       * each location.) */
      ralloc_asprintf_append(&f, "ps_inputs per_primitive_mask 0x%x float32_mask 0x%x explicit_mask 0x%x explicit_strict_mask 0x%x float16_mask 0x%x float16_hi_mask 0x%x clips_culls_mask 0x%x has_pcoord %d prim_id %d viewport_index %d reads_layer %d\n",
              info->ps.input_per_primitive_mask, info->ps.float32_shaded_mask, info->ps.explicit_shaded_mask,
              info->ps.explicit_strict_shaded_mask, info->ps.float16_shaded_mask, info->ps.float16_hi_shaded_mask,
              info->ps.input_clips_culls_mask, info->ps.has_pcoord, info->ps.prim_id_input, info->ps.viewport_index_input,
              info->ps.reads_layer);
      ralloc_asprintf_append(&f, "ps writes_z %d writes_stencil %d writes_sample_mask %d writes_memory %d can_discard %d early_fragment_test %d sample_shading %d needs_sample_positions %d reads_sample_mask_in %d reads_front_face %d reads_sample_id %d reads_frag_coord_mask 0x%x has_epilog %d load_provoking_vtx %d load_rasterization_prim %d uses_fbfetch_output %d depth_layout %u\n",
              info->ps.writes_z, info->ps.writes_stencil, info->ps.writes_sample_mask, info->ps.writes_memory, info->ps.can_discard,
              info->ps.early_fragment_test, info->ps.uses_sample_shading, info->ps.needs_sample_positions,
              info->ps.reads_sample_mask_in, info->ps.reads_front_face, info->ps.reads_sample_id, info->ps.reads_frag_coord_mask,
              info->ps.has_epilog, info->ps.load_provoking_vtx, info->ps.load_rasterization_prim, info->ps.uses_fbfetch_output,
              info->ps.depth_layout);
   }
   if (is_cs) {
      ralloc_asprintf_append(&f, "cs block_size %u %u %u uses_grid_size %d uses_block_id %d %d %d uses_thread_id %d %d %d uses_local_invocation_idx %d\n",
              info->cs.block_size[0], info->cs.block_size[1], info->cs.block_size[2], info->cs.uses_grid_size,
              info->cs.uses_block_id[0], info->cs.uses_block_id[1], info->cs.uses_block_id[2], info->cs.uses_thread_id[0],
              info->cs.uses_thread_id[1], info->cs.uses_thread_id[2], info->cs.uses_local_invocation_idx);
      ralloc_asprintf_append(&f, "cs_regs num_thread_x 0x%08x num_thread_y 0x%08x num_thread_z 0x%08x resource_limits 0x%08x\n",
              info->regs.cs.compute_num_thread_x, info->regs.cs.compute_num_thread_y, info->regs.cs.compute_num_thread_z,
              info->regs.cs.compute_resource_limits);
   }
   ralloc_strcat(&f, "ir:\n(none)\n");

   return f;
}

static char *
agc_copy_text(const char *text)
{
   const size_t size = strlen(text) + 1;
   char *copy = malloc(size);

   if (copy)
      memcpy(copy, text, size);
   return copy;
}

static bool
agc_add_stage(AGCCompilerResult *result, AGCCompilerStage stage, void *mem_ctx,
              const struct radv_shader_binary *binary)
{
   AGCCompiledStage *compiled = &result->stages[result->stage_count++];

   compiled->stage = stage;
   compiled->code_size = binary->code_size;
   compiled->code = malloc(MAX2(binary->code_size, 1));
   compiled->facts = agc_copy_text(agc_facts(mem_ctx, binary));
   if (!compiled->code || !compiled->facts)
      return false;
   memcpy(compiled->code, binary->code, binary->code_size);
   return true;
}

static const mesa_shader_stage agc_mesa_stages[] = {
   [AGC_COMPILER_STAGE_VERTEX] = MESA_SHADER_VERTEX,
   [AGC_COMPILER_STAGE_FRAGMENT] = MESA_SHADER_FRAGMENT,
   [AGC_COMPILER_STAGE_COMPUTE] = MESA_SHADER_COMPUTE,
};

bool
agc_compiler_compile(const AGCCompilerRequest *request, AGCCompilerResult *result)
{
   void *mem_ctx = ralloc_context(NULL);
   struct radv_device *device = rzalloc(mem_ctx, struct radv_device);
   struct radv_shader_stage *stages = rzalloc_array(mem_ctx, struct radv_shader_stage, MESA_VULKAN_SHADER_STAGES);
   struct radv_shader_binary *binaries[MESA_VULKAN_SHADER_STAGES] = {0};
   struct radv_shader_layout *layout = rzalloc(mem_ctx, struct radv_shader_layout);
   uint32_t dynamic_shader_stages = 0, active_stages = 0;
   char *layout_text = NULL;

   memset(result, 0, sizeof(*result));
   glsl_type_singleton_init_or_ref();
   agc_init_device(device, request);

   for (unsigned i = 0; i < MESA_VULKAN_SHADER_STAGES; i++) {
      stages[i].stage = MESA_SHADER_NONE;
      stages[i].next_stage = MESA_SHADER_NONE;
   }

   if (request->color_count > MAX_RTS) {
      agc_error(device, "more than 8 colors");
      goto done;
   }
   if (!agc_create_layout(device, mem_ctx, request, layout, &dynamic_shader_stages, &layout_text))
      goto done;

   for (uint32_t i = 0; i < request->source_count; i++) {
      const AGCCompilerSource *source = &request->sources[i];
      if ((unsigned)source->stage > AGC_COMPILER_STAGE_COMPUTE) {
         agc_error(device, "a stage that is not one that is compiled");
         goto done;
      }

      const mesa_shader_stage s = agc_mesa_stages[source->stage];
      if (active_stages & BITFIELD_BIT(s)) {
         agc_error(device, "a stage is there twice");
         goto done;
      }
      active_stages |= BITFIELD_BIT(s);

      stages[s].stage = s;
      stages[s].spirv.data = source->spirv;
      stages[s].spirv.size = source->spirv_word_count * 4;
      stages[s].entrypoint = "main";

      /* (radv_shader_layout_init) */
      stages[s].layout = *layout;
      stages[s].layout.use_dynamic_descriptors =
         layout->dynamic_offset_count && (dynamic_shader_stages & BITFIELD_BIT(s));
   }

   if (active_stages == BITFIELD_BIT(MESA_SHADER_COMPUTE)) {
      radv_compile_cs(device, &stages[MESA_SHADER_COMPUTE], &binaries[MESA_SHADER_COMPUTE]);
   } else if (active_stages == BITFIELD_BIT(MESA_SHADER_VERTEX) ||
              active_stages == (BITFIELD_BIT(MESA_SHADER_VERTEX) | BITFIELD_BIT(MESA_SHADER_FRAGMENT))) {
      const struct radv_graphics_state_key gfx_state = radv_generate_graphics_state_key(request);

      radv_graphics_shaders_compile(device, stages, &gfx_state, binaries);
   } else {
      agc_error(device, "the stages are not a vertex and a fragment one, a vertex one, or a compute one");
   }

   if (!device->error) {
      bool complete = true;

      for (int i = ARRAY_SIZE(agc_mesa_stages) - 1; i >= 0; i--) {
         if (binaries[agc_mesa_stages[i]])
            complete &= agc_add_stage(result, i, mem_ctx, binaries[agc_mesa_stages[i]]);
      }
      result->layout = agc_copy_text(layout_text);
      if (!complete || !result->layout)
         agc_error(device, "out of memory");
   }

done:
   if (device->error) {
      agc_compiler_result_free(result);
      result->error = agc_copy_text(device->error);
      ralloc_free(device->error);
   }

   const bool compiled = result->stage_count > 0;

   for (unsigned i = 0; i < MESA_VULKAN_SHADER_STAGES; i++) {
      ralloc_free(stages[i].nir);
      free(binaries[i]);
   }
   glsl_type_singleton_decref();
   ralloc_free(mem_ctx);

   return compiled;
}

void
agc_compiler_result_free(AGCCompilerResult *result)
{
   for (uint32_t i = 0; i < ARRAY_SIZE(result->stages); i++) {
      free(result->stages[i].code);
      free(result->stages[i].facts);
   }
   free(result->layout);
   free(result->error);
   memset(result, 0, sizeof(*result));
}
