/*---------------------------------------------------------*\
| OpenRGBClientInfoPage.cpp                                 |
|                                                           |
|   User interface for OpenRGB client information page      |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include <mutex>
#include <algorithm>
#include <QCheckBox>
#include "OpenRGBClientInfoPage.h"
#include "ResourceManager.h"
#include "SettingsManager.h"
#include "ui_OpenRGBClientInfoPage.h"

static void UpdateInfoCallback(void * this_ptr)
{
    OpenRGBClientInfoPage * this_obj = (OpenRGBClientInfoPage *)this_ptr;

    QMetaObject::invokeMethod(this_obj, "UpdateInfo", Qt::QueuedConnection);
}

OpenRGBClientInfoPage::OpenRGBClientInfoPage(QWidget *parent) :
    QFrame(parent),
    ui(new Ui::OpenRGBClientInfoPage)
{
    /*-----------------------------------------------------*\
    | Set initial values for GUI fields                     |
    \*-----------------------------------------------------*/
    ui->setupUi(this);
    ui->ClientIPValue->setText("127.0.0.1");
    ui->ClientPortValue->setText(QString::number(OPENRGB_SDK_PORT));

    /*-----------------------------------------------------*\
    | Register callbacks with resource manager              |
    \*-----------------------------------------------------*/
    ResourceManager::get()->RegisterClientInfoChangeCallback(UpdateInfoCallback, this);

    /*-----------------------------------------------------*\
    | Update the information view                           |
    \*-----------------------------------------------------*/
    UpdateInfo();
}

OpenRGBClientInfoPage::~OpenRGBClientInfoPage()
{
    ResourceManager::get()->UnregisterClientInfoChangeCallback(UpdateInfoCallback, this);
    delete ui;
}

void OpenRGBClientInfoPage::changeEvent(QEvent *event)
{
    if(event->type() == QEvent::LanguageChange)
    {
        ui->retranslateUi(this);
    }
}

void OpenRGBClientInfoPage::UpdateInfo()
{
    /*-----------------------------------------------------*\
    | Clear the tree view before recreating its contents    |
    \*-----------------------------------------------------*/
    ui->ClientTree->clear();

    /*-----------------------------------------------------*\
    | Set up the tree view header                           |
    \*-----------------------------------------------------*/
    ui->ClientTree->setColumnCount(5);
    ui->ClientTree->header()->setStretchLastSection(false);
    ui->ClientTree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    ui->ClientTree->setColumnWidth(1, 140);
    ui->ClientTree->setColumnWidth(2, 140);
    ui->ClientTree->setColumnWidth(3, 140);
    ui->ClientTree->setColumnWidth(4, 140);

    /*-------------------------------------------------*\
    | Get Client settings                               |
    \*-------------------------------------------------*/
    json                client_settings;

    client_settings = ResourceManager::get()->GetSettingsManager()->GetSettings("Client");

    /*-----------------------------------------------------*\
    | Loop through all clients in list and display them     |
    \*-----------------------------------------------------*/
    for(NetworkClient* client : ResourceManager::get()->GetClientsSnapshot())
    {
        /*-----------------------------------------------------*\
        | Check to see if this client is in the saved clients   |
        | list                                                  |
        \*-----------------------------------------------------*/
        bool found = false;
        if(client_settings.contains("clients"))
        {
            for(unsigned int saved_client_idx = 0; saved_client_idx < client_settings["clients"].size(); saved_client_idx++)
            {
                if(client_settings["clients"][saved_client_idx].contains("ip") && client_settings["clients"][saved_client_idx].contains("port"))
                {
                    std::string     saved_ip    = client_settings["clients"][saved_client_idx]["ip"];
                    unsigned short  saved_port  = client_settings["clients"][saved_client_idx]["port"];
                    std::string     client_ip   = client->GetIP();
                    unsigned short  client_port = client->GetPort();

                    if((client_ip == saved_ip) && (client_port == saved_port))
                    {
                        found = true;
                        break;
                    }
                }
            }
        }

        /*-----------------------------------------------------*\
        | Create the top level tree widget items and display the|
        | client IP addresses and protocol versions in them     |
        \*-----------------------------------------------------*/
        QTreeWidgetItem* new_top_item = new QTreeWidgetItem(ui->ClientTree);
        new_top_item->setText(0, QString::fromStdString(client->GetIP()));
        new_top_item->setText(1, QString::number(client->GetProtocolVersion()));

        /*-----------------------------------------------------*\
        | Create the save checkbox                              |
        \*-----------------------------------------------------*/
        QCheckBox* checkbox_save                = new QCheckBox( "" );
        ui->ClientTree->setItemWidget(new_top_item, 2, checkbox_save);
        checkbox_save->setChecked(found);

        connect(checkbox_save, &QCheckBox::clicked, this, [this, client](bool checked)
        {
            const auto clients = ResourceManager::get()->GetClientsSnapshot();
            if(std::find(clients.begin(), clients.end(), client) == clients.end()) return;
            SetClientSaved(client, checked);
        });

        /*-----------------------------------------------------*\
        | Create the rescan button if protocol version is 5 or  |
        | greater                                               |
        \*-----------------------------------------------------*/
        if(client->GetProtocolVersion() >= 5)
        {
            QPushButton* button_rescan              = new QPushButton(tr("Rescan Devices"));
            ui->ClientTree->setItemWidget(new_top_item, 3, button_rescan);

            connect(button_rescan, &QPushButton::clicked, this, [client]()
            {
                const auto clients = ResourceManager::get()->GetClientsSnapshot();
                if(std::find(clients.begin(), clients.end(), client) == clients.end()) return;
                client->SendRequest_RescanDevices();
            });
        }

        /*-----------------------------------------------------*\
        | Create the disconnect button                          |
        \*-----------------------------------------------------*/
        QPushButton* button_disconnect          = new QPushButton(tr("Disconnect"));
        ui->ClientTree->setItemWidget(new_top_item, 4, button_disconnect);

        connect(button_disconnect, &QPushButton::clicked, this, [client]()
        {
            ResourceManager::get()->UnregisterNetworkClient(client);
        });

        // This queued GUI update runs after the network callback releases
        // its lock. Copy the display text before a rescan can free a device.
        struct DeviceInfo
        {
            QString     name;
            QStringList zones;
        };
        std::vector<DeviceInfo> devices;
        {
            std::lock_guard<std::mutex> lock(client->ControllerListMutex);
            devices.reserve(client->server_controllers.size());
            for(RGBController* controller : client->server_controllers)
            {
                DeviceInfo info;
                info.name = QString::fromStdString(controller->GetName());
                for(const zone& area : controller->zones)
                {
                    QString text = QString::fromStdString(area.name) + ", " + QString::number(area.leds_count) + " LEDs, ";
                    switch(area.type)
                    {
                        case ZONE_TYPE_SINGLE: text += "Single"; break;
                        case ZONE_TYPE_LINEAR: text += "Linear"; break;
                        case ZONE_TYPE_MATRIX: text += "Matrix"; break;
                    }
                    info.zones.append(text);
                }
                devices.push_back(std::move(info));
            }
        }

        for(const DeviceInfo& device : devices)
        {
            QTreeWidgetItem* item = new QTreeWidgetItem(new_top_item);
            item->setText(0, device.name);
            for(const QString& text : device.zones)
            {
                QTreeWidgetItem* child = new QTreeWidgetItem(item);
                child->setText(0, text);
            }
        }
    }
}

void OpenRGBClientInfoPage::on_ClientConnectButton_clicked()
{
    /*-----------------------------------------------------*\
    | Read the new client IP and Port values from the UI    |
    \*-----------------------------------------------------*/
    unsigned short  port = std::stoi(ui->ClientPortValue->text().toStdString());
    std::string     ip   = ui->ClientIPValue->text().toStdString();

    /*-----------------------------------------------------*\
    | Create a new client and set name, IP, and port values |
    \*-----------------------------------------------------*/
    NetworkClient * rgb_client = new NetworkClient(ResourceManager::get()->GetRGBControllers());

    std::string titleString = "OpenRGB ";
    titleString.append(VERSION_STRING);

    rgb_client->SetIP(ip.c_str());
    rgb_client->SetName(titleString.c_str());
    rgb_client->SetPort(port);

    rgb_client->StartClient();

    /*-----------------------------------------------------*\
    | Add new client to list and register update callback   |
    \*-----------------------------------------------------*/
    ResourceManager::get()->RegisterNetworkClient(rgb_client);
}

void OpenRGBClientInfoPage::SetClientSaved(NetworkClient* save_client, bool saved)
{
    json            client_settings;

    /*-------------------------------------------------*\
    | Get Client settings                               |
    \*-------------------------------------------------*/
    client_settings = ResourceManager::get()->GetSettingsManager()->GetSettings("Client");

    if(saved)
    {
        bool found = false;
        for(unsigned int client_idx = 0; client_idx < client_settings["clients"].size(); client_idx++)
        {
            if(client_settings["clients"][client_idx].contains("ip") && client_settings["clients"][client_idx].contains("port"))
            {
                std::string     client_ip   = client_settings["clients"][client_idx]["ip"];
                unsigned short  client_port = client_settings["clients"][client_idx]["port"];
                std::string     save_ip     = save_client->GetIP();
                unsigned short  save_port   = save_client->GetPort();

                if((client_ip == save_ip) && (client_port == save_port))
                {
                    found = true;
                    break;
                }
            }
        }

        if(!found)
        {
            json new_client;

            new_client["ip"]    = save_client->GetIP();
            new_client["port"]  = save_client->GetPort();

            client_settings["clients"].push_back(new_client);
        }
    }
    else
    {
        if(client_settings.contains("clients"))
        {
            for(unsigned int client_idx = 0; client_idx < client_settings["clients"].size(); client_idx++)
            {
                if(client_settings["clients"][client_idx].contains("ip") && client_settings["clients"][client_idx].contains("port"))
                {
                    std::string     client_ip   = client_settings["clients"][client_idx]["ip"];
                    unsigned short  client_port = client_settings["clients"][client_idx]["port"];
                    std::string     save_ip     = save_client->GetIP();
                    unsigned short  save_port   = save_client->GetPort();

                    if((client_ip == save_ip) && (client_port == save_port))
                    {
                        client_settings["clients"].erase(client_settings["clients"].begin() + client_idx);
                        break;
                    }
                }
            }
        }
    }

    ResourceManager::get()->GetSettingsManager()->SetSettings("Client", client_settings);
    ResourceManager::get()->GetSettingsManager()->SaveSettings();
}
