// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <typeinfo>

// Windows device I/O can require sub-millisecond timer resolution. Keep
// other platforms' timing unchanged. Concrete drivers opt in by type so
// the controller and plugin interfaces do not change.
namespace DeviceTiming
{
#ifdef _WIN32
class Session
{
public:
    Session();
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
};

class Activity
{
public:
    Activity();
    ~Activity();
    Activity(const Activity&) = delete;
    Activity& operator=(const Activity&) = delete;
};

void AllowScoped(const std::type_info& controller);
void Registered(const std::type_info& controller);
void RequireContinuous();
bool Requested();
#else
struct Activity { Activity() {} };
inline void AllowScoped(const std::type_info&) {}
#endif
}
