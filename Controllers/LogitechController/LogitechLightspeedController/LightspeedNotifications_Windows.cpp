// SPDX-License-Identifier: GPL-2.0-or-later
#include "LightspeedNotifications_Windows.h"
#include <cstring>

extern "C"
{
#include <hidsdi.h>
}

namespace
{
constexpr int SHORT_REPORT_BYTES = 7;

struct Close
{
    void operator()(HANDLE handle) const { CloseHandle(handle); }
};
using Handle = std::unique_ptr<void, Close>;

class WindowsNotifications final : public LightspeedNotificationSource
{
public:
    explicit WindowsNotifications(Handle handle) : input(std::move(handle))
    {
    }

    bool Ready() const { return stopped && complete; }

    int Read(unsigned char* report, int size, int timeout_ms) override
    {
        if(size < SHORT_REPORT_BYTES)
        {
            return -1;
        }
        if(!pending)
        {
            operation = {};
            operation.hEvent = complete.get();
            ResetEvent(complete.get());
            DWORD bytes = 0;
            if(ReadFile(input.get(), buffer, sizeof(buffer), &bytes, &operation))
            {
                return Copy(report, bytes);
            }
            if(GetLastError() != ERROR_IO_PENDING)
            {
                return -1;
            }
            pending = true;
        }

        // A slot deadline does not cancel the outstanding read. There is
        // never a gap in which a link report has to be read by a command.
        const HANDLE events[] = {stopped.get(), complete.get()};
        const DWORD result = WaitForMultipleObjects(2, events, FALSE, timeout_ms);
        if(result == WAIT_TIMEOUT || result == WAIT_OBJECT_0)
        {
            return 0;
        }
        if(result != WAIT_OBJECT_0 + 1)
        {
            Finish();
            return -1;
        }
        DWORD bytes = 0;
        const BOOL ok = GetOverlappedResult(input.get(), &operation, &bytes, TRUE);
        pending = false;
        return ok ? Copy(report, bytes) : -1;
    }

    void Interrupt() override
    {
        SetEvent(stopped.get());
    }

    void Finish() override
    {
        if(pending)
        {
            // Cancellation can race with completion. In both cases wait
            // until the kernel has finished with the buffer and OVERLAPPED.
            CancelIoEx(input.get(), &operation);
            DWORD bytes = 0;
            GetOverlappedResult(input.get(), &operation, &bytes, TRUE);
            pending = false;
        }
    }

    ~WindowsNotifications() override { Finish(); }

private:
    int Copy(unsigned char* report, DWORD bytes) const
    {
        if(bytes != sizeof(buffer))
        {
            return -1;
        }
        std::memcpy(report, buffer, bytes);
        return SHORT_REPORT_BYTES;
    }

    Handle input;
    Handle stopped{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    Handle complete{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    OVERLAPPED operation{};
    unsigned char buffer[SHORT_REPORT_BYTES]{};
    bool pending = false;
};
}

std::unique_ptr<LightspeedNotificationSource> MakeLightspeedReader(HANDLE input)
{
    if(input == INVALID_HANDLE_VALUE || !input)
    {
        return nullptr;
    }
    auto reader = std::make_unique<WindowsNotifications>(Handle(input));
    if(!reader->Ready())
    {
        return nullptr;
    }
    return reader;
}

std::unique_ptr<LightspeedNotificationSource> OpenLightspeedNotifications(const std::string& path)
{
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.c_str(), -1, nullptr, 0);
    std::vector<wchar_t> wide(size);
    if(!size || !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.c_str(), -1, wide.data(), size))
    {
        return nullptr;
    }
    HANDLE file = CreateFileW(wide.data(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if(file == INVALID_HANDLE_VALUE)
    {
        return nullptr;
    }
    Handle input(file);
    PHIDP_PREPARSED_DATA data = nullptr;
    if(!HidD_GetPreparsedData(file, &data))
    {
        return nullptr;
    }
    HIDP_CAPS caps{};
    const auto status = HidP_GetCaps(data, &caps);
    HidD_FreePreparsedData(data);
    if(status != HIDP_STATUS_SUCCESS || caps.InputReportByteLength != SHORT_REPORT_BYTES ||
       !HidD_SetNumInputBuffers(file, 64))
    {
        return nullptr;
    }
    return MakeLightspeedReader(input.release());
}
