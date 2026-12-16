/*
 * Copyright © 2019 Google, LLC
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#include "fuchsia.h"
#include "util/log.h"

#include <pthread.h>
#include <zircon/syscalls.h>

#include <lib/magma/magma.h>

static fuchsia_open_callback_t g_open_callback;
static pthread_once_t g_initialize_flag = PTHREAD_ONCE_INIT;

static bool initialize_logging(void)
{
   zx_handle_t channel;
   if (!fuchsia_open("/svc/fuchsia.logger.LogSink", &channel)) {
      // This may go nowhere
      mesa_loge("Connecting to log sink failed");
      return false;
   }
   magma_status_t status = magma_initialize_logging(channel);
   if (status != MAGMA_STATUS_OK) {
      // This may go nowhere
      mesa_loge("magma_initialize_logging failed: %d", status);
      return false;
   }
   return true;
}

static void initialize_tracing(void)
{
   zx_handle_t channel;
   if (!fuchsia_open("/svc/fuchsia.tracing.provider.Registry", &channel)) {
      mesa_loge("Connecting to trace provider failed");
      return;
   }
   magma_status_t status = magma_initialize_tracing(channel);
   if (status != MAGMA_STATUS_OK) {
      mesa_loge("magma_initialize_tracing failed: %d", status);
      return;
   }
}

static void initialize(void)
{
   initialize_logging();
   initialize_tracing();
}

void fuchsia_init(fuchsia_open_callback_t open_callback)
{
   g_open_callback = open_callback;

   // Multiple loader instances may call this multiple times.
   pthread_once(&g_initialize_flag, &initialize);
}

bool fuchsia_open(const char* name, zx_handle_t* channel_out)
{
   if (!g_open_callback) {
      mesa_loge("g_open_callback is null");
      return false;
   }

   zx_handle_t client_handle, service_handle;
   zx_status_t status = zx_channel_create(0, &client_handle, &service_handle);
   if (status != ZX_OK) {
      mesa_loge("zx_channel_create failed: %d", status);
      return false;
   }

   int result = g_open_callback(name, service_handle);
   if (result != 0) {
      mesa_loge("g_open_callback failed: %d", result);
      return false;
   }

   *channel_out = client_handle;
   return true;
}
