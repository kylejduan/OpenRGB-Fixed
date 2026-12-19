// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#ifdef _WIN32
// libusb includes winsock.h for timeval. Select Winsock 2 first so
// translation units using the SDK client can include net_port.h later.
#include <winsock2.h>
#include <libusb.h>
#include <algorithm>
#include <cstdint>
#include <iterator>
#include <memory>
#include <utility>
#include <vector>

// A single list of USB IDs for the otherwise independent Windows libusb
// detectors. Read it only if one is enabled. Never cache handles or use a
// negative result across passes, USB backends or failed descriptor reads.
class USBDetection
{
public:
    USBDetection() : previous(current) { current = this; }
    ~USBDetection() { current = previous; }
    USBDetection(const USBDetection&) = delete;
    USBDetection& operator=(const USBDetection&) = delete;

    bool Attempted() const { return attempted; }
    bool Complete() const { return complete; }
    size_t Count() const { return ids.size(); }

    static bool MayHave(uint16_t vendor, uint16_t product)
    {
        if(!current)
        {
            return true;
        }
        if(!current->attempted)
        {
            current->attempted = true;
            current->complete = current->Read();
        }
        return !current->complete || std::find(current->ids.begin(), current->ids.end(),
                                                std::make_pair(vendor, product)) != current->ids.end();
    }

private:
    bool Read()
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

    inline static thread_local USBDetection* current = nullptr;
    USBDetection* previous;
    std::vector<std::pair<uint16_t, uint16_t>> ids;
    bool attempted = false;
    bool complete = false;
};
#endif
