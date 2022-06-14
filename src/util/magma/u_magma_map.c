/*
 * Copyright © 2022 Google, LLC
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

#include "u_magma_map.h"
#include <stddef.h>

void u_magma_map_init(struct u_magma_map* map)
{
   size_t node_size = 8;  /* grows as necessary */
   uint32_t sentinel = 0; /* invalid handle */

   util_sparse_array_init(&map->array, sizeof(struct u_magma_map_entry), node_size);
   util_sparse_array_free_list_init(&map->free_list, &map->array, sentinel,
                                    offsetof(struct u_magma_map_entry, free_index));

   map->next_index = 1;
}

void u_magma_map_release(struct u_magma_map* map)
{
   struct u_magma_map_entry* entry;
   while ((entry = util_sparse_array_free_list_pop_elem(&map->free_list))) {
   }
   util_sparse_array_finish(&map->array);
}

struct u_magma_map_entry* u_magma_map_get(struct u_magma_map* map)
{
   struct u_magma_map_entry* entry;
   entry = util_sparse_array_free_list_pop_elem(&map->free_list);
   if (entry)
      return entry;

   uint32_t handle = atomic_fetch_add(&map->next_index, 1);

   entry = util_sparse_array_get(&map->array, handle);

   entry->handle = handle;

   return entry;
}

struct u_magma_map_entry* u_magma_map_query(struct u_magma_map* map, uint32_t handle)
{
   struct u_magma_map_entry* entry = util_sparse_array_get(&map->array, handle);
   assert(entry->handle == handle);
   return entry;
}

void u_magma_map_put(struct u_magma_map* map, uint32_t handle)
{
   util_sparse_array_free_list_push(&map->free_list, &handle, 1);
}
