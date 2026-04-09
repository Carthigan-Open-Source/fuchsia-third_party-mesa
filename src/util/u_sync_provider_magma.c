/*
 * Copyright © 2026 Google, Inc.
 * SPDX-License-Identifier: MIT
 */

#include "u_sync_provider_magma.h"

#include "util/u_memory.h"
#include "util/u_atomic.h"
#include "util/macros.h"
#include "util/detect_os.h"

#include <lib/magma/magma.h>
#if DETECT_OS_FUCHSIA
#include <lib/magma/magma_sysmem.h>
#endif

#include <stdlib.h>

static int
stub_create(struct util_sync_provider *p, uint32_t flags, uint32_t *handle)
{
   return -1;
}

static int
stub_destroy(struct util_sync_provider *p, uint32_t handle)
{
   return -1;
}

static int
stub_handle_to_fd(struct util_sync_provider *p, uint32_t handle, int *out_obj_fd)
{
   return -1;
}

static int
stub_fd_to_handle(struct util_sync_provider *p, int obj_fd, uint32_t *handle)
{
   return -1;
}

static int
stub_import_sync_file(struct util_sync_provider *p, uint32_t handle, int sync_file_fd)
{
   return -1;
}

static int
stub_export_sync_file(struct util_sync_provider *p, uint32_t handle, int *out_sync_file_fd)
{
   return -1;
}

static int
stub_wait(struct util_sync_provider *p, uint32_t *handles, unsigned num_handles,
          int64_t timeout_nsec, unsigned flags, uint32_t *first_signaled)
{
   return -1;
}

static int
stub_reset(struct util_sync_provider *p, const uint32_t *handles, uint32_t handle_count)
{
   return -1;
}

static int
stub_signal(struct util_sync_provider *p, const uint32_t *handles, uint32_t handle_count)
{
   return -1;
}

static int
stub_query(struct util_sync_provider *p, uint32_t *handles, uint64_t *points,
            uint32_t handle_count, uint32_t flags)
{
   return -1;
}

static int
stub_transfer(struct util_sync_provider *p, uint32_t dst_handle, uint64_t dst_point,
              uint32_t src_handle, uint64_t src_point, uint32_t flags)
{
   return -1;
}

static struct util_sync_provider *
magma_sync_provider_clone(struct util_sync_provider *p)
{
   struct util_sync_provider_magma *provider = get_sync_provider_magma(p);
   p_atomic_inc(&provider->reference_count);
   return p;
}

static void
magma_sync_provider_finalize(struct util_sync_provider *p)
{
   struct util_sync_provider_magma *provider = get_sync_provider_magma(p);

   if (!p_atomic_dec_zero(&provider->reference_count))
      return;

   if (provider->connection) {
      magma_connection_release(provider->connection);
   }

#if DETECT_OS_FUCHSIA
   if (provider->sysmem_connection) {
      magma_sysmem_connection_release(provider->sysmem_connection);
   }
#endif /* DETECT_OS_FUCHSIA */

   free(p);
}

struct util_sync_provider * util_sync_provider_magma(
   magma_connection_t connection,
   magma_handle_t notification_channel,
   void (*notification_callback)(void* context))
{
   struct util_sync_provider_magma *provider = CALLOC_STRUCT(util_sync_provider_magma);

   provider->connection = connection;
   provider->notification_channel = notification_channel;
   provider->notification_callback = notification_callback;
   provider->sysmem_connection = 0;
   provider->reference_count = 1;

   // We don't use the base sync provider for much, because magma syncobjs require 64-bits.
   provider->base = (struct util_sync_provider) {
      .create = stub_create,
      .destroy = stub_destroy,
      .handle_to_fd = stub_handle_to_fd,
      .fd_to_handle = stub_fd_to_handle,
      .import_sync_file = stub_import_sync_file,
      .export_sync_file = stub_export_sync_file,
      .wait = stub_wait,
      .reset = stub_reset,
      .signal = stub_signal,
      .query = stub_query,
      .transfer = stub_transfer,
      .finalize = magma_sync_provider_finalize,
      .clone = magma_sync_provider_clone,
   };

   return &provider->base;
}
