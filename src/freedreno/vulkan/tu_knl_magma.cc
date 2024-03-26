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
#include <util/magma/u_magma_map.h>
#include <util/magma/u_magma_mmap.h>

static constexpr char* kLogTag = "tu_knl_magma";

struct scope_lock {
   scope_lock(mtx_t* mutex) : mutex_(mutex) { mtx_lock(mutex_); }

   ~scope_lock() {
      if (mutex_) {
         mtx_unlock(mutex_);
      }
   }

   scope_lock(const scope_lock&) = delete;
   scope_lock& operator=(const scope_lock&) = delete;
   scope_lock(scope_lock&&) = delete;
   scope_lock& operator=(scope_lock&&) = delete;

   mtx_t* mutex_ = nullptr;
};

struct tu_magma_buffer {
   magma_buffer_t buffer_ = 0;
   magma_buffer_id_t buffer_id_ = 0;
};

// Returns a 32bit handle referencing the buffer instance (thread safe).
static uint32_t
get_handle(struct u_magma_map* map, tu_magma_buffer* buffer)
{
   uint64_t object = reinterpret_cast<uintptr_t>(buffer);
   return u_magma_map_get(map, object);
}

// Returns a buffer instance corresponding to the given handle.
static tu_magma_buffer*
lookup_handle(struct u_magma_map* map, uint32_t handle) {
   uint64_t object;
   bool found = u_magma_map_query(map, handle, &object);
   auto buffer = reinterpret_cast<tu_magma_buffer*>(object);
   return found ? buffer : nullptr;
}

static VkResult
knl_device_init(struct tu_device *dev)
{
   magma_status_t status = magma_device_create_connection(u_magma_device_from_fd(dev->physical_device->local_fd), &dev->vk.magma_connection);
   if (status != MAGMA_STATUS_OK) {
      mesa_log(MESA_LOG_ERROR, kLogTag, "magma_device_create_connection failed: %d", status);
      return VK_ERROR_INITIALIZATION_FAILED;
   }

   u_magma_map_init(&dev->magma_buffer_map);

   mesa_logd("created magma connection");

   // Just copy the fd, device has no ownership
   dev->fd = dev->physical_device->local_fd;

   return VK_SUCCESS;
}

static void
knl_device_finish(struct tu_device *dev)
{
   // Magma connection released by vulkan runtime.
   u_magma_map_release(&dev->magma_buffer_map);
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

static void
knl_bo_finish(struct tu_device *dev, struct tu_bo *bo)
{
   mesa_logd("knl_bo_finish gem_handle %u", bo->gem_handle);

   if (!p_atomic_dec_zero(&bo->refcnt))
      return;

   tu_magma_buffer* buffer = lookup_handle(&dev->magma_buffer_map, bo->gem_handle);
   assert(buffer);

   {
      uint32_t gem_handle = bo->gem_handle;
      bo->gem_handle = 0;
      u_magma_map_put(&dev->magma_buffer_map, gem_handle);
   }

   // Release the vma after releasing the buffer so if another thread reuses the address,
   // the system driver will see the release first.
   magma_connection_release_buffer(dev->vk.magma_connection, buffer->buffer_);

   {
      scope_lock lock(&dev->vma_mutex);
      util_vma_heap_free(&dev->vma, bo->iova, bo->size);
   }

   vk_free(&dev->instance->vk.alloc, buffer);
}

static VkResult
allocate_userspace_iova(struct tu_device *dev,
                        magma_buffer_t magma_buffer,
                        uint64_t size,
                        enum tu_bo_alloc_flags flags,
                        uint64_t *iova)
{
   {
      scope_lock lock(&dev->vma_mutex);

      dev->vma.alloc_high = false;

      const uint64_t kAlignment = os_page_size;
      *iova = util_vma_heap_alloc(&dev->vma, size, kAlignment);

      if (!*iova) {
         return VK_ERROR_OUT_OF_DEVICE_MEMORY;
      }
   }

   const uint64_t kMapFlags = MAGMA_MAP_FLAG_READ |
      ((flags & TU_BO_ALLOC_GPU_READ_ONLY) ? 0 : MAGMA_MAP_FLAG_WRITE);
   constexpr uint64_t kOffset = 0;

   magma_status_t status = magma_connection_map_buffer(dev->vk.magma_connection, *iova,
      magma_buffer, kOffset, size, kMapFlags);

   if (status != MAGMA_STATUS_OK) {
      mesa_log(MESA_LOG_ERROR, kLogTag, "magma_connection_map_buffer failed: %d", status);
      {
         scope_lock lock(&dev->vma_mutex);
         util_vma_heap_free(&dev->vma, *iova, size);
      }

      return VK_ERROR_OUT_OF_DEVICE_MEMORY;
   }

   return VK_SUCCESS;
}

static VkResult
tu_bo_init(struct tu_device *dev,
           struct tu_bo *bo,
           uint32_t gem_handle,
           magma_buffer_t magma_buffer,
           uint64_t size,
           enum tu_bo_alloc_flags flags,
           const char *name)
{
   assert(dev->physical_device->has_set_iova);

   uint64_t iova = 0;
   VkResult result = allocate_userspace_iova(dev, magma_buffer, size, flags, &iova);
   if (result != VK_SUCCESS) {
      return result;
   }

   name = tu_debug_bos_add(dev, size, name);

   {
      scope_lock lock(&dev->bo_mutex);

      uint32_t idx = dev->submit_bo_count++;

      // TODO: add to bo_list for use as resources on command submission
      *bo = (struct tu_bo) {
         .gem_handle = gem_handle,
         .size = size,
         .iova = iova,
         .name = name,
         .refcnt = 1,
         .submit_bo_list_idx = idx,
      };
   }

   return VK_SUCCESS;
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
   assert((flags & TU_BO_ALLOC_REPLAYABLE) == 0);
   assert(!client_iova);

   magma_buffer_t magma_buffer = {};
   magma_buffer_id_t magma_buffer_id = {};
   uint64_t actual_size = 0;

   if (magma_status_t status = magma_connection_create_buffer(dev->vk.magma_connection,
      size, &actual_size, &magma_buffer, &magma_buffer_id);
      status != MAGMA_STATUS_OK) {
      mesa_log(MESA_LOG_ERROR, kLogTag, "magma_connection_create_buffer failed: %d", status);
      return VK_ERROR_OUT_OF_DEVICE_MEMORY;
   }

   if (magma_status_t status = magma_connection_perform_buffer_op(
      dev->vk.magma_connection, magma_buffer, MAGMA_BUFFER_RANGE_OP_COMMIT, 0,
      actual_size);
      status != MAGMA_STATUS_OK) {
      mesa_log(MESA_LOG_WARN, kLogTag, "magma_connection_perform_buffer_op failed: %d", status);
   }

   // Important to set the cache policy immediately after creating the buffer
   // in order to support magma-on-drm; there, the kernel ioctl to create a gem
   // object requires the cache policy, so the buffer isn't fully created until
   // after this step.
   magma_cache_policy_t cache_policy = (mem_property & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) ?
      MAGMA_CACHE_POLICY_CACHED : MAGMA_CACHE_POLICY_WRITE_COMBINING;
   magma_buffer_set_cache_policy(magma_buffer, cache_policy);

   magma_buffer_set_name(magma_buffer, name);

   auto buffer = (tu_magma_buffer *)vk_alloc(&dev->instance->vk.alloc,
      sizeof(tu_magma_buffer), 8, VK_SYSTEM_ALLOCATION_SCOPE_DEVICE);

   buffer->buffer_ = magma_buffer;
   buffer->buffer_id_ = magma_buffer_id;

   uint32_t gem_handle = get_handle(&dev->magma_buffer_map, buffer);

   struct tu_bo* bo = tu_device_lookup_bo(dev, gem_handle);
   assert(bo && bo->gem_handle == 0);

   memset(bo, 0, sizeof(*bo));

   VkResult result = tu_bo_init(dev, bo, gem_handle, buffer->buffer_, size, flags, name);
   if (result != VK_SUCCESS) {
      knl_bo_finish(dev, bo);
      return result;
   }

   *out_bo = bo;

   mesa_logd("knl_bo_init gem_handle %u id %" PRIu64, bo->gem_handle, buffer->buffer_id_);

   return result;
}

static VkResult
knl_bo_map(struct tu_device *dev, struct tu_bo *bo, void *placed_addr)
{
   assert(!placed_addr);

   if (bo->map) {
      return VK_SUCCESS;
   }

   tu_magma_buffer* buffer = lookup_handle(&dev->magma_buffer_map,
      bo->gem_handle);
   assert(buffer);

   magma_handle_t magma_handle = {};
   magma_status_t status = magma_buffer_get_handle(buffer->buffer_, &magma_handle);
   assert(status == MAGMA_STATUS_OK);

   void *map = u_magma_mmap_handle(magma_handle, /*offset=*/0, bo->size);

   close(magma_handle);

   if (map == MAP_FAILED) {
      return vk_error(dev, VK_ERROR_MEMORY_MAP_FAILED);
   }

   bo->map = map;

   return VK_SUCCESS;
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

static void
knl_bo_allow_dump(struct tu_device *dev, struct tu_bo *bo)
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
