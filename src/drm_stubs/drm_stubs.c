/*
 * Copyright        2022  Google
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

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xf86drm.h>

#define LOG_VERBOSE(format, ...)                                               \
  do {                                                                         \
    if (false)                                                                 \
      fprintf(stderr, format "\n", ##__VA_ARGS__);                             \
    fflush(stderr);                                                            \
  } while (0)

drmVersionPtr drmGetVersion(int fd) {
  LOG_VERBOSE("STUB: drmGetVersion");
  return NULL;
}

void drmFreeVersion(drmVersionPtr version) {
  LOG_VERBOSE("STUB: drmFreeVersion");
}

int drmGetDevices2(uint32_t flags, drmDevicePtr devices[], int max_devices) {
  LOG_VERBOSE("STUB: drmGetDevices2");
  return 0;
}

void drmFreeDevices(drmDevicePtr devices[], int count) {
  LOG_VERBOSE("STUB: drmFreeDevices");
}

int drmGetDevice2(int fd, uint32_t flags, drmDevicePtr *device_out) {
  LOG_VERBOSE("STUB: drmGetDevice2");
  drmDevicePtr device = calloc(1, sizeof(*device) + sizeof(drmPlatformBusInfo));
  device->available_nodes = 1 << DRM_NODE_RENDER;
  device->bustype = DRM_BUS_PLATFORM;
  device->businfo.platform =
      (drmPlatformBusInfoPtr)((char *)device + sizeof(*device));
  *device_out = device;
  return 0;
}

void drmFreeDevice(drmDevicePtr *device) {
  LOG_VERBOSE("STUB: drmFreeDevice");
  free(*device);
}

int drmPrimeFDToHandle(int fd, int prime_fd, uint32_t *handle) {
  LOG_VERBOSE("STUB: drmPrimeFDToHandle");
  return 1;
}

int drmGetMagic(int fd, drm_magic_t *magic) {
  LOG_VERBOSE("STUB: drmGetMagic");
  return 1;
}

int drmGetDeviceFromDevId(dev_t dev_id, uint32_t flags, drmDevicePtr *device) {
  LOG_VERBOSE("STUB: drmGetDeviceFromDevId");
  return 1;
}

char *drmGetDeviceNameFromFd2(int fd) {
  LOG_VERBOSE("STUB: drmGetDeviceNameFromFd2");
  return "device name";
}

int drmGetNodeTypeFromFd(int fd) {
  LOG_VERBOSE("STUB: drmGetNodeTypeFromFd");
  return DRM_NODE_RENDER;
}

char *drmGetRenderDeviceNameFromFd(int fd) {
  LOG_VERBOSE("STUB: drmGetRenderDeviceNameFromFd");
  return strdup("render device");
}

int drmGetCap(int fd, uint64_t capability, uint64_t *value) {
  LOG_VERBOSE("STUB: drmGetCap capability %" PRIu64, capability);
  if (capability == DRM_CAP_PRIME) {
    *value = DRM_PRIME_CAP_IMPORT;
    return 0;
  }
  return 1;
}

int drmDevicesEqual(drmDevicePtr a, drmDevicePtr b) {
  LOG_VERBOSE("STUB: drmDevicesEqual");
  return 0;
}
