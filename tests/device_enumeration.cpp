// SPDX-License-Identifier: GPL-2.0-or-later
#include "HIDDetection.h"
#include "USBDetection.h"
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <libusb.h>
#endif
#include <atomic>
#include <cassert>

static int freed = 0;
static std::thread::id enumerator;
static hid_device_info first{}, other{}, last{};

extern "C" hid_device_info* HID_API_CALL hid_enumerate(unsigned short vid, unsigned short pid)
{
    assert(!vid && !pid);
    enumerator = std::this_thread::get_id();
    return &first;
}

extern "C" void HID_API_CALL hid_free_enumeration(hid_device_info* list)
{
    assert(list == &first);
    ++freed;
}

#ifdef _WIN32
static int scans = 0, releases = 0, exits = 0;
static bool alternate = false, bad_descriptor = false;
struct libusb_context {};
struct libusb_device {};
static libusb_context context;
static libusb_device device;
static libusb_device* list[] = {&device, nullptr};

extern "C" int LIBUSB_CALL libusb_init(libusb_context** ctx) { *ctx = &context; return 0; }
extern "C" void LIBUSB_CALL libusb_exit(libusb_context*) { ++exits; }
extern "C" int LIBUSB_CALLV libusb_set_option(libusb_context*, libusb_option option, ...)
{
    assert(option == LIBUSB_OPTION_USE_USBDK);
    return alternate ? 0 : LIBUSB_ERROR_NOT_FOUND;
}
extern "C" ssize_t LIBUSB_CALL libusb_get_device_list(libusb_context*, libusb_device*** result)
{
    *result = list;
    ++scans;
    return 1;
}
extern "C" void LIBUSB_CALL libusb_free_device_list(libusb_device** devices, int unref)
{
    assert(devices == list && unref == 1);
    ++releases;
}
extern "C" int LIBUSB_CALL libusb_get_device_descriptor(libusb_device*, libusb_device_descriptor* descriptor)
{
    descriptor->idVendor = 3;
    descriptor->idProduct = 5;
    return bad_descriptor ? -1 : 0;
}

static void test_usb()
{
    assert(USBDetection::MayHave(1, 2));
    { USBDetection disabled; }
    assert(exits == 0);
    {
        USBDetection pass;
        assert(USBDetection::MayHave(3, 5));
        assert(!USBDetection::MayHave(3, 4));
        assert(!USBDetection::MayHave(2, 5));
        assert(scans == 1 && releases == 1 && exits == 1);
    }
    bad_descriptor = true;
    { USBDetection pass; assert(USBDetection::MayHave(1, 2)); }
    assert(scans == 2 && releases == 2 && exits == 2);
    alternate = true;
    { USBDetection pass; assert(USBDetection::MayHave(1, 2)); }
    assert(scans == 2 && exits == 3);
}
#endif

int main()
{
    first.next = &other;
    other.next = &last;
    other.product_id = 1;
    { HIDDetection safe; }
    assert(!freed);
    {
        HIDDetection scan;
        scan.Start(true);
        HIDDeviceList devices = scan.Take();
        assert(enumerator != std::this_thread::get_id());
        ScopedHIDList scope(devices.get());
        assert(ScopedHIDList::OnlySibling(&last) == &first);
        assert(!ScopedHIDList::OnlySibling(&other));
        std::thread reader([] { assert(!ScopedHIDList::OnlySibling(&first)); });
        reader.join();
        other.product_id = 0;
        assert(!ScopedHIDList::OnlySibling(&last));
        other.interface_number = 1;
        assert(ScopedHIDList::OnlySibling(&first) == &last);
    }
    assert(freed == 1 && !ScopedHIDList::OnlySibling(&last));
    try
    {
        HIDDetection scan;
        scan.Start(true);
        throw 1;
    }
    catch(int) {}
    assert(freed == 2);
    { HIDDetection scan; scan.Start(false); }
    assert(freed == 3 && enumerator == std::this_thread::get_id());
#ifdef _WIN32
    test_usb();
#endif
}
