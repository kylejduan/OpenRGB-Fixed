// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <hidapi.h>
#include <chrono>
#include <memory>
#include <system_error>
#include <thread>

using HIDDeviceList = std::unique_ptr<hid_device_info, decltype(&hid_free_enumeration)>;

// Only the Windows detection path starts a worker. HID initialization,
// detector calls and device registration stay on the detection thread.
class HIDDetection
{
public:
    void Start(bool parallel)
    {
        if(parallel)
        {
            try
            {
                worker = std::thread(&HIDDetection::Enumerate, this);
                return;
            }
            catch(const std::system_error&)
            {
                // Thread creation failed. The synchronous path still works.
            }
        }
        Enumerate();
    }

    HIDDeviceList Take()
    {
        Join();
        return std::move(devices);
    }

    long long Elapsed()
    {
        Join();
        return elapsed.count();
    }

    ~HIDDetection()
    {
        // Detection can be interrupted before it reaches the HID phase.
        Join();
    }

private:
    void Enumerate()
    {
        const auto start = std::chrono::steady_clock::now();
        devices.reset(hid_enumerate(0, 0));
        elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
    }

    std::chrono::milliseconds elapsed{};
    void Join()
    {
        if(worker.joinable())
        {
            worker.join();
        }
    }

    std::thread worker;
    HIDDeviceList devices{nullptr, hid_free_enumeration};
};

// A detector may look up sibling interfaces while walking the normal HID
// list. Never publish the list to another thread or retain it between scans.
class ScopedHIDList
{
public:
    explicit ScopedHIDList(const hid_device_info* head) : previous(current) { current = head; }
    ~ScopedHIDList() { current = previous; }
    ScopedHIDList(const ScopedHIDList&) = delete;
    ScopedHIDList& operator=(const ScopedHIDList&) = delete;

    static const hid_device_info* OnlySibling(const hid_device_info* info)
    {
        bool seen = false;
        const hid_device_info* sibling = nullptr;
        for(const auto* device = current; device; device = device->next)
        {
            if(device == info)
            {
                seen = true;
            }
            else if(device->vendor_id == info->vendor_id && device->product_id == info->product_id &&
                    device->interface_number == info->interface_number)
            {
                if(sibling)
                {
                    return nullptr;
                }
                sibling = device;
            }
        }
        return seen ? sibling : nullptr;
    }

private:
    inline static thread_local const hid_device_info* current = nullptr;
    const hid_device_info* previous;
};
