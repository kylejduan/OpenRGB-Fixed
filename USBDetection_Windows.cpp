// SPDX-License-Identifier: GPL-2.0-or-later
#include "USBDetection.h"
// libusb brings in legacy Winsock declarations. Keep it out of the
// inventory header shared with the network and device controllers.
#include <libusb.h>
#include <memory>

bool USBDetection::Read()
{
    libusb_context* ctx = nullptr;
    if(libusb_init(&ctx) < 0)
    {
        return false;
    }
    std::unique_ptr<libusb_context, decltype(&libusb_exit)> context(ctx, libusb_exit);

    // Some detectors select UsbDk, others use WinUSB. Only share a
    // negative result if the alternate backend is unavailable.
    if(libusb_set_option(ctx, LIBUSB_OPTION_USE_USBDK) != LIBUSB_ERROR_NOT_FOUND)
    {
        return false;
    }

    libusb_device** list = nullptr;
    const auto count = libusb_get_device_list(ctx, &list);
    if(count < 0)
    {
        return false;
    }
    const auto release = [](libusb_device** devices) { libusb_free_device_list(devices, 1); };
    std::unique_ptr<libusb_device*, decltype(release)> devices(list, release);
    for(ssize_t i = 0; i < count; ++i)
    {
        libusb_device_descriptor descriptor{};
        if(libusb_get_device_descriptor(list[i], &descriptor) != 0)
        {
            return false;
        }
        ids.emplace_back(descriptor.idVendor, descriptor.idProduct);
    }
    return !ids.empty();
}
