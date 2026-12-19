/*---------------------------------------------------------*\
| LogitechControllerDetect.cpp                              |
|                                                           |
|   Detector for Logitech devices                           |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include <algorithm>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <hidapi.h>
#include "Detector.h"
#include "ResourceManager.h"
#include "LogManager.h"
#include "LogitechProtocolCommon.h"
#include "LogitechLightspeedReceiverWatcher.h"
#include "HIDDetection.h"
#include "DeviceTiming.h"
#ifdef _WIN32
#include "LightspeedNotifications_Windows.h"
#endif
#include "ProfileManager.h"
#include "SettingsManager.h"
#include "LogitechG203LController.h"
#include "LogitechG213Controller.h"
#include "LogitechG560Controller.h"
#include "LogitechG600Controller.h"
#include "LogitechG933Controller.h"
#include "LogitechG810Controller.h"
#include "LogitechGProKeyboardController.h"
#include "LogitechG910Controller.h"
#include "LogitechG815Controller.h"
#include "LogitechG915Controller.h"
#include "LogitechGLightsyncController.h"
#include "LogitechLightspeedController.h"
#include "LogitechX56Controller.h"
#include "RGBController_LogitechG203L.h"
#include "RGBController_LogitechG213.h"
#include "RGBController_LogitechG560.h"
#include "RGBController_LogitechG600.h"
#include "RGBController_LogitechG933.h"
#include "RGBController_LogitechG810.h"
#include "RGBController_LogitechGProKeyboard.h"
#include "RGBController_LogitechG910.h"
#include "RGBController_LogitechG815.h"
#include "RGBController_LogitechG915.h"
#include "RGBController_LogitechGLightsync.h"
#include "RGBController_LogitechGLightsync1zone.h"
#include "RGBController_LogitechLightspeed.h"
#include "RGBController_LogitechGPowerPlay.h" // Linux-only
#include "RGBController_LogitechX56.h"
#include "LogitechHIDPP20Controller.h"
#include "RGBController_LogitechHIDPP20.h"

using namespace std::chrono_literals;

/*-----------------------------------------------------*\
| Logitech vendor ID                                    |
\*-----------------------------------------------------*/
#define LOGITECH_VID                                0x046D

/*-----------------------------------------------------*\
| Keyboard product IDs                                  |
\*-----------------------------------------------------*/
#define LOGITECH_G213_PID                           0xC336
#define LOGITECH_G512_PID                           0xC342
#define LOGITECH_G512_RGB_PID                       0xC33C
#define LOGITECH_G610_1_PID                         0xC333
#define LOGITECH_G610_2_PID                         0xC338
#define LOGITECH_G810_1_PID                         0xC331
#define LOGITECH_G810_2_PID                         0xC337
#define LOGITECH_G813_PID                           0xC232
#define LOGITECH_G815_PID                           0xC33F
#define LOGITECH_G915_WIRED_PID                     0xC33E
#define LOGITECH_G915_RECEIVER_PID                  0xC541
#define LOGITECH_G915_RECEIVER_2_PID                0xC547
#define LOGITECH_G915TKL_WIRED_PID                  0xC343
#define LOGITECH_G915TKL_RECEIVER_PID               0xC545
#define LOGITECH_G910_ORION_SPARK_PID               0xC32B
#define LOGITECH_G910_PID                           0xC335
#define LOGITECH_GPRO_KEYBOARD_1_PID                0xC339

/*-----------------------------------------------------*\
| Mouse product IDs                                     |
\*-----------------------------------------------------*/
#define LOGITECH_G203_PID                           0xC084
#define LOGITECH_G203_LIGHTSYNC_PID                 0xC092
#define LOGITECH_G203_LIGHTSYNC_PID_2               0xC09D
#define LOGITECH_G303_PID                           0xC080
#define LOGITECH_G403_PID                           0xC083
#define LOGITECH_G403_HERO_PID                      0xC08F
#define LOGITECH_G403_LIGHTSPEED_PID                0xC082
#define LOGITECH_G502_PROTEUS_SPECTRUM_PID          0xC332
#define LOGITECH_G502_HERO_PID                      0xC08B
#define LOGITECH_G502_LIGHTSPEED_PID                0xC08D
#define LOGITECH_G502_X_PLUS_PID                    0xC095
#define LOGITECH_G515_LS_TKL_PID                    0xC355
#define LOGITECH_G522_LIGHTSPEED_USB_PID            0x0B19
#define LOGITECH_G522_LIGHTSPEED_DONGLE_PID         0x0B18
#define LOGITECH_G600_PID                           0xC24A
#define LOGITECH_G703_LIGHTSPEED_PID                0xC087
#define LOGITECH_G703_HERO_LIGHTSPEED_PID           0xC090
#define LOGITECH_G900_LIGHTSPEED_PID                0xC081
#define LOGITECH_G903_LIGHTSPEED_PID                0xC086
#define LOGITECH_G903_LIGHTSPEED_HERO_PID           0xC091
#define LOGITECH_G_PRO_PID                          0xC085
#define LOGITECH_G_PRO_HERO_PID                     0xC08C
#define LOGITECH_G_PRO_WIRELESS_PID                 0xC088

/*-----------------------------------------------------*\
| Mousemat product IDs                                  |
\*-----------------------------------------------------*/
#define LOGITECH_G_LIGHTSPEED_POWERPLAY_PID         0xC53A

/*-----------------------------------------------------*\
| Speaker product IDs                                   |
\*-----------------------------------------------------*/
#define LOGITECH_G560_PID                           0x0A78

/*-----------------------------------------------------*\
| Headset product IDs                                   |
\*-----------------------------------------------------*/
#define LOGITECH_G633_PID                           0x0A5C
#define LOGITECH_G635_PID                           0x0A89
#define LOGITECH_G733_PID                           0x0AB5
#define LOGITECH_G733_2_PID                         0x0AFE
#define LOGITECH_G733_3_PID                         0x0B1F
#define LOGITECH_G933_PID                           0x0A5B
#define LOGITECH_G935_PID                           0x0A87

/*-----------------------------------------------------*\
| Unifying Device IDs (Including Lightspeed receivers)  |
|   NB: Not used but preserved for debugging            |
\*-----------------------------------------------------*/
#define LOGITECH_G_UNIFYING_RECEIVER_1_PID          0xC52B
#define LOGITECH_G_NANO_RECEIVER_PID                0xC52F
#define LOGITECH_G_G700_RECEIVER_PID                0xC531
#define LOGITECH_G_UNIFYING_RECEIVER_2_PID          0xC532
#define LOGITECH_G_G602_RECEIVER_PID                0xC537

#define LOGITECH_G_LIGHTSPEED_RECEIVER_PID          0xC539
#define LOGITECH_G403_LIGHTSPEED_VIRTUAL_PID        0x405D
#define LOGITECH_G502_LIGHTSPEED_VIRTUAL_PID        0x407F
#define LOGITECH_G703_LIGHTSPEED_VIRTUAL_PID        0x4070
#define LOGITECH_G703_HERO_LIGHTSPEED_VIRTUAL_PID   0x4086
#define LOGITECH_G900_LIGHTSPEED_VIRTUAL_PID        0x4053
#define LOGITECH_G903_LIGHTSPEED_VIRTUAL_PID        0x4067
#define LOGITECH_G903_LIGHTSPEED_VIRTUAL_HERO_PID   0x4087
#define LOGITECH_G_PRO_WIRELESS_VIRTUAL_PID         0x4079
#define LOGITECH_POWERPLAY_MAT_VIRTUAL_PID          0x405F
#define LOGITECH_G502_X_PLUS_LIGHTSPEED_VIRTUAL_PID 0x4099
#define LOGITECH_G515_LS_TKL_LIGHTSPEED_VIRTUAL_PID 0x40B4

/*-----------------------------------------------------*\
| Joystick product IDs                                  |
\*-----------------------------------------------------*/
#define LOGITECH_X56_VID                            0x0738
#define LOGITECH_X56_JOYSTICK_PID                   0x2221
#define LOGITECH_X56_THROTTLE_PID                   0xA221

/*-----------------------------------------------------*\
| Logitech Keyboards                                    |
\*-----------------------------------------------------*/
void DetectLogitechKeyboardG213(hid_device_info* info, const std::string& name)
{
    hid_device* dev = hid_open_path(info->path);

    if(dev)
    {
        LogitechG213Controller*     controller     = new LogitechG213Controller(dev, info->path, name);
        RGBController_LogitechG213* rgb_controller = new RGBController_LogitechG213(controller);

        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
}

void DetectLogitechKeyboardG810(hid_device_info* info, const std::string& name)
{
    /*-------------------------------------------------------------------------------------------------*\
    | Logitech keyboards use two different usages, one for 20-byte packets and one for 64-byte packets  |
    | Usage 0x0602 for 20 byte, usage 0x0604 for 64 byte, both are on usage page 0xFF43                 |
    \*-------------------------------------------------------------------------------------------------*/
#ifdef USE_HID_USAGE
    hid_device* dev_usage_0x0602 = nullptr;
    hid_device* dev_usage_0x0604 = nullptr;
    hid_device_info* info_temp = info;

    while(info_temp)
    {
        if(info_temp->vendor_id        == info->vendor_id           // constant LOGITECH_VID
        && info_temp->product_id       == info->product_id          // NON-constant
        && info_temp->interface_number == info->interface_number    // constant 1
        && info_temp->usage_page       == info->usage_page)         // constant 0xFF43
        {
            if(info_temp->usage == 0x0602)
            {
                dev_usage_0x0602 = hid_open_path(info_temp->path);
            }
            else if(info_temp->usage == 0x0604)
            {
                dev_usage_0x0604 = hid_open_path(info_temp->path);
            }
        }
        if(dev_usage_0x0602 && dev_usage_0x0604)
        {
            break;
        }
        info_temp = info_temp->next;
    }
    if(dev_usage_0x0602 && dev_usage_0x0604)
    {
        LogitechG810Controller*     controller     = new LogitechG810Controller(dev_usage_0x0602, dev_usage_0x0604, name);
        RGBController_LogitechG810* rgb_controller = new RGBController_LogitechG810(controller);

        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
    else
    {
        // Not all of them could be opened, do some cleanup
        hid_close(dev_usage_0x0602);
        hid_close(dev_usage_0x0604);
    }
#else
    hid_device* dev = hid_open_path(info->path);

    if(dev)
    {
        LogitechG810Controller*     controller     = new LogitechG810Controller(dev, dev, name);
        RGBController_LogitechG810* rgb_controller = new RGBController_LogitechG810(controller);

        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
#endif
}

void DetectLogitechKeyboardG910(hid_device_info* info, const std::string& name)
{
    /*-------------------------------------------------------------------------------------------------*\
    | Logitech keyboards use two different usages, one for 20-byte packets and one for 64-byte packets  |
    | Usage 0x0602 for 20 byte, usage 0x0604 for 64 byte, both are on usage page 0xFF43                 |
    \*-------------------------------------------------------------------------------------------------*/
#ifdef USE_HID_USAGE
    hid_device* dev_usage_0x0602 = nullptr;
    hid_device* dev_usage_0x0604 = nullptr;
    hid_device_info* info_temp = info;

    while(info_temp)
    {
        if(info_temp->vendor_id        == info->vendor_id           // constant LOGITECH_VID
        && info_temp->product_id       == info->product_id          // NON-constant
        && info_temp->interface_number == info->interface_number    // constant 1
        && info_temp->usage_page       == info->usage_page)         // constant 0xFF43
        {
            if(info_temp->usage == 0x0602)
            {
                dev_usage_0x0602 = hid_open_path(info_temp->path);
            }
            else if(info_temp->usage == 0x0604)
            {
                dev_usage_0x0604 = hid_open_path(info_temp->path);
            }
        }
        if(dev_usage_0x0602 && dev_usage_0x0604)
        {
            break;
        }
        info_temp = info_temp->next;
    }
    if(dev_usage_0x0602 && dev_usage_0x0604)
    {
        LogitechG910Controller*     controller     = new LogitechG910Controller(dev_usage_0x0602, dev_usage_0x0604, name);
        RGBController_LogitechG910* rgb_controller = new RGBController_LogitechG910(controller);

        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
    else
    {
        // Not all of them could be opened, do some cleanup
        hid_close(dev_usage_0x0602);
        hid_close(dev_usage_0x0604);
    }
#else
    hid_device* dev = hid_open_path(info->path);

    if(dev)
    {
        LogitechG910Controller*     controller     = new LogitechG910Controller(dev, dev, name);
        RGBController_LogitechG910* rgb_controller = new RGBController_LogitechG910(controller);

        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
#endif
}

void DetectLogitechKeyboardG815(hid_device_info* info, const std::string& name)
{
    /*-------------------------------------------------------------------------------------------------*\
    | Logitech keyboards use two different usages, one for 20-byte packets and one for 64-byte packets  |
    | Usage 0x0602 for 20 byte, usage 0x0604 for 64 byte, both are on usage page 0xFF43                 |
    \*-------------------------------------------------------------------------------------------------*/
#ifdef USE_HID_USAGE
    hid_device* dev_usage_0x0602 = nullptr;
    hid_device* dev_usage_0x0604 = nullptr;
    hid_device_info* info_temp = info;

    while(info_temp)
    {
        if(info_temp->vendor_id        == info->vendor_id           // constant LOGITECH_VID
        && info_temp->product_id       == info->product_id          // NON-constant
        && info_temp->interface_number == info->interface_number    // constant 1
        && info_temp->usage_page       == info->usage_page)         // constant 0xFF43
        {
            if(info_temp->usage == 0x0602)
            {
               dev_usage_0x0602 = hid_open_path(info_temp->path);
            }
            else if(info_temp->usage == 0x0604)
            {
                dev_usage_0x0604 = hid_open_path(info_temp->path);
            }
        }
        if(dev_usage_0x0602 && dev_usage_0x0604)
        {
            break;
        }
        info_temp = info_temp->next;
    }
    if(dev_usage_0x0602 && dev_usage_0x0604)
    {
        LogitechG815Controller*     controller     = new LogitechG815Controller(dev_usage_0x0602, dev_usage_0x0604, name);
        RGBController_LogitechG815* rgb_controller = new RGBController_LogitechG815(controller);

        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
    else
    {
        /*-------------------------------------------------*\
        | Not all of them could be opened, do some cleanup  |
        \*-------------------------------------------------*/
        if(dev_usage_0x0602)
        {
            hid_close(dev_usage_0x0602);
        }
        if(dev_usage_0x0604)
        {
            hid_close(dev_usage_0x0604);
        }
    }
#else
    hid_device* dev = hid_open_path(info->path);

    if(dev)
    {
        LogitechG815Controller*     controller     = new LogitechG815Controller(dev, dev, name);
        RGBController_LogitechG815* rgb_controller = new RGBController_LogitechG815(controller);

        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
#endif
}

void DetectLogitechKeyboardG915(hid_device_info* info, const std::string& name)
{
    hid_device* dev = hid_open_path(info->path);
    bool is_tkl = info->product_id == LOGITECH_G915TKL_RECEIVER_PID;

    if(dev)
    {
        LogitechG915Controller*     controller     = new LogitechG915Controller(dev, false, name);
        RGBController_LogitechG915* rgb_controller = new RGBController_LogitechG915(controller, is_tkl);

        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
}

static bool ProbeG915ReceiverName(hid_device* dev, std::string& out_name)
{
    /*---------------------------------------------------------*\n    | HID++ short message name probe.                           |
    | Request:  10 01 03 0E 00 00 00  (get name length)         |
    | Request:  10 01 03 1E 00 00 00  (get name string)         |
    | Response: 11 01 03 1E <name bytes...>                     |
    | Verified against G915 TKL (PID 0xC547) which returns      |
    | "G915 TKL LIGHTSP" (truncated, full: G915 TKL LIGHTSPEED) |
    \*---------------------------------------------------------*/
    const unsigned char req_len[7]  = { 0x10, 0x01, 0x03, 0x0E, 0x00, 0x00, 0x00 };
    const unsigned char req_name[7] = { 0x10, 0x01, 0x03, 0x1E, 0x00, 0x00, 0x00 };
    unsigned char resp[64] = { 0 };

    hid_write(dev, req_len, sizeof(req_len));
    hid_read_timeout(dev, resp, sizeof(resp), 100);

    hid_write(dev, req_name, sizeof(req_name));
    for(int attempt = 0; attempt < 3; attempt++)
    {
        int rd = hid_read_timeout(dev, resp, sizeof(resp), 200);
        if(rd < 8)
        {
            continue;
        }
        if(resp[0] == 0x11 && resp[1] == 0x01 && resp[2] == 0x03 && resp[3] == 0x1E)
        {
            std::string name_str;
            for(int i = 4; i < rd; i++)
            {
                if(resp[i] == 0x00)
                {
                    break;
                }
                name_str.push_back(static_cast<char>(resp[i]));
            }
            out_name = name_str;
            return true;
        }
    }
    return false;
}

void DetectLogitechKeyboardG915Receiver2(hid_device_info* info, const std::string& name)
{
    /*---------------------------------------------------------*\
    | PID 0xC547 is shared by multiple Logitech keyboards.      |
    | Use a HID++ name probe to identify the exact device and   |
    | route to the correct controller.                          |
    |                                                           |
    | Known devices behind this PID:                            |
    |   "G915 TKL LIGHTSP..." -> G915 TKL (is_tkl = true)      |
    |   "G915 LIGHTSP..."     -> G915 full-size (is_tkl = false)|
    |   "G515..."             -> G515 (not handled here)        |
    \*---------------------------------------------------------*/
    hid_device* dev = hid_open_path(info->path);
    if(!dev)
    {
        return;
    }

    std::string probed_name;
    bool ok = ProbeG915ReceiverName(dev, probed_name);

    if(!ok)
    {
        LOG_DEBUG("[LogitechControllerDetect] 0xC547 name probe failed, skipping device");
        hid_close(dev);
        return;
    }

    LOG_DEBUG("[LogitechControllerDetect] 0xC547 probe returned name=\"%s\"", probed_name.c_str());

    /*---------------------------------------------------------*\
    | Route based on probed name. Check for TKL before full    |
    | G915 since both contain "G915".                          |
    \*---------------------------------------------------------*/
    if(probed_name.find("G915 TKL") != std::string::npos)
    {
        LogitechG915Controller*     controller     = new LogitechG915Controller(dev, false, name);
        RGBController_LogitechG915* rgb_controller = new RGBController_LogitechG915(controller, true);
        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
    else if(probed_name.find("G915") != std::string::npos)
    {
        LogitechG915Controller*     controller     = new LogitechG915Controller(dev, false, name);
        RGBController_LogitechG915* rgb_controller = new RGBController_LogitechG915(controller, false);
        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
    else
    {
        /*-----------------------------------------------------*\
        | Unknown device (e.g. G515 or future hardware).        |
        | Close and leave it for another detector to claim.     |
        \*-----------------------------------------------------*/
        LOG_DEBUG("[LogitechControllerDetect] 0xC547 unrecognised device name \"%s\", skipping",
                  probed_name.c_str());
        hid_close(dev);
    }
}

void DetectLogitechKeyboardG915Wired(hid_device_info* info, const std::string& name)
{
    hid_device* dev = hid_open_path(info->path);
    bool is_tkl = info->product_id == LOGITECH_G915TKL_WIRED_PID;

    if(dev)
    {
        LogitechG915Controller*     controller     = new LogitechG915Controller(dev, true, name);
        RGBController_LogitechG915* rgb_controller = new RGBController_LogitechG915(controller, is_tkl);

        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
}

void DetectLogitechKeyboardGPro(hid_device_info* info, const std::string& name)
{
    /*-------------------------------------------------------------------------------------------------*\
    | Logitech keyboards use two different usages, one for 20-byte packets and one for 64-byte packets  |
    | Usage 0x0602 for 20 byte, usage 0x0604 for 64 byte, both are on usage page 0xFF43                 |
    \*-------------------------------------------------------------------------------------------------*/
#ifdef USE_HID_USAGE
    hid_device* dev_usage_0x0602 = nullptr;
    hid_device* dev_usage_0x0604 = nullptr;
    hid_device_info* info_temp = info;

    while(info_temp)
    {
        if(info_temp->vendor_id        == info->vendor_id           // constant LOGITECH_VID
        && info_temp->product_id       == info->product_id          // NON-constant
        && info_temp->interface_number == info->interface_number    // constant 1
        && info_temp->usage_page       == info->usage_page)         // constant 0xFF43
        {
            if(info_temp->usage == 0x0602)
            {
                dev_usage_0x0602 = hid_open_path(info_temp->path);
            }
            else if(info_temp->usage == 0x0604)
            {
                dev_usage_0x0604 = hid_open_path(info_temp->path);
            }
        }
        if(dev_usage_0x0602 && dev_usage_0x0604)
        {
            break;
        }
        info_temp = info_temp->next;
    }
    if(dev_usage_0x0602 && dev_usage_0x0604)
    {
        LogitechGProKeyboardController*     controller     = new LogitechGProKeyboardController(dev_usage_0x0602, dev_usage_0x0604, name);
        RGBController_LogitechGProKeyboard* rgb_controller = new RGBController_LogitechGProKeyboard(controller);

        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
    else
    {
        // Not all of them could be opened, do some cleanup
        hid_close(dev_usage_0x0602);
        hid_close(dev_usage_0x0604);
    }
#else
    hid_device* dev = hid_open_path(info->path);

    if(dev)
    {
        LogitechGProKeyboardController*     controller     = new LogitechGProKeyboardController(dev, dev, name);
        RGBController_LogitechGProKeyboard* rgb_controller = new RGBController_LogitechGProKeyboard(controller);

        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
#endif
}

/*-----------------------------------------------------*\
| Logitech Mice                                         |
\*-----------------------------------------------------*/
static void addLogitechLightsyncMouse1zone(hid_device_info* info, const std::string& name, unsigned char hid_dev_index, unsigned char hid_feature_index, unsigned char hid_fctn_ase_id)
{
#ifdef USE_HID_USAGE
    {
        hid_device* dev_usage_1 = nullptr;
        hid_device* dev_usage_2 = nullptr;
        hid_device_info* info_temp = info;

        while(info_temp)
        {
            if(info_temp->vendor_id        == info->vendor_id           // constant LOGITECH_VID
            && info_temp->product_id       == info->product_id          // NON-constant
            && info_temp->interface_number == info->interface_number    // constant 1
            && info_temp->usage_page       == info->usage_page)         // constant 0x00FF
            {
                if (info_temp->usage == 1)
                {
                    dev_usage_1 = hid_open_path(info_temp->path);
                }
                else if (info_temp->usage == 2)
                {
                    dev_usage_2 = hid_open_path(info_temp->path);
                }
            }
            if (dev_usage_1 && dev_usage_2)
            {
                break;
            }
            info_temp = info_temp->next;
        }
        if(dev_usage_1 && dev_usage_2)
        {
            LogitechGLightsyncController*          controller     = new LogitechGLightsyncController(dev_usage_1, dev_usage_2, info->path, hid_dev_index, hid_feature_index, hid_fctn_ase_id, name);
            RGBController_LogitechGLightsync1zone* rgb_controller = new RGBController_LogitechGLightsync1zone (controller);

            ResourceManager::get()->RegisterRGBController(rgb_controller);
        }
        else
        {
            LOG_INFO("Unable to open all device report endpoints, unable to add device");
            hid_close(dev_usage_1);
            hid_close(dev_usage_2);
        }
    }

#else
    {
        hid_device* dev = hid_open_path(info->path);

        if(dev)
        {
            LogitechGLightsyncController*          controller     = new LogitechGLightsyncController(dev, dev, info->path, hid_dev_index, hid_feature_index, hid_fctn_ase_id, name);
            RGBController_LogitechGLightsync1zone* rgb_controller = new RGBController_LogitechGLightsync1zone(controller);

            ResourceManager::get()->RegisterRGBController(rgb_controller);
        }
    }
#endif
}

static void addLogitechLightsyncMouse2zone(hid_device_info* info, const std::string& name, unsigned char hid_dev_index, unsigned char hid_feature_index, unsigned char hid_fctn_ase_id)
{
#ifdef USE_HID_USAGE
    {
        hid_device* dev_usage_1 = nullptr;
        hid_device* dev_usage_2 = nullptr;
        hid_device_info* info_temp = info;

        while(info_temp)
        {
            if(info_temp->vendor_id        == info->vendor_id           // constant LOGITECH_VID
            && info_temp->product_id       == info->product_id          // NON-constant
            && info_temp->interface_number == info->interface_number    // constant 1
            && info_temp->usage_page       == info->usage_page)         // constant 0x00FF
            {
                if(info_temp->usage == 1)
                {
                    dev_usage_1 = hid_open_path(info_temp->path);
                }
                else if(info_temp->usage == 2)
                {
                    dev_usage_2 = hid_open_path(info_temp->path);
                }
            }
            if(dev_usage_1 && dev_usage_2)
            {
                break;
            }
            info_temp = info_temp->next;
        }
        if(dev_usage_1 && dev_usage_2)
        {
            LogitechGLightsyncController*     controller     = new LogitechGLightsyncController(dev_usage_1, dev_usage_2, info->path, hid_dev_index, hid_feature_index, hid_fctn_ase_id, name);
            RGBController_LogitechGLightsync* rgb_controller = new RGBController_LogitechGLightsync (controller);

            ResourceManager::get()->RegisterRGBController(rgb_controller);
        }
        else
        {
            LOG_INFO("Unable to open all device report endpoints, unable to add device");
            hid_close(dev_usage_1);
            hid_close(dev_usage_2);
        }
    }
#else
    {
        hid_device* dev = hid_open_path(info->path);

        if(dev)
        {
            LogitechGLightsyncController*     controller     = new LogitechGLightsyncController(dev, dev, info->path, hid_dev_index, hid_feature_index, hid_fctn_ase_id, name);
            RGBController_LogitechGLightsync* rgb_controller = new RGBController_LogitechGLightsync(controller);

            ResourceManager::get()->RegisterRGBController(rgb_controller);
        }
    }
#endif
}

void DetectLogitechMouseG203(hid_device_info* info, const std::string& name)
{
    addLogitechLightsyncMouse1zone(info, name, 0xFF, 0x0E, 0x3A);
}

void DetectLogitechMouseG203L(hid_device_info* info, const std::string& name)
{
    hid_device* dev = hid_open_path(info->path);

    if(dev)
    {
        LogitechG203LController*     controller     = new LogitechG203LController(dev, info->path, name);
        RGBController_LogitechG203L* rgb_controller = new RGBController_LogitechG203L(controller);

        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
}

void DetectLogitechMouseG303(hid_device_info* info, const std::string& name)
{
    addLogitechLightsyncMouse2zone(info, name, 0xFF, 0x0E, 0x3A);
}

void DetectLogitechMouseG403(hid_device_info* info, const std::string& name)
{
    addLogitechLightsyncMouse2zone(info, name, 0xFF, 0x0E, 0x3A);
}

void DetectLogitechMouseG600(hid_device_info* info, const std::string& name)
{
    hid_device* dev = hid_open_path(info->path);

    if(dev)
    {
        LogitechG600Controller*     controller     = new LogitechG600Controller(dev, info->path, name);
        RGBController_LogitechG600* rgb_controller = new RGBController_LogitechG600(controller);

        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
}

void DetectLogitechMouseGPRO(hid_device_info* info, const std::string& name)
{
    addLogitechLightsyncMouse1zone(info, name, 0xFF, 0x0E, 0x3C);
}

/*-----------------------------------------------------*\
| Other Logitech Devices                                |
\*-----------------------------------------------------*/
void DetectLogitechG560(hid_device_info* info, const std::string& name)
{
    hid_device* dev = hid_open_path(info->path);

    if(dev)
    {
        /*---------------------------------------------*\
        | Add G560 Speaker                              |
        \*---------------------------------------------*/
        LogitechG560Controller*     controller     = new LogitechG560Controller(dev, info->path, name);
        RGBController_LogitechG560* rgb_controller = new RGBController_LogitechG560(controller);

        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
}

void DetectLogitechG933(hid_device_info* info, const std::string& name)
{
    hid_device* dev = hid_open_path(info->path);

    if(dev)
    {
        /*---------------------------------------------*\
        | Add G933 Headset                              |
        \*---------------------------------------------*/
        LogitechG933Controller*     controller     = new LogitechG933Controller(dev, info->path, name);
        RGBController_LogitechG933* rgb_controller = new RGBController_LogitechG933(controller);

        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
}

void DetectLogitechX56(hid_device_info* info, const std::string& name)
{
    hid_device* dev = hid_open_path(info->path);

    if(dev)
    {
        /*---------------------------------------------*\
        | Add X56 Devices                               |
        \*---------------------------------------------*/
        LogitechX56Controller*     controller     = new LogitechX56Controller(dev, info->path, name);
        RGBController_LogitechX56* rgb_controller = new RGBController_LogitechX56(controller);

        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
}

/*------------------------------------------------------------------------------*\
| Unified HID++ 2.0 Detection                                                    |
|   Probes IRoot (feature 0x0000) to determine if the device speaks HID++ 2.0.   |
|   If it does and has RGB features, the unified controller handles it.          |
|   If not, the device is released for legacy controllers.                       |
\*------------------------------------------------------------------------------*/
void DetectLogitechHIDPP20(hid_device_info* info, const std::string& /*name*/)
{
    hid_device* dev = hid_open_path(info->path);

    if(!dev)
    {
        return;
    }

    LogitechHIDPP20Controller* controller = new LogitechHIDPP20Controller(
        dev, info->path, LOGITECH_DEFAULT_DEVICE_INDEX, false, nullptr,
        info->usage_page);

    if(controller->Probe())
    {
        controller->Initialize();

        const HIDPP20DeviceCapabilities& caps = controller->GetCapabilities();

        if(caps.has_zone_effects || caps.has_perkey)
        {
            /*-------------------------------------------------*\
            | Device has RGB features — create and register     |
            | RGBController for the UI.                         |
            \*-------------------------------------------------*/
            RGBController_LogitechHIDPP20* rgb_controller = new RGBController_LogitechHIDPP20(controller);

            LOG_INFO("[%s] Registering RGB controller", caps.device_name.c_str());

            ResourceManager::get()->RegisterRGBController(rgb_controller);

            /*--------------------------------------------------*\
            | Start reader + power threads immediately so we     |
            | detect connection events and handle power mgmt     |
            | from the start — not deferred to DeviceUpdateMode. |
            \*--------------------------------------------------*/
            if(caps.has_power_mgmt || caps.idx_wireless_status != 0)
            {
                controller->StartPowerManager();

                if(!caps.has_power_mgmt && caps.idx_wireless_status != 0)
                {
                    controller->StartEventWatcher();
                }
            }
        }
        else if(controller->HasBridge())
        {
            /*--------------------------------------------------*\
            | Centurion dongle with no sub-device — keep the     |
            | controller alive and start reader thread to watch  |
            | for sub-device connection events.                  |
            \*--------------------------------------------------*/
            LOG_INFO("[%s] Dongle registered, watching for sub-device",
                     caps.device_name.c_str());

            controller->SetRegisterCallback([](RGBController* rgb)
            {
                ResourceManager::get()->RegisterRGBController(rgb);
            });

            controller->StartEventWatcher();
        }
        else
        {
            /*--------------------------------------------------*\
            | Device probed successfully but has no RGB and no   |
            | bridge — nothing to do (e.g., headset without RGB) |
            \*--------------------------------------------------*/
            LOG_INFO("[%s] No RGB features, skipping", caps.device_name.c_str());
            delete controller;
        }
    }
    else
    {
        /*--------------------------------------------------*\
        | Probe failed. Could be an offline paired device,   |
        | a stale pairing slot, or a receiver itself.        |
        |                                                    |
        | Only skip if the name explicitly says "Receiver".  |
        | Everything else gets a watcher — devices can come  |
        | back at any time (power cycle, dongle swap, etc.)  |
        \*--------------------------------------------------*/
        std::string hid_name;

        if(info->product_string)
        {
            std::wstring ws(info->product_string);
            hid_name = std::string(ws.begin(), ws.end());
        }

        if(hid_name.find("Receiver") != std::string::npos ||
           hid_name.find("receiver") != std::string::npos)
        {
            delete controller;
        }
        else
        {
            LOG_INFO("[HID++2.0 %s] Probe failed — watching for device (name='%s')",
                     info->path, hid_name.c_str());

            controller->SetRegisterCallback([](RGBController* rgb)
            {
                ResourceManager::get()->RegisterRGBController(rgb);
            });

            controller->StartProbeWatcher();
        }
    }
}

#if defined(_WIN32) || defined(__APPLE__)
/*-------------------------------------------------------------------------------------------------------------------------------------------------*\
| Unified HID++ 2.0 Lightspeed Receiver Detection (Windows / macOS)                                                                                 |
|                                                                                                                                                   |
|   On Linux, hid-logitech-dj splits receiver traffic into per-slot virtual child hidraw nodes with their own 0x40XX PIDs, so Linux detection can   |
|   use DetectLogitechHIDPP20 directly against the virtual PIDs. Windows and macOS have no DJ driver — the receiver appears as a single HID device  |
|   and we must probe each paired slot by hand, addressing it via the HID++ device_index header byte.                                               |
|                                                                                                                                                   |
|   Iterates device indices 0x01..0x06. c547 is dual-pair, but the loop covers Unifying-style receivers and any future wider-pair variants. Each    |
|   responding slot gets its own hid_device handle and a shared std::mutex so sibling slots serialize HID writes — matching the pattern in the      |
|   legacy LogitechLightspeedController (see CreateLogitechLightspeedDevice around line 860).                                                       |
|                                                                                                                                                   |
|   TODO (untested on Windows): runtime reader-thread coordination. Each slot controller starts its own reader thread; on a shared receiver both    |
|   threads will see both slots' incoming packets. The reader needs to drop frames whose device_index doesn't match its own, or dispatch across     |
|   sibling controllers. Safe during probe (mutex serializes writes, reads are direct); becomes an issue post-StartPowerManager.                    |
\*-------------------------------------------------------------------------------------------------------------------------------------------------*/
void DetectLogitechHIDPP20LightspeedReceiver(hid_device_info* info, const std::string& /*name*/)
{
    std::shared_ptr<std::mutex> receiver_mutex = std::make_shared<std::mutex>();

    for(uint8_t idx = 0x01; idx <= 0x06; idx++)
    {
        hid_device* dev = hid_open_path(info->path);

        if(!dev)
        {
            continue;
        }

        LogitechHIDPP20Controller* controller = new LogitechHIDPP20Controller(
            dev, info->path, idx, true, receiver_mutex, info->usage_page);

        if(!controller->Probe())
        {
            /*--------------------------------------------------*\
            | Slot is empty, stale, or not HID++ 2.0. Destructor |
            | closes the per-slot handle we opened above.        |
            \*--------------------------------------------------*/
            delete controller;
            continue;
        }

        controller->Initialize();

        const HIDPP20DeviceCapabilities& caps = controller->GetCapabilities();

        if(caps.has_zone_effects || caps.has_perkey)
        {
            RGBController_LogitechHIDPP20* rgb_controller = new RGBController_LogitechHIDPP20(controller);

            LOG_INFO("[%s slot=%u] Registering RGB controller", caps.device_name.c_str(), idx);

            ResourceManager::get()->RegisterRGBController(rgb_controller);

            if(caps.has_power_mgmt || caps.idx_wireless_status != 0)
            {
                controller->StartPowerManager();

                if(!caps.has_power_mgmt && caps.idx_wireless_status != 0)
                {
                    controller->StartEventWatcher();
                }
            }
        }
        else
        {
            LOG_INFO("[%s slot=%u] No RGB features, skipping", caps.device_name.c_str(), idx);
            delete controller;
        }
    }
}
#endif

/*-------------------------------------------------------------------------------------------------------------------------------------------------*\
| Unified HID++ 2.0 Devices                                                                                                                         |
|   PID-specific registrations for devices tested with the unified controller.                                                                      |
|   Wired paths use the device's own USB PID; wireless paths on Linux use the hid-logitech-dj virtual child PIDs (0x40XX range).                    |
\*-------------------------------------------------------------------------------------------------------------------------------------------------*/
REGISTER_HID_DETECTOR_IPU("Logitech HID++ 2.0 G502 X Plus (wired)",                DetectLogitechHIDPP20,        LOGITECH_VID, LOGITECH_G502_X_PLUS_PID,  2, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech HID++ 2.0 G515 LS TKL (wired)",                DetectLogitechHIDPP20,        LOGITECH_VID, LOGITECH_G515_LS_TKL_PID,  2, 0xFF00, 2);
#ifdef __linux__
REGISTER_HID_DETECTOR_IPU("Logitech HID++ 2.0 G502 X Plus (wireless)",             DetectLogitechHIDPP20,        LOGITECH_VID, LOGITECH_G502_X_PLUS_LIGHTSPEED_VIRTUAL_PID, 2, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech HID++ 2.0 G515 LS TKL (wireless)",             DetectLogitechHIDPP20,        LOGITECH_VID, LOGITECH_G515_LS_TKL_LIGHTSPEED_VIRTUAL_PID, 2, 0xFF00, 2);
#endif
#if defined(_WIN32) || defined(__APPLE__)
REGISTER_HID_DETECTOR_IPU("Logitech HID++ 2.0 Lightspeed Receiver (C547)",         DetectLogitechHIDPP20LightspeedReceiver, LOGITECH_VID, 0xC547, 2, 0xFF00, 2);
#endif

/*-------------------------------------------------------------------------------------------------------------------------------------------------*\
| Centurion-transport devices (63-byte reports on usage page 0xFFA0, 0x50 addressed or 0x51 direct).                                                |
|   Centurion receivers are not DJ-style Lightspeed receivers and are not split by hid-logitech-dj — the dongle PID enumerates as a single hidraw   |
|   on all platforms. The controller's DiscoverTransport parses the report descriptor to pick the 0x50/0x51 variant and runs a 0x00..0xFF address   |
|   sweep for the 0x50 (addressed) variant, so the detector only needs VID/PID + usage page 0xFFA0.                                                 |
\*-------------------------------------------------------------------------------------------------------------------------------------------------*/
REGISTER_HID_DETECTOR_P("Logitech HID++ 2.0 G522 Lightspeed (wired)",              DetectLogitechHIDPP20,        LOGITECH_VID, LOGITECH_G522_LIGHTSPEED_USB_PID,    0xFFA0);
REGISTER_HID_DETECTOR_P("Logitech HID++ 2.0 G522 Lightspeed (dongle)",             DetectLogitechHIDPP20,        LOGITECH_VID, LOGITECH_G522_LIGHTSPEED_DONGLE_PID, 0xFFA0);

/*-------------------------------------------------------------------------------------------------------------------------------------------------*\
| Keyboards                                                                                                                                         |
\*-------------------------------------------------------------------------------------------------------------------------------------------------*/
REGISTER_HID_DETECTOR_IPU("Logitech G213",                                  DetectLogitechKeyboardG213, LOGITECH_VID, LOGITECH_G213_PID,                    1, 0xFF43, 0x0602);
REGISTER_HID_DETECTOR_IP ("Logitech G512",                                  DetectLogitechKeyboardG810, LOGITECH_VID, LOGITECH_G512_PID,                    1, 0xFF43);
REGISTER_HID_DETECTOR_IP ("Logitech G512 RGB",                              DetectLogitechKeyboardG810, LOGITECH_VID, LOGITECH_G512_RGB_PID,                1, 0xFF43);
REGISTER_HID_DETECTOR_IP ("Logitech G610 Orion",                            DetectLogitechKeyboardG810, LOGITECH_VID, LOGITECH_G610_1_PID,                  1, 0xFF43);
REGISTER_HID_DETECTOR_IP ("Logitech G610 Orion",                            DetectLogitechKeyboardG810, LOGITECH_VID, LOGITECH_G610_2_PID,                  1, 0xFF43);
REGISTER_HID_DETECTOR_IP ("Logitech G810 Orion Spectrum",                   DetectLogitechKeyboardG810, LOGITECH_VID, LOGITECH_G810_1_PID,                  1, 0xFF43);
REGISTER_HID_DETECTOR_IP ("Logitech G810 Orion Spectrum",                   DetectLogitechKeyboardG810, LOGITECH_VID, LOGITECH_G810_2_PID,                  1, 0xFF43);
REGISTER_HID_DETECTOR_IP ("Logitech G813 RGB Mechanical Gaming Keyboard",   DetectLogitechKeyboardG815, LOGITECH_VID, LOGITECH_G813_PID,                    1, 0xFF43);
REGISTER_HID_DETECTOR_IP ("Logitech G815 RGB Mechanical Gaming Keyboard",   DetectLogitechKeyboardG815, LOGITECH_VID, LOGITECH_G815_PID,                    1, 0xFF43);
REGISTER_HID_DETECTOR_IP ("Logitech G910 Orion Spark",                      DetectLogitechKeyboardG910, LOGITECH_VID, LOGITECH_G910_ORION_SPARK_PID,        1, 0xFF43);
REGISTER_HID_DETECTOR_IP ("Logitech G910 Orion Spectrum",                   DetectLogitechKeyboardG910, LOGITECH_VID, LOGITECH_G910_PID,                    1, 0xFF43);
REGISTER_HID_DETECTOR_IP ("Logitech G Pro RGB Mechanical Gaming Keyboard",  DetectLogitechKeyboardGPro, LOGITECH_VID, LOGITECH_GPRO_KEYBOARD_1_PID,         1, 0xFF43);

REGISTER_HID_DETECTOR_IPU("Logitech G915 Wireless RGB Mechanical Gaming Keyboard",              DetectLogitechKeyboardG915,      LOGITECH_VID, LOGITECH_G915_RECEIVER_PID,      2, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G915 Wireless RGB Mechanical Gaming Keyboard (Receiver 2)", DetectLogitechKeyboardG915Receiver2, LOGITECH_VID, LOGITECH_G915_RECEIVER_2_PID, 2, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G915 Wireless RGB Mechanical Gaming Keyboard (Wired)",      DetectLogitechKeyboardG915Wired, LOGITECH_VID, LOGITECH_G915_WIRED_PID,         2, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G915TKL Wireless RGB Mechanical Gaming Keyboard",           DetectLogitechKeyboardG915,      LOGITECH_VID, LOGITECH_G915TKL_RECEIVER_PID,   2, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G915TKL Wireless RGB Mechanical Gaming Keyboard (Wired)",   DetectLogitechKeyboardG915Wired, LOGITECH_VID, LOGITECH_G915TKL_WIRED_PID,      2, 0xFF00, 2);
/*-------------------------------------------------------------------------------------------------------------------------------------------------*\
| Mice                                                                                                                                              |
\*-------------------------------------------------------------------------------------------------------------------------------------------------*/
REGISTER_HID_DETECTOR_IP ("Logitech G203 Prodigy",                          DetectLogitechMouseG203,    LOGITECH_VID, LOGITECH_G203_PID,                    1, 0xFF00);
REGISTER_HID_DETECTOR_IPU("Logitech G203 Lightsync",                        DetectLogitechMouseG203L,   LOGITECH_VID, LOGITECH_G203_LIGHTSYNC_PID,          1, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G203 Lightsync",                        DetectLogitechMouseG203L,   LOGITECH_VID, LOGITECH_G203_LIGHTSYNC_PID_2,        1, 0xFF00, 2);
REGISTER_HID_DETECTOR_IP ("Logitech G303 Daedalus Apex",                    DetectLogitechMouseG303,    LOGITECH_VID, LOGITECH_G303_PID,                    1, 0xFF00);
REGISTER_HID_DETECTOR_IP ("Logitech G403 HERO",                             DetectLogitechMouseG403,    LOGITECH_VID, LOGITECH_G403_HERO_PID,               1, 0xFF00);
REGISTER_HID_DETECTOR_IP ("Logitech G600 Gaming Mouse",                     DetectLogitechMouseG600,    LOGITECH_VID, LOGITECH_G600_PID,                    1, 0xFF80);
REGISTER_HID_DETECTOR_IP ("Logitech G Pro Gaming Mouse",                    DetectLogitechMouseGPRO,    LOGITECH_VID, LOGITECH_G_PRO_PID,                   1, 0xFF00);
REGISTER_HID_DETECTOR_IP ("Logitech G Pro HERO Gaming Mouse",               DetectLogitechMouseGPRO,    LOGITECH_VID, LOGITECH_G_PRO_HERO_PID,              1, 0xFF00);
/*-------------------------------------------------------------------------------------------------------------------------------------------------*\
| Speakers                                                                                                                                          |
\*-------------------------------------------------------------------------------------------------------------------------------------------------*/
REGISTER_HID_DETECTOR_IPU("Logitech G560 Lightsync Speaker",                DetectLogitechG560,         LOGITECH_VID, LOGITECH_G560_PID,                    2, 0xFF43, 514);
/*-------------------------------------------------------------------------------------------------------------------------------------------------*\
| Headsets                                                                                                                                          |
\*-------------------------------------------------------------------------------------------------------------------------------------------------*/
REGISTER_HID_DETECTOR_IPU("Logitech G933 Lightsync Headset",                DetectLogitechG933,         LOGITECH_VID, LOGITECH_G933_PID,                    3, 0xFF43, 514);
/*-------------------------------------------------------------------------------------------------------------------------------------------------*\
| Joysticks                                                                                                                                         |
|   Older versions of the HOTAS have the controller on usage 1 however registering a IP detector resulted in duplicate detections on Linux          |
\*-------------------------------------------------------------------------------------------------------------------------------------------------*/
REGISTER_HID_DETECTOR_IPU("Logitech X56 Rhino Hotas Joystick",              DetectLogitechX56,          LOGITECH_X56_VID, LOGITECH_X56_JOYSTICK_PID,        2, 0xFF00, 1);
REGISTER_HID_DETECTOR_IPU("Logitech X56 Rhino Hotas Throttle",              DetectLogitechX56,          LOGITECH_X56_VID, LOGITECH_X56_THROTTLE_PID,        2, 0xFF00, 1);
REGISTER_HID_DETECTOR_IPU("Logitech X56 Rhino Hotas Joystick",              DetectLogitechX56,          LOGITECH_X56_VID, LOGITECH_X56_JOYSTICK_PID,        2, 0xFF00, 3);
REGISTER_HID_DETECTOR_IPU("Logitech X56 Rhino Hotas Throttle",              DetectLogitechX56,          LOGITECH_X56_VID, LOGITECH_X56_THROTTLE_PID,        2, 0xFF00, 3);





/*---------------------------------------------------------------------------------------------------------*\
| Common Lightspeed Detection                                                                               |
|                                                                                                           |
\*---------------------------------------------------------------------------------------------------------*/

static RGBController_LogitechLightspeed* BuildLogitechLightspeedDevice(char *path, const usages& device_usages, uint8_t device_index, uint16_t pid, bool wireless, std::shared_ptr<std::mutex> mutex_ptr, int attempts, bool recovering = false)
{
    /*-----------------------------------------------------------------*\
    | A receiver that is still enumerating may expose its short-report  |
    | interface before the long-report one                              |
    \*-----------------------------------------------------------------*/
    const usages::const_iterator long_reports = device_usages.find(2);

    if(long_reports == device_usages.end())
    {
        LOG_INFO("Lightspeed device %u: receiver long-report interface unavailable", device_index);
        return(nullptr);
    }

    const auto started = std::chrono::steady_clock::now();
    LogitechLightspeedController* controller                = new LogitechLightspeedController(long_reports->second.get(), path);
    bool lightspeedDeviceIsValid                            = false;
    int retryCount                                          = 0;

    while (!lightspeedDeviceIsValid && retryCount < attempts)
    {
        std::this_thread::sleep_for(50ms);
        controller->lightspeed                              = new logitech_device(path, device_usages, device_index, wireless, mutex_ptr, recovering || retryCount > 0);
        lightspeedDeviceIsValid                             = controller->lightspeed->is_valid();
        if(!lightspeedDeviceIsValid)
        {
            delete controller->lightspeed;
            controller->lightspeed = nullptr;
        }
        retryCount++;
    }

    if (lightspeedDeviceIsValid)
    {
        RGBController_LogitechLightspeed* rgb_controller    = new RGBController_LogitechLightspeed(controller);
        rgb_controller->pid                                 = pid;

        /*-------------------------------------------------------------*\
        | The controller queries the connection again; if the device    |
        | stopped answering in between it is built without modes. Never |
        | register that placeholder: a later attempt will succeed.      |
        \*-------------------------------------------------------------*/
        if(rgb_controller->modes.size() <= 1 || rgb_controller->zones.empty())
        {
            LOG_INFO("Lightspeed device %u disconnected during setup", device_index);
            rgb_controller->StopDeviceThread();
            delete rgb_controller;
            return(nullptr);
        }

        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
        LOG_INFO("Lightspeed slot %u: ready after %d attempt(s) in %lld ms", device_index,
                 retryCount, static_cast<long long>(elapsed.count()));
        return(rgb_controller);
    }
    else
    {
        delete controller;
        if(!recovering)
        {
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
            LOG_INFO("Lightspeed slot %u: unavailable after %d attempt(s) in %lld ms", device_index,
                     retryCount, static_cast<long long>(elapsed.count()));
        }
        LOG_DEBUG("Failed to set up device - exceeded retries");
        return(nullptr);
    }
}

static RGBController_LogitechLightspeed* CreateLogitechLightspeedDeviceWithAttempts(char *path, usages device_usages, uint8_t device_index, uint16_t pid, bool wireless, std::shared_ptr<std::mutex> mutex_ptr, int attempts)
{
    RGBController_LogitechLightspeed* rgb_controller = BuildLogitechLightspeedDevice(path, device_usages, device_index, pid, wireless, mutex_ptr, attempts);

    if(rgb_controller)
    {
        ResourceManager::get()->RegisterRGBController(rgb_controller);
    }
    return(rgb_controller);
}

RGBController_LogitechLightspeed* CreateLogitechLightspeedDevice(char *path, usages device_usages, uint8_t device_index, uint16_t pid, bool wireless, std::shared_ptr<std::mutex> mutex_ptr)
{
    return CreateLogitechLightspeedDeviceWithAttempts(path, device_usages, device_index, pid, wireless, mutex_ptr, LOGITECH_LIGHTSPEED_DETECT_MAX_RETRY);
}

void DetectLogitechWired(hid_device_info* info, const std::string& /*name*/)
{
    /*-----------------------------------------------------------------*\
    | Wired lightspeed devices don't use the FAP short message          |
    |   Be sure to specify a Page AND Usage when using this detector    |
    |   i.e. REGISTER_HID_DETECTOR_IPU                                  |
    \*-----------------------------------------------------------------*/
    //char        *path           = info->path;
    usages      device_usages;
    hid_device* dev             = hid_open_path(info->path);

    if(dev)
    {
        LOG_DEBUG("Adding Usage %i for device @ path %s", info->usage, info->path);
        device_usages.emplace((uint8_t)info->usage, std::shared_ptr<hid_device>(dev, hid_close));
    }
    else
    {
        LOG_DEBUG("Error opening Usage %i for device @ path %s", info->usage, info->path);
    }

    if(device_usages.size() > 0)
    {
        CreateLogitechLightspeedDevice(info->path, device_usages, LOGITECH_DEFAULT_DEVICE_INDEX, info->product_id, false, nullptr);
    }
}

/*---------------------------------------------------------------------------------------------------------*\
| Windows and MacOS Lightspeed Detection                                                                    |
|                                                                                                           |
| The Lightspeed receiver is a unifying receiver that will only accept 1 connection                         |
| We must probe the receiver to check what is currently connected                                           |
|                                                                                                           |
| Hat tip - kernel driver  https://github.com/torvalds/linux/blob/master/drivers/hid/hid-logitech-dj.c      |
|         - ltunify        https://github.com/Lekensteyn/ltunify/                                           |
\*---------------------------------------------------------------------------------------------------------*/
#if defined(_WIN32) || defined(__APPLE__)

usages BundleLogitechUsages(hid_device_info* info, std::string* short_report_path = nullptr)
{
    /*-----------------------------------------------------------------*\
    | Need a unique ID to group usages for 1 device if multiple exist   |
    |   Grab all usages that you can open. For normal Logitech FAP      |
    |   devices this will be usage 1, 2 and 4                           |
    \*-----------------------------------------------------------------*/
    usages temp_usages;

#ifdef _WIN32
    // Trust only a complete, unambiguous pair from this scan. Multiple
    // receivers, extra usages and devices still arriving need a fresh list.
    const hid_device_info* long_report = ScopedHIDList::OnlySibling(info);
    if(info->interface_number == 2 && long_report && info->usage == 1 && long_report->usage == 2 &&
       long_report->usage_page == info->usage_page && info->path && long_report->path)
    {
        std::unique_ptr<hid_device, decltype(&hid_close)> short_dev(hid_open_path(info->path), hid_close);
        std::unique_ptr<hid_device, decltype(&hid_close)> long_dev(hid_open_path(long_report->path), hid_close);
        if(short_dev && long_dev)
        {
            LOG_DEBUG("[Lightspeed] Reusing report pair for receiver %04X", info->product_id);
            temp_usages.emplace(1, std::move(short_dev));
            temp_usages.emplace(2, std::move(long_dev));
            if(short_report_path)
            {
                *short_report_path = info->path;
            }
            return temp_usages;
        }
    }
#endif

    LOG_DEBUG("[Lightspeed] Enumerating report interfaces for receiver %04X", info->product_id);
    HIDDeviceList enumeration(hid_enumerate(info->vendor_id, info->product_id), hid_free_enumeration);
    hid_device_info* temp_info = enumeration.get();
    while(temp_info)
    {
        /*-----------------------------------------------------------------*\
        | Only bundle the device that triggered this callback               |
        \*-----------------------------------------------------------------*/
        if(temp_info->interface_number == 2)
        {
            LOG_DEBUG("Attempting to open dev path: %s", info->path);
            hid_device* dev = hid_open_path(temp_info->path);

            if(dev)
            {
                LOG_DEBUG("Success! Adding Usage %i for device @ path %s", temp_info->usage, temp_info->path);
                const bool inserted = temp_usages.emplace((uint8_t)temp_info->usage, std::shared_ptr<hid_device>(dev, hid_close)).second;

                /*---------------------------------------------------------*\
                | Report the short-report collection actually bundled so a  |
                | second handle listens to the same receiver                |
                \*---------------------------------------------------------*/
                if(inserted && temp_info->usage == 1 && short_report_path)
                {
                    *short_report_path = temp_info->path;
                }
            }
            else
            {
                LOG_INFO("FAILED! Can not add Usage %i for device @ path %s", temp_info->usage, temp_info->path);
            }
        }
        temp_info = temp_info->next;
    }

    return temp_usages;
}

/*---------------------------------------------------------------------------------------------------------*\
| Lightspeed receiver watcher                                                                               |
|   Restores lighting when a paired device loses 0x8071 software control after sleep, wake, or another      |
|   application's takeover, and registers devices that were asleep during detection.                        |
\*---------------------------------------------------------------------------------------------------------*/
using LightspeedSlotList = std::vector<std::pair<uint8_t, RGBController_LogitechLightspeed*>>;

static LightspeedSlotHooks LightspeedSlotHooksFor(RGBController_LogitechLightspeed* controller, LogitechLightspeedReceiverWatcher* watcher)
{
    LightspeedSlotHooks hooks;
    hooks.name         = controller->GetName();
    hooks.read_control   = [controller](int deadline_ms) { return controller->ReadLightingControl(deadline_ms); };
    hooks.read_power     = [controller](int deadline_ms) { return controller->ReadLightingPower(deadline_ms); };
    hooks.static_colors  = [controller]() { return controller->ActiveModeUsesHostColors(); };
    hooks.reapply      = [controller, watcher]()
    {
        /*-------------------------------------------------------------*\
        | Wait for detection or startup profile work so the saved state |
        | is what gets painted                                          |
        \*-------------------------------------------------------------*/
        ResourceManager::get()->RunWhenBackgroundIdle([watcher] { return watcher->StopRequested(); },
                                                      [controller] { controller->UpdateMode(); });
    };
    return(hooks);
}

/*---------------------------------------------------------------------------------------------------------*\
| Receivers with a running watcher, by short-report interface path. A missing receiver has returned when    |
|   its own path is enumerated again, or, if it moved to another port, when an unclaimed receiver of the    |
|   same model appears. Another receiver of the same model that is still attached is never mistaken for it,|
|   and the tracker gives each found receiver to only one missing one.                                       |
\*---------------------------------------------------------------------------------------------------------*/
static std::mutex               live_receivers_mutex;
static std::set<std::string>    live_receivers;

static std::string FindLogitechReceiver(uint16_t dev_pid, const std::string& short_report_path)
{
    hid_device_info* devices = hid_enumerate(LOGITECH_VID, dev_pid);
    std::string      found;

    {
        std::lock_guard<std::mutex> lock(live_receivers_mutex);

        for(hid_device_info* info = devices; info; info = info->next)
        {
            if(info->interface_number != 2 || info->usage != 1 || info->path == nullptr)
            {
                continue;
            }
            if(short_report_path == info->path)
            {
                found = info->path;
                break;
            }
            if(found.empty() && live_receivers.count(info->path) == 0)
            {
                found = info->path;
            }
        }
    }

    hid_free_enumeration(devices);
    return(found);
}

static bool StartLogitechLightspeedWatcher(const char* path, const usages& device_usages, uint16_t dev_pid, std::shared_ptr<std::mutex> logitech_mutex, const LightspeedSlotList& slot_list, const std::map<uint8_t, bool>& link_up, std::shared_ptr<hid_device> notifications, std::unique_ptr<LightspeedNotificationSource> events, const std::string& short_report_path, const json& settings)
{
    bool shared_handle = false;

    if(!notifications && !events)
    {
        const usages::const_iterator shared = device_usages.find(1);

        if(shared == device_usages.end())
        {
            LOG_INFO("[Lightspeed watcher] Receiver has no short-report interface; not watching");
            return(false);
        }
        LOG_INFO("[Lightspeed watcher] Using the shared short-report handle");
        notifications = shared->second;
        shared_handle = true;
    }

    LightspeedWatcherTiming timing;

    if(settings.contains("ownership_poll_seconds") && settings["ownership_poll_seconds"].is_number_integer())
    {
        timing.poll = std::chrono::seconds(std::clamp(settings["ownership_poll_seconds"].get<int>(), 5, 600));
    }

    if(settings.contains("repaint_seconds") && settings["repaint_seconds"].is_number_integer())
    {
        const int repaint = settings["repaint_seconds"].get<int>();

        timing.repaint = std::chrono::seconds(repaint <= 0 ? 0 : std::clamp(repaint, 30, 3600));
    }

    std::unique_ptr<LogitechLightspeedReceiverWatcher> watcher = std::make_unique<LogitechLightspeedReceiverWatcher>(notifications, timing);
    LogitechLightspeedReceiverWatcher*                 self    = watcher.get();
    const std::string                                  receiver_path(path);

    watcher->SetEventSource(std::move(events));
    if(shared_handle)
    {
        watcher->SetSharedReadLock(logitech_mutex);
    }

    /*-------------------------------------------------------------*\
    | An unplugged or re-enumerated receiver leaves every handle    |
    | invalid. ResourceManager checks for its return on the         |
    | background thread, then rescans and re-applies the profile.   |
    \*-------------------------------------------------------------*/
    if(!short_report_path.empty())
    {
        {
            std::lock_guard<std::mutex> lock(live_receivers_mutex);
            live_receivers.insert(short_report_path);
        }

        LightspeedReceiverHooks receiver_hooks;
        receiver_hooks.lost      = [dev_pid, short_report_path]
        {
            ResourceManager::get()->WatchForHardwareReturn(short_report_path, [dev_pid, short_report_path] { return FindLogitechReceiver(dev_pid, short_report_path); });
        };
        receiver_hooks.recovered = [short_report_path] { ResourceManager::get()->ForgetHardwareReturn(short_report_path); };
        receiver_hooks.stopped   = [short_report_path]
        {
            std::lock_guard<std::mutex> lock(live_receivers_mutex);
            live_receivers.erase(short_report_path);
        };
        watcher->SetReceiverHooks(std::move(receiver_hooks));
    }

    watcher->SetCreateHook([self, receiver_path, device_usages, dev_pid, logitech_mutex](uint8_t slot) -> std::optional<LightspeedSlotHooks>
    {
        /*-------------------------------------------------------------*\
        | One attempt per scheduled retry, built outside the background |
        | lock so rescans and exit never wait on device queries         |
        \*-------------------------------------------------------------*/
        DeviceTiming::Activity create_timing;
        std::string                       mutable_path = receiver_path;
        RGBController_LogitechLightspeed* created      = BuildLogitechLightspeedDevice(&mutable_path[0], device_usages, slot, dev_pid, true, logitech_mutex, 1, true);

        if(!created)
        {
            return(std::nullopt);
        }

        const bool registered = ResourceManager::get()->RunWhenBackgroundIdle([self] { return self->StopRequested(); }, [created]()
        {
            ProfileManager* profiles = ResourceManager::get()->GetProfileManager();

            /*---------------------------------------------------------*\
            | Apply saved state before publishing, so the GUI and SDK   |
            | never see the controller change under them. Wake the      |
            | device thread only after registration has set its flags.  |
            \*---------------------------------------------------------*/
            const bool applied = profiles && profiles->ApplyLastProfile(created);

            ResourceManager::get()->RegisterRGBController(created);

            if(applied)
            {
                created->UpdateMode();
            }
        });

        if(!registered)
        {
            /*---------------------------------------------------------*\
            | OpenRGB is shutting down or rescanning: discard the       |
            | unregistered controller after its worker has stopped      |
            \*---------------------------------------------------------*/
            created->StopDeviceThread();
            delete created;
            return(std::nullopt);
        }
        return(LightspeedSlotHooksFor(created, self));
    });

    for(const std::pair<uint8_t, RGBController_LogitechLightspeed*>& entry : slot_list)
    {
        if(entry.second)
        {
            watcher->AddRegistered(entry.first, LightspeedSlotHooksFor(entry.second, self));
        }
        else
        {
            const std::map<uint8_t, bool>::const_iterator link = link_up.find(entry.first);
            watcher->AddPending(entry.first, link != link_up.end() && link->second);
        }
    }

    watcher->Start();
    ResourceManager::get()->RegisterBackgroundWorker(std::move(watcher));
    return(true);
}

void DetectLogitechLightspeedReceiver(hid_device_info* info, const std::string& /*name*/)
{
    /*-----------------------------------------------------------------*\
    | Need to save the PID and the device path before iterating         |
    |    over "info" in BundleLogitechUsages()                          |
    \*-----------------------------------------------------------------*/
    char        *path           = info->path;
    uint16_t    dev_pid         = info->product_id;

    std::string short_report_path;
    usages      device_usages   = BundleLogitechUsages(info, &short_report_path);

    /*-----------------------------------------------------------------*\
    | A receiver still enumerating may lack its long-report interface.  |
    |   Do not claim it: if it was missing, it stays tracked and the    |
    |   next return check rescans once it is complete.                  |
    \*-----------------------------------------------------------------*/
    if(device_usages.count(2) == 0)
    {
        LOG_WARNING("[Lightspeed watcher] Receiver %04X long-report interface unavailable; not using it", dev_pid);
        return;
    }

    /*-----------------------------------------------------------------*\
    | The watcher reads link notifications from its own handle to the   |
    |   bundled short-report collection. Device queries flush and read  |
    |   the shared handle and would otherwise consume those reports.    |
    \*-----------------------------------------------------------------*/
    const json settings = ResourceManager::get()->GetSettingsManager()->GetSettings("LogitechLightspeed");
    const bool watcher_enabled = !(settings.contains("reconnect_watcher") && settings["reconnect_watcher"].is_boolean() && !settings["reconnect_watcher"].get<bool>());
    std::unique_ptr<LightspeedNotificationSource> events;
    std::shared_ptr<hid_device> watcher_notifications;
    if(watcher_enabled && !short_report_path.empty())
    {
#ifdef _WIN32
        events = OpenLightspeedNotifications(short_report_path);
#endif
        if(!events)
        {
            if(hid_device* watcher_dev = hid_open_path(short_report_path.c_str()))
            {
                watcher_notifications.reset(watcher_dev, hid_close);
            }
        }
    }

    wireless_map                wireless_devices;
    std::map<uint8_t, bool>     link_up;
    unsigned int device_count   = getWirelessDevice(device_usages, dev_pid, &wireless_devices, &link_up);

    /*-----------------------------------------------------------------*\
    | Lightspeed Receivers will only have one paired /connected device  |
    | Unifying Receivers can have up to 6 devices paired / connected    |
    \*-----------------------------------------------------------------*/
    /*-------------------------------------------------*\
    | Create mutex to prevent the controllers sharing a |
    |   receiver from interfering with each other       |
    \*-------------------------------------------------*/
    std::shared_ptr<std::mutex>       logitech_mutex = std::make_shared<std::mutex>();
    LightspeedSlotList                slot_list;

    for(wireless_map::iterator wd = wireless_devices.begin(); wd != wireless_devices.end(); wd++)
    {
        const int attempts = lightspeedDetectionAttempts(wd->second, link_up, events || watcher_notifications);
        slot_list.emplace_back(wd->second, CreateLogitechLightspeedDeviceWithAttempts(path, device_usages, wd->second, dev_pid, true, logitech_mutex, attempts));
    }

    /*-------------------------------------------------*\
    | Watch even when enumeration found nothing: late   |
    |   announcements and wakes still register devices  |
    \*-------------------------------------------------*/
    if(!watcher_enabled)
    {
        LOG_INFO("[Lightspeed watcher] Disabled by LogitechLightspeed.reconnect_watcher");
        return;
    }
    if(device_count == 0)
    {
        LOG_INFO("[Lightspeed watcher] No devices enumerated on receiver %04X; waiting for connections", dev_pid);
    }
    const bool watching = StartLogitechLightspeedWatcher(path, device_usages, dev_pid, logitech_mutex, slot_list, link_up, watcher_notifications, std::move(events), short_report_path, settings);

    /*-------------------------------------------------*\
    | A missing receiver is recovered once a rescan     |
    |   watches it again. Otherwise keep it tracked     |
    |   for a retry.                                    |
    \*-------------------------------------------------*/
    if(watching && !short_report_path.empty())
    {
        ResourceManager::get()->ForgetHardwareReturn(short_report_path);
    }
}

/*-------------------------------------------------------------------------------------------------------------------------------------------------*\
| Lightspeed Receivers (Windows Wireless)                                                                                                           |
\*-------------------------------------------------------------------------------------------------------------------------------------------------*/
REGISTER_HID_DETECTOR_IPU("Logitech Lightspeed Receiver",                        DetectLogitechLightspeedReceiver,   LOGITECH_VID, LOGITECH_G_LIGHTSPEED_RECEIVER_PID,   2, 0xFF00, 1);
REGISTER_HID_DETECTOR_IPU("Logitech G Powerplay Mousepad",                       DetectLogitechLightspeedReceiver,   LOGITECH_VID, LOGITECH_G_LIGHTSPEED_POWERPLAY_PID,  2, 0xFF00, 1);

#endif

/*---------------------------------------------------------------------------------------------------------*\
| Linux Lightspeed Detection                                                                                |
|                                                                                                           |
| The Linux kernel handles detecting wireless devices connected to a Unifying Receiver.                     |
\*---------------------------------------------------------------------------------------------------------*/
#ifdef __linux__

void DetectLogitechWireless(hid_device_info* info, const std::string& /*name*/)
{
    /*-----------------------------------------------------------------*\
    | Wireless lightspeed devices on Linux are handled by the Kernel    |
    |   and as such can largely be treated as Wired with the caveat     |
    |   that they may not be connected                                  |
    \*-----------------------------------------------------------------*/
    //char        *path           = info->path;
    usages      device_usages;
    hid_device* dev             = hid_open_path(info->path);

    if(dev)
    {
        LOG_DEBUG("Adding Usage %i for device @ path %s", info->usage, info->path);
        device_usages.emplace((uint8_t)info->usage, std::shared_ptr<hid_device>(dev, hid_close));
    }
    else
    {
        LOG_DEBUG("Error opening Usage %i for device @ path %s", info->usage, info->path);
    }

    if(device_usages.size() > 0)
    {
        /*-------------------------------------------------*\
        | Create mutex to prevent the controllers sharing a |
        |   receiver from interfering with each other       |
        \*-------------------------------------------------*/
        std::shared_ptr<std::mutex>       logitech_mutex = std::make_shared<std::mutex>();

        CreateLogitechLightspeedDevice(info->path, device_usages, LOGITECH_DEFAULT_DEVICE_INDEX, info->product_id, true, logitech_mutex);
    }
}

/*--------------------------------------------------------------------------------------------------------------------------------------------------*\
| Lightspeed Devices (Linux Wireless)                                                                                                                |
|                                                                                                                                                    |
|    DUMMY_DEVICE_DETECTOR("Logitech G Lightspeed Receiver", DetectLogitechWireless, 0x046D, 0xC539 )                                                |
|    DUMMY_DEVICE_DETECTOR("Logitech Powerplay Mat Receiver", DetectLogitechWireless, 0x046D, 0xC53A )                                               |
\*--------------------------------------------------------------------------------------------------------------------------------------------------*/
REGISTER_HID_DETECTOR_IPU("Logitech G403 Wireless Gaming Mouse",                DetectLogitechWireless,     LOGITECH_VID, LOGITECH_G403_LIGHTSPEED_VIRTUAL_PID,         2, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G502 Wireless Gaming Mouse",                DetectLogitechWireless,     LOGITECH_VID, LOGITECH_G502_LIGHTSPEED_VIRTUAL_PID,         2, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G703 Wireless Gaming Mouse",                DetectLogitechWireless,     LOGITECH_VID, LOGITECH_G703_LIGHTSPEED_VIRTUAL_PID,         2, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G703 HERO Wireless Gaming Mouse",           DetectLogitechWireless,     LOGITECH_VID, LOGITECH_G703_HERO_LIGHTSPEED_VIRTUAL_PID,    2, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G900 Wireless Gaming Mouse",                DetectLogitechWireless,     LOGITECH_VID, LOGITECH_G900_LIGHTSPEED_VIRTUAL_PID,         2, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G903 Wireless Gaming Mouse",                DetectLogitechWireless,     LOGITECH_VID, LOGITECH_G903_LIGHTSPEED_VIRTUAL_PID,         2, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G903 HERO Wireless Gaming Mouse",           DetectLogitechWireless,     LOGITECH_VID, LOGITECH_G903_LIGHTSPEED_VIRTUAL_HERO_PID,    2, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G Pro Wireless Gaming Mouse",               DetectLogitechWireless,     LOGITECH_VID, LOGITECH_G_PRO_WIRELESS_VIRTUAL_PID,          2, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech Powerplay Mat",                             DetectLogitechWireless,     LOGITECH_VID, LOGITECH_POWERPLAY_MAT_VIRTUAL_PID,           2, 0xFF00, 2);

#endif

/*-------------------------------------------------------------------------------------------------------------------------------------------------*\
| Lightspeed Wireless Devices (Common Wired)                                                                                                        |
|   G502 changed to PU to accomodate old and new firmware. Other devices may require similar update #4627                                           |
\*-------------------------------------------------------------------------------------------------------------------------------------------------*/
REGISTER_HID_DETECTOR_PU("Logitech G502 Wireless Gaming Mouse (wired)",         DetectLogitechWired,        LOGITECH_VID, LOGITECH_G502_LIGHTSPEED_PID,                    0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G502 Proteus Spectrum Gaming Mouse",        DetectLogitechWired,        LOGITECH_VID, LOGITECH_G502_PROTEUS_SPECTRUM_PID,           1, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G502 HERO Gaming Mouse",                    DetectLogitechWired,        LOGITECH_VID, LOGITECH_G502_HERO_PID,                       1, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G403 Prodigy Gaming Mouse",                 DetectLogitechWired,        LOGITECH_VID, LOGITECH_G403_PID,                            1, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G403 Wireless Gaming Mouse (wired)",        DetectLogitechWired,        LOGITECH_VID, LOGITECH_G403_LIGHTSPEED_PID,                 1, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G703 Wireless Gaming Mouse (wired)",        DetectLogitechWired,        LOGITECH_VID, LOGITECH_G703_LIGHTSPEED_PID,                 1, 0xFF00, 2);
REGISTER_HID_DETECTOR_PU("Logitech G703 HERO Wireless Gaming Mouse (wired)",    DetectLogitechWired,        LOGITECH_VID, LOGITECH_G703_HERO_LIGHTSPEED_PID,               0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G900 Wireless Gaming Mouse (wired)",        DetectLogitechWired,        LOGITECH_VID, LOGITECH_G900_LIGHTSPEED_PID,                 1, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G903 Wireless Gaming Mouse (wired)",        DetectLogitechWired,        LOGITECH_VID, LOGITECH_G903_LIGHTSPEED_PID,                 1, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G903 HERO Wireless Gaming Mouse (wired)",   DetectLogitechWired,        LOGITECH_VID, LOGITECH_G903_LIGHTSPEED_HERO_PID,            2, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G Pro Wireless Gaming Mouse (wired)",       DetectLogitechWired,        LOGITECH_VID, LOGITECH_G_PRO_WIRELESS_PID,                  2, 0xFF00, 2);
REGISTER_HID_DETECTOR_IPU("Logitech G633 Gaming Headset",                       DetectLogitechWired,        LOGITECH_VID, LOGITECH_G633_PID,                            3, 0xFF43, 514);
REGISTER_HID_DETECTOR_IPU("Logitech G635 Gaming Headset",                       DetectLogitechWired,        LOGITECH_VID, LOGITECH_G635_PID,                            3, 0xFF43, 514);
REGISTER_HID_DETECTOR_IPU("Logitech G733 Gaming Headset",                       DetectLogitechWired,        LOGITECH_VID, LOGITECH_G733_PID,                            3, 0xFF43, 514);
REGISTER_HID_DETECTOR_IPU("Logitech G733 Gaming Headset",                       DetectLogitechWired,        LOGITECH_VID, LOGITECH_G733_2_PID,                          3, 0xFF43, 514);
REGISTER_HID_DETECTOR_IPU("Logitech G733 Gaming Headset",                       DetectLogitechWired,        LOGITECH_VID, LOGITECH_G733_3_PID,                          3, 0xFF43, 514);
REGISTER_HID_DETECTOR_IPU("Logitech G935 Gaming Headset",                       DetectLogitechWired,        LOGITECH_VID, LOGITECH_G935_PID,                            3, 0xFF43, 514);
