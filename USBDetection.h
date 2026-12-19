// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#ifdef _WIN32
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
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
    std::size_t Count() const { return ids.size(); }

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
    bool Read();

    inline static thread_local USBDetection* current = nullptr;
    USBDetection* previous;
    std::vector<std::pair<uint16_t, uint16_t>> ids;
    bool attempted = false;
    bool complete = false;
};
#endif
