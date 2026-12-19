#include "pch.h"
#include "Native/UnityBridge.h"

// winsock.h comes with windows.h in the precompiled header; its calls are all this needs.
#pragma comment(lib, "ws2_32.lib")

namespace Multivy::Native::UnityBridge
{
    namespace
    {
        /// One request line to the editor bridge on this loopback port; true
        /// when it answered ok.
        bool Ask(int port, char const* request, DWORD timeout)
        {
            WSADATA data{};
            if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;

            bool taken = false;
            SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (s != INVALID_SOCKET)
            {
                setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char const*>(&timeout), sizeof(timeout));
                setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<char const*>(&timeout), sizeof(timeout));
                sockaddr_in address{};
                address.sin_family = AF_INET;
                address.sin_port = htons(static_cast<u_short>(port));
                address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                // Loopback: refused at once when nothing listens.
                if (connect(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 &&
                    send(s, request, static_cast<int>(strlen(request)), 0) > 0)
                {
                    char reply[1024];
                    int got = recv(s, reply, sizeof(reply) - 1, 0);
                    if (got > 0)
                    {
                        reply[got] = 0;
                        taken = strstr(reply, "\"ok\":true") != nullptr || strstr(reply, "\"ok\": true") != nullptr;
                    }
                }
                closesocket(s);
            }
            WSACleanup();
            return taken;
        }
    }

    bool AskToQuit(int port)
    {
        return Ask(port, "{\"id\":\"stop\",\"cmd\":\"quit\"}\n", 3000);
    }

    bool AskToSave(int port)
    {
        // Saving a big scene takes a while, and an untitled one asks the user
        // for a name (Save As) first.
        return Ask(port, "{\"id\":\"save\",\"cmd\":\"save\"}\n", 120000);
    }
}
