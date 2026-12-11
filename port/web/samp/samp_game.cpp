// Bridge between SA-MP / open.mp RakNet client (raknet_client.cpp) and sa_modern world entities.
// Supports OnFootSync (207), InCarSync (200), Enter/Exit/PutInVehicle, ShowDialog (61/62), and 3D nametags.
#include "samp_game.h"
#include "raknet_client.h"

#include "Buildings/Building.h"
#include "Clothes/clothes.h"
#include "Collision/ColStore.h"
#include "Core/Camera.h"
#include "Core/Clock.h"
#include "Core/Dummy.h"
#include "Core/Game.h"
#include "Core/Pools.h"
#include "Core/Timer.h"
#include "Core/World.h"
#include "Core/player.h"
#include "Control/carctrl.h"
#include "Control/script.h"
#include "FrontEnd/hud.h"
#include "Maths/Quaternion.h"
#include "ModelInfo/ModelInfo.h"
#include "ModelInfo/VehicleModelInfo.h"
#include "Objects/CutsceneObject.h"
#include "Objects/Object.h"
#include "Peds/CivilianPed.h"
#include "Peds/PedIntelligence.h"
#include "Peds/PlayerPed.h"
#include "Peds/population.h"
#include "Renderer/Sprite.h"
#include "Renderer/Streaming.h"
#include "Renderer/weather.h"
#include "RwStuff/setup.h"
#include "skeleton/skeleton.h"
#include "Task/TaskCarAccessories.h"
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
constexpr float NAMETAG_MAX_DIST = 70.0f;

struct RemotePedEntity {
    CCivilianPed *ped = nullptr;
    uint32_t modelId = 105;
    bool pendingSpawn = true;
    uint16_t inVehicleId = 0;       // desired vehicle ID (0 = on foot)
    uint16_t seatedVehicleId = 0;   // currently warped into this vehicle ID
    float targetPos[3] = {0, 0, 0};
    float targetAngle = 0.0f;
    float vel[3] = {0, 0, 0};
};

struct RemoteVehEntity {
    CVehicle *veh = nullptr;
    samp::RemoteVehicle info;
    bool pendingSpawn = true;
    bool hasRemoteSync = false;
    uint32_t lastSyncMs = 0;
};

struct PendingTeleport {
    bool active = false;
    float x = 0, y = 0, z = 0, angle = 0;
    bool hasAngle = false;
};

struct PendingPutInVeh {
    bool active = false;
    uint16_t vehicleId = 0;
    uint8_t seatId = 0;
};

struct WorldObjEntity {
    CObject *obj = nullptr;
    samp::WorldObject info;
    bool pendingSpawn = true;
};

samp::RakNetClient gClient;
bool gInitialized = false;
bool gWsOpened = false;
uint32_t gLastSyncSentMs = 0;
uint32_t gLastHudUpdateMs = 0;
uint16_t gLocalVehicleId = 0;
std::vector<std::vector<uint8_t>> gInbox;
std::map<uint16_t, RemotePedEntity> gRemotePeds;
std::map<uint16_t, RemoteVehEntity> gRemoteVehs;
std::map<uint16_t, WorldObjEntity> gWorldObjs;
std::vector<samp::RemovedBuilding> gRemovedBuildings;
uint32_t gRemovedEntityTotal = 0;
uint32_t gSpawnedObjectCount = 0;
PendingTeleport gPendingTp;
PendingPutInVeh gPendingPutVeh;

EM_JS(void, js_mp_connect, (const char *wsUrlPtr), {
    if (globalThis.__saMpConnect) globalThis.__saMpConnect(UTF8ToString(wsUrlPtr));
});

EM_JS(void, js_mp_send_raw, (const uint8_t *ptr, int len), {
    if (globalThis.__saMpSendRaw) globalThis.__saMpSendRaw(ptr, len);
});

EM_JS(void, js_mp_chat, (uint32_t rgba, const char *textPtr), {
    if (globalThis.__saMpChat) globalThis.__saMpChat(rgba >>> 0, globalThis.__saDecodeSampStr(textPtr));
});

EM_JS(void, js_mp_status, (const char *statusPtr, int playerId, int playerCount, int vehCount), {
    if (globalThis.__saMpStatus) globalThis.__saMpStatus(UTF8ToString(statusPtr), playerId, playerCount, vehCount);
});

EM_JS(void, js_mp_dialog, (int id, int style, const char *titlePtr, const char *btn1Ptr, const char *btn2Ptr, const char *bodyPtr), {
    if (globalThis.__saMpDialog) {
        const dec = globalThis.__saDecodeSampStr;
        globalThis.__saMpDialog(id, style, dec(titlePtr), dec(btn1Ptr), dec(btn2Ptr), dec(bodyPtr));
    }
});

EM_JS(void, js_mp_nametags, (const char *jsonPtr), {
    if (globalThis.__saMpNametags) globalThis.__saMpNametags(UTF8ToString(jsonPtr));
});

std::string JsonEscape(const std::string &s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { out.push_back('\\'); out.push_back(static_cast<char>(c)); }
        else if (c >= 0x20) out.push_back(static_cast<char>(c));
    }
    return out;
}

uint32_t SafeRemotePedModel(uint32_t skin) {
    if (skin == 0 || skin == 74 || skin > 299) return 105;
    if (!CModelInfo::GetModelInfo(static_cast<int>(skin))) return 105;
    return skin;
}

uint16_t FindServerVehicleId(CVehicle *veh) {
    if (!veh) return 0;
    for (const auto &kv : gRemoteVehs) {
        if (kv.second.veh == veh) return kv.first;
    }
    return 0;
}

void DestroyRemotePed(RemotePedEntity &slot) {
    if (slot.ped) {
        if (slot.ped->m_nPedFlags.bInVehicle && slot.ped->m_pMyVehicle) {
            CTaskSimpleCarSetPedOut out(slot.ped->m_pMyVehicle, 0, false);
            out.ProcessPed(slot.ped);
        }
        CWorld::Remove(slot.ped);
        delete slot.ped;
        slot.ped = nullptr;
        slot.seatedVehicleId = 0;
    }
}

void DestroyRemoteVeh(RemoteVehEntity &slot) {
    if (slot.veh) {
        // Eject any remote ped seated in this vehicle before deleting it
        for (auto &pkv : gRemotePeds) {
            if (pkv.second.ped && pkv.second.ped->m_pMyVehicle == slot.veh) {
                CTaskSimpleCarSetPedOut out(slot.veh, 0, false);
                out.ProcessPed(pkv.second.ped);
                pkv.second.seatedVehicleId = 0;
            }
        }
        CWorld::Remove(slot.veh);
        delete slot.veh;
        slot.veh = nullptr;
    }
}

void DestroyWorldObj(WorldObjEntity &slot) {
    if (slot.obj) {
        CWorld::Remove(slot.obj);
        delete slot.obj;
        slot.obj = nullptr;
        if (gSpawnedObjectCount > 0) --gSpawnedObjectCount;
    }
}

void TrySpawnWorldObj(WorldObjEntity &slot, int &streamBudget) {
    if (slot.obj || !slot.pendingSpawn) return;
    int model = static_cast<int>(slot.info.modelId);
    // Built-in GTA SA models live in [0, 19999]; skip unloaded 0.3.DL custom negative/high IDs safely.
    if (model < 0 || model >= 20000 || !CModelInfo::GetModelInfo(model)) {
        slot.pendingSpawn = false;
        return;
    }
    if (CPools::GetObjectPool().GetNoOfFreeSpaces() < 24) return;
    if (!CStreaming::HasModelLoaded(model)) {
        if (streamBudget > 0) {
            CStreaming::RequestModel(model, STRFLAG_DONTDELETE);
            --streamBudget;
        }
        return;
    }
    CBaseModelInfo *mi = CModelInfo::GetModelInfo(model);
    if (mi) mi->SetAlpha(255);
    CObject *obj = CObject::Create(model, false);
    if (!obj) {
        slot.pendingSpawn = false;
        return;
    }
    obj->ObjectCreatedBy = MISSION_OBJECT;
    obj->SetAreaCode(AREA_EVERYWHERE);
    obj->SetPosition(slot.info.pos[0], slot.info.pos[1], slot.info.pos[2]);
    obj->SetOrientation(slot.info.rot[0] * DEG_TO_RAD,
                        slot.info.rot[1] * DEG_TO_RAD,
                        slot.info.rot[2] * DEG_TO_RAD);
    obj->UpdateRwMatrix();
    obj->UpdateRwFrame();
    CWorld::Add(obj);
    slot.obj = obj;
    slot.pendingSpawn = false;
    ++gSpawnedObjectCount;
    if (gSpawnedObjectCount <= 5 || (gSpawnedObjectCount % 50) == 0) {
        std::fprintf(stderr, "[samp_mp] spawned world objects=%u (tracked=%zu)\n",
                     gSpawnedObjectCount, gWorldObjs.size());
    }
}

uint32_t ApplyRemoveBuilding(const samp::RemovedBuilding &rb) {
    CVector center(rb.pos[0], rb.pos[1], rb.pos[2]);
    float rSq = rb.radius * rb.radius;
    uint32_t removed = 0;

    auto stripEntity = [&](CEntity *e) {
        if (!e || !e->GetIsVisible()) return;
        if (rb.modelId != -1 && e->GetModelIndex() != rb.modelId) return;
        CVector diff = e->GetPosition() - center;
        if (diff.MagnitudeSqr() > rSq) return;
        CWorld::Remove(e);
        e->DeleteRwObject();
        e->SetIsVisible(false);
        e->SetUsesCollision(false);
        ++removed;
    };

    auto &bPool = CPools::GetBuildingPool();
    for (int i = 0; i < bPool.GetSize(); ++i) {
        stripEntity(bPool.GetSlot(i));
    }
    auto &dPool = CPools::GetDummyPool();
    for (int i = 0; i < dPool.GetSize(); ++i) {
        stripEntity(dPool.GetSlot(i));
    }
    return removed;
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

void UpdateRemotePedVehicleSeat(RemotePedEntity &slot) {
    if (!slot.ped) return;
    if (slot.inVehicleId == slot.seatedVehicleId) return;

    // Exit old vehicle first if currently seated
    if (slot.seatedVehicleId != 0) {
        if (slot.ped->m_nPedFlags.bInVehicle && slot.ped->m_pMyVehicle) {
            CTaskSimpleCarSetPedOut out(slot.ped->m_pMyVehicle, 0, false);
            out.ProcessPed(slot.ped);
        }
        slot.seatedVehicleId = 0;
    }

    // Warp into target server vehicle as driver
    if (slot.inVehicleId != 0) {
        auto vit = gRemoteVehs.find(slot.inVehicleId);
        if (vit != gRemoteVehs.end() && vit->second.veh) {
            CVehicle *veh = vit->second.veh;
            if (veh->pDriver != slot.ped) {
                CTaskSimpleCarSetPedInAsDriver task(veh, nullptr);
                task.SetIsWarpingPedIntoCar();
                task.ProcessPed(slot.ped);
            }
            slot.seatedVehicleId = slot.inVehicleId;
        }
    }
}

void UpdateNametags() {
    if (RsGlobal.screenWidth <= 0 || RsGlobal.screenHeight <= 0) return;
    const auto &players = gClient.players();
    CVector camPos = TheCamera.GetPosition();

    std::string json = "[";
    bool first = true;
    for (const auto &kv : gRemotePeds) {
        uint16_t pid = kv.first;
        const auto &slot = kv.second;
        if (!slot.ped) continue;

        CVector headPos = slot.ped->GetPosition();
        bool inCar = (slot.seatedVehicleId != 0);
        if (inCar) {
            auto vit = gRemoteVehs.find(slot.seatedVehicleId);
            if (vit != gRemoteVehs.end() && vit->second.veh) {
                headPos = vit->second.veh->GetPosition();
                headPos.z += 1.45f;
            } else {
                headPos.z += 1.35f;
            }
        } else {
            headPos.z += 1.05f;
        }

        float dx = headPos.x - camPos.x, dy = headPos.y - camPos.y, dz = headPos.z - camPos.z;
        float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist > NAMETAG_MAX_DIST || dist < 0.5f) continue;

        RwV3d in = {headPos.x, headPos.y, headPos.z};
        RwV3d screen = {0, 0, 0};
        float sx = 0, sy = 0;
        if (!CSprite::CalcScreenCoors(in, &screen, &sx, &sy, true, true)) continue;

        float nx = screen.x / static_cast<float>(RsGlobal.screenWidth);
        float ny = screen.y / static_cast<float>(RsGlobal.screenHeight);
        if (nx < -0.1f || nx > 1.1f || ny < -0.1f || ny > 1.1f) continue;

        std::string name = "Player";
        uint32_t color = 0xFFFFFFFF;
        int hp = 100, ar = 0;
        auto pit = players.find(pid);
        if (pit != players.end()) {
            if (!pit->second.name.empty()) name = pit->second.name;
            color = pit->second.color;
            hp = pit->second.health;
            ar = pit->second.armour;
        }

        char item[320];
        std::snprintf(
            item, sizeof(item),
            "%s{\"id\":%u,\"name\":\"%s\",\"color\":%u,\"hp\":%d,\"ar\":%d,\"x\":%.4f,\"y\":%.4f,\"d\":%.1f,\"car\":%d}",
            first ? "" : ",", pid, JsonEscape(name).c_str(), color, hp, ar, nx, ny, dist, inCar ? 1 : 0);
        json += item;
        first = false;
    }
    json += "]";
    js_mp_nametags(json.c_str());
}

void RestoreCameraBehindPlayer() {
    TheCamera.m_vectorMoveDuration = -1.0f;
    TheCamera.m_vectorTrackDuration = -1.0f;
    TheCamera.m_bVectorMoveScript = false;
    TheCamera.m_bVectorTrackScript = false;
    TheCamera.PersistPosition(false);
    TheCamera.PersistLookAt(false);
    TheCamera.RestoreWithJumpCut();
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
        slot.inVehicleId = p.vehicleId;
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
        auto &slot = gRemotePeds[p.id];
        if (!slot.ped && !slot.pendingSpawn) {
            slot.modelId = SafeRemotePedModel(p.skin);
            slot.pendingSpawn = true;
        }
        slot.inVehicleId = 0;
        slot.targetPos[0] = p.pos[0];
        slot.targetPos[1] = p.pos[1];
        slot.targetPos[2] = p.pos[2];
        slot.targetAngle = p.angle;
        slot.vel[0] = p.vel[0];
        slot.vel[1] = p.vel[1];
        slot.vel[2] = p.vel[2];
    };
    cb.onVehicleStreamIn = [](const samp::RemoteVehicle &v) {
        auto it = gRemoteVehs.find(v.id);
        if (it != gRemoteVehs.end() && it->second.veh && it->second.info.modelId == v.modelId) {
            it->second.info = v;
            it->second.veh->SetPosition(v.pos[0], v.pos[1], v.pos[2]);
            it->second.veh->SetOrientation(0.0f, 0.0f, v.angle * DEG_TO_RAD);
            return;
        }
        auto &slot = gRemoteVehs[v.id];
        DestroyRemoteVeh(slot);
        slot.info = v;
        slot.pendingSpawn = true;
        slot.hasRemoteSync = false;
    };
    cb.onVehicleStreamOut = [](uint16_t vid) {
        auto it = gRemoteVehs.find(vid);
        if (it != gRemoteVehs.end()) {
            DestroyRemoteVeh(it->second);
            gRemoteVehs.erase(it);
        }
    };
    cb.onRemoteEnterVehicle = [](uint16_t pid, uint16_t vid, uint8_t) {
        auto it = gRemotePeds.find(pid);
        if (it != gRemotePeds.end()) it->second.inVehicleId = vid;
    };
    cb.onRemoteExitVehicle = [](uint16_t pid, uint16_t) {
        auto it = gRemotePeds.find(pid);
        if (it != gRemotePeds.end()) it->second.inVehicleId = 0;
    };
    cb.onVehicleSync = [](const samp::RemotePlayer &driver, const samp::RemoteVehicle &v) {
        auto &pslot = gRemotePeds[driver.id];
        if (!pslot.ped && !pslot.pendingSpawn) {
            pslot.modelId = SafeRemotePedModel(driver.skin);
            pslot.pendingSpawn = true;
        }
        pslot.inVehicleId = v.id;
        pslot.targetPos[0] = v.pos[0];
        pslot.targetPos[1] = v.pos[1];
        pslot.targetPos[2] = v.pos[2];
        pslot.targetAngle = v.angle;

        auto vit = gRemoteVehs.find(v.id);
        if (vit != gRemoteVehs.end()) {
            vit->second.info.pos[0] = v.pos[0];
            vit->second.info.pos[1] = v.pos[1];
            vit->second.info.pos[2] = v.pos[2];
            std::memcpy(vit->second.info.quat, v.quat, sizeof(v.quat));
            vit->second.info.hasQuat = v.hasQuat;
            vit->second.info.angle = v.angle;
            vit->second.info.vel[0] = v.vel[0];
            vit->second.info.vel[1] = v.vel[1];
            vit->second.info.vel[2] = v.vel[2];
            vit->second.info.health = v.health;
            vit->second.info.driverId = driver.id;
            vit->second.hasRemoteSync = true;
            vit->second.lastSyncMs = static_cast<uint32_t>(emscripten_get_now());
        }
    };
    cb.onPutLocalInVehicle = [](uint16_t vid, uint8_t seat) {
        gPendingPutVeh = {true, vid, seat};
    };
    cb.onShowDialog = [](const samp::DialogInfo &dlg) {
        std::fprintf(stderr, "[samp_mp] show dialog id=%d style=%u title=%s\n",
                     dlg.id, dlg.style, dlg.title.c_str());
        js_mp_dialog(dlg.id, dlg.style, dlg.title.c_str(), dlg.button1.c_str(), dlg.button2.c_str(), dlg.body.c_str());
    };
    cb.onCameraPos = [](float x, float y, float z) {
        CVector pos(x, y, z);
        if ((TheCamera.GetPosition() - pos).MagnitudeSqr() > 22500.0f) {
            CStreaming::LoadScene(pos);
        }
        TheCamera.SetCamPositionForFixedMode(pos, CVector(0.0f, 0.0f, 0.0f));
        TheCamera.PersistPosition(true);
    };
    cb.onCameraLookAt = [](float x, float y, float z) {
        TheCamera.TakeControlNoEntity(CVector(x, y, z), CCamera::TRANS_JUMP_CUT, 1);
        TheCamera.PersistLookAt(true);
    };
    cb.onCameraBehind = []() {
        RestoreCameraBehindPlayer();
    };
    cb.onInterpolateCamera = [](bool isPos, float fx, float fy, float fz,
                                float tx, float ty, float tz, uint32_t timeMs, uint8_t cut) {
        CVector from(fx, fy, fz);
        CVector to(tx, ty, tz);
        float dur = static_cast<float>(timeMs > 0 ? timeMs : 1);
        bool smooth = (cut == 1);
        if (isPos) {
            if ((TheCamera.GetPosition() - from).MagnitudeSqr() > 22500.0f) {
                CStreaming::LoadScene(from);
            }
            TheCamera.SetCamPositionForFixedMode(from, CVector(0.0f, 0.0f, 0.0f));
            TheCamera.VectorMoveLinear(&to, &from, dur, smooth);
            TheCamera.PersistPosition(true);
        } else {
            TheCamera.TakeControlNoEntity(from, smooth ? CCamera::TRANS_INTERPOLATION : CCamera::TRANS_JUMP_CUT, 1);
            TheCamera.VectorTrackLinear(&to, &from, dur, smooth);
            TheCamera.PersistLookAt(true);
        }
    };
    cb.onSetInterior = [](uint8_t interiorId) {
        CGame::currArea = static_cast<int32>(interiorId);
        if (CPlayerPed *p = FindPlayerPed()) {
            p->SetAreaCode(interiorId);
            if (p->m_pMyVehicle) p->m_pMyVehicle->SetAreaCode(interiorId);
            CColStore::RequestCollision(p->GetPosition(), interiorId);
        }
        std::fprintf(stderr, "[samp_mp] set interior=%u\n", interiorId);
    };
    cb.onObjectCreate = [](const samp::WorldObject &obj) {
        auto &slot = gWorldObjs[obj.id];
        DestroyWorldObj(slot);
        slot.info = obj;
        slot.pendingSpawn = true;
    };
    cb.onObjectSetPos = [](uint16_t id, float x, float y, float z) {
        auto it = gWorldObjs.find(id);
        if (it == gWorldObjs.end()) return;
        it->second.info.pos[0] = x;
        it->second.info.pos[1] = y;
        it->second.info.pos[2] = z;
        if (it->second.obj) {
            it->second.obj->SetPosition(x, y, z);
            it->second.obj->UpdateRwMatrix();
            it->second.obj->UpdateRwFrame();
        }
    };
    cb.onObjectSetRot = [](uint16_t id, float rx, float ry, float rz) {
        auto it = gWorldObjs.find(id);
        if (it == gWorldObjs.end()) return;
        it->second.info.rot[0] = rx;
        it->second.info.rot[1] = ry;
        it->second.info.rot[2] = rz;
        if (it->second.obj) {
            it->second.obj->SetOrientation(rx * DEG_TO_RAD, ry * DEG_TO_RAD, rz * DEG_TO_RAD);
            it->second.obj->UpdateRwMatrix();
            it->second.obj->UpdateRwFrame();
        }
    };
    cb.onObjectDestroy = [](uint16_t id) {
        auto it = gWorldObjs.find(id);
        if (it != gWorldObjs.end()) {
            DestroyWorldObj(it->second);
            gWorldObjs.erase(it);
        }
    };
    cb.onRemoveBuilding = [](const samp::RemovedBuilding &rb) {
        gRemovedBuildings.push_back(rb);
        uint32_t n = ApplyRemoveBuilding(rb);
        gRemovedEntityTotal += n;
        if (gRemovedBuildings.size() <= 5 || (gRemovedBuildings.size() % 50) == 0) {
            std::fprintf(stderr, "[samp_mp] RemoveBuilding rules=%zu removed_entities=%u\n",
                         gRemovedBuildings.size(), gRemovedEntityTotal);
        }
    };
    cb.onUnhandledRpc = [](uint8_t rpcId) {
        static uint32_t seen[256] = {};
        if (++seen[rpcId] == 1) {
            std::fprintf(stderr, "[samp_mp] unhandled RPC %u (first occurrence)\n", rpcId);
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

    CCarCtrl::CarDensityMultiplier = 0.0f;
    CPopulation::PedDensityMultiplier = 0.0f;

    uint32_t nowMs = static_cast<uint32_t>(emscripten_get_now());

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
        RestoreCameraBehindPlayer();
        std::fprintf(stderr, "[samp_mp] teleported local player to (%.2f, %.2f, %.2f)\n",
                     gPendingTp.x, gPendingTp.y, gPendingTp.z);
    }

    // Apply server PutPlayerInVehicle once the target vehicle is streamed & spawned
    if (player && gPendingPutVeh.active) {
        auto vit = gRemoteVehs.find(gPendingPutVeh.vehicleId);
        if (vit != gRemoteVehs.end() && vit->second.veh) {
            gPendingPutVeh.active = false;
            CVehicle *veh = vit->second.veh;
            if (player->m_nPedFlags.bInVehicle && player->m_pMyVehicle) {
                CTaskSimpleCarSetPedOut out(player->m_pMyVehicle, 0, false);
                out.ProcessPed(player);
            }
            CTaskSimpleCarSetPedInAsDriver task(veh, nullptr);
            task.SetIsWarpingPedIntoCar();
            task.ProcessPed(player);
            gLocalVehicleId = gPendingPutVeh.vehicleId;
            gClient.sendEnterVehicle(gLocalVehicleId, 0);
            std::fprintf(stderr, "[samp_mp] warped local player into vehicle id=%u\n", gLocalVehicleId);
        }
    }

    // Stream & spawn server objects (budgeted per frame so bulk streamer bursts stay smooth)
    int objStreamBudget = 32;
    for (auto &kv : gWorldObjs) {
        if (kv.second.pendingSpawn) {
            TrySpawnWorldObj(kv.second, objStreamBudget);
        }
    }

    // Spawn & interpolate streamed server vehicles
    for (auto &kv : gRemoteVehs) {
        auto &slot = kv.second;
        if (slot.pendingSpawn) {
            TrySpawnRemoteVeh(slot);
        } else if (slot.veh && slot.hasRemoteSync && kv.first != gLocalVehicleId) {
            // Only apply remote driver sync if local player isn't driving this vehicle
            if (nowMs - slot.lastSyncMs < 2000) {
                CVector cur = slot.veh->GetPosition();
                CVector tgt(slot.info.pos[0], slot.info.pos[1], slot.info.pos[2]);
                float dx = tgt.x - cur.x, dy = tgt.y - cur.y, dz = tgt.z - cur.z;
                float distSq = dx * dx + dy * dy + dz * dz;
                CVector nextPos = distSq > 25.0f ? tgt : CVector(cur.x + dx * 0.45f, cur.y + dy * 0.45f, cur.z + dz * 0.45f);
                if (slot.info.hasQuat) {
                    CQuaternion q(slot.info.quat[1], slot.info.quat[2], slot.info.quat[3], slot.info.quat[0]);
                    slot.veh->GetMatrix().SetRotate(q);
                    slot.veh->GetMatrix().SetTranslateOnly(nextPos);
                    slot.veh->UpdateRwMatrix();
                    slot.veh->UpdateRwFrame();
                } else {
                    slot.veh->SetPosition(nextPos);
                    slot.veh->SetOrientation(0.0f, 0.0f, slot.info.angle * DEG_TO_RAD);
                }
                slot.veh->SetMoveSpeed(CVector(slot.info.vel[0], slot.info.vel[1], slot.info.vel[2]));
                slot.veh->m_nHealth = slot.info.health;
            }
        }
    }

    // Spawn, seat, and interpolate remote players
    for (auto &kv : gRemotePeds) {
        auto &slot = kv.second;
        if (slot.pendingSpawn) {
            TrySpawnRemotePed(slot);
        } else if (slot.ped) {
            UpdateRemotePedVehicleSeat(slot);
            if (slot.seatedVehicleId == 0) {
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
    }

    // Detect local player entering/exiting a server vehicle & send OnFoot (207) or InCar (200) sync at 25 Hz
    if (player && gClient.state() == samp::ConnState::Spawned) {
        uint16_t curVehId = 0;
        if (player->m_nPedFlags.bInVehicle && player->m_pMyVehicle) {
            curVehId = FindServerVehicleId(player->m_pMyVehicle);
        }
        if (curVehId != gLocalVehicleId) {
            if (gLocalVehicleId != 0) gClient.sendExitVehicle(gLocalVehicleId);
            if (curVehId != 0) gClient.sendEnterVehicle(curVehId, 0);
            gLocalVehicleId = curVehId;
        }

        if (nowMs - gLastSyncSentMs >= 40) {
            gLastSyncSentMs = nowMs;
            uint8_t hp = static_cast<uint8_t>(player->m_nHealth < 0 ? 0 : (player->m_nHealth > 100 ? 100 : player->m_nHealth));
            uint8_t ar = static_cast<uint8_t>(player->m_nArmour < 0 ? 0 : (player->m_nArmour > 100 ? 100 : player->m_nArmour));

            if (gLocalVehicleId != 0 && player->m_nPedFlags.bInVehicle && player->m_pMyVehicle) {
                CVehicle *veh = player->m_pMyVehicle;
                samp::InCarData ic;
                ic.vehicleId = gLocalVehicleId;
                CVector pos = veh->GetPosition();
                CVector vel = veh->GetMoveSpeed();
                ic.pos[0] = pos.x; ic.pos[1] = pos.y; ic.pos[2] = pos.z;
                ic.vel[0] = vel.x; ic.vel[1] = vel.y; ic.vel[2] = vel.z;
                RwMatrix rwMat;
                veh->GetMatrix().UpdateRwMatrix(&rwMat);
                CQuaternion q;
                q.Set(rwMat);
                ic.quat[0] = q.w; ic.quat[1] = q.x; ic.quat[2] = q.y; ic.quat[3] = q.z;
                ic.vehicleHealth = veh->m_nHealth;
                ic.playerHealth = hp;
                ic.playerArmour = ar;
                gClient.sendInCarSync(ic);
            } else {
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
                s.health = hp;
                s.armour = ar;
                gClient.sendOnFootSync(s);
            }
        }
    }

    // Project 3D nametags onto screen every frame
    UpdateNametags();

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
    const char *dlEnv = std::getenv("GTASA_MP_DL");
    uint16_t sport = (sportEnv && sportEnv[0]) ? static_cast<uint16_t>(std::atoi(sportEnv)) : 7777;
    bool useDL = (dlEnv && std::strcmp(dlEnv, "1") == 0);
    gClient.connect(nick ? nick : "WebPlayer", sport, passEnv ? passEnv : "", useDL);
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

EMSCRIPTEN_KEEPALIVE void SampWebDialogResponse(int dialogId, int response, int listItem, const char *inputText) {
    gClient.sendDialogResponse(static_cast<int16_t>(dialogId), static_cast<uint8_t>(response),
                               static_cast<int16_t>(listItem), inputText ? inputText : "");
}

}  // extern "C"
