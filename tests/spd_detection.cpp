// SPDX-License-Identifier: GPL-2.0-or-later
#include "DDR5DirectAccessor.h"
#include "SPDWrapper.h"
#include "LogManager.h"
#include <cassert>
#include <cstdio>

LogManager::LogManager() {}
LogManager::~LogManager() {}
LogManager* LogManager::get() { static LogManager logger; return &logger; }
void LogManager::append(const char*, int, unsigned int, const char*, ...) {}
unsigned int LogManager::getLoglevel() { return 0; }

struct MemoryBus : i2c_smbus_interface
{
    int reads = 0, writes = 0;
    int page = 0;
    bool empty = false, missing_sensor = false;

    s32 i2c_xfer(u8, char, int*, u8*) override { assert(false); return -1; }
    s32 i2c_smbus_xfer(u8 addr, char direction, u8 reg, int size, i2c_smbus_data* data) override
    {
        assert(addr == 0x51 && size == I2C_SMBUS_BYTE_DATA);
        if(direction == I2C_SMBUS_WRITE)
        {
            assert(reg == 0x0B);
            ++writes;
            page = data->byte;
            return 0;
        }
        ++reads;
        if(empty || (reg == 1 && missing_sensor)) return -1;
        switch(reg)
        {
            case 0x00: data->byte = page ? 0 : 0x51; break;
            case 0x01: data->byte = 0x18; break;
            case 0x0B: data->byte = page; break;
            case 0x82: data->byte = SPD_DDR5_SDRAM; break;
            case 0x80: data->byte = 0x01; break;
            case 0x81: data->byte = 0x98; break;
            default: assert(false); return -1;
        }
        return 0;
    }
};

int main()
{
    MemoryBus bus;
    bus.empty = true;
    assert(!DDR5DirectAccessor::isAvailable(&bus, 0x51));
    assert(bus.reads == 1 && bus.writes == 0);
    bus.empty = false;
    bus.missing_sensor = true;
    assert(!DDR5DirectAccessor::isAvailable(&bus, 0x51));
    bus.missing_sensor = false;
    bus.page = 3;
    assert(DDR5DirectAccessor::isAvailable(&bus, 0x51));
    assert(bus.writes == 1 && bus.page == 0);
    SPDDetector spd(&bus, 0x51, SPD_DDR5_SDRAM);
    assert(spd.is_valid() && spd.memory_type() == SPD_DDR5_SDRAM);
    SPDWrapper original(spd);
    assert(original.jedec_id() == JEDEC_KINGSTON);
    const int reads = bus.reads, writes = bus.writes;
    SPDWrapper copy(original);
    assert(copy.address() == 0x51 && copy.jedec_id() == original.jedec_id());
    assert(bus.reads == reads && bus.writes == writes);
}
