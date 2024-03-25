/*
 * Copyright © 2024 Google, Inc.
 * SPDX-License-Identifier: MIT
 */

#include <lib/magma/magma.h>
#include "magma-qcom-adreno-defs.h"

#include "tu_device.h"
#include "tu_knl.h"
#include "tu_util.h"
#include "util/magma/u_magma.h"
#include <util/log.h>

static constexpr char* kLogTag = "tu_knl_magma";

static VkResult
knl_device_init(struct tu_device *dev)
{
   magma_status_t status = magma_device_create_connection(u_magma_device_from_fd(dev->physical_device->local_fd), &dev->vk.magma_connection);
   if (status != MAGMA_STATUS_OK) {
      mesa_log(MESA_LOG_ERROR, kLogTag, "magma_device_create_connection failed: %d", status);
      return VK_ERROR_INITIALIZATION_FAILED;
   }

   mesa_log(MESA_LOG_INFO, kLogTag, "created magma connection");

   // Just copy the fd, device has no ownership
   dev->fd = dev->physical_device->local_fd;

   return VK_SUCCESS;
}

static void
knl_device_finish(struct tu_device *dev)
{
   // Magma connection released by vulkan runtime.
}

static int
knl_device_get_gpu_timestamp(struct tu_device *dev, uint64_t *ts)
{
   tu_stub();
   return 0;
}

static int
knl_device_get_suspend_count(struct tu_device *dev, uint64_t *suspend_count)
{
   tu_stub();
   return 0;
}

static VkResult
knl_device_check_status(struct tu_device *device)
{
   tu_stub();
   return VK_SUCCESS;
}

static int
knl_submitqueue_new(struct tu_device *dev,
                     int priority,
                     uint32_t *queue_id)
{
   // We are given `priority` as a value from [0-2] where lower is more
   // important.
   magma_priority_t magma_priority = MAGMA_PRIORITY_MEDIUM;
   switch (priority) {
      case 0:
         magma_priority = MAGMA_PRIORITY_HIGH;
         break;
      case 1:
         magma_priority = MAGMA_PRIORITY_MEDIUM;
         break;
      case 2:
         magma_priority = MAGMA_PRIORITY_LOW;
         break;
      default:
         mesa_log(MESA_LOG_ERROR, kLogTag, "Unknown priority seen: %d", priority);
   }

   magma_status_t status = magma_connection_create_context2(
      dev->vk.magma_connection, magma_priority, queue_id);
   if (status != MAGMA_STATUS_OK) {
      mesa_log(MESA_LOG_ERROR, kLogTag, "magma_connection_create_context2 failed: %d", status);
      return -1;
   }

   return 0;
}

static void
knl_submitqueue_close(struct tu_device *dev, uint32_t queue_id)
{
   magma_connection_release_context(dev->vk.magma_connection, queue_id);
}

static VkResult
knl_bo_init(struct tu_device *dev,
            struct vk_object_base *base,
             struct tu_bo **out_bo,
             uint64_t size,
             uint64_t client_iova,
             VkMemoryPropertyFlags mem_property,
             enum tu_bo_alloc_flags flags,
             const char *name)
{
    tu_stub();
    return VK_ERROR_INITIALIZATION_FAILED;
}

static VkResult
knl_bo_init_dmabuf(struct tu_device *dev,
                    struct tu_bo **out_bo,
                    uint64_t size,
                    int fd)
{
    tu_stub();
    return VK_SUCCESS;
}

static int
knl_bo_export_dmabuf(struct tu_device *dev, struct tu_bo *bo)
{
   tu_stub();

   return -0;
}

static VkResult
knl_bo_map(struct tu_device *dev, struct tu_bo *bo, void *placed_addr)
{
    tu_stub();
    return VK_SUCCESS;
}

static void
knl_bo_allow_dump(struct tu_device *dev, struct tu_bo *bo)
{
    tu_stub();
}

static void
knl_bo_finish(struct tu_device *dev, struct tu_bo *bo)
{
    tu_stub();
}

static VkResult
knl_queue_submit(struct tu_queue *queue, void *_submit,
                 struct vk_sync_wait *waits, uint32_t wait_count,
                 struct vk_sync_signal *signals, uint32_t signal_count,
                 struct tu_u_trace_submission_data *u_trace_submission_data)
{
    tu_stub();
    return VK_SUCCESS;
}

static const struct tu_knl magma_drm_knl_funcs = {
      .name = "magma",
      .device_init = knl_device_init,
      .device_finish = knl_device_finish,
      .device_get_gpu_timestamp = knl_device_get_gpu_timestamp,
      .device_get_suspend_count = knl_device_get_suspend_count,
      .device_check_status = knl_device_check_status,
      .submitqueue_new = knl_submitqueue_new,
      .submitqueue_close = knl_submitqueue_close,
      .bo_init = knl_bo_init,
      .bo_init_dmabuf = knl_bo_init_dmabuf,
      .bo_export_dmabuf = knl_bo_export_dmabuf,
      .bo_map = knl_bo_map,
      .bo_allow_dump = knl_bo_allow_dump,
      .bo_finish = knl_bo_finish,
      .queue_submit = knl_queue_submit,
};

VkResult
tu_knl_magma_load(struct tu_instance *instance, int fd)
{
   magma_device_t magma_device = u_magma_device_from_fd(fd);

   uint64_t chip_id = 0;
   magma_status_t status = magma_device_query(magma_device, MAGMA_QUERY_DEVICE_ID,
      /*result_buffer_out=*/nullptr, &chip_id);
   if (status != MAGMA_STATUS_OK) {
      return vk_errorf(instance, VK_ERROR_INITIALIZATION_FAILED,
                       "magma_device_query failed: %d", status);
   }

   uint64_t gmem_size = 0x00020000; // 128KB
   uint64_t gmem_base = 0;
   uint64_t va_start = 0x1000; // can't be zero
   uint64_t va_size = 0;

   status = magma_device_query(magma_device, kMagmaQcomAdrenoQueryMappableClientSize,
      /*result_buffer_out=*/nullptr, &va_size);
   if (status != MAGMA_STATUS_OK) {
      u_magma_close(fd);
      return vk_errorf(instance, VK_ERROR_INITIALIZATION_FAILED,
                       "magma_device_query failed: %d", status);
   }

   // Adjust for non-zero start
   va_size -= va_start;

   struct tu_physical_device *device = (struct tu_physical_device *)
      vk_zalloc(&instance->vk.alloc, sizeof(*device), 8,
                VK_SYSTEM_ALLOCATION_SCOPE_INSTANCE);
   if (!device) {
      u_magma_close(fd);
      return vk_error(instance, VK_ERROR_OUT_OF_HOST_MEMORY);
   }

   device->instance = instance;
   device->master_fd = -1;
   device->kgsl_dma_fd = -1;
   device->local_fd = fd;
   device->dev_id.gpu_id =
      ((chip_id >> 24) & 0xff) * 100 +
      ((chip_id >> 16) & 0xff) * 10 +
      ((chip_id >>  8) & 0xff);
   device->dev_id.chip_id = chip_id;
   device->gmem_size = debug_get_num_option("TU_GMEM", gmem_size);
   device->gmem_base = gmem_base;
   device->has_set_iova = true;
   device->va_start = va_start;
   device->va_size = va_size;
   device->submitqueue_priority_count = 3;
   device->has_cached_coherent_memory = false;
   device->heap.size = tu_get_system_heap_size(device);
   device->heap.used = 0u;
   device->heap.flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;

   // TODO: hook into magma sync objs
   //device->timeline_type = vk_sync_timeline_get_type(&vk_kgsl_sync_type);
   device->sync_types[0] = NULL;
   device->sync_types[1] = NULL;
   device->sync_types[2] = NULL;

   instance->knl = &magma_drm_knl_funcs;

   VkResult result = tu_physical_device_init(device, instance);
   if (result != VK_SUCCESS) {
      u_magma_close(fd);
      vk_free(&instance->vk.alloc, device);
      return result;
   }

   list_addtail(&device->vk.link, &instance->vk.physical_devices.list);

   return VK_SUCCESS;
}
