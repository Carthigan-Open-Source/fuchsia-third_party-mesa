/*
 * Copyright © 2023 Google, LLC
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

#pragma once

/* JJOSH: where should this go?  in the .c file? */
#include <zircon/syscalls.h>

#include <zircon/types.h>

#include "vulkan/vulkan_core.h"
#include "vulkan/vulkan_fuchsia.h"

#ifdef __cplusplus
extern "C" {
#endif

/* JJOSH: finish documenting

    - if it returns anything other than VK_SUCCESS, then it will close the `vmo` handle.
*/
VkResult lvp_fuchsia_map_vmo(zx_handle_t vmo, size_t len, zx_vaddr_t* ptr_out);

/*
    Return the size of the VMO.  Prefers to return the "content size", if available.  Otherwise,
    return the result of `zx_vmo_get_size()`.

    - if anything other than VK_SUCCESS is returned, the `vmo` handle will be closed.
*/
VkResult lvp_fuchsia_get_vmo_size(zx_handle_t vmo, uint64_t* size_out);

#ifdef __cplusplus
}
#endif
