/*---------------------------------------------------------*\
| SeagateControllerDetect.cpp                               |
|                                                           |
|   Detector for Seagate                                    |
|                                                           |
|   Adam Honse (CalcProgrammer1)                15 Jun 2023 |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include <memory>
#include "Detector.h"
#include "SeagateController.h"
#include "RGBController_Seagate.h"
#include "scsiapi.h"

/******************************************************************************************\
*                                                                                          *
*   DetectSeagateControllers                                                               *
*                                                                                          *
*           Detects Seagate FireCuda HDD devices                                           *
*                                                                                          *
\******************************************************************************************/

void DetectSeagateControllers()
{
    std::unique_ptr<scsi_device_info, decltype(&scsi_free_enumeration)> devices(scsi_enumerate(NULL, NULL), scsi_free_enumeration);

    for(scsi_device_info* info = devices.get(); info; info = info->next)
    {
        if(strncmp(info->vendor, "Seagate", 7) == 0 && strncmp(info->product, "FireCuda HDD", 12) == 0)
        {
            scsi_device * dev = scsi_open_path(info->path);

            if(dev)
            {
                SeagateController*     controller     = new SeagateController(dev, info->path);
                RGBController_Seagate* rgb_controller = new RGBController_Seagate(controller);

                ResourceManager::get()->RegisterRGBController(rgb_controller);
            }
        }
    }

}   /* DetectSeagateControllers() */

REGISTER_DETECTOR("Seagate Firecuda HDD", DetectSeagateControllers);
