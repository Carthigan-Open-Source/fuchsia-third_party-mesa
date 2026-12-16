/*
 * Copyright 2025 The Fuchsia Authors. All rights reserved.
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef LVP_FUCHSIA_SIGNALLER_H
#define LVP_FUCHSIA_SIGNALLER_H

#include <zircon/types.h>

typedef struct async_loop async_loop_t;

typedef struct {
  async_loop_t* loop;
} fuchsia_signaller_t;

fuchsia_signaller_t* fuchsia_signaller_new(void);

void fuchsia_signaller_delete(fuchsia_signaller_t* signaller);

/* Async wait until `input_handle` is signaled, then signal all
 * of the `output_handles`.  Handle ownership is transferred.
 */
void fuchsia_signaller_post(
  fuchsia_signaller_t* signaller,
  zx_handle_t input_handle,
  uint32_t output_handle_count,
  zx_handle_t* output_handles);

#endif /* LVP_FUCHSIA_SIGNALLER_H */
