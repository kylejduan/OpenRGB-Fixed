/*---------------------------------------------------------*\
| LogitechProtocolCommon.cpp                                |
|                                                           |
|   Common functionality for Logitech RAP and FAP protocols |
|                                                           |
|   Chris M (Dr_No)                             04 May 2021 |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include <LogitechProtocolCommon.h>
#include <chrono>
#include <cstring>
#include <iterator>
#include <set>
#include <thread>

/*---------------------------------------------------------*\
| Initialization queries pair each request with its own     |
| reply. Wireless replies arrived about 487 ms late after a |
| wake, beyond the upstream 300 ms read timeout.            |
\*---------------------------------------------------------*/
static const int LOGITECH_QUERY_DEADLINE_MS = 1000;
static const int LOGITECH_FLUSH_LIMIT       = 64;

const char* logitech_led_locations[] =
{
    "Unknown",
    "Primary",
    "Logo",
    "Left",
    "Right",
    "Combined",
    "Group One",
    "Group Two",
    "Group Three",
    "Group Four",
    "Group Five",
    "Group Six"
};

const int NUM_LOGITECH_LED_LOCATIONS = static_cast<int>(std::size(logitech_led_locations));

static std::vector<uint16_t> logitech_RGB_pages =
{
    LOGITECH_HIDPP_PAGE_RGB_EFFECTS1,
    LOGITECH_HIDPP_PAGE_RGB_EFFECTS2
};

/*---------------------------------------------------------*\
| Receiver enumeration waits for matching replies. At boot  |
| the receiver acknowledged the reconnect request first and |
| announced paired devices after the old 300 ms reads.      |
\*---------------------------------------------------------*/
static const int LOGITECH_RECEIVER_REPLY_DEADLINE_MS    = 1000;
static const int LOGITECH_RECEIVER_ANNOUNCE_DEADLINE_MS = 3000;
static const uint8_t LOGITECH_DJ_CONNECTION_NOTIFICATION = 0x41;
static const uint8_t LOGITECH_HIDPP_SHORT_ERROR         = 0x8F;

static int readReceiverRegisterReply(hid_device* dev, uint8_t sub_id, uint8_t reg, blankFAPmessage& response)
{
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(LOGITECH_RECEIVER_REPLY_DEADLINE_MS);

    while(true)
    {
        const long long remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        if(remaining <= 0)
        {
            return(-1);
        }

        response.init();
        const int result = hid_read_timeout(dev, response.buffer, response.size(), static_cast<int>(remaining));
        if(result < 0)
        {
            return(-1);
        }
        if(result < LOGITECH_SHORT_MESSAGE_LEN || response.report_id != LOGITECH_SHORT_MESSAGE || response.device_index != LOGITECH_RECEIVER_DEVICE_INDEX)
        {
            continue;
        }
        if(response.feature_index == sub_id && response.feature_command == reg)
        {
            return(result);
        }
        if(response.feature_index == LOGITECH_HIDPP_SHORT_ERROR && response.feature_command == sub_id && response.data[0] == reg)
        {
            LOG_WARNING("Logitech receiver register %02X/%02X error %02X", sub_id, reg, response.data[1]);
            return(-1);
        }
    }
}

int getWirelessDevice(usages device_usages, uint16_t pid, wireless_map *wireless_devices, std::map<uint8_t, bool> *link_up)
{
    usages::iterator find_usage = device_usages.find(1);
    if (find_usage == device_usages.end())
    {
        LOG_INFO("Unable get_Wireless_Device due to missing FAP Short Message (0x10) usage");
        LOG_DEBUG("Dumping device usages:");
        for(usages::iterator dev = device_usages.begin(); dev != device_usages.end(); dev++)
        {
            LOG_DEBUG("Usage index:\t%i", dev->first);
        }
        return((int)wireless_devices->size());
    }

    hid_device*     dev_use1 = find_usage->second.get();
    blankFAPmessage response;
    shortFAPrequest request;

    /*-----------------------------------------------------------------*\
    | Register 0x00: enable wireless notifications (r1 bit 0) while     |
    |   keeping the receiver's other reporting flags                    |
    \*-----------------------------------------------------------------*/
    request.init(LOGITECH_RECEIVER_DEVICE_INDEX, LOGITECH_GET_REGISTER_REQUEST);
    request.feature_command = 0x00;
    hid_write(dev_use1, request.buffer, request.size());

    const bool     reporting_read   = readReceiverRegisterReply(dev_use1, LOGITECH_GET_REGISTER_REQUEST, 0x00, response) > 0;
    const uint8_t  reporting[3]     = {response.data[0], response.data[1], response.data[2]};

    if(!reporting_read || !(reporting[1] & 1))
    {
        request.init(LOGITECH_RECEIVER_DEVICE_INDEX, LOGITECH_SET_REGISTER_REQUEST);
        request.feature_command = 0x00;
        request.data[0]         = reporting_read ? reporting[0] : 0;
        request.data[1]         = (reporting_read ? reporting[1] : 0) | 1;
        request.data[2]         = reporting_read ? reporting[2] : 0;
        hid_write(dev_use1, request.buffer, request.size());

        if(readReceiverRegisterReply(dev_use1, LOGITECH_SET_REGISTER_REQUEST, 0x00, response) < 0)
        {
            LOG_WARNING("Unable to enable wireless notifications on receiver %04X", pid);
        }
    }

    /*-----------------------------------------------------------------*\
    | Register 0x02: r1 holds the number of paired devices              |
    \*-----------------------------------------------------------------*/
    request.init(LOGITECH_RECEIVER_DEVICE_INDEX, LOGITECH_GET_REGISTER_REQUEST);
    request.feature_command = 0x02;
    hid_write(dev_use1, request.buffer, request.size());

    unsigned int device_count = 0;
    if(readReceiverRegisterReply(dev_use1, LOGITECH_GET_REGISTER_REQUEST, 0x02, response) > 0)
    {
        device_count = response.data[1];
    }
    LOG_INFO("Count of connected devices to %4X: %i", pid, device_count);

    if(device_count == 0)
    {
        LOG_WARNING("No devices were found connected to receiver!");
        return((int)wireless_devices->size());
    }

    /*-----------------------------------------------------------------*\
    | Writing 0x02 to register 0x02 makes the receiver acknowledge and  |
    |   announce every paired device with a connection notification,    |
    |   in either order. Collect announcements until all have arrived.  |
    \*-----------------------------------------------------------------*/
    LOG_INFO("Faking a reconnect to get device list");
    request.init(LOGITECH_RECEIVER_DEVICE_INDEX, LOGITECH_SET_REGISTER_REQUEST);
    request.feature_command = 0x02;
    request.data[0]         = 0x02;
    hid_write(dev_use1, request.buffer, request.size());

    std::set<uint8_t> announced;
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(LOGITECH_RECEIVER_ANNOUNCE_DEADLINE_MS);

    while(announced.size() < device_count)
    {
        const long long remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        if(remaining <= 0)
        {
            break;
        }

        blankFAPmessage devices;
        devices.init();

        const int result = hid_read_timeout(dev_use1, devices.buffer, devices.size(), static_cast<int>(remaining));
        if(result < 0)
        {
            break;
        }
        if(result < LOGITECH_SHORT_MESSAGE_LEN || devices.report_id != LOGITECH_SHORT_MESSAGE || devices.feature_index != LOGITECH_DJ_CONNECTION_NOTIFICATION)
        {
            continue;
        }

        const uint8_t slot = devices.device_index;
        if(slot == 0 || slot == LOGITECH_RECEIVER_DEVICE_INDEX)
        {
            continue;
        }

        unsigned int wireless_PID = (devices.data[2] << 8) | devices.data[1];
        LOG_INFO("Connected Device Index %i:\tVirtualID=%04X\t\t%02X %02X %02X %02X %02X %02X %02X", slot, wireless_PID, devices.buffer[0], devices.buffer[1], devices.buffer[2], devices.buffer[3], devices.buffer[4], devices.buffer[5], devices.buffer[6]);

        announced.insert(slot);
        wireless_devices->emplace(wireless_PID, slot);

        /*---------------------------------------------------------*\
        | Connection notification flags: bit 6 set means the link   |
        | is not established (device asleep or out of range)        |
        \*---------------------------------------------------------*/
        if(link_up)
        {
            (*link_up)[slot] = (devices.data[0] & 0x40) == 0;
        }
    }

    if(announced.size() < device_count)
    {
        LOG_WARNING("Receiver %04X announced %u of %u paired devices", pid, static_cast<unsigned int>(announced.size()), device_count);
    }

    return((int)wireless_devices->size());
}

int lightspeedDetectionAttempts(uint8_t slot, const std::map<uint8_t, bool>& link_up, bool dedicated_watcher)
{
    // Only a separate notification handle can retain a wake during setup.
    const auto link = link_up.find(slot);
    return (dedicated_watcher && link != link_up.end() && !link->second) ? 1 : LOGITECH_LIGHTSPEED_DETECT_MAX_RETRY;
}

logitech_device::logitech_device(char *path, usages _usages, uint8_t _device_index, bool _wireless)
    : logitech_device(path, _usages, _device_index, _wireless, nullptr, false)
{
}

logitech_device::logitech_device(char *path, usages _usages, uint8_t _device_index, bool _wireless, std::shared_ptr<std::mutex> mutex_ptr)
    : logitech_device(path, _usages, _device_index, _wireless, mutex_ptr, false)
{
}

logitech_device::logitech_device(char *path, usages _usages, uint8_t _device_index, bool _wireless, std::shared_ptr<std::mutex> mutex_ptr, bool retry)
{
    device_index        = _device_index;
    location            = path;
    device_usages       = _usages;
    wireless            = _wireless;
    RGB_feature_index   = 0;
    mutex               = mutex_ptr;

    initialiseDevice(retry);
}

logitech_device::~logitech_device() = default;

void logitech_device::initialiseDevice(bool retry)
{
    // A device can be created after detection while siblings on the same
    // receiver are painting. Keep the whole query sequence serialized.
    std::unique_lock<std::mutex> guard;
    if(mutex) guard = std::unique_lock<std::mutex>(*mutex);

    bool is_connected = readConnected();
    flushReadQueue(retry ? LOGITECH_PROTOCOL_TIMEOUT : 0);

    if(is_connected)
    {
        // A missing name already disqualifies this attempt. Do not spend
        // more query deadlines probing RGB pages on a silent device.
        if(getDeviceName() == 0)
        {
            return;
        }

        /*-----------------------------------------------------------------*\
        | If this is running with DEBUG or higher loglevel then             |
        |   dump the entire Feature list to log                             |
        \*-----------------------------------------------------------------*/
        if(LogManager::get()->getLoglevel() > 4)
        {
            getDeviceFeatureList();     //This will populate the feature list
        }

        /*-----------------------------------------------------------------*\
        | Check device for known RGB Effects Feature pages & save the index |
        \*-----------------------------------------------------------------*/
        for(std::vector<uint16_t>::iterator page = logitech_RGB_pages.begin(); page != logitech_RGB_pages.end(); page++)
        {
            int feature_index = getFeatureIndex(*page);
            if(feature_index > 0)
            {
                feature_list.emplace(*page, feature_index);
                RGB_feature_index = feature_index;
                break;
            }
        }

        /*-----------------------------------------------------------------*\
        | If there was no RGB Effect Feature  page found                    |
        |   dump the entire Feature list to log                             |
        \*-----------------------------------------------------------------*/
        if (RGB_feature_index == 0)
        {
            LOG_INFO("[%s] Unable add this device due to missing RGB Effects Feature", device_name.c_str());
        }
        else
        {
            getRGBconfig();
        }
    }
}

bool logitech_device::is_valid()
{
    if(device_name.empty())
    {
        return(false);
    }

    bool is_connected = connected();
    bool valid_test = false;

    if(is_connected)
    {
        LOG_DEBUG("[%s] valid_test - type %i   led_count - %i   RGB_index - %i", device_name.c_str(), logitech_device_type, leds.size(), RGB_feature_index);

        valid_test          = logitech_device_type <= 8                                     // Check if device type has a valid index
                            && (device_name[0] >= 32 && device_name[0] < 122)               // Check for non valid characters in device name
                            && device_name.length() > 3                                     // Check for valid device names lenght
                            && leds.size() > 0                                              // Check if a device has at least 1 led
                            && RGB_feature_index > 0;                                       // Check if a feature index is "valid"
    }
    else
    {
        LOG_INFO("Unable add this Logitech device: Not Connected");
    }

    return(valid_test);
}

bool logitech_device::connected()
{
    std::unique_lock<std::mutex> guard;
    if(mutex) guard = std::unique_lock<std::mutex>(*mutex);

    return(readConnected());
}

bool logitech_device::readConnected()
{
    /*-----------------------------------------------------------------*    | If this is a wireless device test that it's connected             |
    |   Wired devices will always be connected.                         |
    \*-----------------------------------------------------------------*/
    if(!wireless)
    {
        return(true);
    }

    hid_device* dev_use1 = getDevice(1);

    if(!dev_use1)
    {
        return(false);
    }

    shortFAPrequest get_connected_devices;
    get_connected_devices.init(device_index, LOGITECH_GET_REGISTER_REQUEST);
    get_connected_devices.feature_command = 0x02;    //0x02 Connection State register

    if(hid_write(dev_use1, get_connected_devices.buffer, get_connected_devices.size()) < 0)
    {
        return(false);
    }

    /*-----------------------------------------------------------------*    | Wait for this slot's register reply or its error. The upstream    |
    |   unbounded read could block a late-device build, and with it     |
    |   rescan and exit, if the receiver stopped answering.             |
    \*-----------------------------------------------------------------*/
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(LOGITECH_QUERY_DEADLINE_MS);
    blankFAPmessage response;

    while(true)
    {
        const long long remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        if(remaining <= 0)
        {
            LOG_DEBUG("Wireless device index %i did not answer the connection query", device_index);
            return(false);
        }

        response.init();
        const int result = hid_read_timeout(dev_use1, response.buffer, response.size(), static_cast<int>(remaining));
        if(result < 0)
        {
            return(false);
        }
        if(result < LOGITECH_SHORT_MESSAGE_LEN || response.report_id != LOGITECH_SHORT_MESSAGE || response.device_index != device_index)
        {
            continue;
        }

        const bool reply = response.feature_index == LOGITECH_GET_REGISTER_REQUEST && response.feature_command == 0x02;
        const bool error = response.feature_index == LOGITECH_HIDPP_SHORT_ERROR && response.feature_command == LOGITECH_GET_REGISTER_REQUEST && response.data[0] == 0x02;
        if(!reply && !error)
        {
            continue;
        }

        const bool test = (response.data[1] != 0x09);  //ERR_RESOURCE_ERROR i.e. not currently connected
        LOG_DEBUG("Wireless device index %i is %s - %02X %02X %02X", device_index,
                  (test ? "connected" : "disconnected"), response.data[0], response.data[1], response.data[2]);
        return(test);
    }
}

uint8_t logitech_device::getLED_count()
{
    return((uint8_t)leds.size());
}

logitech_led logitech_device::getLED_info(uint8_t LED_num)
{
    /*-----------------------------------------------------------------*\
    | Get all info about the LEDs and Zones                             |
    \*-----------------------------------------------------------------*/
    if(!(LED_num > leds.size()))
    {
        return(leds[LED_num]);
    }
    else
    {
        return(leds[0]);
    }
}

void logitech_device::flushReadQueue()
{
    flushReadQueue(0);
}

void logitech_device::flushReadQueue(int timeout_ms)
{
    /*-----------------------------------------------------------------*\
    | Create a buffer for reads                                         |
    \*-----------------------------------------------------------------*/
    blankFAPmessage response;
    response.init();

    for(usages::iterator dev = device_usages.begin(); dev != device_usages.end(); dev++)
    {
        //Flush the buffer
        int flushed     = 0;
        int result      = 1;

        // Drain queued reports immediately on the first attempt. On a
        // retry allow the original quiet period for slower receivers.
        const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(LOGITECH_QUERY_DEADLINE_MS);
        while( result > 0 && flushed < LOGITECH_FLUSH_LIMIT && std::chrono::steady_clock::now() < deadline )
        {
            result = hid_read_timeout(dev->second.get(), response.buffer, response.size(), timeout_ms);
            if (result > 0)
            {
                flushed++;
            }
        }
        //device_name has not yet been set so can not use it in the log
        LOG_DEBUG("Preparing read queue for device %i - flushed %i packet%s", dev->first, flushed, ((flushed == 1) ? "" : "s"));
    }
}

hid_device* logitech_device::getDevice(uint8_t usage_index)
{
    /*-----------------------------------------------------------------*\
    | Check the usage map for usage_index                               |
    |   Return the associated device if found otherwise a nullptr       |
    \*-----------------------------------------------------------------*/
#ifdef WIN32
    usages::iterator find_usage = device_usages.find(usage_index);
#else
    //Linux does not need bundle the device usages hence .begin()
    usages::iterator find_usage = device_usages.begin();
#endif //WIN32

    if (find_usage == device_usages.end())
    {
        LOG_INFO("Unable add this device due to missing FAP Message usage %i", usage_index);
        return(nullptr);
    }
    else
    {
        return(find_usage->second.get());
    }
}

uint8_t logitech_device::getFeatureIndex(uint16_t feature_page)
{
    /*-----------------------------------------------------------------*\
    | Get the feature index from the Root Index                         |
    |   Return the mapped feature_index of the given feature page       |
    |   for this device or else return 0                                |
    \*-----------------------------------------------------------------*/
    uint8_t     feature_index   = 0;
    hid_device* dev_use2        = getDevice(2);

    if(dev_use2)
    {
        blankFAPmessage response;
        longFAPrequest get_index;
        get_index.init(device_index, LOGITECH_HIDPP_PAGE_ROOT_IDX, LOGITECH_CMD_ROOT_GET_FEATURE);
        get_index.data[0]       = feature_page >> 8;
        get_index.data[1]       = feature_page & 0xFF;

        if(sendLightingRequest(dev_use2, get_index, response, false, LOGITECH_QUERY_DEADLINE_MS, false) > 0)
        {
            feature_index       = response.data[0];
        }

        LOG_DEBUG("[%s] Feature Page %04X found @ index %02X - %02X %02X %02X %02X %02X %02X %02X %02X", device_name.c_str(), feature_page, feature_index,
                response.data[0], response.data[1],  response.data[2],  response.data[3], response.data[4], response.data[5],  response.data[6],  response.data[7]);
    }

    return(feature_index);
}

uint16_t logitech_device::getFeaturePage(uint8_t feature_index)
{
    /*-----------------------------------------------------------------*\
    | Get the feature page from the feature_list                        |
    |   Return the mapped feature page given the feature index          |
    |   for this device or else return 0                                |
    \*-----------------------------------------------------------------*/
    rvrse_features rvrse_feature_list = reverse_map(feature_list);

    rvrse_features::iterator find_page = rvrse_feature_list.find(feature_index);
    if (find_page == rvrse_feature_list.end())
    {
        LOG_DEBUG("[%s] Feature index %02X not found!", device_name.c_str(), feature_index);

        //TODO: Handle cache miss
        return(0);
    }
    else
    {
        return(find_page->second);
    }
}

int logitech_device::getDeviceFeatureList()
{
    /*-----------------------------------------------------------------*\
    | Check the usage map for usage2 (0x11 Long FAP Message)            |
    |   then list all features for device                               |
    \*-----------------------------------------------------------------*/
    hid_device* dev_use2 = getDevice(2);

    if(dev_use2)
    {
        /*-----------------------------------------------------------------*\
        | Create a buffer for reads                                         |
        \*-----------------------------------------------------------------*/
        blankFAPmessage response;
        response.init();

        /*-----------------------------------------------------------------*\
        | Query the root index for the index of the feature list            |
        |   This is done for safety as it is generaly at feature index 0x01 |
        \*-----------------------------------------------------------------*/
        int feature_index = getFeatureIndex(LOGITECH_HIDPP_PAGE_FEATURE_SET);

        /*-----------------------------------------------------------------*\
        | Get the count of Features                                         |
        \*-----------------------------------------------------------------*/
        longFAPrequest get_count;
        get_count.init(device_index, feature_index, LOGITECH_CMD_FEATURE_SET_GET_COUNT);

        unsigned int feature_count = 0;
        if(sendLightingRequest(dev_use2, get_count, response, false, LOGITECH_QUERY_DEADLINE_MS, false) > 0)
        {
            feature_count = response.data[0];
        }

        longFAPrequest get_features;
        get_features.init(device_index, feature_index, LOGITECH_CMD_FEATURE_SET_GET_ID);
        for(std::size_t i = 1; i <= feature_count && feature_list.size() < feature_count; i++ )
        {
            get_features.data[0] = (uint8_t)i;
            if(sendLightingRequest(dev_use2, get_features, response, false, LOGITECH_QUERY_DEADLINE_MS, false) < 0)
            {
                break;
            }
            LOG_DEBUG("[%s] Feature %04X @ index: %02X", device_name.c_str(), (response.data[0] << 8) | response.data[1], i);
            feature_list.emplace((uint16_t)((response.data[0] << 8) | response.data[1]), (uint8_t)i);
        }
    }
    else
    {
        LOG_INFO("[%s] Unable get the feature index list - missing FAP Long Message (0x11) usage", device_name.c_str());
    }

    return((int)feature_list.size());
}

int logitech_device::getDeviceName()
{
    /*-----------------------------------------------------------------*\
    | Check the usage map for usage2 (0x11 Long FAP Message)            |
    |   Then use it to get the name for this device                     |
    \*-----------------------------------------------------------------*/
    hid_device* dev_use2 = getDevice(2);

    if(dev_use2)
    {
        /*-----------------------------------------------------------------*\
        | Create a buffer for reads                                         |
        \*-----------------------------------------------------------------*/
        blankFAPmessage response;
        response.init();

        /*-----------------------------------------------------------------*\
        | Query the root index for the index of the name feature            |
        \*-----------------------------------------------------------------*/
        int feature_index = getFeatureIndex(LOGITECH_HIDPP_PAGE_DEVICE_NAME_TYPE);

        /*-----------------------------------------------------------------*\
        | Get the device name length                                        |
        \*-----------------------------------------------------------------*/
        if(feature_index > 0)
        {
            longFAPrequest get_length;
            get_length.init(device_index, feature_index, LOTITECH_CMD_DEVICE_NAME_TYPE_GET_COUNT);
            if(sendLightingRequest(dev_use2, get_length, response, false, LOGITECH_QUERY_DEADLINE_MS, false) < 0)
            {
                return(0);
            }
            unsigned int name_length = response.data[0];
            LOG_DEBUG("[%s] Name Length %02i - %02X %02X %02X %02X %02X %02X %02X %02X   %02X %02X %02X %02X %02X %02X %02X %02X", device_name.c_str(), name_length,
                response.data[0], response.data[1],  response.data[2],  response.data[3],  response.data[4],  response.data[5],  response.data[6],  response.data[7],
                response.data[8], response.data[9], response.data[10], response.data[11], response.data[12], response.data[13], response.data[14], response.data[15]);

            longFAPrequest get_name;
            get_name.init(device_index, feature_index, LOGITECH_CMD_DEVICE_NAME_TYPE_GET_DEVICE_NAME);
            while(device_name.length() < name_length)
            {
                get_name.data[0] = (uint8_t)device_name.length();   //This sets the character index to get from the device
                // Name replies carry characters, not an echoed index.
                if(sendLightingRequest(dev_use2, get_name, response, false, LOGITECH_QUERY_DEADLINE_MS, false) < 0)
                {
                    device_name.clear();
                    return(0);
                }
                std::string temp((char *)&response.data, strnlen((char *)&response.data, sizeof(response.data)));
                if(temp.empty())
                {
                    break;
                }
                device_name.append(temp);
                LOG_DEBUG("[%s] Get Name %02i - %02X %02X %02X %02X %02X %02X %02X %02X   %02X %02X %02X %02X %02X %02X %02X %02X", device_name.c_str(), device_name.length(),
                    response.data[0], response.data[1],  response.data[2],  response.data[3],  response.data[4],  response.data[5],  response.data[6],  response.data[7],
                    response.data[8], response.data[9], response.data[10], response.data[11], response.data[12], response.data[13], response.data[14], response.data[15]);
            }

            get_name.init(device_index, feature_index, LOGITECH_CMD_DEVICE_NAME_TYPE_GET_TYPE);
            if(sendLightingRequest(dev_use2, get_name, response, false, LOGITECH_QUERY_DEADLINE_MS, false) < 0)
            {
                device_name.clear();
                return(0);
            }
            logitech_device_type = response.data[0];
            LOG_DEBUG("[%s] Get Type %02i - %02X %02X %02X %02X %02X %02X %02X %02X   %02X %02X %02X %02X %02X %02X %02X %02X", device_name.c_str(), logitech_device_type,
                response.data[0], response.data[1],  response.data[2],  response.data[3],  response.data[4],  response.data[5],  response.data[6],  response.data[7],
                response.data[8], response.data[9], response.data[10], response.data[11], response.data[12], response.data[13], response.data[14], response.data[15]);
        }
    }

    return((int)device_name.length());
}

void logitech_device::getRGBconfig()
{
    /*-----------------------------------------------------------------*\
    | Check the usage map for usage2 (0x11 Long FAP Message)            |
    |   Then use it to get the name for this device                     |
    \*-----------------------------------------------------------------*/
    hid_device* dev_use2    = getDevice(2);
    uint16_t feature_page   = getFeaturePage(RGB_feature_index);
    uint8_t led_response    = 0;
    uint8_t led_counter     = 0;

    if(dev_use2)
    {
        /*-----------------------------------------------------------------*\
        | Create a buffer for reads                                         |
        \*-----------------------------------------------------------------*/
        blankFAPmessage response;
        response.init();

        longFAPrequest get_count;
        get_count.init(device_index, RGB_feature_index, LOGITECH_CMD_RGB_EFFECTS_GET_COUNT);

        if(feature_page == LOGITECH_HIDPP_PAGE_RGB_EFFECTS1)
        {
            /*-------------------------------------------------------------*\
            | Each query is paired with its own reply within a deadline,    |
            | as for 0x8071. The Powerplay mat uses this page, and is set   |
            | up again by every rescan, including automatic ones.           |
            \*-------------------------------------------------------------*/
            if(sendLightingRequest(dev_use2, get_count, response, false, LOGITECH_QUERY_DEADLINE_MS, false) < 0)
            {
                LOG_DEBUG("[%s] FP8070 - No LED count reply", device_name.c_str());
                return;
            }
            LOG_DEBUG("[%s] FP8070 - LED Count - %02X :   %04X %04X %04X %04X   %02X %02X %02X %02X %02X %02X %02X", device_name.c_str(),
                response.data[0], (response.data[1] << 8 | response.data[2]), (response.data[3] << 8 | response.data[4]), (response.data[5] << 8 | response.data[6]),
                (response.data[7] << 8 | response.data[8]), response.data[9], response.data[10], response.data[11], response.data[12], response.data[13], response.data[14], response.data[15]);

            led_response = response.data[0];

            get_count.feature_command = LOGITECH_CMD_RGB_EFFECTS_GET_INFO;
            for(size_t i = 0; i < led_response; i++)
            {
                get_count.data[0] = (uint8_t)i;
                if(sendLightingRequest(dev_use2, get_count, response, false, LOGITECH_QUERY_DEADLINE_MS, false) < 0)
                {
                    LOG_DEBUG("[%s] FP8070 - No LED %02i reply", device_name.c_str(), i);
                    leds.clear();
                    return;
                }
                LOG_DEBUG("[%s] FP8070 - LED %02i - %02X %02X %02X %02X %02X %02X %02X %02X   %02X %02X %02X %02X %02X %02X %02X %02X", device_name.c_str(), get_count.data[0],
                    response.data[0], response.data[1],  response.data[2],  response.data[3],  response.data[4],  response.data[5],  response.data[6],  response.data[7],
                    response.data[8], response.data[9], response.data[10], response.data[11], response.data[12], response.data[13], response.data[14], response.data[15]);
                if(response.data[0] != 0x10 && response.data[1] != 0x02)
                {
                    logitech_led new_led;

                    new_led.location    = response.data[1] << 8 | response.data[2];
                    new_led.fx_count    = response.data[3];

                    for(uint8_t i = 0; i < new_led.fx_count; i++)
                    {
                        blankFAPmessage fx_response;
                        fx_response.init();

                        longFAPrequest get_effect;
                        get_effect.init(device_index, RGB_feature_index, LOGITECH_CMD_RGB_EFFECTS_GET_CONTROL);

                        get_effect.data[0] = get_count.data[0];
                        get_effect.data[1] = i;
                        if(sendLightingRequest(dev_use2, get_effect, fx_response, false, LOGITECH_QUERY_DEADLINE_MS, false) < 0)
                        {
                            LOG_DEBUG("[%s] FP8070 - No LED %02i effect %02X reply", device_name.c_str(), get_count.data[0], i);
                            leds.clear();
                            return;
                        }
                        LOG_DEBUG("[%s] FP8070 - LED %02i Effect %02X - %02X %02X %02X %02X %02X %02X %02X %02X   %02X %02X %02X %02X %02X %02X %02X %02X", device_name.c_str(), get_count.data[0], i,
                            fx_response.data[0], fx_response.data[1],  fx_response.data[2],  fx_response.data[3],  fx_response.data[4],  fx_response.data[5],  fx_response.data[6],  fx_response.data[7],
                            fx_response.data[8], fx_response.data[9], fx_response.data[10], fx_response.data[11], fx_response.data[12], fx_response.data[13], fx_response.data[14], fx_response.data[15]);

                        logitech_fx new_fx;

                        new_fx.index    = i;
                        new_fx.mode     = static_cast<LOGITECH_DEVICE_MODE>(fx_response.data[2] << 8 | fx_response.data[3]);
                        new_fx.speed    = fx_response.data[6] << 8 | fx_response.data[7];

                        new_led.fx.push_back(new_fx);
                    }

                    leds.emplace(response.data[0], new_led);
                }
            }
        }
        else if(feature_page == LOGITECH_HIDPP_PAGE_RGB_EFFECTS2)
        {
            get_count.data[0] = 0xFF;
            get_count.data[1] = 0xFF;
            get_count.data[2] = 0;
            get_count.data[3] = 0;
            get_count.data[4] = 0;

            if(sendLightingRequest(dev_use2, get_count, response, true, LOGITECH_QUERY_DEADLINE_MS, false) < 0)
            {
                LOG_DEBUG("[%s] FP8071 - No device info reply", device_name.c_str());
                return;
            }
            LOG_DEBUG("[%s] FP8071 - LED Count - %04X :   %02X %04X %04X %04X %04X   %02X %02X %02X %02X %02X %02X %02X", device_name.c_str(),
                (response.data[1] << 8 | response.data[2]), response.data[0], (response.data[1] << 8 | response.data[2]), (response.data[3] << 8 | response.data[4]), (response.data[5] << 8 | response.data[6]),
                (response.data[7] << 8 | response.data[8]), response.data[9], response.data[10], response.data[11], response.data[12], response.data[13], response.data[14], response.data[15]);

            led_response = (response.data[1] << 8 | response.data[2]);
            for(size_t i = 0; i < led_response; i++)
            {
                get_count.data[0] = (uint8_t)i;
                get_count.data[1] = 0xFF;
                get_count.data[2] = 0;

                if(sendLightingRequest(dev_use2, get_count, response, true, LOGITECH_QUERY_DEADLINE_MS, false) < 0)
                {
                    LOG_DEBUG("[%s] FP8071 - No cluster %02i reply", device_name.c_str(), i);
                    leds.clear();
                    return;
                }
                LOG_DEBUG("[%s] FP8071 - LED %02i - %02X %02X %02X %02X %02X %02X %02X %02X   %02X %02X %02X %02X %02X %02X %02X %02X", device_name.c_str(), i,
                    response.data[0], response.data[1],  response.data[2],  response.data[3],  response.data[4],  response.data[5],  response.data[6],  response.data[7],
                    response.data[8], response.data[9], response.data[10], response.data[11], response.data[12], response.data[13], response.data[14], response.data[15]);

                logitech_led new_led;

                new_led.location    = response.data[2] << 8 | response.data[3];
                new_led.fx_count    = response.data[4];

                for(uint8_t i = 0; i < new_led.fx_count; i++)
                {
                    blankFAPmessage fx_response;
                    fx_response.init();

                    longFAPrequest get_effect;
                    get_effect.init(device_index, RGB_feature_index, LOGITECH_CMD_RGB_EFFECTS_GET_COUNT);

                    get_effect.data[0] = get_count.data[0];
                    get_effect.data[1] = i;
                    if(sendLightingRequest(dev_use2, get_effect, fx_response, true, LOGITECH_QUERY_DEADLINE_MS, false) < 0)
                    {
                        LOG_DEBUG("[%s] FP8071 - No cluster %02i effect %02X reply", device_name.c_str(), get_count.data[0], i);
                        leds.clear();
                        return;
                    }
                    LOG_DEBUG("[%s] FP8071 - LED %02i Effect %02X - %02X %02X %02X %02X %02X %02X %02X %02X   %02X %02X %02X %02X %02X %02X %02X %02X", device_name.c_str(), get_count.data[0], i,
                        fx_response.data[0], fx_response.data[1],  fx_response.data[2],  fx_response.data[3],  fx_response.data[4],  fx_response.data[5],  fx_response.data[6],  fx_response.data[7],
                        fx_response.data[8], fx_response.data[9], fx_response.data[10], fx_response.data[11], fx_response.data[12], fx_response.data[13], fx_response.data[14], fx_response.data[15]);

                    logitech_fx new_fx;

                    new_fx.index    = i;
                    new_fx.mode     = static_cast<LOGITECH_DEVICE_MODE>(fx_response.data[2] << 8 | fx_response.data[3]);
                    new_fx.speed    = fx_response.data[6] << 8 | fx_response.data[7];

                    new_led.fx.push_back(new_fx);
                }

                leds.emplace(response.data[0], new_led);
            }
            /*-----------------------------------------------------------------*\
            | Set the config to SW control mode. initialiseDevice() already     |
            | holds the shared receiver mutex.                                  |
            \*-----------------------------------------------------------------*/
            longFAPrequest claim;
            blankFAPmessage claim_response;
            claim.init(device_index, RGB_feature_index, LOGITECH_FP8071_CONTROL);
            claim.data[0] = 1;
            claim.data[1] = 3; // RGB clusters and power modes.
            claim.data[2] = 5; // Effect-sync and idle-timeout events.
            sendLightingRequest(dev_use2, claim, claim_response, true);
        }

        /*get_count.feature_command = LOGITECH_CMD_RGB_EFFECTS_GET_STATE;
        for(std::size_t i = 0; i < feature_count; i++ )
        {
            get_count.data[0] = i;
            result = hid_write(dev_use2, get_count.buffer, get_count.size());
            result = hid_read_timeout(dev_use2, response.buffer, response.size(), LOGITECH_PROTOCOL_TIMEOUT);
        }

        get_count.feature_command = LOGITECH_CMD_RGB_EFFECTS_GET_CONFIG;
        for(std::size_t i = 0; i < feature_count; i++ )
        {
            get_count.data[0] = i;
            result = hid_write(dev_use2, get_count.buffer, get_count.size());
            result = hid_read_timeout(dev_use2, response.buffer, response.size(), LOGITECH_PROTOCOL_TIMEOUT);
        }*/
    }

    LOG_DEBUG("[%s] led_response returned %i led_counter returned %i : setting controller to %i LED%s", device_name.c_str(), led_response, led_counter, leds.size(), ((leds.size() == 1) ? "" : "s"));
}

int logitech_device::sendLightingRequest(hid_device* dev, longFAPrequest& request, blankFAPmessage& response, bool match_selector, int deadline_ms, bool warn_on_timeout)
{
    // Discard queued replies from earlier transactions. The shared receiver
    // lock means no sibling has an in-flight request on this handle.
    for(int queued = 0; ; queued++)
    {
        const int drained = hid_read_timeout(dev, response.buffer, response.size(), 0);
        if(drained == 0) break;
        if(queued == 64)
        {
            LOG_WARNING("[%s] Lighting input queue did not drain", device_name.c_str());
            return -1;
        }
        if(drained < 0)
        {
            LOG_WARNING("[%s] Lighting HID queue read failed", device_name.c_str());
            return -1;
        }
    }
    // Match the newer OpenRGB HIDPP20 driver's software identity. Zero is
    // reserved for events; other applications use their own nonzero IDs.
    request.feature_command = (request.feature_command & 0xF0) | 0x07;
    response.init();
    if(hid_write(dev, request.buffer, request.size()) != request.size())
    {
        LOG_WARNING("[%s] Lighting HID write failed", device_name.c_str());
        return -1;
    }

    // A post-wake wireless color reply took about 487 ms in hardware testing.
    // Keep lighting transactions bounded without rejecting that valid reply.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(deadline_ms);
    while(std::chrono::steady_clock::now() < deadline)
    {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        if(remaining <= 0) break;
        response.init();
        int result = hid_read_timeout(dev, response.buffer, response.size(), static_cast<int>(remaining));
        if(result < 0)
        {
            LOG_WARNING("[%s] Lighting HID read failed", device_name.c_str());
            return -1;
        }
        if(result < 4 || response.device_index != request.device_index ||
           (response.report_id != LOGITECH_LONG_MESSAGE && response.report_id != LOGITECH_SHORT_MESSAGE))
        {
            continue;
        }
        if((response.feature_index == 0xFF || response.feature_index == 0x8F) && result >= 7 &&
           response.feature_command == request.feature_index && response.data[0] == request.feature_command)
        {
            LOG_WARNING("[%s] Lighting HID++ error %02X for %02X/%02X",
                        device_name.c_str(), response.data[1], request.feature_index, request.feature_command);
            return -1;
        }
        if(response.feature_index != request.feature_index || response.feature_command != request.feature_command)
        {
            continue;
        }
        const int report_size = response.report_id == LOGITECH_SHORT_MESSAGE
                              ? LOGITECH_SHORT_MESSAGE_LEN : LOGITECH_LONG_MESSAGE_LEN;
        if(result < report_size)
        {
            LOG_WARNING("[%s] Truncated lighting reply (%i bytes)", device_name.c_str(), result);
            return -1;
        }
        if(match_selector && response.data[0] != request.data[0])
        {
            continue; // 0x8071 get/set share a function but echo this selector.
        }
        return result;
    }
    if(warn_on_timeout)
    {
        LOG_WARNING("[%s] No matching lighting reply for %02X/%02X before timeout",
                    device_name.c_str(), request.feature_index, request.feature_command);
    }
    return -1;
}

int logitech_device::ensure8071Control(hid_device* dev)
{
    // Re-query actual state: firmware or another host can release our claim
    // after detection. Do not reset a claim that is already held.
    longFAPrequest request;
    blankFAPmessage response;
    request.init(device_index, RGB_feature_index, LOGITECH_FP8071_CONTROL);
    int result = sendLightingRequest(dev, request, response, true);
    if(result < 0) return result;
    if(response.data[0] != 0) return -1;
    if((response.data[1] & 3) != 3)
    {
        request.data[0] = 1;
        request.data[1] = 3; // RGB clusters and power modes.
        request.data[2] = 5; // Use the same event flags as detection.
        result = sendLightingRequest(dev, request, response, true);
        if(result < 0) return result;
        request.init(device_index, RGB_feature_index, LOGITECH_FP8071_CONTROL);
        result = sendLightingRequest(dev, request, response, true);
        if(result < 0) return result;
        if(response.data[0] != 0 || (response.data[1] & 3) != 3)
        {
            LOG_WARNING("[%s] Software lighting control was not acquired", device_name.c_str());
            return -1;
        }
    }
    return result;
}

int logitech_device::prepare8071Lighting(hid_device* dev)
{
    int result = ensure8071Control(dev);
    if(result < 0) return result;
    longFAPrequest request;
    blankFAPmessage response;
    request.init(device_index, RGB_feature_index, LOGITECH_FP8071_PWR_MODE);
    result = sendLightingRequest(dev, request, response, true);
    if(result < 0) return result;
    if(response.data[0] != 0 || response.data[1] < 1 || response.data[1] > 3) return -1;
    if(response.data[1] != 1)
    {
        request.data[0] = 1;
        request.data[1] = 1; // An explicit color command wakes the RGB engine.
        result = sendLightingRequest(dev, request, response, true);
        // A failed ACK does not prove the device ignored the power write.
        // Preserve the guard for the next update, including an immediate
        // LED update following a failed GUI mode change.
        rgb_ready_after = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        if(result < 0) return result;
    }

    if(rgb_ready_after != std::chrono::steady_clock::time_point{})
    {
        // A G502 through Powerplay ACKed immediate post-wake frames without
        // displaying them, including with the vendor lighting service off.
        // Single frames sent after one second worked in repeated trials.
        // Power readback is not a render-ready signal. This bounded interval
        // is an empirical accommodation, not a documented firmware deadline.
        LOG_DEBUG("[%s] Waiting for RGB engine after power recovery", device_name.c_str());
        std::this_thread::sleep_until(rgb_ready_after);

        // Another host or firmware may change state during the interval.
        // Check again under the same shared receiver lock before painting.
        request.init(device_index, RGB_feature_index, LOGITECH_FP8071_PWR_MODE);
        result = sendLightingRequest(dev, request, response, true);
        if(result < 0) return result;
        if(response.data[0] != 0 || response.data[1] != 1)
        {
            LOG_WARNING("[%s] RGB power changed during wake settling", device_name.c_str());
            return -1;
        }
        result = ensure8071Control(dev);
        if(result < 0) return result;
        rgb_ready_after = {};
    }
    return result;
}

int logitech_device::setDirectMode(bool direct)
{
    hid_device* dev = getDevice(2);
    if(!dev) return -1;
    std::unique_lock<std::mutex> guard;
    if(mutex) guard = std::unique_lock<std::mutex>(*mutex);
    const uint16_t page = getFeaturePage(RGB_feature_index);
    if(page == LOGITECH_HIDPP_PAGE_RGB_EFFECTS2)
    {
        // On 0x8071 fn8 controls RGB power, not software ownership. All
        // host-selected effects require fn5 ownership, including Static.
        return prepare8071Lighting(dev);
    }
    if(page != LOGITECH_HIDPP_PAGE_RGB_EFFECTS1) return -1;
    longFAPrequest request;
    blankFAPmessage response;
    request.init(device_index, RGB_feature_index, LOGITECH_FP8070_SET_SW_CTL);
    request.data[0] = direct ? 1 : 0;
    request.data[1] = request.data[0];
    return sendLightingRequest(dev, request, response);
}

int logitech_device::setMode(uint8_t mode, uint16_t speed, uint8_t zone, uint8_t red, uint8_t green, uint8_t blue, uint8_t brightness)
{
    hid_device* dev = getDevice(2);
    const uint16_t page = getFeaturePage(RGB_feature_index);
    const auto led = leds.find(zone);
    if(!dev || led == leds.end() || mode >= led->second.fx.size() ||
       (page != LOGITECH_HIDPP_PAGE_RGB_EFFECTS1 && page != LOGITECH_HIDPP_PAGE_RGB_EFFECTS2))
    {
        return -1;
    }
    // Both the mat and mouse use this handle. Keep the entire claim/power/
    // color transaction serialized, not just individual writes.
    std::unique_lock<std::mutex> guard;
    if(mutex) guard = std::unique_lock<std::mutex>(*mutex);
    const bool fp8070 = page == LOGITECH_HIDPP_PAGE_RGB_EFFECTS1;
    if(!fp8070 && prepare8071Lighting(dev) < 0) return -1;

    longFAPrequest request;
    blankFAPmessage response;
    request.init(device_index, RGB_feature_index,
                 fp8070 ? static_cast<uint8_t>(LOGITECH_FP8070_SET_EFFECT) : static_cast<uint8_t>(LOGITECH_FP8071_SET_LED_EFFECT));
    request.data[0] = zone;
    request.data[1] = mode;
    request.data[2] = red;
    request.data[3] = green;
    request.data[4] = blue;
    request.data[12] = fp8070 ? 0 : 1; // 0x8071 volatile, full-power effect.
    speed *= 100;
    switch(led->second.fx[mode].mode)
    {
        case LOGITECH_DEVICE_LED_ON:
            // Select the explicit no-ramp static parameter, also used by
            // the HIDPP20 controller, instead of inheriting firmware defaults.
            if(!fp8070) request.data[5] = 2;
            break;
        case LOGITECH_DEVICE_LED_SPECTRUM:
            request.data[7] = speed >> 8;
            request.data[8] = speed & 0xFF;
            request.data[9] = brightness;
            break;
        case LOGITECH_DEVICE_LED_BREATHING:
            request.data[5] = speed >> 8;
            request.data[6] = speed & 0xFF;
            request.data[8] = brightness;
            break;
        default:
            break;
    }
    const int result = sendLightingRequest(dev, request, response);
    LOG_DEBUG("[%s] LED command: zone=%i mode=%i RGB=%02X%02X%02X request=%02X/%02X/%02X reply=%02X/%02X/%02X bytes=%i",
              device_name.c_str(), zone, mode, red, green, blue,
              request.device_index, request.feature_index, request.feature_command,
              response.device_index, response.feature_index, response.feature_command, result);
    return result;
}

int logitech_device::readRgbPowerMode(int deadline_ms)
{
    hid_device* dev = getDevice(2);
    if(!dev || RGB_feature_index == 0) return -1;
    if(getFeaturePage(RGB_feature_index) != LOGITECH_HIDPP_PAGE_RGB_EFFECTS2) return -2;
    std::unique_lock<std::mutex> guard;
    if(mutex) guard = std::unique_lock<std::mutex>(*mutex);
    longFAPrequest request;
    blankFAPmessage response;
    request.init(device_index, RGB_feature_index, LOGITECH_FP8071_PWR_MODE);
    // 1 full RGB, 2 power save, 3 off. A sleeping mouse does not answer.
    if(sendLightingRequest(dev, request, response, true, deadline_ms, false) < 0) return -1;
    return response.data[1];
}

int logitech_device::readSoftwareControl(int deadline_ms)
{
    hid_device* dev = getDevice(2);
    if(!dev || RGB_feature_index == 0) return -1;
    if(getFeaturePage(RGB_feature_index) != LOGITECH_HIDPP_PAGE_RGB_EFFECTS2) return -2;
    std::unique_lock<std::mutex> guard;
    if(mutex) guard = std::unique_lock<std::mutex>(*mutex);
    longFAPrequest request;
    blankFAPmessage response;
    request.init(device_index, RGB_feature_index, LOGITECH_FP8071_CONTROL);
    // A sleeping mouse does not answer; that is expected, not a warning.
    if(sendLightingRequest(dev, request, response, true, deadline_ms, false) < 0) return -1;
    return response.data[1];
}

uint8_t logitech_device::set8071TimeoutControl(uint8_t /*control*/)
{
    int result = 0;

    /*-----------------------------------------------------------------*\
    | Check the usage map for usage2 (0x11 Long FAP Message)            |
    |   then set the device into direct mode via register 0x80          |
    \*-----------------------------------------------------------------*/
    hid_device* dev_use2 = getDevice(2);

    if(dev_use2)
    {
        /*-----------------------------------------------------------------*\
        | Create a buffer for reads                                         |
        \*-----------------------------------------------------------------*/
        blankFAPmessage response;
        response.init();

        /*-----------------------------------------------------------------*\
        | Turn the direct mode on or off via the RGB_feature_index          |
        \*-----------------------------------------------------------------*/
        longFAPrequest set_control;
        set_control.init(device_index, RGB_feature_index, LOGITECH_FP8071_PWR_CFG);
        set_control.data[0] = 1; //1;
        set_control.data[3] = 0; //0x3C;        //Inactive Lighting timeout MSB
        set_control.data[4] = 5; //0x3C;       //Inactive Lighting timeout LSB
        set_control.data[5] = 0; //1;           //Lights off timeout MSB
        set_control.data[6] = 20; //0x2C;        //Lights off timeout LSB

        /*-----------------------------------------------------*\
        | Send packet                                           |
        | This code has to be protected to avoid crashes when   |
        | this is called at the same time to change a powerplay |
        | mat and its paired wireless mouse leds. It will       |
        | happen when using effects engines with high framerate |
        \*-----------------------------------------------------*/
        if(mutex)
        {
            std::lock_guard<std::mutex> guard(*mutex);

            result = hid_write(dev_use2, set_control.buffer, set_control.size());
            result = hid_read_timeout(dev_use2, response.buffer, response.size(), LOGITECH_PROTOCOL_TIMEOUT);
        }
        else
        {
            result = hid_write(dev_use2, set_control.buffer, set_control.size());
            result = hid_read_timeout(dev_use2, response.buffer, response.size(), LOGITECH_PROTOCOL_TIMEOUT);
        }
    }
    return(result);
}
