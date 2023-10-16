/*
 * Copyright © 2024 Google, LLC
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

#include <lib/magma/magma.h>

/* fuchsia_init() calls this, which is unavailable on Lavapipe, which uses Magma sysmem utils,
   but nothing else (in particular, no Magma IPC to communicate with a Magma System Driver). */
magma_status_t magma_initialize_logging(magma_handle_t channel) {
    return MAGMA_STATUS_UNIMPLEMENTED;
}

/* fuchsia_init() calls this, which is unavailable on Lavapipe, which uses Magma sysmem utils,
   but nothing else (in particular, no Magma IPC to communicate with a Magma System Driver). */
magma_status_t magma_initialize_tracing(magma_handle_t channel) {
    return MAGMA_STATUS_UNIMPLEMENTED;
}
