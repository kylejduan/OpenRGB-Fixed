// SPDX-License-Identifier: GPL-2.0-or-later
// Exercise the real SDK client on a private loopback port, without RGB hardware.
#include "NetworkClient.h"
#include "RGBController_Dummy.h"
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <memory>

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

static void Read(SOCKET peer, void* buffer, int size)
{
    char* out = static_cast<char*>(buffer);
    while(size > 0)
    {
        const int count = recv(peer, out, size, 0);
        assert(count > 0);
        out += count;
        size -= count;
    }
}

static void Expect(SOCKET peer, unsigned int id, unsigned int index = 0)
{
    NetPacketHeader header;
    Read(peer, &header, sizeof(header));
    assert(std::memcmp(header.pkt_magic, openrgb_sdk_magic, OPENRGB_SDK_MAGIC_SIZE) == 0);
    assert(header.pkt_id == id && header.pkt_dev_idx == index);
    char body[64]{};
    assert(header.pkt_size <= sizeof(body));
    Read(peer, body, header.pkt_size);
    if(id == NET_PACKET_ID_SET_CLIENT_NAME)
    {
        assert(header.pkt_size == sizeof("fixture") && std::memcmp(body, "fixture", sizeof("fixture")) == 0);
    }
}

static void Reply(SOCKET peer, unsigned int id, const void* data, unsigned int size, unsigned int index = 0)
{
    NetPacketHeader header;
    InitNetPacketHeader(&header, index, id, size);
    std::vector<char> packet(sizeof(header) + size);
    std::memcpy(packet.data(), &header, sizeof(header));
    if(size)
    {
        std::memcpy(packet.data() + sizeof(header), data, size);
    }
    int sent = 0;
    while(sent < static_cast<int>(packet.size()))
    {
        const int count = send(peer, packet.data() + sent, static_cast<int>(packet.size()) - sent, 0);
        assert(count > 0);
        sent += count;
    }
}

static void ReplyCount(SOCKET peer, unsigned int count)
{
    Expect(peer, NET_PACKET_ID_REQUEST_CONTROLLER_COUNT);
    Reply(peer, NET_PACKET_ID_REQUEST_CONTROLLER_COUNT, &count, sizeof(count));
}

static void Stop(NetworkClient& client)
{
    const auto start = Clock::now();
    client.StopClient();
    assert(Clock::now() - start < 2s && "Stopping a listener waited for its socket timeout");
    assert(!client.GetOnline() && !client.GetConnected());
}

static void Unregister(void* arg)
{
    static_cast<NetworkClient*>(arg)->ClearCallbacks();
}

int main()
{
#ifdef _WIN32
    WSADATA data;
    assert(WSAStartup(MAKEWORD(2, 2), &data) == 0);
#endif
    SOCKET server = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    assert(server != INVALID_SOCKET);
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert(bind(server, reinterpret_cast<sockaddr*>(&local), sizeof(local)) == 0);
    socklen_t len = sizeof(local);
    assert(getsockname(server, reinterpret_cast<sockaddr*>(&local), &len) == 0);
    const unsigned short port = ntohs(local.sin_port);
    std::vector<RGBController*> devices;

    // A client callback can remove itself during dispatch.
    {
        NetworkClient client(devices);
        client.RegisterClientInfoChangeCallback(Unregister, &client);
        client.ClientInfoChanged();
    }

    // Reserve the port without listening. No other local app can accept the probe.
    const auto start = Clock::now();
    {
        NetworkClient client(devices);
        client.SetPort(port);
        assert(!client.TryStartLocalClient());
        assert(!client.GetConnected() && !client.GetOnline());
    }
    assert(Clock::now() - start < 1s && "Standalone startup waited for a connection worker");

    assert(listen(server, 4) == 0);
    {
        NetworkClient client(devices);
        client.SetName("fixture");
        client.SetPort(port);
        assert(client.TryStartLocalClient());
        assert(client.GetConnected());
        SOCKET peer = accept(server, nullptr, nullptr);
        assert(peer != INVALID_SOCKET);
        Expect(peer, NET_PACKET_ID_REQUEST_PROTOCOL_VERSION);
        const unsigned int version = OPENRGB_SDK_PROTOCOL_VERSION;
        // Deliver a valid header in pieces. The client must consume the
        // entire message before interpreting the next frame.
        NetPacketHeader response;
        InitNetPacketHeader(&response, 0, NET_PACKET_ID_REQUEST_PROTOCOL_VERSION, sizeof(version));
        const char* bytes = reinterpret_cast<const char*>(&response);
        assert(send(peer, bytes, 3, 0) == 3);
        assert(!client.WaitForOnline(10ms));
        assert(send(peer, bytes + 3, sizeof(response) - 3, 0) == sizeof(response) - 3);
        assert(send(peer, reinterpret_cast<const char*>(&version), sizeof(version), 0) == sizeof(version));
        Expect(peer, NET_PACKET_ID_SET_CLIENT_NAME);
        ReplyCount(peer, 2);

        RGBController_Dummy device;
        device.type = DEVICE_TYPE_KEYBOARD;
        auto expect_devices = [&](std::initializer_list<std::string> expected)
        {
            std::lock_guard<std::mutex> lock(client.ControllerListMutex);
            assert(devices.size() == expected.size());
            size_t index = 0;
            for(const std::string& name : expected)
            {
                assert(devices[index++]->name == name);
            }
        };
        auto send_device = [&](unsigned int index)
        {
            std::unique_ptr<unsigned char[]> description(device.GetDeviceDescription(version));
            unsigned int size;
            std::memcpy(&size, description.get(), sizeof(size));
            Reply(peer, NET_PACKET_ID_REQUEST_CONTROLLER_DATA, description.get(), size, index);
        };
        for(unsigned int i = 0; i < 2; ++i)
        {
            Expect(peer, NET_PACKET_ID_REQUEST_CONTROLLER_DATA, i);
            assert(!client.WaitForOnline(10ms));
            device.name = "keyboard " + std::to_string(i);
            if(i == 0)
            {
                device.zones.emplace_back();
                device.zones.back().name = "Panel";
                device.zones.back().type = ZONE_TYPE_SINGLE;
            }
            send_device(i);
            device.zones.clear();
        }
        assert(client.WaitForOnline(2s));
        assert(client.GetProtocolVersion() == version);
        expect_devices({"keyboard 0", "keyboard 1"});

        // A live update with a different zone count must keep the original
        // controller intact. The old merge indexed past the new zone list.
        device.name = "keyboard 0";
        std::unique_ptr<unsigned char[]> changed_layout(device.GetDeviceDescription(version));
        unsigned int changed_size;
        std::memcpy(&changed_size, changed_layout.get(), sizeof(changed_size));
        client.ProcessReply_ControllerData(changed_size, reinterpret_cast<char*>(changed_layout.get()), 0);
        {
            std::lock_guard<std::mutex> lock(client.ControllerListMutex);
            assert(devices[0]->zones.size() == 1 && devices[0]->zones[0].name == "Panel");
        }

        // A single-controller refresh while online still completes.
        client.SendRequest_ControllerData(1);
        Expect(peer, NET_PACKET_ID_REQUEST_CONTROLLER_DATA, 1);
        send_device(1);
        client.WaitOnControllerData();
        assert(client.GetOnline());
        expect_devices({"keyboard 0", "keyboard 1"});

        // A second rescan overtakes an outstanding count. The old zero
        // must not mark the client online while the new count is pending.
        Reply(peer, NET_PACKET_ID_DEVICE_LIST_UPDATED, nullptr, 0);
        Expect(peer, NET_PACKET_ID_REQUEST_CONTROLLER_COUNT);
        Reply(peer, NET_PACKET_ID_DEVICE_LIST_UPDATED, nullptr, 0);
        const unsigned int zero = 0;
        Reply(peer, NET_PACKET_ID_REQUEST_CONTROLLER_COUNT, &zero, sizeof(zero));
        Expect(peer, NET_PACKET_ID_REQUEST_CONTROLLER_COUNT);
        assert(!client.WaitForOnline(50ms));
        const unsigned int one = 1;
        Reply(peer, NET_PACKET_ID_REQUEST_CONTROLLER_COUNT, &one, sizeof(one));
        Expect(peer, NET_PACKET_ID_REQUEST_CONTROLLER_DATA);

        // A third rescan overtakes an outstanding description. The old
        // device must not be published with the new, empty list.
        Reply(peer, NET_PACKET_ID_DEVICE_LIST_UPDATED, nullptr, 0);
        send_device(0);
        ReplyCount(peer, 0);
        assert(client.WaitForOnline(2s));
        expect_devices({});

        // The server drops a request for an index that no longer exists.
        // Recover the remaining device on this socket, without waiting for
        // the missing reply or forcing another handshake.
        Reply(peer, NET_PACKET_ID_DEVICE_LIST_UPDATED, nullptr, 0);
        ReplyCount(peer, 2);
        Expect(peer, NET_PACKET_ID_REQUEST_CONTROLLER_DATA, 0);
        send_device(0);
        Expect(peer, NET_PACKET_ID_REQUEST_CONTROLLER_DATA, 1);
        Reply(peer, NET_PACKET_ID_DEVICE_LIST_UPDATED, nullptr, 0);
        ReplyCount(peer, 1);
        Expect(peer, NET_PACKET_ID_REQUEST_CONTROLLER_DATA, 0);
        device.name = "remaining keyboard";
        send_device(0);
        assert(client.WaitForOnline(2s));
        expect_devices({device.name});

        // A replacement may reuse the old index. Even if the new count
        // arrives first, a late description must not satisfy a fresh request.
        Reply(peer, NET_PACKET_ID_DEVICE_LIST_UPDATED, nullptr, 0);
        ReplyCount(peer, 1);
        Expect(peer, NET_PACKET_ID_REQUEST_CONTROLLER_DATA, 0);
        Reply(peer, NET_PACKET_ID_DEVICE_LIST_UPDATED, nullptr, 0);
        Expect(peer, NET_PACKET_ID_REQUEST_CONTROLLER_COUNT);
        // A further update supersedes that count. Neither the old count
        // nor data from another index should release the pending slot.
        Reply(peer, NET_PACKET_ID_DEVICE_LIST_UPDATED, nullptr, 0);
        Reply(peer, NET_PACKET_ID_REQUEST_CONTROLLER_COUNT, &zero, sizeof(zero));
        ReplyCount(peer, 1);
        send_device(1);
        assert(!client.WaitForOnline(50ms));
        send_device(0);
        Expect(peer, NET_PACKET_ID_REQUEST_CONTROLLER_DATA, 0);
        assert(!client.WaitForOnline(50ms));
        device.name = "replacement keyboard";
        send_device(0);
        assert(client.WaitForOnline(2s));
        expect_devices({device.name});

        // Reconnect on the same port to a legacy server that ignores the version request.
        closesocket(peer);
        peer = accept(server, nullptr, nullptr);
        assert(peer != INVALID_SOCKET);
        Expect(peer, NET_PACKET_ID_REQUEST_PROTOCOL_VERSION);
        Expect(peer, NET_PACKET_ID_SET_CLIENT_NAME);
        // A late version reply cannot change the format of a pending list.
        Reply(peer, NET_PACKET_ID_REQUEST_PROTOCOL_VERSION, &version, sizeof(version));
        ReplyCount(peer, 1);
        NetPacketHeader legacy;
        Read(peer, &legacy, sizeof(legacy));
        assert(legacy.pkt_id == NET_PACKET_ID_REQUEST_CONTROLLER_DATA && legacy.pkt_size == 0);
        assert(client.GetProtocolVersion() == 0);
        std::unique_ptr<unsigned char[]> description(device.GetDeviceDescription(0));
        unsigned int size;
        std::memcpy(&size, description.get(), sizeof(size));
        Reply(peer, NET_PACKET_ID_REQUEST_CONTROLLER_DATA, description.get(), size);
        assert(client.WaitForOnline(2s));
        expect_devices({device.name});

        // The peer stops reading in the middle of a large LED update.
        // Stopping the client must also release a blocked sender.
        std::vector<unsigned char> leds(OPENRGB_SDK_MAX_PACKET_SIZE);
        std::thread sender([&] { client.SendRequest_RGBController_UpdateLEDs(0, leds.data(), leds.size()); });
        NetPacketHeader frame;
        Read(peer, &frame, sizeof(frame));
        assert(frame.pkt_id == NET_PACKET_ID_RGBCONTROLLER_UPDATELEDS && frame.pkt_size == leds.size());
        Stop(client);
        sender.join();
        assert(devices.empty());
        closesocket(peer);
    }

    // Explicit clients still connect asynchronously. Stop with a reply outstanding.
    {
        NetworkClient client(devices);
        client.SetPort(port);
        client.StartClient();
        assert(client.WaitForConnection(2s));
        SOCKET peer = accept(server, nullptr, nullptr);
        assert(peer != INVALID_SOCKET);
        Expect(peer, NET_PACKET_ID_REQUEST_PROTOCOL_VERSION);
        // Stop during a fragmented reply. The socket and any partial
        // payload must remain valid until the pending read has ended.
        NetPacketHeader header;
        InitNetPacketHeader(&header, 0, NET_PACKET_ID_REQUEST_PROTOCOL_VERSION, 16);
        assert(send(peer, reinterpret_cast<const char*>(&header), sizeof(header), 0) == sizeof(header));
        assert(send(peer, "abc", 3, 0) == 3);
        assert(!client.WaitForOnline(50ms));
        Stop(client);
        closesocket(peer);
    }

    // A rescan can cancel the server's reply to an old count request.
    // The client must reconnect and resume discovery.
    {
        NetworkClient client(devices);
        client.SetName("fixture");
        client.SetPort(port);
        client.StartClient();
        assert(client.WaitForConnection(2s));
        SOCKET peer = accept(server, nullptr, nullptr);
        assert(peer != INVALID_SOCKET);
        Expect(peer, NET_PACKET_ID_REQUEST_PROTOCOL_VERSION);
        const unsigned int version = OPENRGB_SDK_PROTOCOL_VERSION;
        Reply(peer, NET_PACKET_ID_REQUEST_PROTOCOL_VERSION, &version, sizeof(version));
        Expect(peer, NET_PACKET_ID_SET_CLIENT_NAME);
        Expect(peer, NET_PACKET_ID_REQUEST_CONTROLLER_COUNT);
        Reply(peer, NET_PACKET_ID_DEVICE_LIST_UPDATED, nullptr, 0);

        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(server, &readable);
        timeval timeout{5, 0};
        const int ready = select(static_cast<int>(server) + 1, &readable, nullptr, nullptr, &timeout);
        if(ready != 1)
        {
#ifdef _WIN32
            std::fprintf(stderr, "Reconnect did not arrive, select=%d, WSA error=%d, connected=%d\n",
                         ready, WSAGetLastError(), client.GetConnected());
#else
            std::fprintf(stderr, "Reconnect did not arrive, select=%d, errno=%d, connected=%d\n",
                         ready, errno, client.GetConnected());
#endif
        }
        assert(ready == 1);
        SOCKET replacement = accept(server, nullptr, nullptr);
        assert(replacement != INVALID_SOCKET);
        Expect(replacement, NET_PACKET_ID_REQUEST_PROTOCOL_VERSION);
        Stop(client);
        closesocket(peer);
        closesocket(replacement);
    }
    closesocket(server);
#ifdef _WIN32
    WSACleanup();
#endif
    std::puts("PASS: standalone probe, SDK handshake, list refresh, reconnect and stop");
}
