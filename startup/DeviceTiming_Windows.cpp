// SPDX-License-Identifier: GPL-2.0-or-later
#include "DeviceTiming.h"
#include <windows.h>
#include <mmsystem.h>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <set>
#include <thread>
#include <typeindex>

namespace DeviceTiming
{
namespace
{
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using SetResolution = LONG (NTAPI*)(ULONG, BOOLEAN, PULONG);

struct Timer
{
    std::mutex mutex;
    std::condition_variable changed;
    std::thread worker;
    std::set<std::type_index> scoped;
    bool running = false;
    bool continuous = false;
    unsigned users = 0;
    Clock::time_point last_use{};
    Clock::time_point last_refresh{};
    SetResolution set_resolution = nullptr;
    bool period = false;
    bool precise = false;

    bool Held() const { return period || precise; }

    void Request()
    {
        if(!Held())
        {
            // Keep a balanced multimedia request so another component's
            // timeEndPeriod(1) cannot undo our timing during active I/O.
            period = timeBeginPeriod(1) == TIMERR_NOERROR;
            changed.notify_one();
        }
        const auto now = Clock::now();
        if(set_resolution && (!precise || now - last_refresh >= 500ms))
        {
            ULONG current;
            if(set_resolution(5000, TRUE, &current) >= 0)
            {
                precise = true;
                last_refresh = now;
            }
        }
    }

    void Release()
    {
        if(precise)
        {
            ULONG current;
            set_resolution(5000, FALSE, &current);
            precise = false;
        }
        if(period)
        {
            timeEndPeriod(1);
            period = false;
        }
    }

    void Run()
    {
        std::unique_lock<std::mutex> lock(mutex);
        while(running)
        {
            changed.wait(lock, [this] { return !running || Held(); });
            while(running && Held())
            {
                // Keep the original refresh during continuous use. Once
                // idle, release after a short gap to cover bursts of frames.
                if(changed.wait_for(lock, 500ms, [this] { return !running; }))
                {
                    break;
                }
                if(continuous || users)
                {
                    Request();
                }
                else if(Clock::now() - last_use >= 2s)
                {
                    Release();
                }
            }
        }
        Release();
    }
};

Timer& State()
{
    static Timer state;
    return state;
}

thread_local unsigned depth = 0;
thread_local bool burst = false;
}

Session::Session()
{
    Timer& timer = State();
    std::lock_guard<std::mutex> lock(timer.mutex);
    // PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION is absent in
    // older Windows SDK headers. Preserve precision while minimized.
    PROCESS_POWER_THROTTLING_STATE state{PROCESS_POWER_THROTTLING_CURRENT_VERSION, 4, 0};
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof(state));
    if(HMODULE module = GetModuleHandleW(L"ntdll.dll"))
    {
        timer.set_resolution = reinterpret_cast<SetResolution>(GetProcAddress(module, "NtSetTimerResolution"));
    }
    timer.running = true;
    timer.worker = std::thread(&Timer::Run, &timer);
}

Session::~Session()
{
    Timer& timer = State();
    {
        std::lock_guard<std::mutex> lock(timer.mutex);
        timer.running = false;
        timer.changed.notify_one();
    }
    timer.worker.join();
}

Activity::Activity(Use use)
{
    // A one-shot query may itself cause a burst of lighting updates.
    // Preserve the longest lifetime requested anywhere in this scope.
    burst = (depth && burst) || use == Use::Burst;
    if(depth++ == 0)
    {
        Timer& timer = State();
        std::lock_guard<std::mutex> lock(timer.mutex);
        if(timer.users++ == 0 && timer.running && !timer.continuous)
        {
            timer.Request();
        }
    }
}

Activity::~Activity()
{
    if(--depth == 0)
    {
        Timer& timer = State();
        std::lock_guard<std::mutex> lock(timer.mutex);
        const auto now = Clock::now();
        if(burst)
        {
            timer.last_use = now;
        }
        if(--timer.users == 0 && !timer.continuous && now - timer.last_use >= 2s)
        {
            timer.Release();
        }
    }
}

void AllowScoped(const std::type_info& controller)
{
    Timer& timer = State();
    std::lock_guard<std::mutex> lock(timer.mutex);
    timer.scoped.emplace(controller);
}

void Registered(const std::type_info& controller)
{
    Timer& timer = State();
    std::lock_guard<std::mutex> lock(timer.mutex);
    if(!timer.scoped.count(controller) && timer.running)
    {
        timer.continuous = true;
        timer.Request();
    }
}

void RequireContinuous()
{
    Timer& timer = State();
    std::lock_guard<std::mutex> lock(timer.mutex);
    if(timer.running)
    {
        timer.continuous = true;
        timer.Request();
    }
}

bool Requested()
{
    Timer& timer = State();
    std::lock_guard<std::mutex> lock(timer.mutex);
    return timer.Held();
}
}
