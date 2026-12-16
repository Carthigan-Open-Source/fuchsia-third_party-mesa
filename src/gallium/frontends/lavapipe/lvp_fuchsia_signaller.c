/*
 * Copyright 2025 The Fuchsia Authors. All rights reserved.
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "lvp_fuchsia_signaller.h"

#include "util/log.h"

#include "zircon/system/public/zircon/errors.h"
#include <lib/async-loop/loop.h>
#include <lib/async/wait.h>
#include <zircon/status.h>
#include <zircon/syscalls.h>

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <assert.h>

typedef struct {
  async_wait_t wait;
  zx_handle_t* handles;
  size_t handle_count;
} wait_task_t;

const zx_signals_t kSignal = ZX_EVENT_SIGNALED;

// The handler function that executes when the trigger event is signaled.
static void trigger_event_handler(
  async_dispatcher_t* dispatcher,
  async_wait_t* wait,
  zx_status_t status,
  const zx_packet_signal_t* signal)
{
  wait_task_t* wait_task = (wait_task_t*)wait;
  assert(&wait_task->wait == wait);

  if (status != ZX_OK && status != ZX_ERR_CANCELED) {
    mesa_loge("Handler error: Wait failed with status: %s", zx_status_get_string(status));
  }

  for (size_t i = 0; i < wait_task->handle_count; i++) {
    if (status == ZX_OK) {
      zx_status_t status = zx_object_signal(wait_task->handles[i], 0, kSignal);
      if (status != ZX_OK) {
        mesa_loge("Failed to signal handle: %s\n", zx_status_get_string(status));
      }
    }

    status = zx_handle_close(wait_task->handles[i]);
    assert(status == ZX_OK);
  }

  status = zx_handle_close(wait->object);
  assert(status == ZX_OK);

  free(wait_task->handles);
  free(wait_task);
}

fuchsia_signaller_t* fuchsia_signaller_new(void) {
  async_loop_t* loop;
  zx_status_t status = async_loop_create(&kAsyncLoopConfigNeverAttachToThread, &loop);
  if (status != ZX_OK) {
    return NULL;
  }

  status = async_loop_start_thread(loop, "fuchsia-signaller-thread", NULL);
  assert(status == ZX_OK);

  fuchsia_signaller_t* signaller = (fuchsia_signaller_t*)malloc(sizeof(fuchsia_signaller_t));
  assert(signaller);

  signaller->loop = loop;

  return signaller;
}

void fuchsia_signaller_delete(fuchsia_signaller_t* signaller) {
  async_loop_destroy(signaller->loop);

  free(signaller);
}

void fuchsia_signaller_post(
  fuchsia_signaller_t* signaller,
  zx_handle_t input_handle,
  uint32_t output_handle_count,
  zx_handle_t* output_handles)
{
  zx_handle_t* handles = malloc(output_handle_count * sizeof(zx_handle_t));
  assert(handles);

  for (size_t i = 0; i < output_handle_count; i++) {
    handles[i] = output_handles[i];
  }

  async_wait_t wait = {
      .handler = trigger_event_handler,
      .object = input_handle,
      .trigger = kSignal,
  };

  wait_task_t* wait_task = malloc(sizeof(wait_task_t));
  assert(wait_task);

  wait_task->wait = wait;
  wait_task->handles = handles;
  wait_task->handle_count = output_handle_count;

  async_dispatcher_t* dispatcher = async_loop_get_dispatcher(signaller->loop);

  zx_status_t status = async_begin_wait(dispatcher, &wait_task->wait);
  if (status != ZX_OK) {
    mesa_loge("async_begin_wait failed: %s", zx_status_get_string(status));
    free(handles);
  }
}
