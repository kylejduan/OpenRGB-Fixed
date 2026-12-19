// SPDX-License-Identifier: GPL-2.0-or-later
#include "LightspeedNotifications_Windows.h"
#include <cassert>
#include <chrono>
#include <cstring>
#include <thread>

using namespace std::chrono_literals;

int main()
{
    assert(!MakeLightspeedReader(INVALID_HANDLE_VALUE));
    assert(!OpenLightspeedNotifications(""));
    const std::wstring name = L"\\\\.\\pipe\\OpenRGB-NotificationTest-" + std::to_wstring(GetCurrentProcessId());
    HANDLE server = INVALID_HANDLE_VALUE;
    auto open = [&]
    {
        server = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_OUTBOUND | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                  PIPE_TYPE_BYTE | PIPE_WAIT, 1, 512, 512, 0, nullptr);
        assert(server != INVALID_HANDLE_VALUE);
        auto source = MakeLightspeedReader(CreateFileW(name.c_str(), GENERIC_READ, 0, nullptr,
                                                       OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr));
        assert(source);
        assert(ConnectNamedPipe(server, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED);
        return source;
    };
    unsigned char report[64]{};
    const unsigned char link[] = {0x10, 1, 0x41, 0x11, 0xA2, 0x99, 0x40};
    DWORD written = 0;
    auto source = open();
    assert(source->Read(report, sizeof(report), 1) == 0);
    assert(source->Read(report, sizeof(report), 2) == 0);
    assert(WriteFile(server, link, sizeof(link), &written, nullptr) && written == sizeof(link));
    assert(source->Read(report, sizeof(report), 1000) == 7);
    assert(std::memcmp(report, link, sizeof(link)) == 0);
    assert(source->Read(report, sizeof(report), 1) == 0);
    assert(DisconnectNamedPipe(server));
    assert(source->Read(report, sizeof(report), 1000) < 0);
    source->Finish();
    source.reset();
    CloseHandle(server);
    source = open();

    std::atomic<bool> waiting{false};
    std::thread worker([&]
    {
        assert(source->Read(report, sizeof(report), 0) == 0);
        waiting = true;
        assert(source->Read(report, sizeof(report), 30000) == 0);
        source->Finish();
    });
    while(!waiting) std::this_thread::yield();
    std::this_thread::sleep_for(10ms);
    const auto start = std::chrono::steady_clock::now();
    source->Interrupt();
    worker.join();
    assert(std::chrono::steady_clock::now() - start < 600ms);
    source->Interrupt();
    source.reset();
    CloseHandle(server);
}
