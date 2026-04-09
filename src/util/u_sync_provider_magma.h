/*
 * Copyright © 2026 Google, Inc.
 * SPDX-License-Identifier: MIT
 */

#ifndef U_SYNC_PROVIDER_MAGMA_H
#define U_SYNC_PROVIDER_MAGMA_H

#include "u_sync_provider.h"
#include "macros.h"

#include <lib/magma/magma_common_defs.h>

#ifdef __cplusplus
extern "C" {
#endif

struct util_sync_provider_magma {
   struct util_sync_provider base;

   int reference_count;

   magma_connection_t connection;

   magma_handle_t notification_channel;
   /* A callback to service the notification channel while waiting for syncobjs. */
   void (*notification_callback)(void* context);

   magma_sysmem_connection_t sysmem_connection;
};

struct util_sync_provider * util_sync_provider_magma(
  magma_connection_t connection,
  magma_handle_t notification_channel,
  void (*notification_callback)(void* context)
);

static inline struct util_sync_provider_magma*
get_sync_provider_magma(struct util_sync_provider* provider) {
   return container_of(provider, struct util_sync_provider_magma, base);
}

#ifdef __cplusplus
}
#endif

#endif /* U_SYNC_PROVIDER_MAGMA_H */
