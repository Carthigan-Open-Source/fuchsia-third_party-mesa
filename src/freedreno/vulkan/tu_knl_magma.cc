/*
 * Copyright © 2024 Google, Inc.
 * SPDX-License-Identifier: MIT
 */

#include <lib/magma/magma.h>

#include "tu_device.h"
#include "tu_knl.h"
#include "util/magma/u_magma.h"

VkResult
tu_knl_magma_load(struct tu_instance *instance, int fd)
{
   struct tu_physical_device *device =
      (struct tu_physical_device *) vk_zalloc(
         &instance->vk.alloc, sizeof(*device), 8,
         VK_SYSTEM_ALLOCATION_SCOPE_INSTANCE);

   if (!device) {
      u_magma_close(fd);
      return vk_error(instance, VK_ERROR_OUT_OF_HOST_MEMORY);
   }

   device->magma_device = u_magma_device_from_fd(fd);

   mesa_logi("got magma_device %lu from fd %d", device->magma_device, fd);

   // TODO: init physical device and add to list in instance

   return VK_SUCCESS;
}
