/*
 * Copyright © 2025 Google, Inc.
 * SPDX-License-Identifier: MIT
 */

#include "tu_magma_buffer_collection.h"

#include "drm-uapi/drm_fourcc.h"
#include "vulkan/vulkan.h"
#include <lib/magma/magma_sysmem.h>
#include <lib/zx/vmo.h>

#include "util/fuchsia/fuchsia.h"
#include "util/u_sync_provider_magma.h"
#include "vk_object.h"

#include "tu_device.h"
#include "tu_formats.h"
#include "tu_image.h"

#define MAX_FORMAT_INDICES 128
static const uint32_t kMaxFormatIndices = MAX_FORMAT_INDICES;

struct tu_buffer_collection {
   struct vk_object_base base;
   magma_buffer_collection_t buffer_collection;
   magma_sysmem_buffer_constraints_t constraints;
   uint32_t format_index_input_index_map[MAX_FORMAT_INDICES];
};

VK_DEFINE_HANDLE_CASTS(tu_buffer_collection, base, VkBufferCollectionFUCHSIA,
   VK_OBJECT_TYPE_BUFFER_COLLECTION_FUCHSIA)

static magma_status_t
get_sysmem_connection(vk_device* device, magma_sysmem_connection_t* sysmem_connection_out) {
   auto provider = get_sync_provider_magma(device->sync);

   if (!provider->sysmem_connection) {
      zx_handle_t client_handle;
      if (!fuchsia_open("/svc/fuchsia.sysmem2.Allocator", &client_handle)) {
         return MAGMA_STATUS_INTERNAL_ERROR;
      }

      magma_status_t status = magma_sysmem2_connection_import(
         client_handle, &provider->sysmem_connection);
      if (status != MAGMA_STATUS_OK) {
         return status;
      }
   }

   *sysmem_connection_out = provider->sysmem_connection;

   return MAGMA_STATUS_OK;
}

VkResult
tu_CreateBufferCollectionFUCHSIA(VkDevice vk_device,
                                 const VkBufferCollectionCreateInfoFUCHSIA* pCreateInfo,
                                 const VkAllocationCallbacks* pAllocator,
                                 VkBufferCollectionFUCHSIA* pCollection)
{
   VK_FROM_HANDLE(tu_device, device, vk_device);

   magma_sysmem_connection_t sysmem_connection;
   magma_status_t status = get_sysmem_connection(&device->vk, &sysmem_connection);
   if (status != MAGMA_STATUS_OK) {
      return VK_ERROR_DEVICE_LOST;
   }

   magma_buffer_collection_t magma_buffer_collection;
   status = magma_sysmem_connection_import_buffer_collection(
       sysmem_connection, pCreateInfo->collectionToken, &magma_buffer_collection);
   if (status != MAGMA_STATUS_OK) {
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;
   }

   auto buffer_collection = reinterpret_cast<struct tu_buffer_collection*>(
       vk_alloc2(&device->vk.alloc, pAllocator, sizeof(struct tu_buffer_collection), 8,
                 VK_SYSTEM_ALLOCATION_SCOPE_DEVICE));

   vk_object_base_init(&device->vk, &buffer_collection->base, VK_OBJECT_TYPE_BUFFER_COLLECTION_FUCHSIA);

   buffer_collection->buffer_collection = magma_buffer_collection;
   buffer_collection->constraints = 0;

   *pCollection = tu_buffer_collection_to_handle(buffer_collection);

   return VK_SUCCESS;
}

void
tu_DestroyBufferCollectionFUCHSIA(VkDevice vk_device, VkBufferCollectionFUCHSIA vk_collection,
                                  const VkAllocationCallbacks* pAllocator)
{
   VK_FROM_HANDLE(tu_device, device, vk_device);
   VK_FROM_HANDLE(tu_buffer_collection, buffer_collection, vk_collection);

   magma_sysmem_connection_t sysmem_connection;
   magma_status_t status = get_sysmem_connection(&device->vk, &sysmem_connection);
   if (status != MAGMA_STATUS_OK) {
      return;
   }

   if (buffer_collection->constraints) {
      magma_buffer_constraints_release2(buffer_collection->constraints);
   }

   magma_buffer_collection_release2(buffer_collection->buffer_collection);

   vk_free2(&device->vk.alloc, pAllocator, buffer_collection);
}

static VkResult
get_image_format_constraints(VkDevice vk_device, VkFormat format,
   const VkImageCreateInfo* pImageCreateInfo, VkImageTiling tiling,
   magma_image_format_constraints_t* image_constraints_out,
   const VkImageFormatConstraintsInfoFUCHSIA* format_constraints)
{
   VK_FROM_HANDLE(tu_device, device, vk_device);

   VkImageCreateInfo image_create_info = *pImageCreateInfo;
   image_create_info.tiling = tiling;

   VkImage vk_image;
   VkResult result = tu_CreateImage(vk_device, &image_create_info, nullptr, &vk_image);
   if (result != VK_SUCCESS) {
      return result;
   }

   VK_FROM_HANDLE(tu_image, image, vk_image);

   unsigned level = 0;
   uint32_t min_bytes_per_row = fdl_pitch(&image->layout[0], level);

   // Aligning in height is needed to prevent MMU faults due to GPU overreach
   // with write transactions.  In qcom Linux gralloc the alignment is to 32
   // and triggered by 'display' constraints rather than 'graphics'.  Since
   // alignment to 32 would cause a non-trivial increase in memory for
   // framebuffers, we choose instead a smaller number which appears to be
   // sufficient to prevent MMU faults in known reproducible cases.
   // Apparent overreach cases have also been observed when height is already
   // aligned to (4/8), so we handle those by extending the height by an
   // extra row.
   uint32_t height = ALIGN(pImageCreateInfo->extent.height, 4);

   if (height == pImageCreateInfo->extent.height) {
      height += 1;
   }

   magma_image_format_constraints_t image_constraints = {
      .width = pImageCreateInfo->extent.width,
      .height = height,
      .layers = 1,
      .bytes_per_row_divisor = 256,
      .min_bytes_per_row = min_bytes_per_row
   };

   bool is_yuv_format = false;
   switch (format) {
   case VK_FORMAT_B8G8R8A8_SINT:
   case VK_FORMAT_B8G8R8A8_UNORM:
   case VK_FORMAT_B8G8R8A8_SRGB:
   case VK_FORMAT_B8G8R8A8_SNORM:
   case VK_FORMAT_B8G8R8A8_SSCALED:
   case VK_FORMAT_B8G8R8A8_USCALED:
      image_constraints.image_format = MAGMA_FORMAT_BGRA32;
      break;
   case VK_FORMAT_R8G8B8A8_SINT:
   case VK_FORMAT_R8G8B8A8_UNORM:
   case VK_FORMAT_R8G8B8A8_SRGB:
   case VK_FORMAT_R8G8B8A8_SNORM:
   case VK_FORMAT_R8G8B8A8_SSCALED:
   case VK_FORMAT_R8G8B8A8_USCALED:
      image_constraints.image_format = MAGMA_FORMAT_R8G8B8A8;
      break;
   case VK_FORMAT_G8_B8R8_2PLANE_420_UNORM:
      image_constraints.image_format = MAGMA_FORMAT_NV12;
      is_yuv_format = true;
      break;
   case VK_FORMAT_G8_B8_R8_3PLANE_420_UNORM:
      image_constraints.image_format = MAGMA_FORMAT_I420;
      is_yuv_format = true;
      break;
   case VK_FORMAT_R8_UNORM:
      image_constraints.image_format = MAGMA_FORMAT_R8;
      if (format_constraints && format_constraints->sysmemPixelFormat) {
         if (format_constraints->sysmemPixelFormat == MAGMA_FORMAT_L8) {
            image_constraints.image_format = MAGMA_FORMAT_L8;
         } else if (format_constraints->sysmemPixelFormat != MAGMA_FORMAT_R8) {
            return VK_ERROR_FORMAT_NOT_SUPPORTED;
         }
      }
      break;
   case VK_FORMAT_R8G8_UNORM:
      image_constraints.image_format = MAGMA_FORMAT_R8G8;
      break;
   case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
      image_constraints.image_format = MAGMA_FORMAT_A2B10G10R10;
      break;
   case VK_FORMAT_R5G6B5_UNORM_PACK16:
      image_constraints.image_format = MAGMA_FORMAT_RGB565;
      break;
   default:
      return VK_ERROR_FORMAT_NOT_SUPPORTED;
   }

   switch (tiling) {
   case VK_IMAGE_TILING_LINEAR:
      image_constraints.has_format_modifier = false;
      break;
   case VK_IMAGE_TILING_OPTIMAL:
      // TODO: add magmga support for qcom tiled images?
      image_constraints.has_format_modifier = false;
      break;
   default:
      return VK_ERROR_FORMAT_NOT_SUPPORTED;
   }

   *image_constraints_out = image_constraints;

   return VK_SUCCESS;
}

VkResult
tu_SetBufferCollectionBufferConstraintsFUCHSIA(VkDevice vk_device,
                                               VkBufferCollectionFUCHSIA vk_collection,
                                               const VkBufferConstraintsInfoFUCHSIA* pConstraints)
{
   VK_FROM_HANDLE(tu_device, device, vk_device);
   VK_FROM_HANDLE(tu_buffer_collection, buffer_collection, vk_collection);

   magma_sysmem_connection_t sysmem_connection;
   magma_status_t status = get_sysmem_connection(&device->vk, &sysmem_connection);
   if (status != MAGMA_STATUS_OK) {
      return VK_ERROR_DEVICE_LOST;
   }

   magma_buffer_format_constraints_t format_constraints = {
       .count = pConstraints->bufferCollectionConstraints.minBufferCount,
       .usage = 0,
       .secure_permitted = false,
       .secure_required = false,
       .ram_domain_supported = true,
       .cpu_domain_supported = false,
       .min_size_bytes = pConstraints->createInfo.size,
       .options = MAGMA_BUFFER_FORMAT_CONSTRAINT_OPTIONS_EXTRA_COUNTS,
       .min_buffer_count_for_camping =
           pConstraints->bufferCollectionConstraints.minBufferCountForCamping,
       .min_buffer_count_for_shared_slack =
           pConstraints->bufferCollectionConstraints.minBufferCountForSharedSlack,
       .min_buffer_count_for_dedicated_slack =
           pConstraints->bufferCollectionConstraints.minBufferCountForDedicatedSlack,
       .max_buffer_count = pConstraints->bufferCollectionConstraints.maxBufferCount};

   magma_sysmem_buffer_constraints_t constraints;
   status = magma_sysmem_connection_create_buffer_constraints(sysmem_connection,
                                                              &format_constraints, &constraints);
   if (status != MAGMA_STATUS_OK) {
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }

   status = magma_buffer_collection_set_constraints2(buffer_collection->buffer_collection,
      constraints);

   magma_buffer_constraints_release2(constraints);

   if (status != MAGMA_STATUS_OK) {
      return VK_ERROR_FORMAT_NOT_SUPPORTED;
   }

   return VK_SUCCESS;
}

static VkFormat sysmem_to_vk_format(uint32_t sysmem_format)
{
   switch (sysmem_format) {
   case MAGMA_FORMAT_BGRA32:
      return VK_FORMAT_B8G8R8A8_UNORM;
   case MAGMA_FORMAT_R8G8B8A8:
      return VK_FORMAT_R8G8B8A8_UNORM;
   case MAGMA_FORMAT_NV12:
      return VK_FORMAT_G8_B8R8_2PLANE_420_UNORM;
   case MAGMA_FORMAT_I420:
      return VK_FORMAT_G8_B8_R8_3PLANE_420_UNORM;
   case MAGMA_FORMAT_L8:
   case MAGMA_FORMAT_R8:
      return VK_FORMAT_R8_UNORM;
   case MAGMA_FORMAT_R8G8:
      return VK_FORMAT_R8G8_UNORM;
   case MAGMA_FORMAT_A2B10G10R10:
      return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
   default:
      return VK_FORMAT_UNDEFINED;
   }
}

static zx_status_t is_cached(magma_buffer_collection_t collection, bool* is_cached_out) {
   zx::vmo vmo;
   uint32_t vmo_offset;

   magma_status_t status = magma_buffer_collection_get_buffer_handle(collection,
      /*index=*/0, vmo.reset_and_get_address(), &vmo_offset);
   if (status != ZX_OK) {
      return status;
   }

   zx_info_vmo_t vmo_info;
   status = vmo.get_info(ZX_INFO_VMO, &vmo_info, sizeof(vmo_info), nullptr, 0);
   if (status != ZX_OK) {
      return status;
   }

   *is_cached_out = vmo_info.cache_policy == ZX_CACHE_POLICY_CACHED;
   return ZX_OK;
}

VkResult
tu_GetBufferCollectionPropertiesFUCHSIA(VkDevice vk_device,
                                        VkBufferCollectionFUCHSIA vk_collection,
                                        VkBufferCollectionPropertiesFUCHSIA* pProperties)
{
   VK_FROM_HANDLE(tu_device, device, vk_device);
   VK_FROM_HANDLE(tu_buffer_collection, buffer_collection, vk_collection);

   magma_sysmem_connection_t sysmem_connection;
   magma_status_t status = get_sysmem_connection(&device->vk, &sysmem_connection);
   if (status != MAGMA_STATUS_OK) {
      return VK_ERROR_DEVICE_LOST;
   }

   magma_collection_info_t collection_info;
   status = magma_buffer_collection_get_collection_info(buffer_collection->buffer_collection,
                                                        &collection_info);
   if (status != MAGMA_STATUS_OK) {
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }

   uint32_t count;
   status = magma_collection_info_get_buffer_count(collection_info, &count);
   if (status != MAGMA_STATUS_OK) {
      magma_collection_info_release(collection_info);
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }

   uint32_t sysmem_format;
   status = magma_collection_info_get_format(collection_info, &sysmem_format);
   if (status != MAGMA_STATUS_OK) {
      magma_collection_info_release(collection_info);
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }

   pProperties->sysmemPixelFormat = sysmem_format;

   magma_bool_t has_format_modifier;
   uint64_t format_modifier = 0;
   status = magma_collection_info_get_format_modifier(collection_info, &has_format_modifier,
                                                      &format_modifier);
   if (status != MAGMA_STATUS_OK) {
      magma_collection_info_release(collection_info);
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }

   uint32_t color_space = MAGMA_COLORSPACE_INVALID;
   magma_collection_info_get_color_space(collection_info, &color_space);
   // Colorspace may be invalid for non-images, so ignore error.

   pProperties->sysmemColorSpaceIndex.colorSpace = color_space;
   pProperties->samplerYcbcrConversionComponents.r = VK_COMPONENT_SWIZZLE_IDENTITY;
   pProperties->samplerYcbcrConversionComponents.g = VK_COMPONENT_SWIZZLE_IDENTITY;
   pProperties->samplerYcbcrConversionComponents.b = VK_COMPONENT_SWIZZLE_IDENTITY;
   pProperties->samplerYcbcrConversionComponents.a = VK_COMPONENT_SWIZZLE_IDENTITY;

   pProperties->suggestedYcbcrRange = VK_SAMPLER_YCBCR_RANGE_ITU_NARROW;
   pProperties->suggestedXChromaOffset = VK_CHROMA_LOCATION_COSITED_EVEN;
   pProperties->suggestedYChromaOffset = VK_CHROMA_LOCATION_MIDPOINT;

   switch (color_space) {
   case MAGMA_COLORSPACE_REC601_NTSC:
   case MAGMA_COLORSPACE_REC601_PAL:
      pProperties->suggestedYcbcrModel = VK_SAMPLER_YCBCR_MODEL_CONVERSION_YCBCR_601;
      break;

   case MAGMA_COLORSPACE_REC601_NTSC_FULL_RANGE:
   case MAGMA_COLORSPACE_REC601_PAL_FULL_RANGE:
      pProperties->suggestedYcbcrModel = VK_SAMPLER_YCBCR_MODEL_CONVERSION_YCBCR_601;
      pProperties->suggestedYcbcrRange = VK_SAMPLER_YCBCR_RANGE_ITU_FULL;
      break;

   case MAGMA_COLORSPACE_REC709:
      pProperties->suggestedYcbcrModel = VK_SAMPLER_YCBCR_MODEL_CONVERSION_YCBCR_709;
      break;

   case MAGMA_COLORSPACE_REC2020:
      pProperties->suggestedYcbcrModel = VK_SAMPLER_YCBCR_MODEL_CONVERSION_YCBCR_2020;
      break;

   case MAGMA_COLORSPACE_SRGB:
      pProperties->suggestedYcbcrModel = VK_SAMPLER_YCBCR_MODEL_CONVERSION_RGB_IDENTITY;
      pProperties->suggestedYcbcrRange = VK_SAMPLER_YCBCR_RANGE_ITU_FULL;
      break;

   default:
      pProperties->suggestedYcbcrModel = VK_SAMPLER_YCBCR_MODEL_CONVERSION_RGB_IDENTITY;
      pProperties->suggestedYcbcrRange = VK_SAMPLER_YCBCR_RANGE_ITU_FULL;
      break;
   }

   pProperties->createInfoIndex = 0;

   if (buffer_collection->constraints) {
      magma_bool_t format_valid[kMaxFormatIndices];
      status = magma_collection_info_get_format_index(
          collection_info, buffer_collection->constraints, format_valid, kMaxFormatIndices);
      if (status != MAGMA_STATUS_OK) {
         magma_collection_info_release(collection_info);
         return VK_ERROR_OUT_OF_HOST_MEMORY;
      }

      // Choose the first valid format for now.
      for (uint32_t i = 0; i < kMaxFormatIndices; i++) {
         if (format_valid[i]) {
            pProperties->createInfoIndex = buffer_collection->format_index_input_index_map[i];
            break;
         }
      }
   }

   if (!has_format_modifier) {
      format_modifier = MAGMA_FORMAT_MODIFIER_LINEAR;
   }

   {
      VkFormat format = sysmem_to_vk_format(sysmem_format);
      VkFormatProperties3 format_properties;
      tu_physical_device_get_format_properties(device->physical_device, format, &format_properties);

      if (format_modifier == MAGMA_FORMAT_MODIFIER_LINEAR) {
         pProperties->formatFeatures = format_properties.linearTilingFeatures;
      } else {
         pProperties->formatFeatures = format_properties.optimalTilingFeatures;
      }
   }

   magma_collection_info_release(collection_info);

   pProperties->bufferCount = count;
   pProperties->memoryTypeBits = 0u;

   if (pProperties->bufferCount > 0) {
      bool cached = true;
      zx_status_t status = is_cached(buffer_collection->buffer_collection, &cached);
      assert(status == ZX_OK);

      for (uint32_t memory_type_index = 0;
            memory_type_index < device->physical_device->memory.type_count; memory_type_index++) {
         bool memory_type_cached = (device->physical_device->memory.types[memory_type_index] &
            VK_MEMORY_PROPERTY_HOST_CACHED_BIT) != 0;

         // Use the first memory type that matches
         if (cached == memory_type_cached) {
            pProperties->memoryTypeBits = 1 << memory_type_index;
            break;
         }
      }

      assert(pProperties->memoryTypeBits);
   }

   return VK_SUCCESS;
}

VkResult
tu_SetBufferCollectionImageConstraintsFUCHSIA(VkDevice vk_device,
   VkBufferCollectionFUCHSIA vk_collection,
   const VkImageConstraintsInfoFUCHSIA* pImageConstraintsInfo)
{
   VK_FROM_HANDLE(tu_device, device, vk_device);
   VK_FROM_HANDLE(tu_buffer_collection, collection, vk_collection);

   // Can't set constraints twice.
   if (collection->constraints) {
      return VK_ERROR_INITIALIZATION_FAILED;
   }

   magma_sysmem_connection_t sysmem_connection;
   magma_status_t status = get_sysmem_connection(&device->vk, &sysmem_connection);
   if (status != MAGMA_STATUS_OK) {
      return VK_ERROR_DEVICE_LOST;
   }

   if (pImageConstraintsInfo->formatConstraintsCount < 1) {
      assert(!(pImageConstraintsInfo->formatConstraintsCount < 1));
      return VK_ERROR_FORMAT_NOT_SUPPORTED;
   }

   const bool have_format_constraints = (pImageConstraintsInfo->pFormatConstraints != NULL);

   // Secure formats not supported.
   for (uint32_t i = 0; i < pImageConstraintsInfo->formatConstraintsCount; ++i) {
      bool secure_required =
          (pImageConstraintsInfo->pFormatConstraints[i].imageCreateInfo.flags &
           VK_IMAGE_CREATE_PROTECTED_BIT);

      if (secure_required) {
         assert(!secure_required);
         return VK_ERROR_FORMAT_NOT_SUPPORTED;
      }
   }

   magma_sysmem_buffer_constraints_t constraints;

   // Create the buffer constraints.
   {
      magma_buffer_format_constraints_t format_constraints = {
          .count = pImageConstraintsInfo->bufferCollectionConstraints.minBufferCount,
          .usage = 0,
          .secure_permitted = false,
          .secure_required = false,
          .ram_domain_supported = true,
          .cpu_domain_supported = false,
          .min_size_bytes = 0,
          .options = MAGMA_BUFFER_FORMAT_CONSTRAINT_OPTIONS_EXTRA_COUNTS,
          .min_buffer_count_for_camping =
              pImageConstraintsInfo->bufferCollectionConstraints.minBufferCountForCamping,
          .min_buffer_count_for_shared_slack =
              pImageConstraintsInfo->bufferCollectionConstraints.minBufferCountForSharedSlack,
          .min_buffer_count_for_dedicated_slack =
              pImageConstraintsInfo->bufferCollectionConstraints.minBufferCountForDedicatedSlack,
          .max_buffer_count = pImageConstraintsInfo->bufferCollectionConstraints.maxBufferCount};

      status = magma_sysmem_connection_create_buffer_constraints(sysmem_connection,
                                                                 &format_constraints, &constraints);
      if (status != MAGMA_STATUS_OK) {
         return VK_ERROR_OUT_OF_HOST_MEMORY;
      }
   }

   uint32_t format_index = 0;

   // Set format slots for each image info.
   for (uint32_t i = 0; i < pImageConstraintsInfo->formatConstraintsCount; ++i) {
      const VkImageCreateInfo* pCreateInfo =
          &pImageConstraintsInfo->pFormatConstraints[i].imageCreateInfo;
      VkFormat format = pCreateInfo->format;

      VkFormatProperties3 format_properties;
      tu_physical_device_get_format_properties(device->physical_device, format, &format_properties);

      const VkFormatFeatureFlags linear_flags = format_properties.linearTilingFeatures;
      const VkFormatFeatureFlags optimal_flags = format_properties.optimalTilingFeatures;

      const VkImageFormatConstraintsInfoFUCHSIA* format_constraints =
          have_format_constraints ? &pImageConstraintsInfo->pFormatConstraints[i] : NULL;

      const uint32_t colorSpaceCount = format_constraints ? format_constraints->colorSpaceCount : 0;
      uint32_t color_spaces[colorSpaceCount];

      for (uint32_t j = 0; j < colorSpaceCount; ++j) {
         color_spaces[j] = format_constraints->pColorSpaces[j].colorSpace;
      }

      enum { SLOT0_LINEAR, SLOT1_TILED };
      const uint32_t kSlotCount = 2;
      magma_image_format_constraints_t image_constraints[kSlotCount];
      bool image_constraints_valid[kSlotCount];

      status = get_image_format_constraints(vk_device, format, pCreateInfo, VK_IMAGE_TILING_LINEAR,
                                            &image_constraints[SLOT0_LINEAR],
                                            format_constraints);
      if (status != VK_SUCCESS) {
         continue;
      }

      // Sysmem can't handle certain formats tiled, so don't attempt it.
      bool skip_optimal = (pCreateInfo->tiling == VK_IMAGE_TILING_LINEAR) ||
                          (image_constraints[SLOT0_LINEAR].image_format == MAGMA_FORMAT_NV12) ||
                          (image_constraints[SLOT0_LINEAR].image_format == MAGMA_FORMAT_I420) ||
                          (image_constraints[SLOT0_LINEAR].image_format == MAGMA_FORMAT_L8) ||
                          (image_constraints[SLOT0_LINEAR].image_format == MAGMA_FORMAT_R8) ||
                          (image_constraints[SLOT0_LINEAR].image_format == MAGMA_FORMAT_R8G8) ||
                          (image_constraints[SLOT0_LINEAR].image_format == MAGMA_FORMAT_RGB565);

      image_constraints_valid[SLOT0_LINEAR] =
          !format_constraints || !(~linear_flags & format_constraints->requiredFormatFeatures);

      if (skip_optimal) {
         image_constraints_valid[SLOT1_TILED] = false;
      } else {
         image_constraints_valid[SLOT1_TILED] =
             !format_constraints || !(~optimal_flags & format_constraints->requiredFormatFeatures);
      }

      for (uint32_t slot = 0; slot < kSlotCount; slot++) {
         if (!image_constraints_valid[slot]) {
            continue;
         }

         switch (slot) {
         case SLOT0_LINEAR:
            // Image constraints already initialized.
            break;
         case SLOT1_TILED:
            status = get_image_format_constraints(
                vk_device, format, pCreateInfo, VK_IMAGE_TILING_OPTIMAL, &image_constraints[SLOT1_TILED],
                format_constraints);
            break;
         default:
            assert(false);
         }

         if (status != VK_SUCCESS) {
            continue;
         }

         // Currently every vulkan format maps to only 1 sysmem format, so ensure the client is
         // using the same format.
         if (format_constraints && format_constraints->sysmemPixelFormat &&
             (format_constraints->sysmemPixelFormat != image_constraints[slot].image_format)) {
            continue;
         }

         collection->format_index_input_index_map[format_index] = i;

         status = magma_buffer_constraints_set_format2(constraints, format_index,
                                                       &image_constraints[slot]);
         if (status != MAGMA_STATUS_OK) {
            magma_buffer_constraints_release2(constraints);
            return VK_ERROR_FORMAT_NOT_SUPPORTED;
         }

         if (colorSpaceCount) {
            magma_buffer_constraints_set_colorspaces2(constraints, format_index, colorSpaceCount,
                                                      color_spaces);
         }

         format_index += 1;
         if (format_index >= kMaxFormatIndices) {
            assert(!(format_index >= kMaxFormatIndices));
            magma_buffer_constraints_release2(constraints);
            return VK_ERROR_OUT_OF_HOST_MEMORY;
         }
      }
   }

   if (format_index == 0) {
      magma_buffer_constraints_release2(constraints);
      return VK_ERROR_FORMAT_NOT_SUPPORTED;
   }

   status = magma_buffer_collection_set_constraints2(collection->buffer_collection, constraints);
   if (status != MAGMA_STATUS_OK) {
      magma_buffer_constraints_release2(constraints);
      return VK_ERROR_FORMAT_NOT_SUPPORTED;
   }

   collection->constraints = constraints;

   return VK_SUCCESS;
}

// Takes ownership of the buffer format collection_info.
static VkResult
image_params_from_collection_info(magma_collection_info_t collection_info,
   uint32_t width, uint32_t height,
   VkImageDrmFormatModifierExplicitCreateInfoEXT* modifier_info_out,
   VkSubresourceLayout* subresource_layout_out)
{
   magma_bool_t has_format_modifier;
   uint64_t format_modifier;
   magma_status_t status = MAGMA_STATUS_OK;
   magma_image_plane_t magma_planes[MAGMA_MAX_IMAGE_PLANES];

   status = magma_collection_info_get_plane_info_with_size(collection_info,
      width, height, magma_planes);
   if (status == MAGMA_STATUS_OK) {
      status = magma_collection_info_get_format_modifier(collection_info, &has_format_modifier,
                                                         &format_modifier);
   }
   uint32_t magma_format;
   if (status == MAGMA_STATUS_OK) {
      status = magma_collection_info_get_format(collection_info, &magma_format);
   }

   magma_collection_info_release(collection_info);

   if (status != MAGMA_STATUS_OK) {
      return VK_ERROR_FORMAT_NOT_SUPPORTED;
   }

   uint64_t drm_format_modifier = DRM_FORMAT_MOD_LINEAR;
   bool has_aux = false;
   if (has_format_modifier) {
      switch (format_modifier) {
      case MAGMA_FORMAT_MODIFIER_INTEL_X_TILED:
         drm_format_modifier = I915_FORMAT_MOD_X_TILED;
         break;
      case MAGMA_FORMAT_MODIFIER_INTEL_Y_TILED:
         drm_format_modifier = I915_FORMAT_MOD_Y_TILED;
         break;
      case MAGMA_FORMAT_MODIFIER_INTEL_YF_TILED:
         drm_format_modifier = I915_FORMAT_MOD_Yf_TILED;
         break;
      case MAGMA_FORMAT_MODIFIER_INTEL_Y_TILED_CCS:
         drm_format_modifier = I915_FORMAT_MOD_Y_TILED_CCS;
         has_aux = true;
         break;
      case MAGMA_FORMAT_MODIFIER_INTEL_YF_TILED_CCS:
         drm_format_modifier = I915_FORMAT_MOD_Yf_TILED_CCS;
         has_aux = true;
         break;
      case MAGMA_FORMAT_MODIFIER_LINEAR:
         break;
      default:
         assert(false);
      }
   }

   uint32_t planes = has_aux ? 2 : 1;
   switch (magma_format) {
   case MAGMA_FORMAT_I420:
      planes = 3;
      break;

   case MAGMA_FORMAT_NV12:
      planes = 2;
      break;

   default:
      break;
   }

   for (uint32_t i = 0; i < MAGMA_MAX_IMAGE_PLANES; i++) {
      subresource_layout_out[i].rowPitch = magma_planes[i].bytes_per_row;
      subresource_layout_out[i].offset = magma_planes[i].byte_offset;
      subresource_layout_out[i].size = magma_planes[i].bytes_per_row * height;
   }

   if (has_aux) {
      // magma always puts the CCS surface in plane 3, while the rest of the driver expects it
      // in plane 1.
      memcpy(&subresource_layout_out[1], &subresource_layout_out[3],
             sizeof(subresource_layout_out[1]));
   }

   modifier_info_out->sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT;
   modifier_info_out->pNext = NULL;
   modifier_info_out->drmFormatModifier = drm_format_modifier;
   modifier_info_out->drmFormatModifierPlaneCount = planes;
   modifier_info_out->pPlaneLayouts = subresource_layout_out;

   return VK_SUCCESS;
}

VkResult
tu_image_params_from_buffer_collection(struct tu_device* device,
   VkBufferCollectionFUCHSIA vk_collection, const VkExtent3D* extent,
   VkImageDrmFormatModifierExplicitCreateInfoEXT* modifier_info_out,
   VkSubresourceLayout* subresource_layout_out)
{
   VK_FROM_HANDLE(tu_buffer_collection, buffer_collection, vk_collection);

   magma_sysmem_connection_t sysmem_connection;
   magma_status_t status = get_sysmem_connection(&device->vk, &sysmem_connection);
   if (status != MAGMA_STATUS_OK) {
      return VK_ERROR_DEVICE_LOST;
   }

   magma_collection_info_t collection_info;
   status = magma_buffer_collection_get_collection_info(buffer_collection->buffer_collection,
                                                        &collection_info);
   if (status != MAGMA_STATUS_OK) {
      return VK_ERROR_DEVICE_LOST;
   }

   uint32_t width = extent ? extent->width : 0u;
   uint32_t height = extent ? extent->height : 0;

   return image_params_from_collection_info(collection_info, width, height, modifier_info_out,
                                                subresource_layout_out);
}

VkResult
tu_memory_params_from_buffer_collection(VkDevice vk_device,
                                        VkBufferCollectionFUCHSIA vk_collection,
                                        bool* is_cache_coherent_out)
{
   VK_FROM_HANDLE(tu_device, device, vk_device);
   VK_FROM_HANDLE(tu_buffer_collection, buffer_collection, vk_collection);

   magma_sysmem_connection_t sysmem_connection;
   magma_status_t status = get_sysmem_connection(&device->vk, &sysmem_connection);
   if (status != MAGMA_STATUS_OK) {
      return VK_ERROR_DEVICE_LOST;
   }

   magma_collection_info_t collection_info;
   status = magma_buffer_collection_get_collection_info(buffer_collection->buffer_collection,
                                                        &collection_info);
   if (status != MAGMA_STATUS_OK) {
      return VK_ERROR_DEVICE_LOST;
   }

   uint32_t coherency_domain;
   status = magma_collection_info_get_coherency_domain(collection_info, &coherency_domain);
   magma_collection_info_release(collection_info);

   if (status != MAGMA_STATUS_OK) {
      return VK_ERROR_FORMAT_NOT_SUPPORTED;
   }

   *is_cache_coherent_out = coherency_domain == MAGMA_COHERENCY_DOMAIN_CPU;
   return VK_SUCCESS;
}

VkResult
tu_get_buffer_collection_handle(struct tu_device* device,
                                VkBufferCollectionFUCHSIA vk_collection, uint32_t index,
                                uint32_t* handle_out, uint32_t* offset_out)
{
   VK_FROM_HANDLE(tu_buffer_collection, buffer_collection, vk_collection);

   magma_sysmem_connection_t sysmem_connection;
   magma_status_t status = get_sysmem_connection(&device->vk, &sysmem_connection);
   if (status != MAGMA_STATUS_OK) {
      return VK_ERROR_DEVICE_LOST;
   }

   if (magma_buffer_collection_get_buffer_handle(buffer_collection->buffer_collection, index,
                                                 handle_out, offset_out) != MAGMA_STATUS_OK) {
      return VK_ERROR_DEVICE_LOST;
   }

   return VK_SUCCESS;
}
