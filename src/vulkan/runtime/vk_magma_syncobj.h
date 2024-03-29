/*
 * Copyright © 2024 Google, Inc.
 * SPDX-License-Identifier: MIT
 */

#ifndef VK_MAGMA_SYNCOBJ_H
#define VK_MAGMA_SYNCOBJ_H

#include "vk_sync.h"

#include <lib/magma/magma.h>

#include "util/macros.h"

#ifdef __cplusplus
extern "C" {
#endif

struct vk_magma_syncobj {
   struct vk_sync base;
   magma_semaphore_t semaphore;
   magma_semaphore_id_t id;
};

void vk_magma_syncobj_finish(struct vk_device *device,
                             struct vk_sync *sync);

static inline bool
vk_sync_type_is_magma_syncobj(const struct vk_sync_type *type)
{
   return type->finish == vk_magma_syncobj_finish;
}

static inline struct vk_magma_syncobj *
vk_sync_as_magma_syncobj(struct vk_sync *sync)
{
   if (!vk_sync_type_is_magma_syncobj(sync->type))
      return NULL;

   return container_of(sync, struct vk_magma_syncobj, base);
}

struct vk_sync_type vk_magma_syncobj_get_type(void);

#ifdef __cplusplus
}
#endif

#endif /* VK_MAGMA_SYNCOBJ_H */
