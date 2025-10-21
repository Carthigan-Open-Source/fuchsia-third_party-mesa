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

#include "lp_fuchsia_memory.h"
#include "lp_texture.h"

#include <zircon/process.h>
#include <zircon/syscalls.h>

#include <assert.h>
#include <stdio.h>

bool lp_fuchsia_map_vmo(zx_handle_t vmo, size_t len, zx_vaddr_t* ptr)
{
   zx_status_t status = zx_vmar_map(zx_vmar_root_self(), ZX_VM_PERM_READ | ZX_VM_PERM_WRITE,
                                    /*vmar_offset=*/ 0, vmo, /*vmo_offset=*/0, len, ptr);

   switch (status) {
      case ZX_OK:
         return true;
      case ZX_ERR_BAD_HANDLE:
         return false;
      case ZX_ERR_NO_RESOURCES:
      case ZX_ERR_BUFFER_TOO_SMALL:
      case ZX_ERR_NO_MEMORY:
      default:
         zx_handle_close(vmo);
         return false;
   }
}

bool lp_fuchsia_get_vmo_size(zx_handle_t vmo, uint64_t* size_out)
{
   zx_status_t status = zx_vmo_get_size(vmo, size_out);
   if (status != ZX_OK) {
      zx_handle_close(vmo);
      fprintf(stderr,
               "lvp_fuchsia_get_vmo_size(): zx_vmo_get_size failed with status: %d\n", status);
      return false;
   }
   return true;
}

bool lp_fuchsia_import_vmo(
    zx_handle_t vmo,
    uint64_t allocation_size,
    struct llvmpipe_memory_allocation *alloc_out)
{
   uint64_t vmo_size = 0;
   if (!lp_fuchsia_get_vmo_size(vmo, &vmo_size))
      return false;

   assert(vmo_size >= allocation_size);

   zx_vaddr_t vmo_ptr = 0;
   if (!lp_fuchsia_map_vmo(vmo, allocation_size, &vmo_ptr))
      return false;

   alloc_out->fd = -1;
   alloc_out->offset = 0;
   alloc_out->cpu_addr = (void*)vmo_ptr;
   alloc_out->size = allocation_size;
   alloc_out->type = LLVMPIPE_MEMORY_FD_TYPE_ZIRCON_HANDLE;
   alloc_out->mem_fd = -1;
   alloc_out->vmo_handle = vmo;

   return true;
}

void lp_fuchsia_release(struct llvmpipe_memory_allocation *alloc)
{
   zx_status_t status = zx_vmar_unmap(
      zx_vmar_root_self(), (zx_vaddr_t)alloc->cpu_addr, alloc->size);
   if (status != ZX_OK) {
      fprintf(stderr, "lp_fuchsia_release: zx_vmar_unmap() failed with status: %d\n", status);
   }

   status = zx_handle_close(alloc->vmo_handle);
   if (status != ZX_OK) {
      fprintf(stderr, "lp_fuchsia_release: failed to close VMO handle with status: %d\n",
               status);
   }
}
