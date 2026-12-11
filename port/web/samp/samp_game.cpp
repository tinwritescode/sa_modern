// Bridge between SA-MP / open.mp RakNet client (raknet_client.cpp) and sa_modern world entities.
#include "samp_game.h"
#include "raknet_client.h"

#include "Clothes/clothes.h"
#include "Core/Camera.h"
#include "Core/Clock.h"
#include "Core/Game.h"
#include "Core/Pools.h"
#include "Core/Timer.h"
#include "Core/World.h"
#include "Core/player.h"
#include "Control/carctrl.h"
#include "Control/script.h"
#include "FrontEnd/hud.h"
#include "ModelInfo/ModelInfo.h"
#include "ModelInfo/VehicleModelInfo.h"
#include "Peds/CivilianPed.h"
#include "Peds/PedIntelligence.h"
#include "Peds/PlayerPed.h"
#include "Peds/population.h"
#include "Renderer/Streaming.h"
#include "Renderer/weather.h"
#include "Task/TaskPlayer.h"
#include "Vehicles/Automobile.h"
#include "Vehicles/Bike.h"
#include "Vehicles/Bmx.h"
#include "Vehicles/Boat.h"
#include "Vehicles/Heli.h"
#include "Vehicles/MonsterTruck.h"
#include "Vehicles/Planes.h"
#include "Vehicles/QuadBike.h"
#include "Vehicles/Trailer.h"

#include <emscripten.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

constexpr float DEG_TO_RAD = 3.1415926535f / 180.0f;
constexpr float RAD_TO_DEG = 180.0f / 3.1415926535f;

struct RemotePedEntity {
    CCivilianPed *ped = nullptr;
    uint32_t modelId = 105;
    bool pendingSpawn = true;
    float targetPos[3] = {0, 0, 0};
    float targetAngle = 0.0f;
    float vel[3] = {0, 0, 0};
};

struct RemoteVehEntity {
    CVehicle *veh = nullptr;
    samp::RemoteVehicle info;
    bool pendingSpawn = true;
};

struct PendingTeleport {
    bool active = false;
    float x = 0, y = 0, z = 0, angle = 0;
    bool hasAngle = false;
};

samp::RakNetClient gClient;
bool gInitialized = false;
bool gWsOpened = false;
uint32_t gLastSyncSentMs = 0;
uint32_t gLastHudUpdateMs = 0;
std::vector<std::vector<uint8_t>> gInbox;
std::map<uint16_t, RemotePedEntity> gRemotePeds;
std::map<uint16_t, RemoteVehEntity> gRemoteVehs;
PendingTeleport gPendingTp;

EM_JS(void, js_mp_connect, (const char *wsUrlPtr), {
    if (globalThis.__saMpConnect) {
        globalThis.__saMpConnect(UTF8ToString(wsUrlPtr));
    }
});

EM_JS(void, js_mp_send_raw, (const uint8_t *ptr, int len), {
    if (globalThis.__saMpSendRaw) {
        globalThis.__saMpSendRaw(ptr, len);
    }
});

EM_JS(void, js_mp_chat, (uint32_t rgba, const char *textPtr), {
    if (globalThis.__saMpChat) {
        globalThis.__saMpChat(rgba >>> 0, UTF8ToString(textPtr));
    }
});

EM_JS(void, js_mp_status, (const char *statusPtr, int playerId, int playerCount, int vehCount), {
    if (globalThis.__saMpStatus) {
        globalThis.__saMpStatus(UTF8ToString(statusPtr), playerId, playerCount, vehCount);
    }
});

uint32_t SafeRemotePedModel(uint32_t skin) {
    // Model 0 (CJ) requires CPlayerPed clothes pipeline; map 0/74/out-of-range to Grove homie (105).
    if (skin == 0 || skin == 74 || skin > 299) return 105;
    if (!CModelInfo::GetModelInfo(static_cast<int>(skin))) return 105;
    return skin;
}

void DestroyRemotePed(RemotePedEntity &slot) {
    if (slot.ped) {
        CWorld::Remove(slot.ped);
        delete slot.ped;
        slot.ped = nullptr;
    }
}

void DestroyRemoteVeh(RemoteVehEntity &slot) {
    if (slot.veh) {
        CWorld::Remove(slot.veh);
        delete slot.veh;
        slot.veh = nullptr;
    }
}

void TrySpawnRemotePed(RemotePedEntity &slot) {
    if (slot.ped || !slot.pendingSpawn) return;
    int model = static_cast<int>(slot.modelId);
    if (!CStreaming::HasModelLoaded(model)) {
        CStreaming::RequestModel(model, STRFLAG_DONTDELETE);
        return;
    }
    CCivilianPed *ped = new CCivilianPed(PEDTYPE_CIVMALE, model);
    if (!ped) return;
    ped->SetCharCreatedBy(MISSION_CHAR);
    ped->SetPosition(slot.targetPos[0], slot.targetPos[1], slot.targetPos[2]);
    float rad = slot.targetAngle * DEG_TO_RAD;
    ped->SetHeading(rad);
    ped->m_fCurrentHeading = rad;
    ped->m_fDesiredHeading = rad;
    CWorld::Add(ped);
    slot.ped = ped;
    slot.pendingSpawn = false;
    std::fprintf(stderr, "[samp_mp] spawned remote ped model=%d at (%.1f, %.1f, %.1f)\n",
                 model, slot.targetPos[0], slot.targetPos[1], slot.targetPos[2]);
}

void TrySpawnRemoteVeh(RemoteVehEntity &slot) {
    if (slot.veh || !slot.pendingSpawn) return;
    int model = static_cast<int>(slot.info.modelId);
    if (model < 400 || model > 611 || !CModelInfo::GetModelInfo(model)) {
        slot.pendingSpawn = false;
        return;
    }
    if (!CStreaming::HasModelLoaded(model)) {
        CStreaming::RequestModel(model, STRFLAG_DONTDELETE);
        return;
    }
    CVehicle *v = nullptr;
    switch (((CVehicleModelInfo *)CModelInfo::GetModelInfo(model))->GetVehicleClass()) {
    case VEHICLE_TYPE_MONSTERTRUCK: v = new CMonsterTruck(model, MISSION_VEHICLE); break;
    case VEHICLE_TYPE_QUADBIKE:     v = new CQuadBike(model, MISSION_VEHICLE); break;
    case VEHICLE_TYPE_HELI:         v = new CHeli(model, MISSION_VEHICLE); break;
    case VEHICLE_TYPE_PLANE:        v = new CPlane(model, MISSION_VEHICLE); break;
    case VEHICLE_TYPE_BIKE:
        v = new CBike(model, MISSION_VEHICLE);
        if (v) ((CBike *)v)->m_nBikeFlags.bOnSideStand = true;
        break;
    case VEHICLE_TYPE_BMX:
        v = new CBmx(model, MISSION_VEHICLE);
        if (v) ((CBmx *)v)->m_nBikeFlags.bOnSideStand = true;
        break;
    case VEHICLE_TYPE_TRAILER:      v = new CTrailer(model, MISSION_VEHICLE); break;
    case VEHICLE_TYPE_BOAT:         v = new CBoat(model, MISSION_VEHICLE); break;
    default:                        v = new CAutomobile(model, MISSION_VEHICLE, true); break;
    }
    if (!v) return;
    v->SetPosition(slot.info.pos[0], slot.info.pos[1], slot.info.pos[2]);
    v->SetOrientation(0.0f, 0.0f, slot.info.angle * DEG_TO_RAD);
    v->m_colour1 = slot.info.color1;
    v->m_colour2 = slot.info.color2;
    v->SetStatus(STATUS_ABANDONED);
    v->SetCarDoorLocks(CARLOCK_UNLOCKED);
    CWorld::Add(v);
    if (v->GetBaseVehicleType() == VEHICLE_TYPE_BIKE) {
        ((CBike *)v)->PlaceOnRoadProperly();
    } else if (v->GetBaseVehicleType() != VEHICLE_TYPE_BOAT &&
               v->GetBaseVehicleType() != VEHICLE_TYPE_HELI &&
               v->GetBaseVehicleType() != VEHICLE_TYPE_PLANE) {
        ((CAutomobile *)v)->PlaceOnRoadProperly();
    }
    slot.veh = v;
    slot.pendingSpawn = false;
    std::fprintf(stderr, "[samp_mp] spawned remote vehicle id=%u model=%d at (%.1f, %.1f, %.1f)\n",
                 slot.info.id, model, slot.info.pos[0], slot.info.pos[1], slot.info.pos[2]);
}

void SetupClientCallbacks() {
    samp::Callbacks cb;
    cb.sendRawDatagram = [](const uint8_t *data, size_t len) {
        js_mp_send_raw(data, static_cast<int>(len));
    };
    cb.onChatMessage = [](uint32_t rgba, const std::string &text) {
        std::fprintf(stderr, "[samp_mp] chat: %s\n", text.c_str());
        js_mp_chat(rgba, text.c_str());
    };
    cb.onStateChange = [](const std::string &status) {
        std::fprintf(stderr, "[samp_mp] state: %s\n", status.c_str());
        js_mp_status(status.c_str(),
                     gClient.state() >= samp::ConnState::Connected ? static_cast<int>(gClient.localPlayerId()) : -1,
                     static_cast<int>(gClient.players().size()) + 1,
                     static_cast<int>(gClient.vehicles().size()));
    };
    cb.onLocalTeleport = [](float x, float y, float z, float angle, bool hasAngle) {
        gPendingTp = {true, x, y, z, angle, hasAngle};
    };
    cb.onWeather = [](uint8_t weather) {
        CWeather::ForceWeatherNow(static_cast<short>(weather));
    };
    cb.onTime = [](uint8_t hour, uint8_t minute) {
        CClock::SetGameClock(hour, minute, 0);
    };
    cb.onPlayerStreamIn = [](const samp::RemotePlayer &p) {
        auto &slot = gRemotePeds[p.id];
        DestroyRemotePed(slot);
        slot.modelId = SafeRemotePedModel(p.skin);
        slot.targetPos[0] = p.pos[0];
        slot.targetPos[1] = p.pos[1];
        slot.targetPos[2] = p.pos[2];
        slot.targetAngle = p.angle;
        slot.vel[0] = p.vel[0];
        slot.vel[1] = p.vel[1];
        slot.vel[2] = p.vel[2];
        slot.pendingSpawn = true;
    };
    cb.onPlayerStreamOut = [](uint16_t pid) {
        auto it = gRemotePeds.find(pid);
        if (it != gRemotePeds.end()) {
            DestroyRemotePed(it->second);
            gRemotePeds.erase(it);
        }
    };
    cb.onPlayerSync = [](const samp::RemotePlayer &p) {
        auto it = gRemotePeds.find(p.id);
        if (it == gRemotePeds.end()) {
            auto &slot = gRemotePeds[p.id];
            slot.modelId = SafeRemotePedModel(p.skin);
            slot.pendingSpawn = true;
            it = gRemotePeds.find(p.id);
        }
        it->second.targetPos[0] = p.pos[0];
        it->second.targetPos[1] = p.pos[1];
        it->second.targetPos[2] = p.pos[2];
        it->second.targetAngle = p.angle;
        it->second.vel[0] = p.vel[0];
        it->second.vel[1] = p.vel[1];
        it->second.vel[2] = p.vel[2];
    };
    cb.onVehicleStreamIn = [](const samp::RemoteVehicle &v) {
        auto &slot = gRemoteVehs[v.id];
        DestroyRemoteVeh(slot);
        slot.info = v;
        slot.pendingSpawn = true;
    };
    cb.onVehicleStreamOut = [](uint16_t vid) {
        auto it = gRemoteVehs.find(vid);
        if (it != gRemoteVehs.end()) {
            DestroyRemoteVeh(it->second);
            gRemoteVehs.erase(it);
        }
    };
    gClient.setCallbacks(std::move(cb));
}

}  // namespace

bool SampWebIsEnabled() {
    const char *ws = std::getenv("GTASA_MP_WS");
    return ws && ws[0] != '\0';
}

void SampWebInitPlayer() {
    if (!SampWebIsEnabled()) return;

    // Create Player 0 (CJ) directly at Grove Street without starting main.scm story cutscenes
    if (!CStreaming::HasModelLoaded(0)) {
        CStreaming::RequestSpecialModel(0, "player", STRFLAG_DONTDELETE | STRFLAG_FORCE_LOAD | STRFLAG_PRIORITY_LOAD);
        CStreaming::LoadAllRequestedModels(true);
    }
    CPlayerPed::SetupPlayerPed(0);
    CPlayerPed *player = CWorld::Players[0].pPed;
    if (player) {
        player->SetCharCreatedBy(MISSION_CHAR);
        CPlayerPed::DeactivatePlayerPed(0);
        CVector spawnPos(2495.0f, -1686.0f, 13.8f);
        CStreaming::LoadScene(spawnPos);
        player->SetPosition(spawnPos);
        player->SetHeading(0.0f);
        player->m_fCurrentHeading = 0.0f;
        player->m_fDesiredHeading = 0.0f;
        CPlayerPed::ReactivatePlayerPed(0);
        CClothes::RebuildPlayer(player, false);
        player->GetPedIntelligence()->AddTaskDefault(new CTaskSimplePlayerOnFoot(), false);
    }

    CCarCtrl::CarDensityMultiplier = 0.0f;
    CPopulation::PedDensityMultiplier = 0.0f;
    CWeather::ForceWeatherNow(1);
    CClock::SetGameClock(12, 0, 0);
    TheCamera.m_WideScreenOn = false;
    TheCamera.RestoreWithJumpCut();
    TheCamera.Fade(0.0f, CCamera::FADE_IN);
    CHud::bScriptDontDisplayRadar = false;
    CWorld::Players[0].MakePlayerSafe(false, 10.0f);

    SetupClientCallbacks();
    gInitialized = true;

    const char *wsUrl = std::getenv("GTASA_MP_WS");
    if (wsUrl && wsUrl[0]) {
        std::fprintf(stderr, "[samp_mp] connecting WebSocket relay: %s\n", wsUrl);
        js_mp_connect(wsUrl);
    }
}

void SampWebTick() {
    if (!gInitialized) return;

    // Keep singleplayer ambient traffic/peds disabled while in multiplayer
    CCarCtrl::CarDensityMultiplier = 0.0f;
    CPopulation::PedDensityMultiplier = 0.0f;

    uint32_t nowMs = static_cast<uint32_t>(emscripten_get_now());

    // Drain incoming WebSocket datagrams into RakNet client
    if (!gInbox.empty()) {
        auto batch = std::move(gInbox);
        gInbox.clear();
        for (const auto &pkt : batch) {
            gClient.onRawDatagram(pkt.data(), pkt.size(), nowMs);
        }
    }
    gClient.tick(nowMs);

    CPlayerPed *player = FindPlayerPed();
    if (player && gPendingTp.active) {
        gPendingTp.active = false;
        CVector dst(gPendingTp.x, gPendingTp.y, gPendingTp.z);
        CStreaming::LoadScene(dst);
        player->SetPosition(dst);
        if (gPendingTp.hasAngle) {
            float rad = gPendingTp.angle * DEG_TO_RAD;
            player->SetHeading(rad);
            player->m_fCurrentHeading = rad;
            player->m_fDesiredHeading = rad;
        }
        TheCamera.RestoreWithJumpCut();
        std::fprintf(stderr, "[samp_mp] teleported local player to (%.2f, %.2f, %.2f)\n",
                     gPendingTp.x, gPendingTp.y, gPendingTp.z);
    }

    // Spawn/interpolate remote players
    for (auto &kv : gRemotePeds) {
        auto &slot = kv.second;
        if (slot.pendingSpawn) {
            TrySpawnRemotePed(slot);
        } else if (slot.ped) {
            CVector cur = slot.ped->GetPosition();
            CVector tgt(slot.targetPos[0], slot.targetPos[1], slot.targetPos[2]);
            float dx = tgt.x - cur.x, dy = tgt.y - cur.y, dz = tgt.z - cur.z;
            float distSq = dx * dx + dy * dy + dz * dz;
            if (distSq > 25.0f) {
                slot.ped->SetPosition(tgt);
            } else if (distSq > 0.0004f) {
                slot.ped->SetPosition(cur.x + dx * 0.35f, cur.y + dy * 0.35f, cur.z + dz * 0.35f);
            }
            float rad = slot.targetAngle * DEG_TO_RAD;
            slot.ped->SetHeading(rad);
            slot.ped->m_fCurrentHeading = rad;
            slot.ped->m_fDesiredHeading = rad;
            slot.ped->SetMoveSpeed(CVector(slot.vel[0], slot.vel[1], slot.vel[2]));
        }
    }

    // Spawn streamed-in server vehicles
    for (auto &kv : gRemoteVehs) {
        if (kv.second.pendingSpawn) {
            TrySpawnRemoteVeh(kv.second);
        }
    }

    // Send local player OnFootSync at 25 Hz
    if (player && gClient.state() == samp::ConnState::Spawned && nowMs - gLastSyncSentMs >= 40) {
        gLastSyncSentMs = nowMs;
        samp::OnFootData s;
        CVector pos = player->GetPosition();
        CVector vel = player->GetMoveSpeed();
        s.pos[0] = pos.x; s.pos[1] = pos.y; s.pos[2] = pos.z;
        s.vel[0] = vel.x; s.vel[1] = vel.y; s.vel[2] = vel.z;
        float halfYaw = player->m_fCurrentHeading * 0.5f;
        s.quat[0] = std::cos(halfYaw);
        s.quat[1] = 0.0f;
        s.quat[2] = 0.0f;
        s.quat[3] = std::sin(halfYaw);
        s.health = static_cast<uint8_t>(player->m_nHealth < 0 ? 0 : (player->m_nHealth > 100 ? 100 : player->m_nHealth));
        s.armour = static_cast<uint8_t>(player->m_nArmour < 0 ? 0 : (player->m_nArmour > 100 ? 100 : player->m_nArmour));
        gClient.sendOnFootSync(s);
    }

    // Refresh HUD counters periodically
    if (nowMs - gLastHudUpdateMs >= 1000 && gClient.state() >= samp::ConnState::Connected) {
        gLastHudUpdateMs = nowMs;
        js_mp_status(gClient.state() == samp::ConnState::Spawned ? "Spawned in world" : "Connected",
                     static_cast<int>(gClient.localPlayerId()),
                     static_cast<int>(gClient.players().size()) + 1,
                     static_cast<int>(gClient.vehicles().size()));
    }
}

extern "C" {

EMSCRIPTEN_KEEPALIVE void SampWebOnWsOpen() {
    gWsOpened = true;
    const char *nick = std::getenv("GTASA_MP_NICK");
    const char *sportEnv = std::getenv("GTASA_MP_SPORT");
    const char *passEnv = std::getenv("GTASA_MP_PASS");
    uint16_t sport = (sportEnv && sportEnv[0]) ? static_cast<uint16_t>(std::atoi(sportEnv)) : 7777;
    gClient.connect(nick ? nick : "WebPlayer", sport, passEnv ? passEnv : "");
}

EMSCRIPTEN_KEEPALIVE void SampWebOnWsMessage(const uint8_t *data, int len) {
    if (!data || len <= 0 || len > 4096) return;
    gInbox.emplace_back(data, data + len);
}

EMSCRIPTEN_KEEPALIVE void SampWebOnWsClose() {
    gWsOpened = false;
    gClient.disconnect();
}

EMSCRIPTEN_KEEPALIVE void SampWebSendChat(const char *msg) {
    if (!msg || !msg[0]) return;
    gClient.sendChat(msg);
}

}  // extern "C"
