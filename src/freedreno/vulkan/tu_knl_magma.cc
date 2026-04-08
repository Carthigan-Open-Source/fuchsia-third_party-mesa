/*
 * Copyright © 2024 Google, Inc.
 * SPDX-License-Identifier: MIT
 */

#include "magma-qcom-adreno-defs.h"
#include <lib/magma/magma.h>
#include <util/magma/u_magma_map.h>
#include <util/magma/u_magma_mmap.h>

#include "util/log.h"
#include "util/magma/u_magma.h"
#include "util/u_sync_provider_magma.h"
#include "vk_magma_syncobj.h"

#include "tu_cmd_buffer.h"
#include "tu_device.h"
#include "tu_dynamic_rendering.h"
#include "tu_knl.h"
#include "tu_queue.h"
#include "tu_util.h"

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

struct tu_magma_queue_submit {
   struct util_dynarray commands;
   struct util_dynarray command_entries;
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

// Notifications currently unused.
static void notification_callback(void* context) {}

static VkResult
knl_device_init(struct tu_device *dev)
{
   magma_connection_t connection;
   magma_status_t status = magma_device_create_connection(
      u_magma_device_from_fd(dev->physical_device->local_fd), &connection);
   if (status != MAGMA_STATUS_OK) {
      mesa_log(MESA_LOG_ERROR, kLogTag, "magma_device_create_connection failed: %d", status);
      return VK_ERROR_INITIALIZATION_FAILED;
   }

   magma_handle_t notification_channel =
      magma_connection_get_notification_channel_handle(connection);

   dev->vk.sync = util_sync_provider_magma(connection, notification_channel,
                                           notification_callback);

   u_magma_map_init(&dev->magma_buffer_map);

   mesa_logd("created magma connection");

   // Just copy the fd, device has no ownership
   dev->fd = dev->physical_device->local_fd;

   return VK_SUCCESS;
}

static void
knl_device_finish(struct tu_device *dev)
{
   // dev->sync is finalized by vk_device
   u_magma_map_release(&dev->magma_buffer_map);
}

static int
knl_device_get_gpu_timestamp(struct tu_device *dev, uint64_t *ts)
{
   mesa_logd("stub %s", __func__);
   return 0;
}

static int
knl_device_get_suspend_count(struct tu_device *dev, uint64_t *suspend_count)
{
   mesa_logd("stub %s", __func__);
   return 0;
}

static VkResult
knl_device_check_status(struct tu_device *device)
{
   mesa_logd("stub %s", __func__);
   return VK_SUCCESS;
}

static int
knl_submitqueue_new(struct tu_device *dev, struct tu_queue *queue)
{
   // We are given `priority` as a value from [0-2] where lower is more
   // important.
   magma_priority_t magma_priority = MAGMA_PRIORITY_MEDIUM;
   switch (queue->priority) {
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
      mesa_log(MESA_LOG_ERROR, kLogTag, "Unknown priority seen: %d",
               queue->priority);
   }

   uint32_t context_id;
   magma_status_t status = magma_connection_create_context2(
      get_sync_provider_magma(dev->vk.sync)->connection, magma_priority,
      &context_id);
   if (status != MAGMA_STATUS_OK) {
      mesa_log(MESA_LOG_ERROR, kLogTag, "magma_connection_create_context2 failed: %d", status);
      return -1;
   }

   queue->msm_queue_id = context_id;

   return 0;
}

static void
knl_submitqueue_close(struct tu_device *dev, struct tu_queue *queue)
{
   magma_connection_release_context(
      get_sync_provider_magma(dev->vk.sync)->connection, queue->msm_queue_id);
}

static void
knl_bo_finish(struct tu_device *dev, struct tu_bo *bo)
{
   mesa_logd("knl_bo_finish gem_handle %u iova 0x%" PRIx64 " size 0x%" PRIx64, bo->gem_handle, bo->iova, bo->size);

   if (!p_atomic_dec_zero(&bo->refcnt))
      return;

   tu_magma_buffer* buffer = lookup_handle(&dev->magma_buffer_map, bo->gem_handle);
   assert(buffer);

   {
      scope_lock lock(&dev->bo_mutex);

      // The last element in the list is moved into the hole created by
      // removing the element at bo_list_idx.
      assert(dev->submit_bo_count > 0);

      // The list index of the bo removed becomes the list index of the last in the list.
      uint32_t bo_list_idx = bo->submit_bo_list_idx;
      mesa_logd("bo->submit_bo_list_idx %u dev->submit_bo_count %u", bo->submit_bo_list_idx, dev->submit_bo_count);

      assert(bo_list_idx < dev->submit_bo_count);
      dev->submit_bo_count--;

      dev->submit_bo_list[bo_list_idx] = dev->submit_bo_list[dev->submit_bo_count];
      dev->submit_bo_list[bo_list_idx]->submit_bo_list_idx = bo_list_idx;
   }

   // Release the vma after releasing the buffer so if another thread reuses the address,
   // the system driver will see the release first.
   magma_connection_release_buffer(
      get_sync_provider_magma(dev->vk.sync)->connection, buffer->buffer_);

   if (bo->map) {
      u_magma_munmap(bo->map, bo->size);
   }

   {
      scope_lock lock(&dev->vma_mutex);
      util_vma_heap_free(&dev->vma, bo->iova, bo->size);
   }

   {
      uint32_t gem_handle = bo->gem_handle;
      bo->gem_handle = 0;
      // This gem handle may immediately be reused by another thread, which may then start
      // initializing the struct tu_bo memory.
      u_magma_map_put(&dev->magma_buffer_map, gem_handle);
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

   magma_status_t status = magma_connection_map_buffer(
      get_sync_provider_magma(dev->vk.sync)->connection, *iova, magma_buffer,
      kOffset, size, kMapFlags);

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

      // grow the bo list if needed
      if (idx >= dev->submit_bo_list_size) {
         uint32_t new_len = idx + 64;
         auto new_ptr = reinterpret_cast<struct tu_bo**>(
            vk_realloc(&dev->vk.alloc, dev->submit_bo_list, new_len * sizeof(*dev->submit_bo_list),
               8, VK_SYSTEM_ALLOCATION_SCOPE_DEVICE));
         if (!new_ptr) {
            dev->submit_bo_count--;
            return VK_ERROR_OUT_OF_HOST_MEMORY;
         }

         dev->submit_bo_list = new_ptr;
         dev->submit_bo_list_size = new_len;
      }

      dev->submit_bo_list[idx] = bo;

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
            struct tu_sparse_vma *lazy_vma,
            const char *name)
{
   assert((flags & TU_BO_ALLOC_REPLAYABLE) == 0);
   assert(!client_iova);
   assert(!lazy_vma);

   magma_buffer_t magma_buffer = {};
   magma_buffer_id_t magma_buffer_id = {};
   uint64_t actual_size = 0;

   if (magma_status_t status = magma_connection_create_buffer(
          get_sync_provider_magma(dev->vk.sync)->connection, size,
          &actual_size, &magma_buffer, &magma_buffer_id);
       status != MAGMA_STATUS_OK) {
      mesa_log(MESA_LOG_ERROR, kLogTag, "magma_connection_create_buffer failed: %d", status);
      return VK_ERROR_OUT_OF_DEVICE_MEMORY;
   }

   if (magma_status_t status = magma_connection_perform_buffer_op(
          get_sync_provider_magma(dev->vk.sync)->connection, magma_buffer,
          MAGMA_BUFFER_RANGE_OP_COMMIT, 0, actual_size);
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
   if (!buffer) {
      magma_connection_release_buffer(
         get_sync_provider_magma(dev->vk.sync)->connection, magma_buffer);
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }

   buffer->buffer_ = magma_buffer;
   buffer->buffer_id_ = magma_buffer_id;

   uint32_t gem_handle = get_handle(&dev->magma_buffer_map, buffer);

   struct tu_bo* bo = tu_device_lookup_bo(dev, gem_handle);
   assert(bo && bo->gem_handle == 0);

   memset(bo, 0, sizeof(*bo));

   VkResult result = tu_bo_init(dev, bo, gem_handle, buffer->buffer_, size, flags, name);
   if (result != VK_SUCCESS) {
      magma_connection_release_buffer(
         get_sync_provider_magma(dev->vk.sync)->connection, magma_buffer);
      u_magma_map_put(&dev->magma_buffer_map, gem_handle);
      vk_free(&dev->instance->vk.alloc, buffer);
      return result;
   }

   *out_bo = bo;

   mesa_logd("knl_bo_init gem_handle %u iova 0x%" PRIx64 " id %" PRIu64, bo->gem_handle, bo->iova, buffer->buffer_id_);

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

   u_magma_close_handle(magma_handle);

   if (map == MAP_FAILED) {
      return vk_error(dev, VK_ERROR_MEMORY_MAP_FAILED);
   }

   bo->map = map;

   return VK_SUCCESS;
}

static VkResult
knl_bo_init_dmabuf(struct tu_device *dev,
                    struct tu_bo **out_bo,
                    uint64_t _size,
                    int fd)
{
   // File descriptor ownership is passed only on Fuchsia.
#if DETECT_OS_FUCHSIA
   magma_handle_t magma_handle = fd;
#else
   magma_handle_t magma_handle;
   {
      int new_fd = dup(fd);
      if (new_fd < 0) {
         mesa_log(MESA_LOG_ERROR, kLogTag, "dup(%d) failed: %d", fd, new_fd);
         return VK_ERROR_INVALID_EXTERNAL_HANDLE;
      }
      magma_handle = new_fd;
   }
#endif

   magma_buffer_t magma_buffer = 0;
   magma_buffer_id_t magma_buffer_id = 0;
   uint64_t import_size;

   magma_status_t status = magma_connection_import_buffer(
      get_sync_provider_magma(dev->vk.sync)->connection, magma_handle,
      &import_size, &magma_buffer, &magma_buffer_id);
   if (status != MAGMA_STATUS_OK) {
      mesa_log(MESA_LOG_ERROR, kLogTag, "magma_connection_import_buffer failed: %d", status);
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;
   }

   auto buffer = (tu_magma_buffer *)vk_alloc(&dev->instance->vk.alloc,
      sizeof(tu_magma_buffer), 8, VK_SYSTEM_ALLOCATION_SCOPE_DEVICE);
   if (!buffer) {
      magma_connection_release_buffer(
         get_sync_provider_magma(dev->vk.sync)->connection, magma_buffer);
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }

   buffer->buffer_ = magma_buffer;
   buffer->buffer_id_ = magma_buffer_id;

   uint32_t gem_handle = get_handle(&dev->magma_buffer_map, buffer);

   struct tu_bo* bo = tu_device_lookup_bo(dev, gem_handle);
   assert(bo && bo->gem_handle == 0);

   memset(bo, 0, sizeof(*bo));

   VkResult result = tu_bo_init(dev, bo, gem_handle, buffer->buffer_, import_size,
      TU_BO_ALLOC_DMABUF, "import");
   if (result != VK_SUCCESS) {
      magma_connection_release_buffer(
         get_sync_provider_magma(dev->vk.sync)->connection, magma_buffer);
      u_magma_map_put(&dev->magma_buffer_map, gem_handle);
      vk_free(&dev->instance->vk.alloc, buffer);
      return result;
   }

   *out_bo = bo;

   return VK_SUCCESS;
}

static int
knl_bo_export_dmabuf(struct tu_device *dev, struct tu_bo *bo)
{
#if DETECT_OS_FUCHSIA
   const magma_handle_t kInvalidHandle = ZX_HANDLE_INVALID;
#else
   const int kInvalidHandle = -1;
#endif

   tu_magma_buffer* buffer = lookup_handle(&dev->magma_buffer_map,
      bo->gem_handle);
   if (!buffer) {
      return kInvalidHandle;
   }

   magma_handle_t magma_handle = 0;
   magma_status_t status = magma_buffer_export(buffer->buffer_, &magma_handle);
   if (status != MAGMA_STATUS_OK) {
      return kInvalidHandle;
   }

   return magma_handle;
}

static void
knl_bo_allow_dump(struct tu_device *dev, struct tu_bo *bo)
{
    mesa_logd("stub %s", __func__);
}

void *
knl_submit_create(struct tu_device *device)
{
   return vk_zalloc(&device->vk.alloc, sizeof(struct tu_magma_queue_submit), 8,
                    VK_SYSTEM_ALLOCATION_SCOPE_DEVICE);
}

void
knl_submit_finish(struct tu_device *device,
                  void *submit_ptr)
{
   auto submit = reinterpret_cast<tu_magma_queue_submit*>(submit_ptr);

   util_dynarray_fini(&submit->commands);
   util_dynarray_fini(&submit->command_entries);
   vk_free(&device->vk.alloc, submit);
}

void
knl_submit_add_entries(struct tu_device *device, void *submit_ptr,
                       struct tu_cs_entry *entries, unsigned num_entries)
{
   auto submit = reinterpret_cast<tu_magma_queue_submit*>(submit_ptr);

   auto command_buffers = reinterpret_cast<magma_exec_command_buffer_t*>(
      util_dynarray_grow(&submit->commands, magma_exec_command_buffer_t, num_entries));

   auto command_entries = reinterpret_cast<tu_cs_entry*>(
      util_dynarray_grow(&submit->command_entries, tu_cs_entry, num_entries));

   for (unsigned i = 0; i < num_entries; i++) {
      mesa_logd("entry %u offset %u size %u", i, entries[i].offset, entries[i].size);
      command_entries[i] = entries[i];
      command_buffers[i].start_offset = 0;
      // resource_index will be set on submit.
   }
}

static VkResult
knl_queue_submit(struct tu_queue *queue, void *submit_ptr,
                 struct vk_sync_wait *waits, uint32_t wait_count,
                 struct vk_sync_signal *signals, uint32_t signal_count,
                 struct tu_u_trace_submission_data *u_trace_submission_data)
{
   auto submit = reinterpret_cast<tu_magma_queue_submit*>(submit_ptr);

   uint32_t command_buffer_count =
      util_dynarray_num_elements(&submit->commands, magma_exec_command_buffer_t);

   mesa_logd("command_buffer_count %u wait_count %u signal_count %u", command_buffer_count, wait_count, signal_count);

   {
      // All known buffers are provided as resources.
      // Process resources while locking out other threads from creating/releasing buffers.
      scope_lock lock(&queue->device->bo_mutex);

      assert(queue->device->implicit_sync_bo_count == 0);

      uint32_t magma_resource_count = command_buffer_count + queue->device->submit_bo_count;

      void* tmp_alloc = vk_zalloc(&queue->device->vk.alloc,
         magma_resource_count * sizeof(magma_exec_resource_t) +
         (wait_count + signal_count) * sizeof(uint64_t),
         8, VK_SYSTEM_ALLOCATION_SCOPE_DEVICE);
      if (!tmp_alloc) {
         return VK_ERROR_OUT_OF_HOST_MEMORY;
      }

      auto magma_resources = static_cast<magma_exec_resource_t*>(tmp_alloc);
      auto semaphore_ids = reinterpret_cast<uint64_t*>(magma_resources + magma_resource_count);

      for (uint32_t i = 0; i < queue->device->submit_bo_count; i++) {
         tu_magma_buffer* buffer = lookup_handle(&queue->device->magma_buffer_map,
            queue->device->submit_bo_list[i]->gem_handle);
         assert(buffer);

         magma_resources[i] = {
            .buffer_id = buffer->buffer_id_,
            .offset = 0,
            .length = queue->device->submit_bo_list[i]->size,
         };
      }

      auto command_buffers = util_dynarray_element(&submit->commands, magma_exec_command_buffer_t, 0);

      // Add a resource and update the resource index for each command buffer.
      util_dynarray_foreach (&submit->commands, magma_exec_command_buffer_t, command_buffer) {
         unsigned i = command_buffer - command_buffers;

         tu_cs_entry* entry = util_dynarray_element(&submit->command_entries, tu_cs_entry, i);

         tu_magma_buffer* buffer = lookup_handle(&queue->device->magma_buffer_map,
            entry->bo->gem_handle);
         assert(buffer);

         command_buffer->resource_index = queue->device->submit_bo_count + i;

         magma_resources[command_buffer->resource_index] = {
            .buffer_id = buffer->buffer_id_,
            .offset = entry->offset,
            .length = entry->size,
         };

         mesa_logd("command buffer %u resource_index %u offset %u size %u", i, command_buffer->resource_index, entry->offset, entry->size);
      }

      uint32_t semaphore_index = 0;
      for (uint32_t i = 0; i < wait_count; i++) {
         vk_magma_syncobj* syncobj = vk_sync_as_magma_syncobj(waits[i].sync);
         semaphore_ids[semaphore_index] = syncobj->id;
         semaphore_index++;
      }
      for (uint32_t i = 0; i < signal_count; i++) {
         vk_magma_syncobj* syncobj = vk_sync_as_magma_syncobj(signals[i].sync);
         semaphore_ids[semaphore_index] = syncobj->id;
         semaphore_index++;
      }

      magma_command_descriptor_t command_desc = {
         .resource_count = magma_resource_count,
         .command_buffer_count = command_buffer_count,
         .wait_semaphore_count = wait_count,
         .signal_semaphore_count = signal_count,
         .resources = magma_resources,
         .command_buffers = command_buffers,
         .semaphore_ids = semaphore_ids,
         .flags = 0,
      };

      magma_status_t status = magma_connection_execute_command(
         get_sync_provider_magma(queue->device->vk.sync)->connection,
         queue->msm_queue_id, &command_desc);

      if (status != MAGMA_STATUS_OK) {
         mesa_log(MESA_LOG_ERROR, kLogTag, "magma_connection_execute_command failed: %d", status);
      }

      vk_free(&queue->device->vk.alloc, tmp_alloc);
   }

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
      .submit_create = knl_submit_create,
      .submit_finish = knl_submit_finish,
      .submit_add_entries = knl_submit_add_entries,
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
   device->has_preemption = false;
   device->va_start = va_start;
   device->va_size = va_size;
   device->submitqueue_priority_count = 3;
   device->has_cached_coherent_memory = false;
   device->heap.size = tu_get_system_heap_size(device);
   device->heap.used = 0u;
   device->heap.flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
   device->uche_trap_base = 0; /* TODO(b/477619052)*/
   device->syncobj_type = vk_magma_syncobj_get_type();
   device->timeline_type = vk_sync_timeline_type {};

   device->sync_types[0] = &device->syncobj_type;
   device->sync_types[1] = nullptr;
   device->sync_types[2] = nullptr;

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
