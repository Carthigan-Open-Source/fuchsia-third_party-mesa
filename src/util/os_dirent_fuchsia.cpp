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
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

#include "list.h"
#include "os_dirent.h"
#include <fidl/fuchsia.io/cpp/wire.h>
#include <lib/zx/channel.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>

#include "util/fuchsia.h"
#include "util/log.h"

// Offsets must match struct os_dirent, static_asserts below.
struct os_dirent_impl {
   ino_t d_ino;
   char d_name[NAME_MAX + 1];
};

static_assert(offsetof(struct os_dirent_impl, d_ino) == offsetof(struct os_dirent, d_ino),
              "d_ino offset mismatch");
static_assert(offsetof(struct os_dirent_impl, d_name) == offsetof(struct os_dirent, d_name),
              "d_ino offset mismatch");

constexpr size_t
min(size_t a, size_t b)
{
   return a < b ? a : b;
}

struct os_dir {
 public:
   ~os_dir()
   {
      free(entries_);
   }

   bool Init(zx::channel dir_channel)
   {
      auto client =
         fidl::WireSyncClient(fidl::ClientEnd<fuchsia_io::Directory>(std::move(dir_channel)));

      // Defined in directory.fidl
      struct dirent {
         // Describes the inode of the entry.
         uint64_t ino;
         // Describes the length of the dirent name in bytes.
         uint8_t size;
         // Describes the type of the entry. Aligned with the
         // POSIX d_type values. Use `DirentType` constants.
         uint8_t type;
         // Unterminated name of entry.
         char name[0];
      } __PACKED;

      while (true) {
         // Continue reading a series of dir entries.
         auto result = client->ReadDirents(fuchsia_io::wire::kMaxBuf);
         if (!result.ok()) {
            mesa_loge("Couldn't read from dir, error %d", result.status());
            return false;
         }

         auto &response = result.value();
         if (zx_status_t status = response.s; status != ZX_OK) {
            mesa_loge("Error response reading from dir, error %d", status);
            return false;
         }

         fidl::VectorView dirents = response.dirents;
         if (dirents.count() == 0) {
            // No more entries.
            return true;
         }

         // Iterate through the series of entries.
         for (size_t offset = 0;;) {
            assert(offset <= ZX_CHANNEL_MAX_MSG_BYTES);
            assert(dirents.count() <= ZX_CHANNEL_MAX_MSG_BYTES);
            // offset and dirents.count() can be at most
            // ZX_CHANNEL_MAX_MSG_BYTES, so we don't have to worry about
            // overflow.
            if (offset + sizeof(struct dirent) > dirents.count()) {
               break;
            }

            auto entry = reinterpret_cast<const struct dirent *>(&dirents.data()[offset]);

            size_t entry_size = sizeof(struct dirent) + entry->size;
            assert(offset + entry_size <= dirents.count());
            offset += entry_size;

            size_t last_index = entry_count_;
            entry_count_ += 1;
            entries_ = reinterpret_cast<struct os_dirent_impl *>(
               realloc(entries_, entry_count_ * sizeof(struct os_dirent_impl)));

            size_t chars_to_copy = min(entry->size, sizeof(entries_[last_index].d_name) - 1);
            memcpy(&entries_[last_index].d_name, entry->name, chars_to_copy);
            entries_[last_index].d_name[chars_to_copy] = 0;
            entries_[last_index].d_ino = entry->ino;
         }
      }

      return true;
   }

   struct os_dirent_impl *Next()
   {
      if (current_entry_ < entry_count_) {
         struct os_dirent_impl *impl = &entries_[current_entry_];
         current_entry_ += 1;
         return impl;
      }

      return nullptr;
   }

 private:
   struct os_dirent_impl *entries_ = nullptr;
   size_t entry_count_ = 0;
   size_t current_entry_ = 0;
};

os_dir_t *
os_opendir(const char *path)
{
   zx::channel dir_channel;

   if (!fuchsia_open(path, dir_channel.reset_and_get_address())) {
      mesa_loge("fuchsia_open(%s) failed", path);
      return nullptr;
   }

   auto dir = new os_dir();

   if (!dir->Init(std::move(dir_channel))) {
      delete dir;
      return nullptr;
   }

   return dir;
}

int
os_closedir(os_dir_t *dir)
{
   delete dir;
   return 0;
}

struct os_dirent *
os_readdir(os_dir_t *dir)
{
   return reinterpret_cast<os_dirent *>(dir->Next());
}
