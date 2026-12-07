//-------------------------------------------------------------------------
/*
Copyright (C) 2010-2019 EDuke32 developers and contributors
Copyright (C) 2019 Nuke.YKT

This file is part of NBlood.

NBlood is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License version 2
as published by the Free Software Foundation.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
*/
//-------------------------------------------------------------------------
#include "build.h"
#include "mmulti.h"
#include "pragmas.h"
#if !defined(NETCODE_DISABLE) && !defined(__EMSCRIPTEN__)
#include "enet.h"
#elif defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif
#include "compat.h"
#include "callback.h"
#include "chatpipe.h"
#include "config.h"
#include "controls.h"
#include "demo.h"
#include "eventq.h"
#include "globals.h"
#include "network.h"
#include "menu.h"
#include "player.h"
#include "seq.h"
#include "sfx.h"
#include "sound.h"
#include "fx_man.h"
#include "view.h"
#include "joystick.h"

char packet[1024];
bool gStartNewGame = 0;
PACKETMODE gPacketMode = PACKETMODE_1;
ClockTicks gNetFifoClock = 0;
int gNetFifoTail = 0;
int gNetFifoHead[kMaxPlayers];
int gPredictTail = 0;
int gNetFifoMasterTail = 0;
GINPUT gFifoInput[256][kMaxPlayers];
int myMinLag[kMaxPlayers];
int otherMinLag = 0;
int myMaxLag = 0;
unsigned int gChecksum[4];
unsigned int gCheckFifo[256][kMaxPlayers][4];
int gCheckHead[kMaxPlayers];
int gSendCheckTail = 0;
int gCheckTail = 0;
int gInitialNetPlayers = 0;
int gBufferJitter = 1;
int gPlayerTyping[kMaxPlayers];
int gPlayerReady[kMaxPlayers];
bool bNoResend = true;
bool gRobust = false;
bool bOutOfSync = false;
bool ready2send = false;
bool gNetNotifyProfileUpdate = false; // inform the user that their gProfile settings will update upon next respawn (needed to keep game in sync)
bool gNetNotifySpectating = false; // inform every player that we're spectating

NETWORKMODE gNetMode = NETWORK_NONE;
char gNetAddress[48];
// PORT-TODO: Use different port?
int gNetPort = kNetDefaultPort;
int gNetPortLocal = -1;

const short kNetVersion = 0x248;

PKT_STARTGAME gPacketStartGame;

#ifndef NETCODE_DISABLE
enum BLOOD_ENET_CHANNEL {
    BLOOD_ENET_SERVICE = 0,
    BLOOD_ENET_GAME,
    BLOOD_ENET_CHANNEL_MAX
};

enum BLOOD_SERVICE {
    BLOOD_SERVICE_CONNECTINFO = 0,
    BLOOD_SERVICE_CONNECTID,
    BLOOD_SERVICE_SENDTOID,
};

struct PKT_CONNECTINFO {
    short numplayers;
    short connecthead;
    short connectpoint2[kMaxPlayers];
};

#define kENetFifoSize 2048
bool gNetENetInit = false;

#if !defined(__EMSCRIPTEN__)
ENetAddress gNetENetAddress;
ENetAddress gNetENetAddressLocal;
ENetHost *gNetENetServer;
ENetHost *gNetENetClient;
ENetPeer *gNetENetPeer;
ENetPeer *gNetPlayerPeer[kMaxPlayers];

//ENetPacket *gNetServerPacketFifo[kENetFifoSize];
//int gNetServerPacketHead, gNetServerPacketTail;
ENetPacket *gNetPacketFifo[kENetFifoSize];
int gNetPacketHead, gNetPacketTail;

void netServerDisconnect(void)
{
    ENetEvent event;
    if (gNetMode != NETWORK_SERVER)
        return;
    for (int p = 0; p < kMaxPlayers; p++)
        if (gNetPlayerPeer[p])
        {
            bool bDisconnectStatus = false;
            enet_peer_disconnect_later(gNetPlayerPeer[p], 0);
            if (enet_host_service(gNetENetServer, &event, 3000) > 0)
            {
                switch (event.type)
                {
                case ENET_EVENT_TYPE_DISCONNECT:
                    bDisconnectStatus = true;
                    break;
                default:
                    break;
                }
            }
            if (!bDisconnectStatus)
                enet_peer_reset(gNetPlayerPeer[p]);
            gNetPlayerPeer[p] = NULL;
        }
}

void netClientDisconnect(void)
{
    ENetEvent event;
    if (gNetMode != NETWORK_CLIENT || gNetENetPeer == NULL)
        return;
    enet_peer_disconnect_later(gNetENetPeer, 0);
    bool bDisconnectStatus = false;
    if (enet_host_service(gNetENetClient, &event, 3000) > 0)
    {
        switch (event.type)
        {
        case ENET_EVENT_TYPE_DISCONNECT:
            bDisconnectStatus = true;
            break;
        default:
            break;
        }
    }
    if (!bDisconnectStatus)
        enet_peer_reset(gNetENetPeer);
    gNetENetPeer = NULL;
}
#else // defined(__EMSCRIPTEN__)

typedef void* ENetPeer;
struct ENetPacket {
    uint8_t *data;
    size_t dataLength;
};
#define ENET_PACKET_FLAG_RELIABLE 1

static ENetPacket *enet_packet_create(const void *data, size_t dataLength, uint32_t flags)
{
    UNREFERENCED_PARAMETER(flags);
    ENetPacket *pkt = (ENetPacket *)Xmalloc(sizeof(ENetPacket));
    pkt->dataLength = dataLength;
    pkt->data = (uint8_t *)Xmalloc(dataLength > 0 ? dataLength : 1);
    if (data && dataLength > 0)
        memcpy(pkt->data, data, dataLength);
    return pkt;
}

static void enet_packet_destroy(ENetPacket *pkt)
{
    if (!pkt)
        return;
    if (pkt->data)
        Xfree(pkt->data);
    Xfree(pkt);
}

ENetPeer gNetPlayerPeer[kMaxPlayers];
ENetPacket *gNetPacketFifo[kENetFifoSize];
int gNetPacketHead, gNetPacketTail;

enum WasmNetEventType {
    WASM_NET_EVT_NONE = 0,
    WASM_NET_EVT_OPEN = 1,
    WASM_NET_EVT_PEER_CONNECT = 2,
    WASM_NET_EVT_PEER_DISCONNECT = 3,
    WASM_NET_EVT_ERROR = 4,
    WASM_NET_EVT_PACKET = 5
};

struct WasmNetEvent {
    int type;
    int peerId;
    int channelID;
    ENetPacket *packet;
};

#define kWasmEventFifoSize 2048
static WasmNetEvent gWasmEventFifo[kWasmEventFifoSize];
static int gWasmEventHead = 0, gWasmEventTail = 0;
static char gWasmRoomCode[32] = "";
static char gWasmLastError[128] = "";
static bool gWasmEarlyStartRequested = false;

enum PendingWebNetCmd {
    WEB_NET_CMD_NONE = 0,
    WEB_NET_CMD_HOST = 1,
    WEB_NET_CMD_JOIN = 2,
    WEB_NET_CMD_DISCONNECT = 3
};

static int gPendingWebNetCmd = WEB_NET_CMD_NONE;
static char gPendingWebRoom[48] = "";
static char gPendingWebPlayerName[32] = "";
static int gPendingWebMaxPlayers = 4;

EM_JS(void, wasm_js_net_host, (const char *room, int port, int maxPlayers, const char *playerName), {
    if (window.NotBloodNet && window.NotBloodNet.hostFromEngine) {
        window.NotBloodNet.hostFromEngine(UTF8ToString(room), port, maxPlayers, UTF8ToString(playerName));
    }
});

EM_JS(void, wasm_js_net_join, (const char *address, int port, const char *playerName), {
    if (window.NotBloodNet && window.NotBloodNet.joinFromEngine) {
        window.NotBloodNet.joinFromEngine(UTF8ToString(address), port, UTF8ToString(playerName));
    }
});

EM_JS(void, wasm_js_net_lock_room, (), {
    if (window.NotBloodNet && window.NotBloodNet.lockRoom) {
        window.NotBloodNet.lockRoom();
    }
});

EM_JS(void, wasm_js_net_send, (int targetPeerId, int channelId, const void *dataPtr, int len), {
    if (window.NotBloodNet && window.NotBloodNet.sendPacket) {
        window.NotBloodNet.sendPacket(targetPeerId, channelId, dataPtr, len);
    }
});

EM_JS(void, wasm_js_net_disconnect, (), {
    if (window.NotBloodNet && window.NotBloodNet.disconnectFromEngine) {
        window.NotBloodNet.disconnectFromEngine();
    }
});

EM_JS(void, wasm_js_net_status, (int mode, const char *room, int players, int maxPlayers), {
    if (window.NotBloodNet && window.NotBloodNet.updateEngineStatus) {
        window.NotBloodNet.updateEngineStatus(mode, UTF8ToString(room), players, maxPlayers);
    }
});

static void wasmPushEvent(int type, int peerId, int channelID, ENetPacket *pkt)
{
    int next = (gWasmEventHead + 1) % kWasmEventFifoSize;
    if (next == gWasmEventTail)
    {
        if (pkt)
            enet_packet_destroy(pkt);
        return;
    }
    gWasmEventFifo[gWasmEventHead].type = type;
    gWasmEventFifo[gWasmEventHead].peerId = peerId;
    gWasmEventFifo[gWasmEventHead].channelID = channelID;
    gWasmEventFifo[gWasmEventHead].packet = pkt;
    gWasmEventHead = next;
}

static bool wasmPopEvent(WasmNetEvent *outEv)
{
    if (gWasmEventTail == gWasmEventHead)
        return false;
    *outEv = gWasmEventFifo[gWasmEventTail];
    gWasmEventTail = (gWasmEventTail + 1) % kWasmEventFifoSize;
    return true;
}

static void wasmClearEvents(void)
{
    WasmNetEvent ev;
    while (wasmPopEvent(&ev))
    {
        if (ev.packet)
            enet_packet_destroy(ev.packet);
    }
}

extern "C" {

EMSCRIPTEN_KEEPALIVE void wasm_net_on_event(int eventType, int peerId, const char *info)
{
    if (eventType == WASM_NET_EVT_OPEN && info && info[0])
    {
        Bstrncpyz(gWasmRoomCode, info, sizeof(gWasmRoomCode));
        Bstrncpyz(gNetAddress, info, sizeof(gNetAddress));
    }
    else if (eventType == WASM_NET_EVT_ERROR && info)
    {
        Bstrncpyz(gWasmLastError, info, sizeof(gWasmLastError));
        LOG_F(ERROR, "[WebSocket Net] %s", gWasmLastError);
    }
    wasmPushEvent(eventType, peerId, 0, NULL);
}

EMSCRIPTEN_KEEPALIVE void wasm_net_on_packet(int sourcePeerId, int channelId, const uint8_t *data, int dataLen)
{
    if (dataLen <= 0 || !data)
        return;
    ENetPacket *pkt = enet_packet_create(data, (size_t)dataLen, ENET_PACKET_FLAG_RELIABLE);
    wasmPushEvent(WASM_NET_EVT_PACKET, sourcePeerId, channelId, pkt);
}

EMSCRIPTEN_KEEPALIVE void wasm_net_start_now(void)
{
    gWasmEarlyStartRequested = true;
}

EMSCRIPTEN_KEEPALIVE void wasm_net_host(const char *room, int maxPlayers, const char *playerName)
{
    if (room)
        Bstrncpyz(gPendingWebRoom, room, sizeof(gPendingWebRoom));
    else
        gPendingWebRoom[0] = '\0';
    if (playerName && playerName[0])
        Bstrncpyz(gPendingWebPlayerName, playerName, sizeof(gPendingWebPlayerName));
    gPendingWebMaxPlayers = ClipRange(maxPlayers, 2, kMaxPlayers);
    gPendingWebNetCmd = WEB_NET_CMD_HOST;
}

EMSCRIPTEN_KEEPALIVE void wasm_net_join(const char *room, const char *playerName)
{
    if (room)
        Bstrncpyz(gPendingWebRoom, room, sizeof(gPendingWebRoom));
    else
        gPendingWebRoom[0] = '\0';
    if (playerName && playerName[0])
        Bstrncpyz(gPendingWebPlayerName, playerName, sizeof(gPendingWebPlayerName));
    gPendingWebNetCmd = WEB_NET_CMD_JOIN;
}

EMSCRIPTEN_KEEPALIVE void wasm_net_disconnect(void)
{
    gPendingWebNetCmd = WEB_NET_CMD_DISCONNECT;
}

} // extern "C"

void netServerDisconnect(void)
{
    wasm_js_net_disconnect();
    for (int p = 0; p < kMaxPlayers; p++)
        gNetPlayerPeer[p] = NULL;
}

void netClientDisconnect(void)
{
    wasm_js_net_disconnect();
}

void netCheckPendingWebAction(void)
{
    if (gPendingWebNetCmd == WEB_NET_CMD_NONE)
        return;
    int cmd = gPendingWebNetCmd;
    gPendingWebNetCmd = WEB_NET_CMD_NONE;

    if (cmd == WEB_NET_CMD_DISCONNECT)
    {
        if (gNetMode != NETWORK_NONE)
        {
            if (numplayers > 1 && gGameStarted)
                netBroadcastMyLogoff(false);
            else
            {
                netDeinitialize();
                netResetToSinglePlayer();
                gQuitGame = gRestartGame = true;
            }
        }
        return;
    }

    if (gPendingWebPlayerName[0])
        Bstrncpyz(szPlayerName, gPendingWebPlayerName, sizeof(szPlayerName));

    if (gDemo.bPlaying)
        gDemo.Close();

    sndStopSong();
    FX_StopAllSounds();
    UpdateDacs(0, true);

    if (cmd == WEB_NET_CMD_HOST)
    {
        Bstrncpyz(gNetAddress, gPendingWebRoom, sizeof(gNetAddress));
        gNetPlayers = gPendingWebMaxPlayers;
        gNetMode = NETWORK_SERVER;
        netInitialize(false);
        gGameMenuMgr.Deactivate();
        gQuitGame = gRestartGame = true;
    }
    else if (cmd == WEB_NET_CMD_JOIN)
    {
        Bstrncpyz(gNetAddress, gPendingWebRoom, sizeof(gNetAddress));
        gNetMode = NETWORK_CLIENT;
        netInitialize(false);
        gGameMenuMgr.Deactivate();
        gQuitGame = gRestartGame = true;
    }
}
#endif // __EMSCRIPTEN__
#endif // !NETCODE_DISABLE

void netResetToSinglePlayer(void)
{
    myconnectindex = connecthead = 0;
    gInitialNetPlayers = gNetPlayers = numplayers = 1;
    connectpoint2[0] = -1;
    gGameOptions.nGameType = kGameTypeSinglePlayer;
    gNetMode = NETWORK_NONE;
#if !defined(NETCODE_DISABLE) && defined(__EMSCRIPTEN__)
    wasm_js_net_status(0, "", 1, 1);
#endif
    UpdateNetworkMenus();
    gGameMenuMgr.Deactivate();
    gNetNotifyProfileUpdate = false;
    gPlayerRoundEnding = 0;
    r_mirrormodemulti = 0;
}

void netSendPacket(int nDest, char *pBuffer, int nSize)
{
#ifndef NETCODE_DISABLE
    if (gNetMode == NETWORK_NONE)
        return;
    netUpdate();

#if !defined(__EMSCRIPTEN__)
    if (gNetMode == NETWORK_SERVER)
    {
        if (gNetPlayerPeer[nDest] != NULL)
        {
            ENetPacket *pNetPacket = enet_packet_create(NULL, nSize + 1, ENET_PACKET_FLAG_RELIABLE);
            char *pPBuffer = (char*)pNetPacket->data;
            PutPacketByte(pPBuffer, myconnectindex);
            PutPacketBuffer(pPBuffer, pBuffer, nSize);
            enet_peer_send(gNetPlayerPeer[nDest], BLOOD_ENET_GAME, pNetPacket);
            enet_host_service(gNetENetServer, NULL, 0);
        }
    }
    else
    {
        if (nDest == 0)
        {
            ENetPacket *pNetPacket = enet_packet_create(NULL, nSize + 1, ENET_PACKET_FLAG_RELIABLE);
            char *pPBuffer = (char*)pNetPacket->data;
            PutPacketByte(pPBuffer, myconnectindex);
            PutPacketBuffer(pPBuffer, pBuffer, nSize);
            enet_peer_send(gNetENetPeer, BLOOD_ENET_GAME, pNetPacket);
        }
        else
        {
            ENetPacket *pNetPacket = enet_packet_create(NULL, nSize + 3, ENET_PACKET_FLAG_RELIABLE);
            char *pPBuffer = (char*)pNetPacket->data;
            PutPacketByte(pPBuffer, BLOOD_SERVICE_SENDTOID);
            PutPacketByte(pPBuffer, nDest);
            PutPacketByte(pPBuffer, myconnectindex);
            PutPacketBuffer(pPBuffer, pBuffer, nSize);
            enet_peer_send(gNetENetPeer, BLOOD_ENET_SERVICE, pNetPacket);
        }
        enet_host_service(gNetENetClient, NULL, 0);
    }
#else
    char sendBuf[1100];
    if (gNetMode == NETWORK_SERVER)
    {
        if (gNetPlayerPeer[nDest] != NULL)
        {
            char *pPBuffer = sendBuf;
            PutPacketByte(pPBuffer, myconnectindex);
            PutPacketBuffer(pPBuffer, pBuffer, nSize);
            wasm_js_net_send((int)(intptr_t)gNetPlayerPeer[nDest], BLOOD_ENET_GAME, sendBuf, nSize + 1);
        }
    }
    else
    {
        if (nDest == 0)
        {
            char *pPBuffer = sendBuf;
            PutPacketByte(pPBuffer, myconnectindex);
            PutPacketBuffer(pPBuffer, pBuffer, nSize);
            wasm_js_net_send(0, BLOOD_ENET_GAME, sendBuf, nSize + 1);
        }
        else
        {
            char *pPBuffer = sendBuf;
            PutPacketByte(pPBuffer, BLOOD_SERVICE_SENDTOID);
            PutPacketByte(pPBuffer, nDest);
            PutPacketByte(pPBuffer, myconnectindex);
            PutPacketBuffer(pPBuffer, pBuffer, nSize);
            wasm_js_net_send(0, BLOOD_ENET_SERVICE, sendBuf, nSize + 3);
        }
    }
#endif

    netUpdate();
#endif
}

void netSendPacketAll(char *pBuffer, int nSize)
{
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        if (p != myconnectindex)
            netSendPacket(p, pBuffer, nSize);
}

void netResetState(void)
{
    gNetFifoClock = gFrameClock = totalclock = 0;
    gNetFifoMasterTail = 0;
    gPredictTail = 0;
    gNetFifoTail = 0;
    memset(gNetFifoHead, 0, sizeof(gNetFifoHead));
    memset(gCheckFifo, 0, sizeof(gCheckFifo));
    memset(myMinLag, 0, sizeof(myMinLag));
    otherMinLag = 0;
    myMaxLag = 0;
    memset(gCheckHead, 0, sizeof(gCheckHead));
    gSendCheckTail = 0;
    gCheckTail = 0;
    bOutOfSync = 0;
    gBufferJitter = 1;
    memset(gPlayerTyping, 0, sizeof(gPlayerTyping));
}

void CalcGameChecksum(void)
{
    memset(gChecksum, 0, sizeof(gChecksum));
    gChecksum[0] = wrand();
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
    {
        gChecksum[1] ^= gPlayer[p].CalcNonSpriteChecksum();

        int *pBuffer = (int*)gPlayer[p].pSprite;
        int sum = 0;
        int length = sizeof(spritetype)/4;
        while (length--)
        {
            sum += *pBuffer++;
        }
        gChecksum[2] ^= sum;

        gChecksum[3] ^= gPlayer[p].pXSprite->CalcChecksum();
    }
}

void netCheckSync(void)
{
    char buffer[80];
    if (gGameOptions.nGameType == kGameTypeSinglePlayer)
        return;
    if (numplayers == 1)
        return;
    if (bOutOfSync)
        return;
    while (1)
    {
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
        {
            if (gCheckTail >= gCheckHead[p])
                return;
        }

        for (int p = connecthead; p >= 0; p = connectpoint2[p])
        {
            if (p != myconnectindex)
            {
                int status = memcmp(gCheckFifo[gCheckTail&255][p], gCheckFifo[gCheckTail&255][connecthead], 16);
                if (status)
                {
                    sprintf(buffer, "OUT OF SYNC (%d)", p);
                    char *pBuffer = buffer + strlen(buffer);
                    for (unsigned int i = 0; i < 4; i++)
                    {
                        if (gCheckFifo[gCheckTail&255][p][i] != gCheckFifo[gCheckTail&255][connecthead][i])
                            pBuffer += sprintf(pBuffer, " %d", i);
                    }
                    viewSetErrorMessage(buffer);
                    bOutOfSync = 1;
                }
            }
        }
        gCheckTail++;
    }
}

short netGetPacket(short *pSource, char *pMessage)
{
#ifndef NETCODE_DISABLE
    if (gNetMode == NETWORK_NONE)
        return 0;
    netUpdate();
    if (gNetPacketTail != gNetPacketHead)
    {
        ENetPacket *pEPacket = gNetPacketFifo[gNetPacketTail];
        gNetPacketTail = (gNetPacketTail+1)%kENetFifoSize;
        char *pPacket = (char*)pEPacket->data;
        *pSource = GetPacketByte(pPacket);
        int nSize = pEPacket->dataLength-1;
        memcpy(pMessage, pPacket, nSize);
        enet_packet_destroy(pEPacket);
        netUpdate();
        return nSize;
    }
    netUpdate();
#endif
    return 0;
}

void netGetPackets(void)
{
    short nPlayer;
    short nSize;
    char buffer[128];
    ChatPipe_Poll();
    while ((nSize = netGetPacket(&nPlayer, packet)) > 0)
    {
        char *pPacket = packet;
        switch (GetPacketByte(pPacket))
        {
        case 0: // From master
            for (int p = connecthead; p >= 0; p = connectpoint2[p])
            {
                if (p != myconnectindex)
                {
                    GINPUT *pInput = &gFifoInput[gNetFifoHead[p]&255][p];
                    memset(pInput, 0, sizeof(GINPUT));
                    pInput->syncFlags.byte = GetPacketByte(pPacket);
                    pInput->forward = GetPacketWord(pPacket);
                    pInput->q16turn = GetPacketDWord(pPacket);
                    pInput->strafe = GetPacketWord(pPacket);
                    if (pInput->syncFlags.buttonChange)
                        pInput->buttonFlags.byte = GetPacketByte(pPacket);
                    if (pInput->syncFlags.keyChange)
                        pInput->keyFlags.word = GetPacketWord(pPacket);
                    if (pInput->syncFlags.useChange)
                        pInput->useFlags.byte = GetPacketByte(pPacket);
                    if (pInput->syncFlags.weaponChange)
                        pInput->newWeapon = GetPacketByte(pPacket);
                    if (pInput->syncFlags.mlookChange)
                        pInput->q16mlook = GetPacketDWord(pPacket);
                    gPlayerTyping[p] = pInput->keyFlags.isTyping;
                    gNetFifoHead[p]++;
                }
                else
                {
                    SYNCFLAGS syncFlags;
                    syncFlags.byte = GetPacketByte(pPacket);
                    pPacket += 2+4+2;
                    if (syncFlags.buttonChange)
                        pPacket++;
                    if (syncFlags.keyChange)
                        pPacket+=2;
                    if (syncFlags.useChange)
                        pPacket++;
                    if (syncFlags.weaponChange)
                        pPacket++;
                    if (syncFlags.mlookChange)
                        pPacket+=4;
                }
            }
            if (((gNetFifoHead[connecthead]-1)&15)==0)
            {
                for (int p = connectpoint2[connecthead]; p >= 0; p = connectpoint2[p])
                {
                    int nLag = (signed char)GetPacketByte(pPacket);
                    if (p == myconnectindex)
                        otherMinLag = nLag;
                }
            }
            while (pPacket < packet+nSize)
            {
                int checkSum[4];
                GetPacketBuffer(pPacket, checkSum, sizeof(checkSum));
                for (int p = connecthead; p >= 0; p = connectpoint2[p])
                {
                    if (p != myconnectindex)
                    {
                        memcpy(gCheckFifo[gCheckHead[p]&255][p], checkSum, sizeof(checkSum));
                        gCheckHead[p]++;
                    }
                }
            }
            break;
        case 1: // From slave
        {
            GINPUT *pInput = &gFifoInput[gNetFifoHead[nPlayer]&255][nPlayer];
            memset(pInput, 0, sizeof(GINPUT));
            pInput->syncFlags.byte = GetPacketByte(pPacket);
            pInput->forward = GetPacketWord(pPacket);
            pInput->q16turn = GetPacketDWord(pPacket);
            pInput->strafe = GetPacketWord(pPacket);
            if (pInput->syncFlags.buttonChange)
                pInput->buttonFlags.byte = GetPacketByte(pPacket);
            if (pInput->syncFlags.keyChange)
                pInput->keyFlags.word = GetPacketWord(pPacket);
            if (pInput->syncFlags.useChange)
                pInput->useFlags.byte = GetPacketByte(pPacket);
            if (pInput->syncFlags.weaponChange)
                pInput->newWeapon = GetPacketByte(pPacket);
            if (pInput->syncFlags.mlookChange)
                pInput->q16mlook = GetPacketDWord(pPacket);
            gPlayerTyping[nPlayer] = pInput->keyFlags.isTyping;
            gNetFifoHead[nPlayer]++;
            while (pPacket < packet+nSize)
            {
                int checkSum[4];
                GetPacketBuffer(pPacket, checkSum, sizeof(checkSum));
                memcpy(gCheckFifo[gCheckHead[nPlayer]&255][nPlayer], checkSum, sizeof(checkSum));
                gCheckHead[nPlayer]++;
            }
            break;
        }
        case 2:
        {
            if (nPlayer == connecthead && (gNetFifoHead[nPlayer]&15) == 0)
            {
                for (int p = connectpoint2[connecthead]; p >= 0; p = connectpoint2[p])
                {
                    int nLag = (signed char)GetPacketByte(pPacket);
                    if (p == myconnectindex)
                        otherMinLag = nLag;
                }
            }
            GINPUT *pInput = &gFifoInput[gNetFifoHead[nPlayer]&255][nPlayer];
            memset(pInput, 0, sizeof(GINPUT));
            pInput->syncFlags.byte = GetPacketByte(pPacket);
            pInput->forward = GetPacketWord(pPacket);
            pInput->q16turn = GetPacketDWord(pPacket);
            pInput->strafe = GetPacketWord(pPacket);
            if (pInput->syncFlags.buttonChange)
                pInput->buttonFlags.byte = GetPacketByte(pPacket);
            if (pInput->syncFlags.keyChange)
                pInput->keyFlags.word = GetPacketWord(pPacket);
            if (pInput->syncFlags.useChange)
                pInput->useFlags.byte = GetPacketByte(pPacket);
            if (pInput->syncFlags.weaponChange)
                pInput->newWeapon = GetPacketByte(pPacket);
            if (pInput->syncFlags.mlookChange)
                pInput->q16mlook = GetPacketDWord(pPacket);
            gPlayerTyping[nPlayer] = pInput->keyFlags.isTyping;
            gNetFifoHead[nPlayer]++;
            while (pPacket < packet+nSize)
            {
                int checkSum[4];
                GetPacketBuffer(pPacket, checkSum, sizeof(checkSum));
                memcpy(gCheckFifo[gCheckHead[nPlayer]&255][nPlayer], checkSum, sizeof(checkSum));
                gCheckHead[nPlayer]++;
            }
            break;
        }
        case 8: // team message
            pPacket += 4;
            {
                bool bWhisper = (pPacket[0] == '/');
                int nTarget = (bWhisper && pPacket[1]) ? atoi(pPacket + 1) : 0;
                if (!bWhisper || !pPacket[1] || (nTarget >= 1 && nTarget <= kMaxPlayers && nTarget - 1 == myconnectindex))
                {
                    sprintf(buffer, !VanillaMode() ? "%s (TEAM): %s" : "%s (TEAM) : %s", gProfile[nPlayer].name, pPacket);
                    viewSetMessage(buffer, gColorMsg && !VanillaMode() ? playerColorPalMessage(gPlayer[nPlayer].teamId) : 0);
                    if (gChatSnd) // trigger message beep
                        sndStartSample("DMRADIO", 128, -1);
                }
            }
            break;
        case 3:
            pPacket += 4;
            {
                bool bWhisper = (pPacket[0] == '/');
                int nTarget = (bWhisper && pPacket[1]) ? atoi(pPacket + 1) : 0;
                if (!bWhisper || !pPacket[1] || (nTarget >= 1 && nTarget <= kMaxPlayers && nTarget - 1 == myconnectindex))
                {
                    sprintf(buffer, !VanillaMode() ? "%s: %s" : "%s : %s", gProfile[nPlayer].name, pPacket);
                    viewSetMessage(buffer, gColorMsg && !VanillaMode() ? playerColorPalMessage(gPlayer[nPlayer].teamId) : 0);
                    if (gChatSnd) // trigger message beep
                        sndStartSample("DMRADIO", 128, -1);
                }
            }
            break;
        case 4:
        {
            if (gPlayer[nPlayer].pXSprite && (gPlayer[nPlayer].pXSprite->health == 0) && !VanillaMode()) // if player is dead, don't play taunt
                break;
            int nTaunt = GetPacketByte(pPacket);
            if (gPlayer[nPlayer].pSprite && (nTaunt >= 10) && !VanillaMode()) // cultist talk
            {
                nTaunt = ClipRange(nTaunt-10, 0, 4);
                sfxPlay3DSoundCP(gPlayer[nPlayer].pSprite, 1008+nTaunt, 1, 0, 0, 128);
                break;
            }
            nTaunt = ClipRange(nTaunt, 0, 9);
            if (gPlayer[nPlayer].pSprite && !VanillaMode())
                sfxPlay3DSoundCP(gPlayer[nPlayer].pSprite, 4400+nTaunt, 1, 0, 0, 128);
            else
                sndStartSample(4400+nTaunt, 128, 1, 0);
            break;
        }
        case 6:
            sprintf(buffer, "%s is now spectating", gProfile[nPlayer].name);
            viewSetMessage(buffer, gColorMsg && !VanillaMode() ? playerColorPalMessage(gPlayer[nPlayer].teamId) : 0);
            break;
        case 7:
            nPlayer = GetPacketDWord(pPacket);
            dassert(nPlayer != myconnectindex);
            netWaitForEveryone(0);
            netPlayerQuit(nPlayer);
            netWaitForEveryone(0);
            break;
        case 248:
        {
            char szMapPath[BMAX_PATH];
            memcpy(szMapPath, pPacket, sizeof(szMapPath));
            szMapPath[BMAX_PATH-1] = '\0';
            NetAlertMissingMap(!testkopen(szMapPath, 0));
            break;
        }
        case 249:
            nPlayer = GetPacketDWord(pPacket);
            dassert(nPlayer != myconnectindex);
            netPlayerQuit(nPlayer);
            netWaitForEveryone(0);
            break;
        case 250:
            gPlayerReady[nPlayer]++;
            break;
        case 251:
            memcpy(&gProfile[nPlayer], pPacket, sizeof(PROFILE));
            if (gPlayerMsg.IsWhitespaceOnly(gProfile[nPlayer].name))
                Bstrncpyz(gProfile[nPlayer].name, gPlayerNames[nPlayer], MAXPLAYERNAME);
            gProfileNet[nPlayer] = gProfile[nPlayer];
            break;
        case 253:
            memcpy(&gProfileNet[nPlayer], pPacket, sizeof(PROFILE));
            if (gPlayerMsg.IsWhitespaceOnly(gProfileNet[nPlayer].name))
                Bstrncpyz(gProfileNet[nPlayer].name, gPlayerNames[nPlayer], MAXPLAYERNAME);
            break;
        case 252:
            pPacket += 4;
            memcpy(&gPacketStartGame, pPacket, sizeof(PKT_STARTGAME));
            if (gPacketStartGame.version != kNetVersion)
                ThrowError("\nThese versions of Blood cannot play together.\n");
            gStartNewGame = 1;
            SetGameVanillaMode(0); // turn off vanilla mode for multiplayer so menus don't get bugged
            gPlayerRoundEnding = 0;
            break;
        case 255:
            keystatus[1] = 1;
            break;
        }
    }
}

void netBroadcastPlayerLogoff(int nPlayer)
{
    if (numplayers < 2)
        return;
    netWaitForEveryone(0);
    netPlayerQuit(nPlayer);
    if (nPlayer != myconnectindex)
        netWaitForEveryone(0);
}

void netBroadcastMyLogoff(bool bRestart)
{
    if (numplayers < 2)
        return;
    char *pPacket = packet;
    PutPacketByte(pPacket, 7);
    PutPacketDWord(pPacket, myconnectindex);
    netSendPacketAll(packet, pPacket - packet);
    netWaitForEveryone(0);
    ready2send = 0;
    gQuitGame = true;
    if (bRestart)
        gRestartGame = true;
    netDeinitialize();
    netResetToSinglePlayer();
}

void netBroadcastPlayerInfo(int nPlayer)
{
    PROFILE *pProfile = &gProfile[nPlayer];
    Bstrncpyz(pProfile->name, szPlayerName, sizeof(szPlayerName));
    if (gPlayerMsg.IsWhitespaceOnly(pProfile->name))
        Bstrncpyz(pProfile->name, gPlayerNames[nPlayer], MAXPLAYERNAME);
    pProfile->nAutoAim = gAutoAim;
    pProfile->nWeaponSwitch = gWeaponSwitch;
    pProfile->bWeaponFastSwitch = gWeaponFastSwitch;
    pProfile->nTeamPreference = gPlayerTeamPreference;
    pProfile->nColorPreference = gPlayerColorPreference;
    pProfile->nModel = gPlayerModel;
    pProfile->nWeaponHBobbing = gWeaponHBobbing;
    gProfileNet[nPlayer] = gProfile[nPlayer];
    if (numplayers < 2)
        return;
    pProfile->skill = gProfileNet[nPlayer].skill = gSkill; // only update skill if in multiplayer
    char *pPacket = packet;
    PutPacketByte(pPacket, 251);
    PutPacketBuffer(pPacket, pProfile, sizeof(PROFILE));
    netSendPacketAll(packet, pPacket-packet);
}

void netBroadcastPlayerInfoUpdate(int nPlayer)
{
    PROFILE *pProfile = &gProfileNet[nPlayer];
    Bstrncpyz(pProfile->name, szPlayerName, sizeof(szPlayerName));
    if (gPlayerMsg.IsWhitespaceOnly(pProfile->name))
        Bstrncpyz(pProfile->name, gPlayerNames[nPlayer], MAXPLAYERNAME);
    pProfile->nAutoAim = gAutoAim;
    pProfile->nWeaponSwitch = gWeaponSwitch;
    pProfile->bWeaponFastSwitch = gWeaponFastSwitch;
    pProfile->nTeamPreference = gPlayerTeamPreference;
    pProfile->nColorPreference = gPlayerColorPreference;
    pProfile->nModel = gPlayerModel;
    pProfile->nWeaponHBobbing = gWeaponHBobbing;
    if (numplayers < 2)
        return;
    pProfile->skill = gSkill; // only update skill if in multiplayer
    char *pPacket = packet;
    PutPacketByte(pPacket, 253);
    PutPacketBuffer(pPacket, pProfile, sizeof(PROFILE));
    netSendPacketAll(packet, pPacket-packet);
    gNetNotifyProfileUpdate = true;
}

void netBroadcastNewGame(void)
{
    if (numplayers < 2)
        return;
    gPacketStartGame.version = kNetVersion;
    char *pPacket = packet;
    PutPacketByte(pPacket, 252);
    PutPacketDWord(pPacket, myconnectindex);
    PutPacketBuffer(pPacket, &gPacketStartGame, sizeof(PKT_STARTGAME));
    netSendPacketAll(packet, pPacket-packet);
}

void netBroadcastTaunt(int nPlayer, int nTaunt)
{
    if (gPlayer[nPlayer].pXSprite && (gPlayer[nPlayer].pXSprite->health == 0) && !VanillaMode()) // if player is dead, don't send taunt message
        return;
    if (gPlayer[nPlayer].tauntTime == (gLevelTime>>6))
        return;
    gPlayer[nPlayer].tauntTime = (gLevelTime>>6);
    if (numplayers > 1)
    {
        char *pPacket = packet;
        PutPacketByte(pPacket, 4);
        PutPacketByte(pPacket, nTaunt);
        netSendPacketAll(packet, pPacket-packet);
    }
    sndStartSample(4400+nTaunt, 128, 1, 0);
}

void netBroadcastTauntRandom(int nPlayer)
{
    if (gPlayer[nPlayer].pXSprite && (gPlayer[nPlayer].pXSprite->health == 0) && !VanillaMode()) // if player is dead, don't send taunt message
        return;
    if (gPlayer[nPlayer].tauntTime == (gLevelTime>>6))
        return;
    gPlayer[nPlayer].tauntTime = (gLevelTime>>6);
    const int nTaunt = QRandom(5);
    if (numplayers > 1)
    {
        char *pPacket = packet;
        PutPacketByte(pPacket, 4);
        PutPacketByte(pPacket, 10+nTaunt);
        netSendPacketAll(packet, pPacket-packet);
    }
    sndStartSample(1008+nTaunt, 2, 1, 0);
}

void netBroadcastUserMapPath(const char *pzMapFilename)
{
    if (numplayers > 1)
    {
        int nSize = strlen(pzMapFilename);
        char *pPacket = packet;
        PutPacketByte(pPacket, 248);
        PutPacketBuffer(pPacket, pzMapFilename, nSize+1);
        netSendPacketAll(packet, pPacket-packet);
    }
}

void netBroadcastMessage(int nPlayer, const char *pzMessage, const char bTeamMessage)
{
    if (numplayers > 1)
    {
        int nSize = strlen(pzMessage);
        char *pPacket = packet;
        PutPacketByte(pPacket, !bTeamMessage ? 3 : 8);
        PutPacketDWord(pPacket, nPlayer);
        PutPacketBuffer(pPacket, pzMessage, nSize+1);
        if (!bTeamMessage)
        {
            netSendPacketAll(packet, pPacket-packet);
        }
        else
        {
            for (int p = connecthead; p >= 0; p = connectpoint2[p])
            {
                if ((p != myconnectindex) && (gPlayer[p].teamId == gPlayer[myconnectindex].teamId))
                    netSendPacket(p, packet, pPacket-packet);
            }
        }
    }
}

void netBroadcastNotifySpectating(int nPlayer)
{
    if (gNetNotifySpectating)
        return;
    gNetNotifySpectating = true;
    if (numplayers > 1)
    {
        char *pPacket = packet;
        PutPacketByte(pPacket, 6);
        PutPacketDWord(pPacket, nPlayer);
        netSendPacketAll(packet, pPacket-packet);
    }
}

void netWaitForEveryone(char a1)
{
    if (numplayers < 2)
        return;
    char *pPacket = packet;
    PutPacketByte(pPacket, 250);
    netSendPacketAll(packet, pPacket-packet);
    gPlayerReady[myconnectindex]++;
    int p;
    do
    {
        if (keystatus[sc_Escape] && a1)
            exit(0);
        gameHandleEvents();
        faketimerhandler();
        for (p = connecthead; p >= 0; p = connectpoint2[p])
            if (gPlayerReady[p] < gPlayerReady[myconnectindex])
                break;
        if (gRestartGame || gNetPlayers <= 1)
            break;
    } while (p >= 0);
}

void netBroadcastFrag(const char *pzString)
{
    if (numplayers < 2)
        return;
    if (pzString)
    {
        int nLength = strlen(pzString);
        if (nLength > 0)
        {
            char *pPacket = packet;
            PutPacketByte(pPacket, 5);
            PutPacketBuffer(pPacket, pzString, nLength+1);
            netSendPacketAll(packet, pPacket-packet);
        }
    }
}

void netSendEmptyPackets(void)
{
    ClockTicks nClock = totalclock;
    char *pPacket = packet;
    PutPacketByte(pPacket, 254);
    for (int i = 0; i < 8; i++)
    {
        if (nClock <= totalclock)
        {
            nClock = totalclock+kTicsPerFrame;
            netSendPacketAll(packet, pPacket-packet);
        }
    }
}

void netMasterUpdate(void)
{
    if (myconnectindex != connecthead)
        return;
    char v4 = 0;
    do
    {
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
            if (gNetFifoMasterTail >= gNetFifoHead[p])
            {
                if (v4)
                    return;
                char *pPacket = packet;
                PutPacketByte(pPacket, 254);
                for (; p >= 0; p = connectpoint2[p])
                    netSendPacket(p, packet, pPacket-packet);
                return;
            }
        v4 = 1;
        char *pPacket = packet;
        PutPacketByte(pPacket, 0);
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
        {
            GINPUT *pInput = &gFifoInput[gNetFifoMasterTail&255][p];
            if (pInput->buttonFlags.byte)
                pInput->syncFlags.buttonChange = 1;
            if (pInput->keyFlags.word)
                pInput->syncFlags.keyChange = 1;
            if (pInput->useFlags.byte)
                pInput->syncFlags.useChange = 1;
            if (pInput->newWeapon)
                pInput->syncFlags.weaponChange = 1;
            if (pInput->q16mlook)
                pInput->syncFlags.mlookChange = 1;
            PutPacketByte(pPacket, pInput->syncFlags.byte);
            PutPacketWord(pPacket, pInput->forward);
            PutPacketDWord(pPacket, pInput->q16turn);
            PutPacketWord(pPacket, pInput->strafe);
            if (pInput->syncFlags.buttonChange)
                PutPacketByte(pPacket, pInput->buttonFlags.byte);
            if (pInput->syncFlags.keyChange)
                PutPacketWord(pPacket, pInput->keyFlags.word);
            if (pInput->syncFlags.useChange)
                PutPacketByte(pPacket, pInput->useFlags.byte);
            if (pInput->syncFlags.weaponChange)
                PutPacketByte(pPacket, pInput->newWeapon);
            if (pInput->syncFlags.mlookChange)
                PutPacketDWord(pPacket, pInput->q16mlook);
            gPlayerTyping[p] = pInput->keyFlags.isTyping;
        }
        if ((gNetFifoMasterTail&15) == 0)
        {
            for (int p = connectpoint2[connecthead]; p >= 0; p = connectpoint2[p])
                PutPacketByte(pPacket, ClipRange(myMinLag[p], -128, 127));
            for (int p = connecthead; p >= 0; p = connectpoint2[p])
                myMinLag[p] = 0x7fffffff;
        }
        while (gSendCheckTail != gCheckHead[myconnectindex])
        {
            PutPacketBuffer(pPacket, gCheckFifo[gSendCheckTail&255][myconnectindex], 16);
            gSendCheckTail++;
        }
        for (int p = connectpoint2[connecthead]; p >= 0; p = connectpoint2[p])
            netSendPacket(p, packet, pPacket-packet);
        gNetFifoMasterTail++;
    } while (1);
}

void netGetInput(void)
{
    if (numplayers > 1)
        netGetPackets();
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
        if (gNetFifoHead[myconnectindex]-200 > gNetFifoHead[p])
            return;
    GINPUT &input = gFifoInput[gNetFifoHead[myconnectindex]&255][myconnectindex];
    input = gNetInput;
    gNetFifoHead[myconnectindex]++;
    if (gGameOptions.nGameType == kGameTypeSinglePlayer || numplayers == 1)
    {
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
        {
            if (p != myconnectindex)
            {
                GINPUT *pInput1 = &gFifoInput[(gNetFifoHead[p]-1)&255][p];
                GINPUT *pInput2 = &gFifoInput[gNetFifoHead[p]&255][p];
                memcpy(pInput2, pInput1, sizeof(GINPUT));
                gNetFifoHead[p]++;
            }
        }
        return;
    }
    for (int p = connecthead; p >= 0; p = connectpoint2[p])
    {
        if (p != myconnectindex)
        {
            int nLag = gNetFifoHead[myconnectindex]-1-gNetFifoHead[p];
            myMinLag[p] = ClipHigh(nLag, myMinLag[p]);
            myMaxLag = ClipLow(nLag, myMaxLag);
        }
    }
    if (((gNetFifoHead[myconnectindex]-1)&15) == 0)
    {
        int t = myMaxLag-gBufferJitter;
        myMaxLag = 0;
        if (t > 0)
            gBufferJitter += (3+t)>>2;
        else if (t < 0)
            gBufferJitter -= (1-t)>>2;
    }
    if (gPacketMode == PACKETMODE_2)
    {
        char *pPacket = packet;
        PutPacketByte(pPacket, 2);
        if (((gNetFifoHead[myconnectindex]-1)&15) == 0)
        {
            if (myconnectindex == connecthead)
            {
                for (int p = connectpoint2[connecthead]; p >= 0; p = connectpoint2[p])
                    PutPacketByte(pPacket, ClipRange(myMinLag[p], -128, 127));
            }
            else
            {
                int t = myMinLag[connecthead]-otherMinLag;
                if (klabs(t) > 2)
                {
                    if (klabs(t) > 8)
                    {
                        if (t < 0)
                            t++;
                        t >>= 1;
                    }
                    else
                        t = ksgn(t);
                    totalclock -= t<<2;
                    otherMinLag += t;
                    myMinLag[connecthead] -= t;
                }
            }
            for (int p = connecthead; p >= 0; p = connectpoint2[p])
                myMinLag[p] = 0x7fffffff;
        }
        if (input.buttonFlags.byte)
            input.syncFlags.buttonChange = 1;
        if (input.keyFlags.word)
            input.syncFlags.keyChange = 1;
        if (input.useFlags.byte)
            input.syncFlags.useChange = 1;
        if (input.newWeapon)
            input.syncFlags.weaponChange = 1;
        if (input.q16mlook)
            input.syncFlags.mlookChange = 1;
        PutPacketByte(pPacket, input.syncFlags.byte);
        PutPacketWord(pPacket, input.forward);
        PutPacketDWord(pPacket, input.q16turn);
        PutPacketWord(pPacket, input.strafe);
        if (input.syncFlags.buttonChange)
            PutPacketByte(pPacket, input.buttonFlags.byte);
        if (input.syncFlags.keyChange)
            PutPacketWord(pPacket, input.keyFlags.word);
        if (input.syncFlags.useChange)
            PutPacketByte(pPacket, input.useFlags.byte);
        if (input.syncFlags.weaponChange)
            PutPacketByte(pPacket, input.newWeapon);
        if (input.syncFlags.mlookChange)
            PutPacketDWord(pPacket, input.q16mlook);
        gPlayerTyping[myconnectindex] = input.keyFlags.isTyping;
        while (gSendCheckTail != gCheckHead[myconnectindex])
        {
            unsigned int *checkSum = gCheckFifo[gSendCheckTail&255][myconnectindex];
            PutPacketBuffer(pPacket, checkSum, 16);
            gSendCheckTail++;
        }
        netSendPacketAll(packet, pPacket-packet);
        return;
    }
    if (myconnectindex != connecthead)
    {
        char *pPacket = packet;
        PutPacketByte(pPacket, 1);
        if (input.buttonFlags.byte)
            input.syncFlags.buttonChange = 1;
        if (input.keyFlags.word)
            input.syncFlags.keyChange = 1;
        if (input.useFlags.byte)
            input.syncFlags.useChange = 1;
        if (input.newWeapon)
            input.syncFlags.weaponChange = 1;
        if (input.q16mlook)
            input.syncFlags.mlookChange = 1;
        PutPacketByte(pPacket, input.syncFlags.byte);
        PutPacketWord(pPacket, input.forward);
        PutPacketDWord(pPacket, input.q16turn);
        PutPacketWord(pPacket, input.strafe);
        if (input.syncFlags.buttonChange)
            PutPacketByte(pPacket, input.buttonFlags.byte);
        if (input.syncFlags.keyChange)
            PutPacketWord(pPacket, input.keyFlags.word);
        if (input.syncFlags.useChange)
            PutPacketByte(pPacket, input.useFlags.byte);
        if (input.syncFlags.weaponChange)
            PutPacketByte(pPacket, input.newWeapon);
        if (input.syncFlags.mlookChange)
            PutPacketDWord(pPacket, input.q16mlook);
        gPlayerTyping[myconnectindex] = input.keyFlags.isTyping;
        if (((gNetFifoHead[myconnectindex]-1)&15) == 0)
        {
            int t = myMinLag[connecthead]-otherMinLag;
            if (klabs(t) > 2)
            {
                if (klabs(t) > 8)
                {
                    if (t < 0)
                        t++;
                    t >>= 1;
                }
                else
                    t = ksgn(t);
                totalclock -= t<<2;
                otherMinLag += t;
                myMinLag[connecthead] -= t;
            }
            for (int p = connecthead; p >= 0; p = connectpoint2[p])
                myMinLag[p] = 0x7fffffff;
        }
        while (gSendCheckTail != gCheckHead[myconnectindex])
        {
            PutPacketBuffer(pPacket, gCheckFifo[gSendCheckTail&255][myconnectindex], 16);
            gSendCheckTail++;
        }
        netSendPacket(connecthead, packet, pPacket-packet);
        return;
    }
    netMasterUpdate();
}

#ifndef NETCODE_DISABLE
void netPostEPacket(ENetPacket *pEPacket)
{
    //static int number;
    //LOG_F(INFO, "netPostEPacket %i", number++);
    gNetPacketFifo[gNetPacketHead] = pEPacket;
    gNetPacketHead = (gNetPacketHead+1)%kENetFifoSize;
}
#endif

void netInitialize(bool bConsole)
{
    netDeinitialize();
    memset(gPlayerReady, 0, sizeof(gPlayerReady));
    netResetState();
#ifndef NETCODE_DISABLE
    char buffer[128];
    gNetPacketHead = gNetPacketTail = 0;
    if (gNetMode == NETWORK_NONE)
    {
        netResetToSinglePlayer();
        return;
    }
#if !defined(__EMSCRIPTEN__)
    gNetENetServer = gNetENetClient = NULL;
    if (enet_initialize() != 0)
    {
        LOG_F(ERROR, "An error occurred while initializing ENet.");
        netResetToSinglePlayer();
        return;
    }
    if (gNetMode == NETWORK_SERVER)
    {
        memset(gNetPlayerPeer, 0, sizeof(gNetPlayerPeer));
        ENetEvent event;
        gNetENetAddress.host = ENET_HOST_ANY;
        gNetENetAddress.port = gNetPort;
        gNetENetServer = enet_host_create(&gNetENetAddress, kMaxPlayers, BLOOD_ENET_CHANNEL_MAX, 0, 0);
        if (!gNetENetServer)
        {
            LOG_F(ERROR, "An error occurred while trying to create an ENet server host.");
            netDeinitialize();
            netResetToSinglePlayer();
            return;
        }

        numplayers = 1;
        // Wait for clients
        if (!bConsole)
        {
            char buffer[128];
            sprintf(buffer, "Waiting for players (%i\\%i)", numplayers, gNetPlayers);
            viewLoadingScreen(gMenuPicnum, "Network Game", NULL, buffer);
            videoNextPage();
        }
        while (numplayers < gNetPlayers)
        {
            handleevents();
            if (quitevent)
            {
                netServerDisconnect();
                QuitGame();
            }
            if (!bConsole && KB_KeyPressed(sc_Escape))
            {
                netServerDisconnect();
                netDeinitialize();
                netResetToSinglePlayer();
                return;
            }
            enet_host_service(gNetENetServer, NULL, 0);
            if (enet_host_check_events(gNetENetServer, &event) > 0)
            {
                switch (event.type)
                {
                case ENET_EVENT_TYPE_CONNECT:
                {
                    char ipaddr[32];

                    enet_address_get_host_ip(&event.peer->address, ipaddr, sizeof(ipaddr));
                    LOG_F(INFO, "Client connected: %s:%u", ipaddr, event.peer->address.port);
                    numplayers++;
                    for (int i = 1; i < kMaxPlayers; i++)
                    {
                        if (gNetPlayerPeer[i] == NULL)
                        {
                            gNetPlayerPeer[i] = event.peer;
                            break;
                        }
                    }
                    if (!bConsole)
                    {
                        char buffer[128];
                        sprintf(buffer, "Waiting for players (%i\\%i)", numplayers, gNetPlayers);
                        viewLoadingScreen(gMenuPicnum, "Network Game", NULL, buffer);
                        videoNextPage();
                    }
                    break;
                }
                case ENET_EVENT_TYPE_DISCONNECT:
                {
                    char ipaddr[32];

                    enet_address_get_host_ip(&event.peer->address, ipaddr, sizeof(ipaddr));
                    LOG_F(INFO, "Client disconnected: %s:%u", ipaddr, event.peer->address.port);
                    numplayers--;
                    for (int i = 1; i < kMaxPlayers; i++)
                    {
                        if (gNetPlayerPeer[i] == event.peer)
                        {
                            gNetPlayerPeer[i] = NULL;
                            for (int j = kMaxPlayers-1; j > i; j--)
                            {
                                if (gNetPlayerPeer[j])
                                {
                                    gNetPlayerPeer[i] = gNetPlayerPeer[j];
                                    gNetPlayerPeer[j] = NULL;
                                    break;
                                }
                            }
                        }
                    }
                    if (!bConsole)
                    {
                        char buffer[128];
                        sprintf(buffer, "Waiting for players (%i\\%i)", numplayers, gNetPlayers);
                        viewLoadingScreen(gMenuPicnum, "Network Game", NULL, buffer);
                        videoNextPage();
                    }
                    break;
                }
                default:
                    break;
                }
            }
            enet_host_service(gNetENetServer, NULL, 0);
        }
        LOG_F(INFO, "All clients connected");

        dassert(numplayers >= 1);

        gInitialNetPlayers = gNetPlayers = numplayers;
        connecthead = 0;
        for (int i = 0; i < numplayers-1; i++)
            connectpoint2[i] = i+1;
        connectpoint2[numplayers-1] = -1;

        enet_host_service(gNetENetServer, NULL, 0);

        // Send connect info
        char *pPacket = packet;
        PutPacketByte(pPacket, BLOOD_SERVICE_CONNECTINFO);
        PKT_CONNECTINFO connectinfo;
        connectinfo.numplayers = numplayers;
        connectinfo.connecthead = connecthead;
        for (int i = 0; i < numplayers; i++)
            connectinfo.connectpoint2[i] = connectpoint2[i];
        PutPacketBuffer(pPacket, &connectinfo, sizeof(connectinfo));
        ENetPacket *pEPacket = enet_packet_create(packet, pPacket-packet, ENET_PACKET_FLAG_RELIABLE);
        enet_host_broadcast(gNetENetServer, BLOOD_ENET_SERVICE, pEPacket);
        //enet_packet_destroy(pEPacket);
        
        enet_host_service(gNetENetServer, NULL, 0);

        // Send id
        myconnectindex = 0;
        for (int i = 1; i < numplayers; i++)
        {
            if (!gNetPlayerPeer[i])
                continue;
            char *pPacket = packet;
            PutPacketByte(pPacket, BLOOD_SERVICE_CONNECTID);
            PutPacketByte(pPacket, i);
            ENetPacket *pEPacket = enet_packet_create(packet, pPacket-packet, ENET_PACKET_FLAG_RELIABLE);
            enet_peer_send(gNetPlayerPeer[i], BLOOD_ENET_SERVICE, pEPacket);

            enet_host_service(gNetENetServer, NULL, 0);
        }
        
        enet_host_service(gNetENetServer, NULL, 0);
    }
    else if (gNetMode == NETWORK_CLIENT)
    {
        ENetEvent event;
        sprintf(buffer, "Connecting to %s:%u", gNetAddress, gNetPort);
        LOG_F(INFO, "%s", buffer);
        if (!bConsole)
        {
            viewLoadingScreen(gMenuPicnum, "Network Game", NULL, buffer);
            videoNextPage();
        }
        if (gNetPortLocal != -1)
        {
            gNetENetAddressLocal.host = ENET_HOST_ANY;
            gNetENetAddressLocal.port = gNetPortLocal;
            gNetENetClient = enet_host_create(&gNetENetAddressLocal, 1, BLOOD_ENET_CHANNEL_MAX, 0, 0);
        }
        else
            gNetENetClient = enet_host_create(NULL, 1, BLOOD_ENET_CHANNEL_MAX, 0, 0);
        enet_address_set_host(&gNetENetAddress, gNetAddress);
        gNetENetAddress.port = gNetPort;
        gNetENetPeer = enet_host_connect(gNetENetClient, &gNetENetAddress, BLOOD_ENET_CHANNEL_MAX, 0);
        if (!gNetENetPeer)
        {
            LOG_F(ERROR, "No available peers for initiating an ENet connection.");
            netDeinitialize();
            netResetToSinglePlayer();
            return;
        }
        if (enet_host_service(gNetENetClient, &event, 5000) > 0 && event.type == ENET_EVENT_TYPE_CONNECT)
            LOG_F(INFO, "Connected to %s:%i", gNetAddress, gNetPort);
        else
        {
            LOG_F(ERROR, "Could not connect to %s:%i", gNetAddress, gNetPort);
            netDeinitialize();
            netResetToSinglePlayer();
            videoNextPage();
            handleevents();
            if (gNetRetry && !KB_KeyPressed(sc_Escape))
            {
                gNetMode = NETWORK_CLIENT;
                return netInitialize(bConsole);
            }
            return;
        }
        bool bWaitServer = true;
        if (!bConsole)
        {
            viewLoadingScreen(gMenuPicnum, "Network Game", NULL, "Waiting for server response");
            videoNextPage();
        }
        while (bWaitServer)
        {
            handleevents();
            if (quitevent)
            {
                netClientDisconnect();
                QuitGame();
            }
            if (!bConsole && KB_KeyPressed(sc_Escape))
            {
                netClientDisconnect();
                netDeinitialize();
                netResetToSinglePlayer();
                return;
            }
            enet_host_service(gNetENetClient, NULL, 0);
            if (enet_host_check_events(gNetENetClient, &event) > 0)
            {
                switch (event.type)
                {
                case ENET_EVENT_TYPE_DISCONNECT:
                    LOG_F(ERROR, "Lost connection to server");
                    netDeinitialize();
                    netResetToSinglePlayer();
                    return;
                case ENET_EVENT_TYPE_RECEIVE:
                    //LOG_F(INFO, "NETEVENT");
                    if (event.channelID == BLOOD_ENET_SERVICE)
                    {
                        char *pPacket = (char*)event.packet->data;
                        switch (GetPacketByte(pPacket))
                        {
                        case BLOOD_SERVICE_CONNECTINFO:
                        {
                            PKT_CONNECTINFO *connectinfo = (PKT_CONNECTINFO*)pPacket;
                            gInitialNetPlayers = gNetPlayers = numplayers = connectinfo->numplayers;
                            connecthead = connectinfo->connecthead;
                            for (int i = 0; i < numplayers; i++)
                                connectpoint2[i] = connectinfo->connectpoint2[i];
                            //LOG_F(INFO, "BLOOD_SERVICE_CONNECTINFO");
                            break;
                        }
                        case BLOOD_SERVICE_CONNECTID:
                            dassert(numplayers > 1);
                            myconnectindex = GetPacketByte(pPacket);
                            bWaitServer = false;
                            //LOG_F(INFO, "BLOOD_SERVICE_CONNECTID");
                            break;
                        }
                    }
                    enet_packet_destroy(event.packet);
                    break;
                default:
                    break;
                }
            }
        }
        enet_host_service(gNetENetClient, NULL, 0);
        LOG_F(INFO, "Successfully connected to server");
    }
    gNetENetInit = true;
    gGameOptions.nGameType = kGameTypeBloodBath;
#else // defined(__EMSCRIPTEN__)
    wasmClearEvents();
    gWasmEarlyStartRequested = false;

    if (gNetMode == NETWORK_SERVER)
    {
        memset(gNetPlayerPeer, 0, sizeof(gNetPlayerPeer));
        const char *reqRoom = "";
        if (gNetAddress[0] && Bstrcasecmp(gNetAddress, "localhost") != 0 && Bstrcasecmp(gNetAddress, "127.0.0.1") != 0)
            reqRoom = gNetAddress;
        else if (gNetPort != kNetDefaultPort && gNetPort > 0)
        {
            Bsnprintf(gWasmRoomCode, sizeof(gWasmRoomCode), "%d", gNetPort);
            reqRoom = gWasmRoomCode;
        }

        if (!bConsole)
        {
            viewLoadingScreen(gMenuPicnum, "Network Game", NULL, "Creating Bloodbath Room...");
            videoNextPage();
        }

        wasm_js_net_host(reqRoom, gNetPort, gNetPlayers, szPlayerName);

        bool bRoomOpen = false;
        uint32_t startWait = timerGetTicks();
        while (!bRoomOpen)
        {
            handleevents();
            if (!bConsole && KB_KeyPressed(sc_Escape))
            {
                KB_ClearKeyDown(sc_Escape);
                netServerDisconnect();
                netDeinitialize();
                netResetToSinglePlayer();
                return;
            }
            WasmNetEvent ev;
            while (wasmPopEvent(&ev))
            {
                if (ev.type == WASM_NET_EVT_OPEN)
                {
                    bRoomOpen = true;
                    break;
                }
                else if (ev.type == WASM_NET_EVT_ERROR)
                {
                    netDeinitialize();
                    netResetToSinglePlayer();
                    return;
                }
                if (ev.packet)
                    enet_packet_destroy(ev.packet);
            }
            if (timerGetTicks() - startWait > 8000)
            {
                LOG_F(ERROR, "Timed out creating multiplayer room on relay server.");
                netDeinitialize();
                netResetToSinglePlayer();
                return;
            }
        }

        numplayers = 1;
        KB_ClearKeyDown(sc_Enter);
        KB_ClearKeyDown(sc_kpad_Enter);
        KB_ClearKeyDown(sc_Space);
        JOYSTICK_ClearAllButtons();

        wasm_js_net_status(1, gWasmRoomCode, numplayers, gNetPlayers);

        auto drawWaitingScreen = [&]() {
            if (bConsole)
                return;
            if (numplayers >= 2)
                Bsnprintf(buffer, sizeof(buffer), "Room %s (%i/%i) - ENTER: Start Now", gWasmRoomCode, numplayers, gNetPlayers);
            else
                Bsnprintf(buffer, sizeof(buffer), "Room %s - Waiting for players (%i/%i)", gWasmRoomCode, numplayers, gNetPlayers);
            viewLoadingScreen(gMenuPicnum, "Bloodbath Lobby", NULL, buffer);
            videoNextPage();
        };

        drawWaitingScreen();

        while (numplayers < gNetPlayers)
        {
            handleevents();
            if (quitevent)
            {
                netServerDisconnect();
                QuitGame();
            }
            if (!bConsole && KB_KeyPressed(sc_Escape))
            {
                KB_ClearKeyDown(sc_Escape);
                netServerDisconnect();
                netDeinitialize();
                netResetToSinglePlayer();
                return;
            }
            if (numplayers >= 2)
            {
                int32_t joyBtns = JOYSTICK_GetControllerButtons();
                if (gWasmEarlyStartRequested ||
                    KB_KeyPressed(sc_Enter) || KB_KeyPressed(sc_kpad_Enter) || KB_KeyPressed(sc_Space) ||
                    (joyBtns & ((1 << CONTROLLER_BUTTON_START) | (1 << CONTROLLER_BUTTON_A))))
                {
                    KB_ClearKeyDown(sc_Enter);
                    KB_ClearKeyDown(sc_kpad_Enter);
                    KB_ClearKeyDown(sc_Space);
                    JOYSTICK_ClearAllButtons();
                    LOG_F(INFO, "Host initiated early start with %d players.", numplayers);
                    break;
                }
            }

            WasmNetEvent ev;
            while (wasmPopEvent(&ev))
            {
                switch (ev.type)
                {
                case WASM_NET_EVT_PEER_CONNECT:
                {
                    LOG_F(INFO, "Client connected (peer %d)", ev.peerId);
                    numplayers++;
                    for (int i = 1; i < kMaxPlayers; i++)
                    {
                        if (gNetPlayerPeer[i] == NULL)
                        {
                            gNetPlayerPeer[i] = (ENetPeer)(intptr_t)ev.peerId;
                            break;
                        }
                    }
                    wasm_js_net_status(1, gWasmRoomCode, numplayers, gNetPlayers);
                    drawWaitingScreen();
                    break;
                }
                case WASM_NET_EVT_PEER_DISCONNECT:
                {
                    LOG_F(INFO, "Client disconnected (peer %d)", ev.peerId);
                    numplayers = ClipLow(numplayers - 1, 1);
                    for (int i = 1; i < kMaxPlayers; i++)
                    {
                        if ((int)(intptr_t)gNetPlayerPeer[i] == ev.peerId)
                        {
                            gNetPlayerPeer[i] = NULL;
                            for (int j = kMaxPlayers - 1; j > i; j--)
                            {
                                if (gNetPlayerPeer[j])
                                {
                                    gNetPlayerPeer[i] = gNetPlayerPeer[j];
                                    gNetPlayerPeer[j] = NULL;
                                    break;
                                }
                            }
                        }
                    }
                    wasm_js_net_status(1, gWasmRoomCode, numplayers, gNetPlayers);
                    drawWaitingScreen();
                    break;
                }
                case WASM_NET_EVT_ERROR:
                    netDeinitialize();
                    netResetToSinglePlayer();
                    return;
                default:
                    if (ev.packet)
                        enet_packet_destroy(ev.packet);
                    break;
                }
            }
        }

        wasm_js_net_lock_room();
        wasm_js_net_status(2, gWasmRoomCode, numplayers, numplayers);

        gInitialNetPlayers = gNetPlayers = numplayers;
        connecthead = 0;
        for (int i = 0; i < numplayers - 1; i++)
            connectpoint2[i] = i + 1;
        connectpoint2[numplayers - 1] = -1;

        // Broadcast connect info to all clients (target 0xFF)
        char *pPacket = packet;
        PutPacketByte(pPacket, BLOOD_SERVICE_CONNECTINFO);
        PKT_CONNECTINFO connectinfo;
        connectinfo.numplayers = numplayers;
        connectinfo.connecthead = connecthead;
        for (int i = 0; i < numplayers; i++)
            connectinfo.connectpoint2[i] = connectpoint2[i];
        PutPacketBuffer(pPacket, &connectinfo, sizeof(connectinfo));
        wasm_js_net_send(0xFF, BLOOD_ENET_SERVICE, packet, (int)(pPacket - packet));

        // Send assigned player ID to each client
        myconnectindex = 0;
        for (int i = 1; i < numplayers; i++)
        {
            if (!gNetPlayerPeer[i])
                continue;
            char *pIdPacket = packet;
            PutPacketByte(pIdPacket, BLOOD_SERVICE_CONNECTID);
            PutPacketByte(pIdPacket, i);
            wasm_js_net_send((int)(intptr_t)gNetPlayerPeer[i], BLOOD_ENET_SERVICE, packet, (int)(pIdPacket - packet));
        }
    }
    else if (gNetMode == NETWORK_CLIENT)
    {
        const char *joinTarget = gNetAddress;
        if (!joinTarget[0] || Bstrcasecmp(joinTarget, "localhost") == 0 || Bstrcasecmp(joinTarget, "127.0.0.1") == 0)
        {
            Bsnprintf(gWasmRoomCode, sizeof(gWasmRoomCode), "%d", gNetPort);
            joinTarget = gWasmRoomCode;
        }
        Bsnprintf(buffer, sizeof(buffer), "Joining Room %s...", joinTarget);
        LOG_F(INFO, "%s", buffer);
        if (!bConsole)
        {
            viewLoadingScreen(gMenuPicnum, "Bloodbath Lobby", NULL, buffer);
            videoNextPage();
        }

        wasm_js_net_join(joinTarget, gNetPort, szPlayerName);

        bool bJoined = false;
        uint32_t startWait = timerGetTicks();
        while (!bJoined)
        {
            handleevents();
            if (!bConsole && KB_KeyPressed(sc_Escape))
            {
                KB_ClearKeyDown(sc_Escape);
                netClientDisconnect();
                netDeinitialize();
                netResetToSinglePlayer();
                return;
            }
            WasmNetEvent ev;
            while (wasmPopEvent(&ev))
            {
                if (ev.type == WASM_NET_EVT_OPEN)
                {
                    bJoined = true;
                    break;
                }
                else if (ev.type == WASM_NET_EVT_ERROR || ev.type == WASM_NET_EVT_PEER_DISCONNECT)
                {
                    netDeinitialize();
                    netResetToSinglePlayer();
                    return;
                }
                if (ev.packet)
                    enet_packet_destroy(ev.packet);
            }
            if (timerGetTicks() - startWait > 8000)
            {
                LOG_F(ERROR, "Timed out joining multiplayer room %s", joinTarget);
                netDeinitialize();
                netResetToSinglePlayer();
                return;
            }
        }

        bool bWaitServer = true;
        if (!bConsole)
        {
            Bsnprintf(buffer, sizeof(buffer), "Connected to Room %s - Waiting for host...", gWasmRoomCode);
            viewLoadingScreen(gMenuPicnum, "Bloodbath Lobby", NULL, buffer);
            videoNextPage();
        }
        wasm_js_net_status(3, gWasmRoomCode, 2, kMaxPlayers);

        while (bWaitServer)
        {
            handleevents();
            if (quitevent)
            {
                netClientDisconnect();
                QuitGame();
            }
            if (!bConsole && KB_KeyPressed(sc_Escape))
            {
                KB_ClearKeyDown(sc_Escape);
                netClientDisconnect();
                netDeinitialize();
                netResetToSinglePlayer();
                return;
            }
            WasmNetEvent ev;
            while (wasmPopEvent(&ev))
            {
                switch (ev.type)
                {
                case WASM_NET_EVT_PEER_DISCONNECT:
                case WASM_NET_EVT_ERROR:
                    LOG_F(ERROR, "Lost connection to host");
                    netDeinitialize();
                    netResetToSinglePlayer();
                    return;
                case WASM_NET_EVT_PACKET:
                    if (ev.channelID == BLOOD_ENET_SERVICE && ev.packet)
                    {
                        char *pPacket = (char *)ev.packet->data;
                        switch (GetPacketByte(pPacket))
                        {
                        case BLOOD_SERVICE_CONNECTINFO:
                        {
                            PKT_CONNECTINFO *connectinfo = (PKT_CONNECTINFO *)pPacket;
                            gInitialNetPlayers = gNetPlayers = numplayers = connectinfo->numplayers;
                            connecthead = connectinfo->connecthead;
                            for (int i = 0; i < numplayers; i++)
                                connectpoint2[i] = connectinfo->connectpoint2[i];
                            break;
                        }
                        case BLOOD_SERVICE_CONNECTID:
                            dassert(numplayers > 1);
                            myconnectindex = GetPacketByte(pPacket);
                            bWaitServer = false;
                            break;
                        }
                        enet_packet_destroy(ev.packet);
                    }
                    else if (ev.channelID == BLOOD_ENET_GAME && ev.packet)
                    {
                        netPostEPacket(ev.packet);
                    }
                    else if (ev.packet)
                    {
                        enet_packet_destroy(ev.packet);
                    }
                    break;
                default:
                    if (ev.packet)
                        enet_packet_destroy(ev.packet);
                    break;
                }
                if (!bWaitServer)
                    break;
            }
        }
        wasm_js_net_status(2, gWasmRoomCode, numplayers, numplayers);
        LOG_F(INFO, "Successfully joined Bloodbath room %s as player %d/%d", gWasmRoomCode, myconnectindex + 1, numplayers);
    }
    gNetENetInit = true;
    gGameOptions.nGameType = kGameTypeBloodBath;
#endif // __EMSCRIPTEN__
#else
    netResetToSinglePlayer();
#endif
}

void netDeinitialize(void)
{
#ifndef NETCODE_DISABLE
    gNetENetInit = false;
#if !defined(__EMSCRIPTEN__)
    if (gNetMode != NETWORK_NONE)
    {
        if (gNetENetServer)
        {
            netServerDisconnect();
            enet_host_destroy(gNetENetServer);
        }
        else if (gNetENetClient)
        {
            netClientDisconnect();
            enet_host_destroy(gNetENetClient);
        }
        enet_deinitialize();
    }
    gNetENetServer = gNetENetClient = NULL;
#else
    if (gNetMode != NETWORK_NONE)
    {
        wasm_js_net_disconnect();
        wasm_js_net_status(0, "", 1, 1);
    }
    wasmClearEvents();
    while (gNetPacketTail != gNetPacketHead)
    {
        enet_packet_destroy(gNetPacketFifo[gNetPacketTail]);
        gNetPacketTail = (gNetPacketTail + 1) % kENetFifoSize;
    }
    for (int p = 0; p < kMaxPlayers; p++)
        gNetPlayerPeer[p] = NULL;
#endif
#endif
}

void netUpdate(void)
{
#ifndef NETCODE_DISABLE
    if (gNetMode == NETWORK_NONE)
        return;

#if !defined(__EMSCRIPTEN__)
    ENetEvent event;
    if (gNetENetServer)
    {
        enet_host_service(gNetENetServer, NULL, 0);
        while (enet_host_check_events(gNetENetServer, &event) > 0)
        {
            switch (event.type)
            {
            case ENET_EVENT_TYPE_DISCONNECT:
            {
                int nPlayer;
                for (nPlayer = connectpoint2[connecthead]; nPlayer >= 0; nPlayer = connectpoint2[nPlayer])
                    if (gNetPlayerPeer[nPlayer] == event.peer)
                        break;

                for (int p = 0; p < kMaxPlayers; p++)
                    if (gNetPlayerPeer[p] == event.peer)
                        gNetPlayerPeer[p] = NULL;
                if (nPlayer >= 0)
                {
                    // TODO: Game most likely will go out of sync here...
                    char *pPacket = packet;
                    PutPacketByte(pPacket, 249);
                    PutPacketDWord(pPacket, nPlayer);
                    netSendPacketAll(packet, pPacket - packet);
                    netPlayerQuit(nPlayer);
                    netWaitForEveryone(0);
                }
                if (gNetPlayers <= 1)
                {
                    netDeinitialize();
                    netResetToSinglePlayer();
                    return;
                }
                break;
            }
            case ENET_EVENT_TYPE_RECEIVE:
                switch (event.channelID)
                {
                case BLOOD_ENET_SERVICE:
                {
                    char *pPacket = (char*)event.packet->data;
                    if (GetPacketByte(pPacket) != BLOOD_SERVICE_SENDTOID)
                        ThrowError("Packet error\n");
                    int nDest = GetPacketByte(pPacket);
                    int nSource = GetPacketByte(pPacket);
                    int nSize = event.packet->dataLength-3;
                    if (gNetPlayerPeer[nDest] != NULL)
                    {
                        ENetPacket *pNetPacket = enet_packet_create(NULL, nSize + 1, ENET_PACKET_FLAG_RELIABLE);
                        char *pPBuffer = (char*)pNetPacket->data;
                        PutPacketByte(pPBuffer, nSource);
                        PutPacketBuffer(pPBuffer, pPacket, nSize);
                        enet_peer_send(gNetPlayerPeer[nDest], BLOOD_ENET_GAME, pNetPacket);
                        enet_host_service(gNetENetServer, NULL, 0);
                    }
                    enet_packet_destroy(event.packet);
                    break;
                }
                case BLOOD_ENET_GAME:
                    netPostEPacket(event.packet);
                    break;
                }
            default:
                break;
            }
            enet_host_service(gNetENetServer, NULL, 0);
        }
        enet_host_service(gNetENetServer, NULL, 0);
    }
    else if (gNetENetClient)
    {
        enet_host_service(gNetENetClient, NULL, 0);
        while (enet_host_check_events(gNetENetClient, &event) > 0)
        {
            switch (event.type)
            {
            case ENET_EVENT_TYPE_DISCONNECT:
                LOG_F(ERROR, "Lost connection to server");
                netDeinitialize();
                netResetToSinglePlayer();
                gQuitGame = gRestartGame = true;
                return;
            case ENET_EVENT_TYPE_RECEIVE:
                switch (event.channelID)
                {
                case BLOOD_ENET_SERVICE:
                {
                    ThrowError("Packet error\n");
                    break;
                }
                case BLOOD_ENET_GAME:
                    netPostEPacket(event.packet);
                    break;
                }
            default:
                break;
            }
            enet_host_service(gNetENetClient, NULL, 0);
        }
        enet_host_service(gNetENetClient, NULL, 0);
    }
#else
    WasmNetEvent ev;
    if (gNetMode == NETWORK_SERVER)
    {
        while (wasmPopEvent(&ev))
        {
            switch (ev.type)
            {
            case WASM_NET_EVT_PEER_DISCONNECT:
            {
                int nPlayer;
                for (nPlayer = connectpoint2[connecthead]; nPlayer >= 0; nPlayer = connectpoint2[nPlayer])
                    if ((int)(intptr_t)gNetPlayerPeer[nPlayer] == ev.peerId)
                        break;

                for (int p = 0; p < kMaxPlayers; p++)
                    if ((int)(intptr_t)gNetPlayerPeer[p] == ev.peerId)
                        gNetPlayerPeer[p] = NULL;
                if (nPlayer >= 0)
                {
                    char *pPacket = packet;
                    PutPacketByte(pPacket, 249);
                    PutPacketDWord(pPacket, nPlayer);
                    netSendPacketAll(packet, pPacket - packet);
                    netPlayerQuit(nPlayer);
                    netWaitForEveryone(0);
                }
                if (gNetPlayers <= 1)
                {
                    netDeinitialize();
                    netResetToSinglePlayer();
                    return;
                }
                break;
            }
            case WASM_NET_EVT_PACKET:
                if (!ev.packet)
                    break;
                switch (ev.channelID)
                {
                case BLOOD_ENET_SERVICE:
                {
                    char *pPacket = (char *)ev.packet->data;
                    if (GetPacketByte(pPacket) != BLOOD_SERVICE_SENDTOID)
                    {
                        enet_packet_destroy(ev.packet);
                        break;
                    }
                    int nDest = GetPacketByte(pPacket);
                    int nSource = GetPacketByte(pPacket);
                    int nSize = (int)ev.packet->dataLength - 3;
                    if (nDest >= 0 && nDest < kMaxPlayers && gNetPlayerPeer[nDest] != NULL && nSize >= 0)
                    {
                        char relayBuf[1100];
                        char *pPBuffer = relayBuf;
                        PutPacketByte(pPBuffer, nSource);
                        PutPacketBuffer(pPBuffer, pPacket, nSize);
                        wasm_js_net_send((int)(intptr_t)gNetPlayerPeer[nDest], BLOOD_ENET_GAME, relayBuf, nSize + 1);
                    }
                    enet_packet_destroy(ev.packet);
                    break;
                }
                case BLOOD_ENET_GAME:
                    netPostEPacket(ev.packet);
                    break;
                default:
                    enet_packet_destroy(ev.packet);
                    break;
                }
                break;
            default:
                if (ev.packet)
                    enet_packet_destroy(ev.packet);
                break;
            }
        }
    }
    else if (gNetMode == NETWORK_CLIENT)
    {
        while (wasmPopEvent(&ev))
        {
            switch (ev.type)
            {
            case WASM_NET_EVT_PEER_DISCONNECT:
            case WASM_NET_EVT_ERROR:
                LOG_F(ERROR, "Lost connection to server");
                netDeinitialize();
                netResetToSinglePlayer();
                gQuitGame = gRestartGame = true;
                return;
            case WASM_NET_EVT_PACKET:
                if (!ev.packet)
                    break;
                if (ev.channelID == BLOOD_ENET_GAME)
                    netPostEPacket(ev.packet);
                else
                    enet_packet_destroy(ev.packet);
                break;
            default:
                if (ev.packet)
                    enet_packet_destroy(ev.packet);
                break;
            }
        }
    }
#endif
#endif
}

void faketimerhandler(void)
{
#ifndef NETCODE_DISABLE
    if (gNetMode != NETWORK_NONE && gNetENetInit)
        netUpdate();
#endif
    //if (gNetMode != NETWORK_NONE && gNetENetInit)
    //    enet_host_service(gNetMode == NETWORK_SERVER ? gNetENetServer : gNetENetClient, NULL, 0);
}

void netPlayerQuit(int nPlayer)
{
    char buffer[128];
    sprintf(buffer, "\r%s\r left the game with %d frags.", gProfile[nPlayer].name, gPlayer[nPlayer].fragCount);
    int nPalette = gColorMsg && !VanillaMode() ? playerColorPalMessage(gPlayer[nPlayer].teamId) : 0;
    viewSetMessageColor(buffer, 0, MESSAGE_PRIORITY_NORMAL, nPalette, 0);
    if (gGameStarted)
    {
        seqKill(3, gPlayer[nPlayer].pSprite->extra);
        actPostSprite(gPlayer[nPlayer].nSprite, kStatFree);
        if (nPlayer == gViewIndex)
            gViewIndex = myconnectindex;
        gView = &gPlayer[gViewIndex];
    }
    if (nPlayer == connecthead)
    {
        connecthead = connectpoint2[connecthead];
        //if (gPacketMode == PACKETMODE_1)
        {
            //byte_27B2CC = 1;
            gQuitGame = true;
            gRestartGame = true;
            gNetPlayers = 1;
            gQuitRequest = gNetMode == NETWORK_SERVER ? gQuitRequest : 2;
        }
    }
    else
    {
        for (int p = connecthead; p >= 0; p = connectpoint2[p])
        {
            if (connectpoint2[p] == nPlayer)
                connectpoint2[p] = connectpoint2[nPlayer];
        }
#ifndef NETCODE_DISABLE
        gNetPlayerPeer[nPlayer] = NULL;
#endif
    }
    gNetPlayers--;
    numplayers = ClipLow(numplayers-1, 1);
    if (gNetPlayers <= 1)
    {
        netDeinitialize();
        netResetToSinglePlayer();
    }
}
