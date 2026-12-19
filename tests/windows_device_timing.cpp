// SPDX-License-Identifier: GPL-2.0-or-later
#include "DeviceTiming.h"
#include <cassert>
#include <chrono>
#include <thread>
#include <windows.h>
#include <mmsystem.h>

using namespace std::chrono_literals;

struct Known {};
struct Unknown {};

int main()
{
    {
        DeviceTiming::Session session;
        assert(!DeviceTiming::Requested());
        DeviceTiming::AllowScoped(typeid(Known));
        DeviceTiming::Registered(typeid(Known));
        assert(!DeviceTiming::Requested());
        {
            DeviceTiming::Activity check(DeviceTiming::Use::Single);
            assert(DeviceTiming::Requested());
        }
        assert(!DeviceTiming::Requested());
        {
            DeviceTiming::Activity first(DeviceTiming::Use::Single);
            assert(DeviceTiming::Requested());
            { DeviceTiming::Activity nested; }
            std::thread other([] {
                DeviceTiming::Activity overlap;
                assert(timeBeginPeriod(1) == TIMERR_NOERROR);
                assert(timeEndPeriod(1) == TIMERR_NOERROR);
            });
            other.join();
            std::this_thread::sleep_for(2600ms);
            assert(DeviceTiming::Requested());
        }
        assert(DeviceTiming::Requested());
        { DeviceTiming::Activity check(DeviceTiming::Use::Single); }
        assert(DeviceTiming::Requested());
        const auto limit = std::chrono::steady_clock::now() + 5s;
        while(DeviceTiming::Requested() && std::chrono::steady_clock::now() < limit)
        {
            std::this_thread::sleep_for(50ms);
        }
        assert(!DeviceTiming::Requested());
        { DeviceTiming::Activity reconnect; assert(DeviceTiming::Requested()); }
        DeviceTiming::Registered(typeid(Unknown));
        std::this_thread::sleep_for(2700ms);
        assert(DeviceTiming::Requested());
    }
    assert(!DeviceTiming::Requested());
}
