/* SPDX-License-Identifier: MIT
 * Temporary, opt-in KWin virtual-backend compatibility shim.
 * KWin 6.7.6 returns the first usable DRM device, even when VGEM follows a
 * PCI device. Keep VGEM first without changing permissions or DRM devices.
 * Load only in the headless KWin units, never through /etc/ld.so.preload.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <string.h>
#include <xf86drm.h>

static int is_vgem(const drmDevice *device)
{
    if (!(device->available_nodes & (1 << DRM_NODE_PRIMARY))) {
        return 0;
    }
    if (device->bustype == DRM_BUS_PLATFORM) {
        return strcmp(device->businfo.platform->fullname, "vgem") == 0;
    }
#ifdef DRM_BUS_FAUX
    if (device->bustype == DRM_BUS_FAUX) {
        return strcmp(device->businfo.faux->name, "vgem") == 0;
    }
#endif
    return 0;
}

int drmGetDevices2(uint32_t flags, drmDevicePtr devices[], int max_devices)
{
    typedef int (*get_devices_fn)(uint32_t, drmDevicePtr[], int);
    get_devices_fn original = (get_devices_fn)dlsym(RTLD_NEXT, "drmGetDevices2");
    if (!original) {
        errno = ENOSYS;
        return -ENOSYS;
    }
    int result = original(flags, devices, max_devices);
    if (!devices || result <= 1 || max_devices <= 1) {
        return result;
    }
    int count = result < max_devices ? result : max_devices;
    for (int i = 0; i < count; ++i) {
        if (is_vgem(devices[i])) {
            drmDevicePtr first = devices[i];
            memmove(devices + 1, devices, (size_t)i * sizeof(*devices));
            devices[0] = first;
            break;
        }
    }
    return result;
}
