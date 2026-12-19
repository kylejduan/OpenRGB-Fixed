/*---------------------------------------------------------*\
| NetworkClient.cpp                                         |
|                                                           |
|   OpenRGB SDK network client                              |
|                                                           |
|   Adam Honse (CalcProgrammer1)                09 May 2020 |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <memory>
#include "NetworkClient.h"
#include "RGBController_Network.h"

#ifdef _WIN32
#include <windows.h>
#define MSG_NOSIGNAL 0
#endif

#ifdef __APPLE__
#include <unistd.h>
#endif

#ifdef __linux__
#include <unistd.h>
#include <netinet/tcp.h>
#endif

#ifdef __linux__
const int yes = 1;
#else
const char yes = 1;
#endif

using namespace std::chrono_literals;

NetworkClient::NetworkClient(std::vector<RGBController *>& control) : controllers(control)
{
    port_ip                             = "127.0.0.1";
    port_num                            = OPENRGB_SDK_PORT;
    client_string_sent                  = false;
    client_sock                         = INVALID_SOCKET;
    client_active                       = false;
    protocol_initialized                = false;
    server_connected                    = false;
    server_protocol_version             = 0;
    server_protocol_version_received    = false;
    server_reinitialize                 = false;
    change_in_progress                  = false;
    stale_controller_count_reply        = false;
    stale_controller_data_reply         = false;
    requested_controllers               = 0;
    ResetControllerRequests();

    ListenThread            = NULL;
    ConnectionThread        = NULL;
}

NetworkClient::~NetworkClient()
{
    StopClient();
}

void NetworkClient::ClearCallbacks()
{
    std::lock_guard<std::mutex> lock(ClientInfoChangeMutex);
    ClientInfoChangeCallbacks.clear();
    ClientInfoChangeCallbackArgs.clear();
}

void NetworkClient::ClientInfoChanged()
{
    std::vector<NetClientCallback> callbacks;
    std::vector<void*> arguments;
    {
        std::lock_guard<std::mutex> lock(ClientInfoChangeMutex);
        callbacks = ClientInfoChangeCallbacks;
        arguments = ClientInfoChangeCallbackArgs;
    }
    std::lock_guard<std::mutex> list_lock(ControllerListMutex);
    for(std::size_t index = 0; index < callbacks.size(); ++index)
    {
        callbacks[index](arguments[index]);
    }
}

std::string NetworkClient::GetIP()
{
    return port_ip;
}

unsigned short NetworkClient::GetPort()
{
    return port_num;
}

unsigned int NetworkClient::GetProtocolVersion()
{
    const unsigned int version = server_protocol_version.load();
    return(version > OPENRGB_SDK_PROTOCOL_VERSION ? OPENRGB_SDK_PROTOCOL_VERSION : version);
}

bool NetworkClient::GetConnected()
{
    return(server_connected);
}

bool NetworkClient::GetOnline()
{
    // The device list is published only after the protocol and name exchange.
    return(server_connected && server_initialized);
}

bool NetworkClient::WaitForConnection(std::chrono::milliseconds timeout)
{
    std::unique_lock<std::mutex> lock(connection_mutex);
    connection_cv.wait_for(lock, timeout, [this] { return !client_active || GetConnected(); });
    return(GetConnected());
}

bool NetworkClient::WaitForOnline(std::chrono::milliseconds timeout)
{
    std::unique_lock<std::mutex> lock(connection_mutex);
    connection_cv.wait_for(lock, timeout, [this] { return !client_active || GetOnline(); });
    return(GetOnline());
}

void NetworkClient::RegisterClientInfoChangeCallback(NetClientCallback new_callback, void * new_callback_arg)
{
    std::lock_guard<std::mutex> lock(ClientInfoChangeMutex);
    ClientInfoChangeCallbacks.push_back(new_callback);
    ClientInfoChangeCallbackArgs.push_back(new_callback_arg);
}

void NetworkClient::SetIP(std::string new_ip)
{
    if(server_connected == false)
    {
        port_ip = new_ip;
    }
}

void NetworkClient::SetName(std::string new_name)
{
    client_name = new_name;

    if(server_connected == true)
    {
        SendData_ClientString();
    }
}

void NetworkClient::SetPort(unsigned short new_port)
{
    if(server_connected == false)
    {
        port_num = new_port;
    }
}

bool NetworkClient::ConfigurePort()
{
    char port_str[6];
    snprintf(port_str, 6, "%d", port_num);

    return(port.tcp_client(port_ip.c_str(), port_str));
}

void NetworkClient::StartClient()
{
    ConfigurePort();
    StartConnectionThread();
}

bool NetworkClient::TryStartLocalClient()
{
    // The automatic loopback check runs on the detection thread. Only
    // start persistent workers if the single connection attempt succeeds.
    if(!ConfigurePort() || !port.tcp_client_connect(50ms) || !StartListener())
    {
        return(false);
    }

    StartConnectionThread();
    return(true);
}

bool NetworkClient::StartListener()
{
#ifdef _WIN32
    receive_operation.hEvent = WSACreateEvent();
    if(receive_operation.hEvent == WSA_INVALID_EVENT)
    {
        port.tcp_close();
        return(false);
    }
#endif
    {
        std::lock_guard<std::mutex> lock(send_in_progress);
        std::lock_guard<std::mutex> lifetime(socket_lifetime_mutex);
        client_sock = port.sock;
#ifdef _WIN32
        DWORD send_timeout = 4000;
#else
        timeval send_timeout{4, 0};
#endif
        setsockopt(client_sock, SOL_SOCKET, SO_SNDTIMEO,
                   reinterpret_cast<const char*>(&send_timeout), sizeof(send_timeout));
    }
    printf("Connected to server\n");
    server_initialized = false;
    server_connected = true;
    ListenThread = new std::thread(&NetworkClient::ListenThreadFunction, this);
    return(true);
}

void NetworkClient::StartConnectionThread()
{
    client_active = true;

    /*---------------------------------------------------------*\
    | Start the connection thread                               |
    \*---------------------------------------------------------*/
    ConnectionThread = new std::thread(&NetworkClient::ConnectionThreadFunction, this);

    /*---------------------------------------------------------*\
    | Client info has changed, call the callbacks               |
    \*---------------------------------------------------------*/
    ClientInfoChanged();
}

void NetworkClient::StopListener()
{
    if(ListenThread)
    {
#ifdef _WIN32
        // StopClient clears server_connected under the same mutex used
        // to submit reads. No new read can slip past cancellation.
        CancelIoEx(reinterpret_cast<HANDLE>(client_sock), &receive_operation);
#else
        shutdown(client_sock, SD_RECEIVE);
#endif
        ListenThread->join();
#ifdef _WIN32
        WSACloseEvent(receive_operation.hEvent);
#endif
        delete ListenThread;
        ListenThread = nullptr;
        std::lock_guard<std::mutex> lock(send_in_progress);
        std::lock_guard<std::mutex> lifetime(socket_lifetime_mutex);
        port.tcp_close();
        client_sock = INVALID_SOCKET;
    }
}

void NetworkClient::StopClient()
{
    client_active = false;
    {
        std::lock_guard<std::mutex> lifetime(socket_lifetime_mutex);
        if(client_sock != INVALID_SOCKET)
        {
            // A sender may be blocked while holding connection_mutex.
            shutdown(client_sock, SD_BOTH);
        }
    }
    {
        std::lock_guard<std::mutex> lock(connection_mutex);
        server_connected = false;
    }
    connection_cv.notify_all();

    // Only the connection worker can replace a running listener. Join it
    // first so it cannot install another socket while we are stopping.
    if(ConnectionThread)
    {
        ConnectionThread->join();
        delete ConnectionThread;
        ConnectionThread = nullptr;
    }
    StopListener();
    ClientInfoChanged();
}

void NetworkClient::ConnectionThreadFunction()
{
    std::unique_lock<std::mutex> lock(connection_mutex);

    while(client_active)
    {
        if(!server_connected)
        {
            if(ListenThread)
            {
                lock.unlock();
                StopListener();
                lock.lock();
                // Pace reconnects even when a server repeatedly accepts
                // the connection and immediately closes it.
                if(connection_cv.wait_for(lock, 1s, [this] { return !client_active; }))
                {
                    break;
                }
            }

            // Neither joining a previous listener nor connecting to a
            // remote host should keep callers from timing out their waits.
            lock.unlock();
            const bool connected = client_active && port.tcp_client_connect(4s, &client_active);
            lock.lock();
            if(!client_active)
            {
                if(connected)
                {
                    port.tcp_close();
                }
                break;
            }
            if(!connected || !StartListener())
            {
                printf("Connection attempt failed\n");
                connection_cv.wait_for(lock, 1s, [this] { return !client_active; });
                continue;
            }

            connection_cv.notify_all();
            lock.unlock();
            ClientInfoChanged();
            lock.lock();
            continue;
        }

        if(!protocol_initialized)
        {
            SendRequest_ProtocolVersion();
            connection_cv.wait_for(lock, 1s, [this]
            {
                return !client_active || !server_connected || server_protocol_version_received;
            });
            if(!client_active || !server_connected)
            {
                continue;
            }
            // Legacy servers do not respond to a version request.
            if(!server_protocol_version_received)
            {
                server_protocol_version = 0;
            }
            protocol_initialized = true;
        }

        if(!client_string_sent)
        {
            SendData_ClientString();
            client_string_sent = true;
        }

        if(change_in_progress)
        {
            connection_cv.wait(lock, [this] { return !change_in_progress || !client_active; });
            continue;
        }

        // A count cannot be mistaken for an old device description. Ask
        // for it immediately, unless a previous count is still in flight.
        if(!server_controller_count_requested && !stale_controller_count_reply)
        {
            server_controller_count_requested = true;
            SendRequest_ControllerCount();
        }

        if(stale_controller_count_reply || stale_controller_data_reply)
        {
            // Re-evaluate both kinds of requests on any state change. A
            // second rescan can overtake our count while data is pending.
            if(std::chrono::steady_clock::now() < stale_reply_deadline)
            {
                connection_cv.wait_until(lock, stale_reply_deadline);
                continue;
            }

            // A server can drop an old request during a rescan. Reconnect
            // rather than wait indefinitely for its obsolete reply.
            server_connected = false;
            lock.unlock();
            {
                std::lock_guard<std::mutex> lifetime(socket_lifetime_mutex);
                if(client_sock != INVALID_SOCKET)
                {
#ifdef _WIN32
                    CancelIoEx(reinterpret_cast<HANDLE>(client_sock), &receive_operation);
#endif
                    shutdown(client_sock, SD_BOTH);
                }
            }
            lock.lock();
            continue;
        }

        if(server_controller_count_received && !server_initialized)
        {
            if(requested_controllers < server_controller_count)
            {
                if(!controller_data_requested)
                {
                    controller_data_requested = true;
                    SendRequest_ControllerData(requested_controllers);
                }
                if(controller_data_received)
                {
                    requested_controllers++;
                    controller_data_requested = false;
                    continue;
                }
            }
            else
            {
                {
                    std::lock_guard<std::mutex> list_lock(ControllerListMutex);
                    controllers.insert(controllers.end(), server_controllers.begin(), server_controllers.end());
                }
                server_initialized = true;
                connection_cv.notify_all();
                lock.unlock();
                ClientInfoChanged();
                lock.lock();
                continue;
            }
        }

        // Replies, list changes, disconnects and stop all publish their
        // state under connection_mutex. Recheck it on every wakeup.
        connection_cv.wait(lock);
    }
}

bool NetworkClient::ReadExact(char* buffer, int remaining)
{
    while(remaining > 0)
    {
#ifdef _WIN32
        // A pending Winsock select/recv can outlive shutdown(SD_RECEIVE).
        // Keep one cancellable read in flight and wait for its completion
        // before reusing the event or releasing the destination buffer.
        WSABUF input{static_cast<ULONG>(remaining), buffer};
        DWORD flags = 0;
        DWORD count = 0;
        {
            std::lock_guard<std::mutex> lock(connection_mutex);
            if(!server_connected)
            {
                return(false);
            }
            WSAEVENT event = receive_operation.hEvent;
            receive_operation = {};
            receive_operation.hEvent = event;
            if(WSARecv(client_sock, &input, 1, nullptr, &flags, &receive_operation, nullptr) == SOCKET_ERROR
            && WSAGetLastError() != WSA_IO_PENDING)
            {
                return(false);
            }
        }
        if(!WSAGetOverlappedResult(client_sock, &receive_operation, &count, TRUE, &flags))
        {
            return(false);
        }
#else
#ifdef __linux__
        setsockopt(client_sock, IPPROTO_TCP, TCP_QUICKACK, &yes, sizeof(yes));
#endif
        const int count = recv(client_sock, buffer, remaining, 0);
        if(count < 0 && errno == EINTR)
        {
            continue;
        }
#endif
        if(count <= 0 || !server_connected)
        {
            return(false);
        }
        buffer += count;
        remaining -= count;
    }
    return(true);
}

void NetworkClient::ListenThreadFunction()
{
    printf("Network client listener started\n");

    while(server_connected)
    {
        NetPacketHeader header;
        if(!ReadExact(reinterpret_cast<char*>(&header), sizeof(header))
        || std::memcmp(header.pkt_magic, openrgb_sdk_magic, OPENRGB_SDK_MAGIC_SIZE) != 0
        || header.pkt_size > OPENRGB_SDK_MAX_PACKET_SIZE)
        {
            break;
        }

        // Version and count replies fit on the stack. A partial device
        // description is released even when the connection is stopped.
        alignas(unsigned int) char small_reply[sizeof(unsigned int)];
        std::unique_ptr<char[]> payload;
        char* data = small_reply;
        if(header.pkt_size > sizeof(small_reply))
        {
            payload.reset(new char[header.pkt_size]);
            data = payload.get();
        }
        if(!ReadExact(data, header.pkt_size))
        {
            break;
        }

        switch(header.pkt_id)
        {
            case NET_PACKET_ID_REQUEST_CONTROLLER_COUNT:
                ProcessReply_ControllerCount(header.pkt_size, data);
                break;

            case NET_PACKET_ID_REQUEST_CONTROLLER_DATA:
                ProcessReply_ControllerData(header.pkt_size, data, header.pkt_dev_idx);
                break;

            case NET_PACKET_ID_REQUEST_PROTOCOL_VERSION:
                ProcessReply_ProtocolVersion(header.pkt_size, data);
                break;

            case NET_PACKET_ID_DEVICE_LIST_UPDATED:
                ProcessRequest_DeviceListChanged();
                break;
        }
    }

    printf("Client socket has been closed\n");
    {
        std::lock_guard<std::mutex> lock(connection_mutex);
        client_string_sent                  = false;
        protocol_initialized                = false;
        server_protocol_version_received    = false;
        server_protocol_version             = 0;
        server_connected                    = false;
        ResetControllerRequests();
        stale_controller_count_reply        = false;
        stale_controller_data_reply         = false;
    }
    connection_cv.notify_all();
    ClearServerControllers();
}

void NetworkClient::ResetControllerRequests()
{
    // Keep the last requested index until the new count is known.
    controller_data_requested           = false;
    controller_data_received            = false;
    server_controller_count             = 0;
    server_controller_count_requested   = false;
    server_controller_count_received    = false;
    server_initialized                  = false;
}

void NetworkClient::ClearServerControllers()
{
    std::vector<RGBController*> removed;
    {
        std::lock_guard<std::mutex> lock(ControllerListMutex);
        removed.swap(server_controllers);
        for(RGBController* controller : removed)
        {
            auto it = std::find(controllers.begin(), controllers.end(), controller);
            if(it != controllers.end())
            {
                controllers.erase(it);
            }
        }
    }

    for(RGBController* controller : removed)
    {
        controller->StopDeviceThread();
        delete controller;
    }
    ClientInfoChanged();
}

void NetworkClient::WaitOnControllerData()
{
    std::unique_lock<std::mutex> lock(connection_mutex);
    connection_cv.wait_for(lock, 1s, [this]
    {
        return !client_active || !server_connected || controller_data_received;
    });
}

void NetworkClient::ProcessReply_ControllerCount(unsigned int data_size, char * data)
{
    if(data_size == sizeof(unsigned int))
    {
        std::lock_guard<std::mutex> lock(connection_mutex);
        if(stale_controller_count_reply)
        {
            stale_controller_count_reply = false;
            connection_cv.notify_all();
            return;
        }
        if(!server_controller_count_requested || server_controller_count_received)
        {
            return;
        }
        memcpy(&server_controller_count, data, sizeof(unsigned int));

        // The server omits replies for removed devices. If the old index
        // no longer exists, a late reply cannot match any new request.
        if(requested_controllers >= server_controller_count)
        {
            stale_controller_data_reply = false;
        }
        if(!stale_controller_data_reply)
        {
            requested_controllers = 0;
        }
        server_controller_count_received    = true;
        controller_data_requested           = false;
        connection_cv.notify_all();

        printf("Client: Received controller count from server: %d\r\n", server_controller_count);
    }
}

void NetworkClient::ProcessReply_ControllerData(unsigned int data_size, char * data, unsigned int dev_idx)
{
    std::lock_guard<std::mutex> state_lock(connection_mutex);
    if(stale_controller_data_reply)
    {
        if(dev_idx != requested_controllers)
        {
            return;
        }
        stale_controller_data_reply = false;
        requested_controllers = 0;
        connection_cv.notify_all();
        return;
    }
    if(!server_connected || change_in_progress)
    {
        return;
    }
    if(!server_initialized && (!server_controller_count_received || !controller_data_requested
        || dev_idx != requested_controllers || dev_idx >= server_controller_count))
    {
        return;
    }

    /*---------------------------------------------------------*\
    | Verify the controller description size (first 4 bytes of  |
    | data) matches the packet size in the header               |
    \*---------------------------------------------------------*/
    unsigned int description_size;
    if(data_size < sizeof(description_size))
    {
        return;
    }
    std::memcpy(&description_size, data, sizeof(description_size));
    if(data_size == description_size)
    {
        RGBController_Network * new_controller   = new RGBController_Network(this, dev_idx);

        new_controller->ReadDeviceDescription((unsigned char *)data, GetProtocolVersion());

        /*-----------------------------------------------------*\
        | Mark this controller as remote owned                  |
        \*-----------------------------------------------------*/
        new_controller->flags &= ~CONTROLLER_FLAG_LOCAL;
        new_controller->flags |= CONTROLLER_FLAG_REMOTE;

        std::lock_guard<std::mutex> list_lock(ControllerListMutex);

        if(server_initialized && dev_idx >= server_controllers.size())
        {
            delete new_controller;
            return;
        }

        if(dev_idx >= server_controllers.size())
        {
            server_controllers.push_back(new_controller);
        }
        else
        {
            if(server_controllers[dev_idx]->zones.size() != new_controller->zones.size())
            {
                // An in-place refresh cannot safely merge a different zone
                // layout. The next list notification rebuilds the controller.
                delete new_controller;
                return;
            }
            server_controllers[dev_idx]->active_mode = new_controller->active_mode;
            server_controllers[dev_idx]->leds.clear();
            server_controllers[dev_idx]->leds        = new_controller->leds;
            server_controllers[dev_idx]->colors.clear();
            server_controllers[dev_idx]->colors      = new_controller->colors;
            for(unsigned int i = 0; i < server_controllers[dev_idx]->zones.size(); i++)
            {
                server_controllers[dev_idx]->zones[i].leds_count = new_controller->zones[i].leds_count;
                server_controllers[dev_idx]->zones[i].segments.clear();
                server_controllers[dev_idx]->zones[i].segments = new_controller->zones[i].segments;
            }
            server_controllers[dev_idx]->SetupColors();

            delete new_controller;
        }

        controller_data_received = true;
        connection_cv.notify_all();
    }
}

void NetworkClient::ProcessReply_ProtocolVersion(unsigned int data_size, char * data)
{
    if(data_size == sizeof(unsigned int))
    {
        unsigned int version;
        memcpy(&version, data, sizeof(version));
        std::lock_guard<std::mutex> lock(connection_mutex);
        if(!protocol_initialized && !server_protocol_version_received)
        {
            server_protocol_version = version;
            server_protocol_version_received = true;
            connection_cv.notify_all();
        }
    }
}

void NetworkClient::ProcessRequest_DeviceListChanged()
{
    {
        std::lock_guard<std::mutex> lock(connection_mutex);
        change_in_progress = true;
        const bool already_waiting = stale_controller_count_reply || stale_controller_data_reply;
        stale_controller_count_reply |= server_controller_count_requested && !server_controller_count_received;
        stale_controller_data_reply |= controller_data_requested && !controller_data_received;
        if(!already_waiting && (stale_controller_count_reply || stale_controller_data_reply))
        {
            stale_reply_deadline = std::chrono::steady_clock::now() + 2s;
        }
        ResetControllerRequests();
    }

    ClearServerControllers();

    {
        std::lock_guard<std::mutex> lock(connection_mutex);
        change_in_progress = false;
    }
    connection_cv.notify_all();
}

bool NetworkClient::SendPacket(unsigned int index, unsigned int id, const void* data, unsigned int size)
{
    if(size > OPENRGB_SDK_MAX_PACKET_SIZE || (size != 0 && data == nullptr))
    {
        return(false);
    }

    NetPacketHeader header;
    InitNetPacketHeader(&header, index, id, size);
    std::lock_guard<std::mutex> lock(send_in_progress);
    if(!server_connected || client_sock == INVALID_SOCKET)
    {
        return(false);
    }

    const auto deadline = std::chrono::steady_clock::now() + 4s;
    const auto write_all = [this, deadline](const char* bytes, unsigned int remaining)
    {
        while(remaining > 0 && server_connected && std::chrono::steady_clock::now() < deadline)
        {
            const int count = send(client_sock, bytes, remaining, MSG_NOSIGNAL);
            if(count <= 0)
            {
#ifndef _WIN32
                if(count < 0 && errno == EINTR)
                {
                    continue;
                }
#endif
                return(false);
            }
            bytes += count;
            remaining -= count;
        }
        return(remaining == 0);
    };

    const bool complete = write_all(reinterpret_cast<const char*>(&header), sizeof(header))
                       && write_all(static_cast<const char*>(data), size);
    if(!complete)
    {
        // A truncated packet cannot be repaired on this connection.
        shutdown(client_sock, SD_BOTH);
    }
    return(complete);
}

void NetworkClient::SendData_ClientString()
{
    SendPacket(0, NET_PACKET_ID_SET_CLIENT_NAME, client_name.c_str(),
               static_cast<unsigned int>(client_name.size() + 1));
}

void NetworkClient::SendRequest_ControllerCount()
{
    SendPacket(0, NET_PACKET_ID_REQUEST_CONTROLLER_COUNT, nullptr, 0);
}

void NetworkClient::SendRequest_ControllerData(unsigned int dev_idx)
{
    const unsigned int version = GetProtocolVersion();
    controller_data_received = false;
    SendPacket(dev_idx, NET_PACKET_ID_REQUEST_CONTROLLER_DATA,
               version == 0 ? nullptr : &version, version == 0 ? 0 : sizeof(version));
}

void NetworkClient::SendRequest_ProtocolVersion()
{
    const unsigned int version = OPENRGB_SDK_PROTOCOL_VERSION;
    SendPacket(0, NET_PACKET_ID_REQUEST_PROTOCOL_VERSION, &version, sizeof(version));
}

void NetworkClient::SendRequest_RescanDevices()
{
    if(GetProtocolVersion() >= 5)
    {
        SendPacket(0, NET_PACKET_ID_REQUEST_RESCAN_DEVICES, nullptr, 0);
    }
}

void NetworkClient::SendRequest_RGBController_ClearSegments(unsigned int dev_idx, int zone)
{
    if(!change_in_progress)
    {
        SendPacket(dev_idx, NET_PACKET_ID_RGBCONTROLLER_CLEARSEGMENTS, &zone, sizeof(zone));
    }
}

void NetworkClient::SendRequest_RGBController_AddSegment(unsigned int dev_idx, unsigned char * data, unsigned int size)
{
    if(!change_in_progress)
    {
        SendPacket(dev_idx, NET_PACKET_ID_RGBCONTROLLER_ADDSEGMENT, data, size);
    }
}

void NetworkClient::SendRequest_RGBController_ResizeZone(unsigned int dev_idx, int zone, int new_size)
{
    if(!change_in_progress)
    {
        const int request[2] = {zone, new_size};
        SendPacket(dev_idx, NET_PACKET_ID_RGBCONTROLLER_RESIZEZONE, request, sizeof(request));
    }
}

void NetworkClient::SendRequest_RGBController_UpdateLEDs(unsigned int dev_idx, unsigned char * data, unsigned int size)
{
    if(!change_in_progress)
    {
        SendPacket(dev_idx, NET_PACKET_ID_RGBCONTROLLER_UPDATELEDS, data, size);
    }
}

void NetworkClient::SendRequest_RGBController_UpdateZoneLEDs(unsigned int dev_idx, unsigned char * data, unsigned int size)
{
    if(!change_in_progress)
    {
        SendPacket(dev_idx, NET_PACKET_ID_RGBCONTROLLER_UPDATEZONELEDS, data, size);
    }
}

void NetworkClient::SendRequest_RGBController_UpdateSingleLED(unsigned int dev_idx, unsigned char * data, unsigned int size)
{
    if(!change_in_progress)
    {
        SendPacket(dev_idx, NET_PACKET_ID_RGBCONTROLLER_UPDATESINGLELED, data, size);
    }
}

void NetworkClient::SendRequest_RGBController_UpdateMode(unsigned int dev_idx, unsigned char * data, unsigned int size)
{
    if(!change_in_progress)
    {
        SendPacket(dev_idx, NET_PACKET_ID_RGBCONTROLLER_UPDATEMODE, data, size);
    }
}

void NetworkClient::SendRequest_RGBController_SaveMode(unsigned int dev_idx, unsigned char * data, unsigned int size)
{
    if(!change_in_progress)
    {
        SendPacket(dev_idx, NET_PACKET_ID_RGBCONTROLLER_SAVEMODE, data, size);
    }
}

void NetworkClient::SendRequest_RGBController_SetCustomMode(unsigned int dev_idx)
{
    if(!change_in_progress)
    {
        SendPacket(dev_idx, NET_PACKET_ID_RGBCONTROLLER_SETCUSTOMMODE, nullptr, 0);
    }
}

void NetworkClient::SendRequest_LoadProfile(std::string profile_name)
{
    SendPacket(0, NET_PACKET_ID_REQUEST_LOAD_PROFILE, profile_name.c_str(),
               static_cast<unsigned int>(profile_name.size() + 1));
}

void NetworkClient::SendRequest_SaveProfile(std::string profile_name)
{
    SendPacket(0, NET_PACKET_ID_REQUEST_SAVE_PROFILE, profile_name.c_str(),
               static_cast<unsigned int>(profile_name.size() + 1));
}

void NetworkClient::SendRequest_DeleteProfile(std::string profile_name)
{
    SendPacket(0, NET_PACKET_ID_REQUEST_DELETE_PROFILE, profile_name.c_str(),
               static_cast<unsigned int>(profile_name.size() + 1));
}

void NetworkClient::SendRequest_GetProfileList()
{
    SendPacket(0, NET_PACKET_ID_REQUEST_PROFILE_LIST, nullptr, 0);
}

std::vector<std::string> * NetworkClient::ProcessReply_ProfileList(unsigned int data_size, char * data)
{
    std::vector<std::string> * profile_list;

    if(data_size > 0)
    {
        profile_list = new std::vector<std::string>(data_size);

        /*---------------------------------------------------------*\
        | Skip 4 first bytes (data length, unused)                  |
        \*---------------------------------------------------------*/
        unsigned short data_ptr = sizeof(unsigned short);
        unsigned short num_profile;

        memcpy(&num_profile, data, sizeof(unsigned short));
        data_ptr += sizeof(unsigned short);

        for(int i = 0; i < num_profile; i++)
        {
            unsigned short name_len;

            memcpy(&name_len, data, sizeof(unsigned short));
            data_ptr += sizeof(unsigned short);

            std::string profile_name(data, name_len);
            profile_list->push_back(profile_name);

            data_ptr += name_len;
        }

        server_controller_count_received = true;
    }
    else
    {
        profile_list = new std::vector<std::string>(0);
    }

    return profile_list;
}
