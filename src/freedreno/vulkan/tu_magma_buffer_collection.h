/*
 * Copyright © 2025 Google, Inc.
 * SPDX-License-Identifier: MIT
 */

#ifndef TU_MAGMA_BUFFER_COLLECTION_H_
#define TU_MAGMA_BUFFER_COLLECTION_H_

#include "tu_device.h"
#include "vulkan/vulkan.h"

#include <stdint.h>

#ifdef VK_USE_PLATFORM_FUCHSIA

VkResult tu_image_params_from_buffer_collection(
    struct tu_device* device, VkBufferCollectionFUCHSIA vk_collection, const VkExtent3D* extent,
    VkImageDrmFormatModifierExplicitCreateInfoEXT* modifier_info_out,
    VkSubresourceLayout* subresource_layout_out);

VkResult tu_memory_params_from_buffer_collection(VkDevice device,
                                                  VkBufferCollectionFUCHSIA vk_collection,
                                                  bool* is_cache_coherent_out);

VkResult tu_get_buffer_collection_handle(struct tu_device* device,
                                          VkBufferCollectionFUCHSIA collection, uint32_t index,
                                          uint32_t* handle_out, uint32_t* offset_out);

#endif /* VK_USE_PLATFORM_FUCHSIA */

#endif /* TU_MAGMA_BUFFER_COLLECTION_H_ */
