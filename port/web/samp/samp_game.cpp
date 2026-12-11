// Bridge between SA-MP / open.mp RakNet client (raknet_client.cpp) and sa_modern world entities.
// Implements Mốc 1 (RP/GTAVLC: Checkpoints, Freeze, Health/Armour, VehicleParams, GameText, Animations,
// MoveObject/SetObjectMaterial, Actors, PassengerSync, AttachedObjects, ClientCheck) and Mốc 2
// (PvP/Aux: Weapons, AimSync, BulletSync, GiveTakeDamage, AudioStream, VehicleDamage, GangZones, MapIcons, TextDraws).
#include "samp_game.h"
#include "raknet_client.h"

#include "Animation/AnimBlendAssociation.h"
#include "Animation/AnimManager.h"
#include "Animation/RpAnimBlend.h"
#include "Buildings/Building.h"
#include "Clothes/clothes.h"
#include "Collision/ColModel.h"
#include "Collision/ColStore.h"
#include "Collision/CollisionPlugin.h"
#include "Core/Camera.h"
#include "Core/Clock.h"
#include "Core/Dummy.h"
#include "Core/FileLoader.h"
#include "Core/Game.h"
#include "Core/Pad.h"
#include "Core/Pools.h"
#include "Core/Timer.h"
#include "Core/World.h"
#include "Core/player.h"
#include "Control/carctrl.h"
#include "Control/pickups.h"
#include "Control/script.h"
#include "FrontEnd/Radar.h"
#include "FrontEnd/hud.h"
#include "Maths/Quaternion.h"
#include "ModelInfo/AtomicModelInfo.h"
#include "ModelInfo/ModelInfo.h"
#include "ModelInfo/PedModelInfo.h"
#include "ModelInfo/VehicleModelInfo.h"
#include "Objects/CutsceneObject.h"
#include "Objects/Object.h"
#include "Peds/CivilianPed.h"
#include "Peds/PedIntelligence.h"
#include "Peds/PlayerPed.h"
#include "Peds/population.h"
#include "Renderer/Sprite.h"
#include "Renderer/Streaming.h"
#include "Renderer/specialfx.h"
#include "Renderer/weather.h"
#include "RwStuff/TxdStore.h"
#include "RwStuff/setup.h"
#include "skeleton/skeleton.h"
#include "Task/TaskCarAccessories.h"
#include "Task/TaskCarUtils.h"
#include "Task/TaskPlayer.h"
#include "Vehicles/Automobile.h"
#include "Vehicles/Bike.h"
#include "Vehicles/Bmx.h"
#include "Vehicles/Boat.h"
#include "Vehicles/DamageMgr.h"
#include "Vehicles/Heli.h"
#include "Vehicles/MonsterTruck.h"
#include "Vehicles/Planes.h"
#include "Vehicles/QuadBike.h"
#include "Vehicles/Trailer.h"
#include "Weapons/Weapon.h"
#include "Weapons/WeaponInfo.h"

#include <emscripten.h>

#include <algorithm>
#include <cctype>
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
constexpr uint32_t CP_MARKER_ID = 0x5A100001u;
constexpr uint32_t RCP_MARKER_ID = 0x5A100002u;

struct RemotePedEntity {
    CCivilianPed *ped = nullptr;
    uint32_t modelId = 105;
    bool pendingSpawn = true;
    uint16_t inVehicleId = 0;       // desired vehicle ID (0 = on foot)
    uint8_t inSeatId = 0;           // desired seat (0 = driver, >=1 = passenger)
    uint16_t seatedVehicleId = 0;   // currently warped into this vehicle ID
    uint8_t seatedSeatId = 0;
    float targetPos[3] = {0, 0, 0};
    float targetAngle = 0.0f;
    float vel[3] = {0, 0, 0};
    uint16_t keys = 0;
    uint8_t weaponId = 0;
    bool hasPendingAnim = false;
    samp::AnimRequest pendingAnim;
    uint32_t customAnimUntilMs = 0;
    AnimationId lastLocomotionAnim = ANIM_STD_IDLE;
};

struct RemoteVehEntity {
    CVehicle *veh = nullptr;
    samp::RemoteVehicle info;
    bool pendingSpawn = true;
    bool hasRemoteSync = false;
    uint32_t lastSyncMs = 0;
    bool hasParams = false;
    samp::VehicleParams params;
    bool hasDamage = false;
    samp::VehicleDamage damage;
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
    // MoveObject state
    bool moving = false;
    float moveStartPos[3] = {0, 0, 0};
    float moveTargetPos[3] = {0, 0, 0};
    float moveStartRot[3] = {0, 0, 0};
    float moveTargetRot[3] = {0, 0, 0};
    bool moveHasRot = false;
    float moveSpeed = 0.0f;
    uint32_t moveStartMs = 0;
    // AttachObjectToPlayer (RPC 75)
    uint16_t attachPlayerId = 0xFFFF;
    float attachPlayerOffset[3] = {0, 0, 0};
    float attachPlayerRot[3] = {0, 0, 0};
    // Pending SetObjectMaterial (RPC 84)
    std::vector<samp::ObjectMaterial> materials;
    bool materialsDirty = false;
};

struct WorldPickupEntity {
    samp::WorldPickup info;
    int32_t handle = -1;
    bool pendingSpawn = true;
    uint32_t lastTouchMs = 0;
};

struct WorldActorEntity {
    samp::WorldActor info;
    CCivilianPed *ped = nullptr;
    bool pendingSpawn = true;
    bool hasPendingAnim = false;
    samp::AnimRequest pendingAnim;
};

struct AttachedObjEntity {
    samp::AttachedObjectInfo info;
    CObject *obj = nullptr;
    bool pendingSpawn = true;
};

struct PendingWeaponGive {
    uint32_t weaponId = 0;
    uint32_t ammo = 0;
};

struct CheckpointState {
    bool active = false;
    float pos[3] = {0, 0, 0};
    float size = 3.0f;
    int32_t blipHandle = -1;
};

struct RaceCheckpointState {
    bool active = false;
    uint8_t type = 0;
    float pos[3] = {0, 0, 0};
    float nextPos[3] = {0, 0, 0};
    float size = 3.0f;
    int32_t blipHandle = -1;
};

struct CustomModelEntry {
    samp::CustomModelDef def;
    int32_t internalSlot = -1;
    bool ready = false;
    bool failed = false;
};

samp::RakNetClient gClient;
bool gInitialized = false;
bool gWsOpened = false;
uint32_t gLastSyncSentMs = 0;
uint32_t gLastAimSentMs = 0;
uint32_t gLastHudUpdateMs = 0;
uint16_t gLocalVehicleId = 0;
uint8_t gLocalSeatId = 0;
int32_t gDesiredLocalSkin = 0;
int32_t gAppliedLocalSkin = 0;
bool gControlsFrozen = false;
uint8_t gLocalSpecialAction = 0;
bool gHasPendingHealth = false;
float gPendingHealth = 100.0f;
bool gHasPendingArmour = false;
float gPendingArmour = 0.0f;
bool gHasPendingLocalAnim = false;
samp::AnimRequest gPendingLocalAnim;
bool gPrevWeaponFiring = false;
int32_t gPrevWeaponAmmo = -1;
bool gAudioActive = false;

std::vector<std::vector<uint8_t>> gInbox;
std::map<uint16_t, RemotePedEntity> gRemotePeds;
std::map<uint16_t, RemoteVehEntity> gRemoteVehs;
std::map<uint16_t, WorldObjEntity> gWorldObjs;
std::map<uint16_t, samp::TextLabel3D> gTextLabels;
std::map<int32_t, WorldPickupEntity> gWorldPickups;
std::map<uint16_t, WorldActorEntity> gWorldActors;
std::map<uint64_t, AttachedObjEntity> gAttachedObjs;
std::map<int16_t, samp::GangZoneInfo> gGangZones;
std::map<uint8_t, int32_t> gMapIconBlips;
std::map<uint16_t, samp::TextDrawInfo> gTextDraws;
std::vector<PendingWeaponGive> gPendingWeapons;
std::map<int32_t, CustomModelEntry> gCustomModels;
std::map<uint32_t, std::vector<uint8_t>> gArtworkDff;
std::map<uint32_t, std::vector<uint8_t>> gArtworkTxd;
std::map<uint32_t, int32_t> gLoadedCustomTxdSlots;
std::map<uint32_t, std::string> gLoadedCustomTxdNames;
std::vector<samp::RemovedBuilding> gRemovedBuildings;

CheckpointState gCheckpoint;
RaceCheckpointState gRaceCheckpoint;
PendingTeleport gPendingTp;
PendingPutInVeh gPendingPutVeh;

// Telemetry counters for SampWebGetDebugState
uint32_t gRemovedEntityTotal = 0;
uint32_t gSpawnedObjectCount = 0;
uint32_t gSpawnedPickupCount = 0;
uint32_t gSpawnedActorCount = 0;
uint32_t gSpawnedAttachedCount = 0;
uint32_t gLoadedCustomModelCount = 0;
uint32_t gClientCheckCount = 0;
uint32_t gAnimAppliedCount = 0;
uint32_t gMaterialAppliedCount = 0;
uint32_t gMoveObjectCount = 0;
uint32_t gPassengerRxCount = 0;
uint32_t gPassengerTxCount = 0;
uint32_t gAimRxCount = 0;
uint32_t gBulletRxCount = 0;
uint32_t gBulletTxCount = 0;
uint32_t gGameTextCount = 0;
std::string gLastGameText;
std::string gDebugJsonBuf;

// --- JS interop bindings ---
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
EM_JS(void, js_mp_label_set, (int id, uint32_t rgba, const char *textPtr), {
    if (globalThis.__saMpLabelSet) globalThis.__saMpLabelSet(id, rgba >>> 0, globalThis.__saDecodeSampStr(textPtr));
});
EM_JS(void, js_mp_label_remove, (int id), {
    if (globalThis.__saMpLabelRemove) globalThis.__saMpLabelRemove(id);
});
EM_JS(void, js_mp_labels_frame, (const char *jsonPtr), {
    if (globalThis.__saMpLabelsFrame) globalThis.__saMpLabelsFrame(UTF8ToString(jsonPtr));
});
EM_JS(void, js_mp_fetch_artwork, (int fileType, uint32_t checksum, const char *urlPtr), {
    if (globalThis.__saMpFetchArtwork) globalThis.__saMpFetchArtwork(fileType, checksum >>> 0, UTF8ToString(urlPtr));
});
EM_JS(void, js_mp_gametext, (uint32_t style, uint32_t timeMs, const char *textPtr), {
    if (globalThis.__saMpGameText) globalThis.__saMpGameText(style >>> 0, timeMs >>> 0, globalThis.__saDecodeSampStr(textPtr));
});
EM_JS(void, js_mp_checkpoint, (int active, int isRace, float x, float y, float z, float size, float dist), {
    if (globalThis.__saMpCheckpoint) globalThis.__saMpCheckpoint(!!active, !!isRace, x, y, z, size, dist);
});
EM_JS(void, js_mp_audio_play, (const char *urlPtr, float x, float y, float z, float dist, int usePos), {
    if (globalThis.__saMpAudioPlay) globalThis.__saMpAudioPlay(UTF8ToString(urlPtr), x, y, z, dist, !!usePos);
});
EM_JS(void, js_mp_audio_stop, (), {
    if (globalThis.__saMpAudioStop) globalThis.__saMpAudioStop();
});
EM_JS(void, js_mp_bullet_tracer, (float x1, float y1, float x2, float y2, int hitType, int weaponId), {
    if (globalThis.__saMpBulletTracer) globalThis.__saMpBulletTracer(x1, y1, x2, y2, hitType, weaponId);
});
EM_JS(void, js_mp_gangzone, (int action, int id, float minX, float minY, float maxX, float maxY, uint32_t abgr), {
    if (globalThis.__saMpGangZone) globalThis.__saMpGangZone(action, id, minX, minY, maxX, maxY, abgr >>> 0);
});
EM_JS(void, js_mp_textdraw_show, (int id, float x, float y, float lx, float ly, uint32_t colAbgr, uint32_t boxAbgr, int flags, int style, const char *textPtr), {
    if (globalThis.__saMpTextDrawShow) {
        globalThis.__saMpTextDrawShow(id, x, y, lx, ly, colAbgr >>> 0, boxAbgr >>> 0, flags, style, globalThis.__saDecodeSampStr(textPtr));
    }
});
EM_JS(void, js_mp_textdraw_hide, (int id), {
    if (globalThis.__saMpTextDrawHide) globalThis.__saMpTextDrawHide(id);
});
EM_JS(void, js_mp_textdraw_text, (int id, const char *textPtr), {
    if (globalThis.__saMpTextDrawText) globalThis.__saMpTextDrawText(id, globalThis.__saDecodeSampStr(textPtr));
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

std::string ToLowerAscii(const std::string &s) {
    std::string out = s;
    for (char &c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

uint32_t SampBoneToGtaBone(uint32_t sampBone) {
    switch (sampBone) {
    case 1:  return 3;   // Spine
    case 2:  return 5;   // Head
    case 3:  return 32;  // Left upper arm
    case 4:  return 22;  // Right upper arm
    case 5:  return 34;  // Left hand
    case 6:  return 24;  // Right hand
    case 7:  return 41;  // Left thigh
    case 8:  return 51;  // Right thigh
    case 9:  return 43;  // Left foot
    case 10: return 53;  // Right foot
    case 11: return 52;  // Right calf
    case 12: return 42;  // Left calf
    case 13: return 33;  // Left forearm
    case 14: return 23;  // Right forearm
    case 15: return 31;  // Left clavicle
    case 16: return 21;  // Right clavicle
    case 17: return 4;   // Neck
    case 18: return 8;   // Jaw
    default: return 3;   // Spine fallback
    }
}

uint64_t AttachedKey(uint16_t playerId, uint32_t index) {
    return (static_cast<uint64_t>(playerId) << 8) | static_cast<uint64_t>(index & 0xFF);
}

// --- 0.3.DL Custom Models ---
int32_t ResolveModelSlot(int32_t sampModelId) {
    auto it = gCustomModels.find(sampModelId);
    if (it != gCustomModels.end()) {
        if (it->second.ready && it->second.internalSlot >= 0) return it->second.internalSlot;
        return it->second.failed ? -1 : -2;
    }
    if (sampModelId >= 0 && sampModelId < NUM_MODEL_INFOS && CModelInfo::GetModelInfo(sampModelId)) {
        return sampModelId;
    }
    return -1;
}

int32_t AllocateFreeModelInfoSlot() {
    static int32_t cursor = NUM_MODEL_INFOS - 1;
    for (int tries = 0; tries < 2000 && cursor >= 18000; ++tries, --cursor) {
        if (CModelInfo::GetModelInfo(cursor) == nullptr) {
            return cursor--;
        }
    }
    for (int32_t i = NUM_MODEL_INFOS - 1; i >= 1000; --i) {
        if (CModelInfo::GetModelInfo(i) == nullptr) return i;
    }
    return -1;
}

bool EnsureCustomTxdLoaded(uint32_t txdCrc, int32_t &outSlot, std::string &outName) {
    auto it = gLoadedCustomTxdSlots.find(txdCrc);
    if (it != gLoadedCustomTxdSlots.end()) {
        outSlot = it->second;
        outName = gLoadedCustomTxdNames[txdCrc];
        return true;
    }
    auto dit = gArtworkTxd.find(txdCrc);
    if (dit == gArtworkTxd.end() || dit->second.empty()) return false;

    char nameBuf[24];
    std::snprintf(nameBuf, sizeof(nameBuf), "dl%08x", txdCrc);
    int32_t txdSlot = CTxdStore::FindTxdSlot(nameBuf);
    if (txdSlot == -1) txdSlot = CTxdStore::AddTxdSlot(nameBuf);
    if (txdSlot < 0) return false;

    RwMemory mem;
    mem.start = dit->second.data();
    mem.length = static_cast<RwUInt32>(dit->second.size());
    RwStream *stream = RwStreamOpen(rwSTREAMMEMORY, rwSTREAMREAD, &mem);
    if (!stream) return false;
    bool ok = CTxdStore::LoadTxd(txdSlot, stream);
    RwStreamClose(stream, &mem);
    if (!ok) return false;

    CTxdStore::AddRef(txdSlot);
    gLoadedCustomTxdSlots[txdCrc] = txdSlot;
    gLoadedCustomTxdNames[txdCrc] = nameBuf;
    outSlot = txdSlot;
    outName = nameBuf;
    return true;
}

void TryFinalizeCustomModels() {
    int finalizedThisCall = 0;
    for (auto &kv : gCustomModels) {
        auto &entry = kv.second;
        if (entry.ready || entry.failed) continue;
        auto dffIt = gArtworkDff.find(entry.def.dffChecksum);
        auto txdIt = gArtworkTxd.find(entry.def.txdChecksum);
        if (dffIt == gArtworkDff.end() || txdIt == gArtworkTxd.end()) continue;

        int32_t txdSlot = -1;
        std::string txdName;
        if (!EnsureCustomTxdLoaded(entry.def.txdChecksum, txdSlot, txdName)) {
            entry.failed = true;
            continue;
        }

        int32_t slot = AllocateFreeModelInfoSlot();
        if (slot < 0) {
            entry.failed = true;
            continue;
        }

        char modelName[24];
        std::snprintf(modelName, sizeof(modelName), "dlm%d", entry.def.newId);

        RwMemory mem;
        mem.start = dffIt->second.data();
        mem.length = static_cast<RwUInt32>(dffIt->second.size());
        RwStream *stream = RwStreamOpen(rwSTREAMMEMORY, rwSTREAMREAD, &mem);
        if (!stream) {
            entry.failed = true;
            continue;
        }

        bool loaded = false;
        CTxdStore::SetCurrentTxd(txdSlot);
        if (entry.def.type == 1) {
            CPedModelInfo *mi = new CPedModelInfo();
            if (mi) {
                mi->Init();
                CModelInfo::SetModelInfo(slot, mi);
                mi->SetModelName(modelName);
                mi->SetTexDictionary(txdName.c_str());
                if (entry.def.baseId >= 0 && entry.def.baseId < NUM_MODEL_INFOS &&
                    CModelInfo::GetModelInfo(entry.def.baseId) &&
                    CModelInfo::GetModelInfo(entry.def.baseId)->GetModelType() == MI_TYPE_PED) {
                    auto *basePed = static_cast<CPedModelInfo *>(CModelInfo::GetModelInfo(entry.def.baseId));
                    mi->SetMotionAnimGroup(basePed->GetMotionAnimGroup());
                    mi->SetDefaultPedType(basePed->GetDefaultPedType());
                    mi->SetDefaultPedStats(basePed->GetDefaultPedStats());
                } else {
                    mi->SetMotionAnimGroup(static_cast<AssocGroupId>(0));
                    mi->SetDefaultPedType(PEDTYPE_CIVMALE);
                    mi->SetDefaultPedStats(PEDSTAT_SENSIBLE_GUY);
                }
                loaded = CFileLoader::LoadClumpFile(stream, slot);
            }
        } else {
            CAtomicModelInfo *mi = new CAtomicModelInfo();
            if (mi) {
                mi->Init();
                CModelInfo::SetModelInfo(slot, mi);
                mi->SetModelName(modelName);
                mi->SetTexDictionary(txdName.c_str());
                mi->SetLodDistance(300.0f);
                mi->SetAlpha(255);
                CCollisionPlugin::SetModelInfo(reinterpret_cast<CClumpModelInfo *>(mi));
                loaded = CFileLoader::LoadAtomicFile(stream, slot);
                CCollisionPlugin::SetModelInfo(nullptr);
                if (loaded && !mi->HasColModel()) {
                    auto *col = new CColModel();
                    col->SetBoundBoxMin(CVector(-1.0f, -1.0f, -1.0f));
                    col->SetBoundBoxMax(CVector(1.0f, 1.0f, 1.0f));
                    col->SetBoundOffset(CVector(0.0f, 0.0f, 0.0f));
                    col->SetBoundRadius(1.75f);
                    mi->SetColModel(col, true);
                }
            }
        }
        RwStreamClose(stream, &mem);

        if (loaded) {
            CStreaming::ms_aInfoForModel[slot].SetStatus(STRINFO_LOADED);
            CStreaming::ms_aInfoForModel[slot].SetFlag(STRFLAG_DONTDELETE);
            entry.internalSlot = slot;
            entry.ready = true;
            ++gLoadedCustomModelCount;
            std::fprintf(stderr, "[samp_mp] loaded 0.3.DL model newId=%d -> slot=%d (type=%u, total=%u)\n",
                         entry.def.newId, slot, entry.def.type, gLoadedCustomModelCount);
        } else {
            CModelInfo::SetModelInfo(slot, nullptr);
            entry.failed = true;
            std::fprintf(stderr, "[samp_mp] failed to load 0.3.DL model newId=%d (type=%u)\n",
                         entry.def.newId, entry.def.type);
        }
        if (++finalizedThisCall >= 4) break;
    }
}

uint32_t SafeRemotePedModel(uint32_t skin) {
    int32_t slot = ResolveModelSlot(static_cast<int32_t>(skin));
    if (slot > 0 && slot != 74) return static_cast<uint32_t>(slot);
    return 105;
}

void ApplyDesiredLocalSkin(CPlayerPed *player) {
    if (!player || gDesiredLocalSkin == gAppliedLocalSkin) return;
    int32_t slot = ResolveModelSlot(gDesiredLocalSkin);
    if (slot == -2) return;
    if (slot < 0 || slot == 74) {
        gAppliedLocalSkin = gDesiredLocalSkin;
        return;
    }
    if (slot == 0) {
        if (player->GetModelIndex() != 0) {
            int32 animGrp = player->m_motionAnimGroup;
            player->DeleteRwObject();
            player->m_nModelIndex = -1;
            player->SetModelIndex(0);
            player->m_motionAnimGroup = static_cast<AssocGroupId>(animGrp);
        }
        CClothes::RebuildPlayer(player, false);
        gAppliedLocalSkin = gDesiredLocalSkin;
        return;
    }
    if (!CStreaming::HasModelLoaded(slot)) {
        CStreaming::RequestModel(slot, STRFLAG_DONTDELETE);
        return;
    }
    int32 animGrp = player->m_motionAnimGroup;
    player->DeleteRwObject();
    player->m_nModelIndex = -1;
    player->SetModelIndex(static_cast<uint32>(slot));
    player->m_motionAnimGroup = static_cast<AssocGroupId>(animGrp);
    gAppliedLocalSkin = gDesiredLocalSkin;
    std::fprintf(stderr, "[samp_mp] applied local player skin=%d (slot=%d)\n", gDesiredLocalSkin, slot);
}

uint16_t FindServerVehicleId(CVehicle *veh) {
    if (!veh) return 0;
    for (const auto &kv : gRemoteVehs) {
        if (kv.second.veh == veh) return kv.first;
    }
    return 0;
}

CPed *FindPedByPlayerId(uint16_t pid) {
    if (pid == gClient.localPlayerId()) return FindPlayerPed();
    auto it = gRemotePeds.find(pid);
    if (it != gRemotePeds.end()) return it->second.ped;
    return nullptr;
}

// --- Animations (ApplyAnimation 86 / ClearAnimations 87 / Actor 173/174 / OnFoot locomotion) ---
bool ApplyPedAnimation(CPed *ped, const samp::AnimRequest &req) {
    if (!ped || !ped->GetRwObject() || req.lib.empty() || req.name.empty()) return true;
    std::string libLower = ToLowerAscii(req.lib);
    int32 blockIdx = CAnimManager::GetAnimationBlockIndex(libLower.c_str());
    if (blockIdx < 0) blockIdx = CAnimManager::GetAnimationBlockIndex(req.lib.c_str());
    if (blockIdx < 0) return true;  // unknown IFP library, drop

    CAnimBlock *block = CAnimManager::GetAnimationBlock(blockIdx);
    if (!block) return true;
    if (!block->m_loaded) {
        CStreaming::RequestAnimations(blockIdx, STRFLAG_DONTDELETE);
        return false;  // retry next frame once streamed
    }

    CAnimBlendHierarchy *hier = CAnimManager::GetAnimation(req.name.c_str(), block);
    if (!hier) {
        std::string nameLower = ToLowerAscii(req.name);
        hier = CAnimManager::GetAnimation(nameLower.c_str(), block);
    }
    if (!hier) return true;

    int32 flags = ABA_FLAG_ISPLAYING;
    if (req.loop) flags |= ABA_FLAG_ISLOOPED;
    if (!req.freeze) flags |= ABA_FLAG_ISFINISHAUTOREMOVE;
    if (!req.lockX && !req.lockY) flags |= ABA_FLAG_IGNORE_ROOT_TRANSLATION;

    float delta = (req.delta > 0.1f && req.delta < 50.0f) ? req.delta : 4.1f;
    CAnimManager::BlendAnimation(reinterpret_cast<RpClump *>(ped->GetRwObject()), hier, flags, delta);
    ++gAnimAppliedCount;
    std::fprintf(stderr, "[samp_mp] applied anim %s:%s (loop=%d freeze=%d total=%u)\n",
                 req.lib.c_str(), req.name.c_str(), req.loop ? 1 : 0, req.freeze ? 1 : 0, gAnimAppliedCount);
    return true;
}

void ClearPedAnimation(CPed *ped) {
    if (!ped || !ped->GetRwObject()) return;
    RpClump *clump = reinterpret_cast<RpClump *>(ped->GetRwObject());
    RpAnimBlendClumpRemoveAllAssociations(clump);
    CAnimManager::BlendAnimation(clump, ped->m_motionAnimGroup, ANIM_STD_IDLE, 4.0f);
}

// --- Vehicle Params & Damage ---
void ApplyVehicleParams(CVehicle *veh, const samp::VehicleParams &p) {
    if (!veh) return;
    if (p.engine <= 1) veh->m_nVehicleFlags.bEngineOn = (p.engine == 1);
    if (p.lights <= 1) veh->m_nVehicleFlags.bLightsOn = (p.lights == 1);
    if (p.siren <= 1) veh->m_nVehicleFlags.bSirenOrAlarm = (p.siren == 1);
    if (p.doors <= 1) veh->SetCarDoorLocks(p.doors == 1 ? CARLOCK_LOCKED : CARLOCK_UNLOCKED);
    if (veh->GetBaseVehicleType() == VEHICLE_TYPE_CAR) {
        auto *a = static_cast<CAutomobile *>(veh);
        if (p.bonnet <= 1) a->OpenDoor(nullptr, CAR_BONNET, BONNET, p.bonnet == 1 ? 1.0f : 0.0f, false);
        if (p.boot <= 1) a->OpenDoor(nullptr, CAR_BOOT, BOOT, p.boot == 1 ? 1.0f : 0.0f, false);
    }
}

void ApplyVehicleDamage(CVehicle *veh, const samp::VehicleDamage &d) {
    if (!veh || veh->GetBaseVehicleType() != VEHICLE_TYPE_CAR) return;
    auto *a = static_cast<CAutomobile *>(veh);
    for (int i = 0; i < 7; ++i) {
        a->Damage.SetPanelStatus(i, (d.panels >> (i * 4)) & 0xF);
    }
    for (int i = 0; i < 4; ++i) {
        a->Damage.SetDoorStatus(i, (d.doors >> (i * 8)) & 0xFF);
    }
    a->Damage.SetLightStatus(LEFT_HEADLIGHT, (d.lights & 0x01) ? 1 : 0);
    a->Damage.SetLightStatus(RIGHT_HEADLIGHT, (d.lights & 0x04) ? 1 : 0);
    a->Damage.SetLightStatus(RIGHT_TAIL_LIGHT, (d.lights & 0x40) ? 1 : 0);
    a->Damage.SetLightStatus(LEFT_TAIL_LIGHT, (d.lights & 0x40) ? 1 : 0);
    a->Damage.SetWheelStatus(REAR_RIGHT_WHEEL, (d.tyres & 0x01) ? 1 : 0);
    a->Damage.SetWheelStatus(FRONT_RIGHT_WHEEL, (d.tyres & 0x02) ? 1 : 0);
    a->Damage.SetWheelStatus(REAR_LEFT_WHEEL, (d.tyres & 0x04) ? 1 : 0);
    a->Damage.SetWheelStatus(FRONT_LEFT_WHEEL, (d.tyres & 0x08) ? 1 : 0);
}

// --- Object Material Override (RPC 84) ---
struct MatApplyCtx {
    uint8_t slot;
    RwTexture *tex;
    bool hasColor;
    RwRGBA color;
    uint32_t idx;
};

RpMaterial *MatOverrideCb(RpMaterial *mat, void *data) {
    auto *ctx = static_cast<MatApplyCtx *>(data);
    if (ctx->idx == ctx->slot && mat) {
        if (ctx->tex) RpMaterialSetTexture(mat, ctx->tex);
        if (ctx->hasColor) RpMaterialSetColor(mat, &ctx->color);
    }
    ++ctx->idx;
    return mat;
}

RpAtomic *AtomicMatOverrideCb(RpAtomic *atomic, void *data) {
    if (atomic && RpAtomicGetGeometry(atomic)) {
        RpGeometryForAllMaterials(RpAtomicGetGeometry(atomic), MatOverrideCb, data);
    }
    return atomic;
}

void ApplyObjectMaterials(WorldObjEntity &slot) {
    if (!slot.obj || !slot.materialsDirty) return;
    RwObject *rw = slot.obj->GetRwObject();
    if (!rw) return;
    for (const auto &m : slot.materials) {
        if (m.type == 1) {
            RwTexture *tex = nullptr;
            if (!m.txdName.empty() && !m.texName.empty() && m.txdName != "none" && m.texName != "none") {
                int32 txdSlot = CTxdStore::FindTxdSlot(m.txdName.c_str());
                if (txdSlot == -1) txdSlot = CTxdStore::FindTxdSlot(ToLowerAscii(m.txdName).c_str());
                if (txdSlot >= 0) {
                    CTxdStore::PushCurrentTxd();
                    CTxdStore::SetCurrentTxd(txdSlot);
                    tex = RwTextureRead(m.texName.c_str(), nullptr);
                    if (!tex) tex = RwTextureRead(ToLowerAscii(m.texName).c_str(), nullptr);
                    CTxdStore::PopCurrentTxd();
                }
            }
            MatApplyCtx ctx{};
            ctx.slot = m.slot;
            ctx.tex = tex;
            ctx.hasColor = (m.colorAbgr != 0);
            // SA-MP SetObjectMaterial color is ARGB (0xAARRGGBB)
            ctx.color.alpha = static_cast<RwUInt8>((m.colorAbgr >> 24) & 0xFF);
            ctx.color.red   = static_cast<RwUInt8>((m.colorAbgr >> 16) & 0xFF);
            ctx.color.green = static_cast<RwUInt8>((m.colorAbgr >> 8) & 0xFF);
            ctx.color.blue  = static_cast<RwUInt8>(m.colorAbgr & 0xFF);
            ctx.idx = 0;
            if (RwObjectGetType(rw) == rpATOMIC) {
                AtomicMatOverrideCb(reinterpret_cast<RpAtomic *>(rw), &ctx);
            } else if (RwObjectGetType(rw) == rpCLUMP) {
                RpClumpForAllAtomics(reinterpret_cast<RpClump *>(rw), AtomicMatOverrideCb, &ctx);
            }
            ++gMaterialAppliedCount;
        } else if (m.type == 2) {
            ++gMaterialAppliedCount;
        }
    }
    slot.materialsDirty = false;
}

// --- Entity Destroyers & Spawners ---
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
        slot.seatedSeatId = 0;
    }
}

void DestroyRemoteVeh(RemoteVehEntity &slot) {
    if (slot.veh) {
        for (auto &pkv : gRemotePeds) {
            if (pkv.second.ped && pkv.second.ped->m_pMyVehicle == slot.veh) {
                CTaskSimpleCarSetPedOut out(slot.veh, 0, false);
                out.ProcessPed(pkv.second.ped);
                pkv.second.seatedVehicleId = 0;
                pkv.second.seatedSeatId = 0;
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

void DestroyWorldActor(WorldActorEntity &slot) {
    if (slot.ped) {
        CWorld::Remove(slot.ped);
        delete slot.ped;
        slot.ped = nullptr;
        if (gSpawnedActorCount > 0) --gSpawnedActorCount;
    }
}

void DestroyAttachedObj(AttachedObjEntity &slot) {
    if (slot.obj) {
        CWorld::Remove(slot.obj);
        delete slot.obj;
        slot.obj = nullptr;
        if (gSpawnedAttachedCount > 0) --gSpawnedAttachedCount;
    }
}

void TrySpawnWorldObj(WorldObjEntity &slot, int &streamBudget) {
    if (slot.obj || !slot.pendingSpawn) return;
    int32_t model = ResolveModelSlot(static_cast<int32_t>(slot.info.modelId));
    if (model == -2) return;
    if (model < 0) {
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
    if (slot.materialsDirty) ApplyObjectMaterials(slot);
}

void DestroyWorldPickup(WorldPickupEntity &slot) {
    if (slot.handle >= 0) {
        CPickups::RemovePickUp(slot.handle);
        slot.handle = -1;
        if (gSpawnedPickupCount > 0) --gSpawnedPickupCount;
    }
}

void TrySpawnWorldPickup(WorldPickupEntity &slot, int &streamBudget) {
    if (slot.handle >= 0 || !slot.pendingSpawn) return;
    int32_t model = ResolveModelSlot(slot.info.modelId);
    if (model == -2) return;
    if (model < 0) {
        slot.pendingSpawn = false;
        return;
    }
    if (!CStreaming::HasModelLoaded(model)) {
        if (streamBudget > 0) {
            CStreaming::RequestModel(model, STRFLAG_DONTDELETE);
            --streamBudget;
        }
        return;
    }
    int32_t h = CPickups::GenerateNewOne(
        CVector(slot.info.pos[0], slot.info.pos[1], slot.info.pos[2]),
        static_cast<UInt32>(model),
        PICKUP_ON_STREET, 0, 0, false, nullptr);
    slot.handle = h;
    slot.pendingSpawn = false;
    if (h >= 0) ++gSpawnedPickupCount;
}

void TrySpawnWorldActor(WorldActorEntity &slot) {
    if (slot.ped || !slot.pendingSpawn) return;
    int32_t model = ResolveModelSlot(static_cast<int32_t>(slot.info.skin));
    if (model == -2) return;
    if (model <= 0 || model == 74) model = 105;
    if (!CStreaming::HasModelLoaded(model)) {
        CStreaming::RequestModel(model, STRFLAG_DONTDELETE);
        return;
    }
    CCivilianPed *ped = new CCivilianPed(PEDTYPE_CIVMALE, model);
    if (!ped) {
        slot.pendingSpawn = false;
        return;
    }
    ped->SetCharCreatedBy(MISSION_CHAR);
    ped->SetPosition(slot.info.pos[0], slot.info.pos[1], slot.info.pos[2]);
    float rad = slot.info.angle * DEG_TO_RAD;
    ped->SetHeading(rad);
    ped->m_fCurrentHeading = rad;
    ped->m_fDesiredHeading = rad;
    ped->m_nHealth = slot.info.health;
    if (slot.info.invulnerable) {
        ped->m_nPhysicalFlags.bNotDamagedByBullets = true;
        ped->m_nPhysicalFlags.bNotDamagedByFlames = true;
        ped->m_nPhysicalFlags.bNotDamagedByCollisions = true;
        ped->m_nPhysicalFlags.bNotDamagedByMelee = true;
        ped->m_nPhysicalFlags.bIgnoresExplosions = true;
    }
    CWorld::Add(ped);
    slot.ped = ped;
    slot.pendingSpawn = false;
    ++gSpawnedActorCount;
    std::fprintf(stderr, "[samp_mp] spawned actor id=%u skin=%u(slot=%d) at (%.1f, %.1f, %.1f)\n",
                 slot.info.id, slot.info.skin, model, slot.info.pos[0], slot.info.pos[1], slot.info.pos[2]);
}

void TrySpawnAttachedObj(AttachedObjEntity &slot, int &streamBudget) {
    if (slot.obj || !slot.pendingSpawn) return;
    int32_t model = ResolveModelSlot(static_cast<int32_t>(slot.info.modelId));
    if (model == -2) return;
    if (model < 0) {
        slot.pendingSpawn = false;
        return;
    }
    if (CPools::GetObjectPool().GetNoOfFreeSpaces() < 16) return;
    if (!CStreaming::HasModelLoaded(model)) {
        if (streamBudget > 0) {
            CStreaming::RequestModel(model, STRFLAG_DONTDELETE);
            --streamBudget;
        }
        return;
    }
    CObject *obj = CObject::Create(model, false);
    if (!obj) {
        slot.pendingSpawn = false;
        return;
    }
    obj->ObjectCreatedBy = MISSION_OBJECT;
    obj->SetAreaCode(AREA_EVERYWHERE);
    obj->SetUsesCollision(false);
    CWorld::Add(obj);
    slot.obj = obj;
    slot.pendingSpawn = false;
    ++gSpawnedAttachedCount;
}

void Update3DTextLabels() {
    if (gTextLabels.empty() || RsGlobal.screenWidth <= 0 || RsGlobal.screenHeight <= 0) return;
    CVector camPos = TheCamera.GetPosition();
    std::string json = "[";
    bool first = true;
    for (const auto &kv : gTextLabels) {
        const auto &lbl = kv.second;
        if (lbl.text.empty()) continue;
        CVector worldPos(lbl.pos[0], lbl.pos[1], lbl.pos[2]);
        if (lbl.attachPlayerId != 0xFFFF) {
            if (lbl.attachPlayerId == gClient.localPlayerId()) continue;
            auto pit = gRemotePeds.find(lbl.attachPlayerId);
            if (pit == gRemotePeds.end() || !pit->second.ped) continue;
            worldPos = pit->second.ped->GetPosition() + worldPos;
        } else if (lbl.attachVehicleId != 0xFFFF) {
            auto vit = gRemoteVehs.find(lbl.attachVehicleId);
            if (vit == gRemoteVehs.end() || !vit->second.veh) continue;
            worldPos = vit->second.veh->GetPosition() + worldPos;
        }
        float maxDist = lbl.drawDistance > 1.0f ? lbl.drawDistance : 40.0f;
        float dist = (worldPos - camPos).Magnitude();
        if (dist > maxDist || dist < 0.3f) continue;

        RwV3d screen;
        float w = 0.0f, h = 0.0f;
        if (!CSprite::CalcScreenCoors(worldPos, &screen, &w, &h, true, true)) continue;
        if (screen.z <= 0.1f) continue;
        float nx = screen.x / static_cast<float>(RsGlobal.screenWidth);
        float ny = screen.y / static_cast<float>(RsGlobal.screenHeight);
        if (nx < -0.15f || nx > 1.15f || ny < -0.15f || ny > 1.15f) continue;

        float scale = 1.0f - (dist / (maxDist * 1.6f));
        if (scale < 0.65f) scale = 0.65f;
        if (scale > 1.05f) scale = 1.05f;

        if (!first) json += ",";
        char buf[128];
        std::snprintf(buf, sizeof(buf), "{\"id\":%u,\"x\":%.4f,\"y\":%.4f,\"s\":%.2f}",
                      lbl.id, nx, ny, scale);
        json += buf;
        first = false;
    }
    json += "]";
    js_mp_labels_frame(json.c_str());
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
    for (int i = 0; i < bPool.GetSize(); ++i) stripEntity(bPool.GetSlot(i));
    auto &dPool = CPools::GetDummyPool();
    for (int i = 0; i < dPool.GetSize(); ++i) stripEntity(dPool.GetSlot(i));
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
    if (slot.hasParams) ApplyVehicleParams(v, slot.params);
    if (slot.hasDamage) ApplyVehicleDamage(v, slot.damage);
    slot.veh = v;
    slot.pendingSpawn = false;
    std::fprintf(stderr, "[samp_mp] spawned remote vehicle id=%u model=%d at (%.1f, %.1f, %.1f)\n",
                 slot.info.id, model, slot.info.pos[0], slot.info.pos[1], slot.info.pos[2]);
}

void UpdateRemotePedVehicleSeat(RemotePedEntity &slot) {
    if (!slot.ped) return;
    if (slot.inVehicleId == slot.seatedVehicleId && slot.inSeatId == slot.seatedSeatId) return;

    if (slot.seatedVehicleId != 0) {
        if (slot.ped->m_nPedFlags.bInVehicle && slot.ped->m_pMyVehicle) {
            CTaskSimpleCarSetPedOut out(slot.ped->m_pMyVehicle, 0, false);
            out.ProcessPed(slot.ped);
        }
        slot.seatedVehicleId = 0;
        slot.seatedSeatId = 0;
    }

    if (slot.inVehicleId != 0) {
        auto vit = gRemoteVehs.find(slot.inVehicleId);
        if (vit != gRemoteVehs.end() && vit->second.veh) {
            CVehicle *veh = vit->second.veh;
            if (slot.inSeatId == 0) {
                if (veh->pDriver != slot.ped) {
                    CTaskSimpleCarSetPedInAsDriver task(veh, nullptr);
                    task.SetIsWarpingPedIntoCar();
                    task.ProcessPed(slot.ped);
                }
            } else {
                int seatIdx = static_cast<int>(slot.inSeatId) - 1;
                if (seatIdx < 0) seatIdx = 0;
                int targetDoor = CCarEnterExit::ComputeTargetDoorToEnterAsPassenger(*veh, seatIdx);
                CTaskSimpleCarSetPedInAsPassenger task(veh, targetDoor, nullptr);
                task.SetIsWarpingPedIntoCar();
                task.ProcessPed(slot.ped);
            }
            slot.seatedVehicleId = slot.inVehicleId;
            slot.seatedSeatId = slot.inSeatId;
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
                headPos.z += (slot.seatedSeatId > 0) ? 1.80f : 1.45f;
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
            "%s{\"id\":%u,\"name\":\"%s\",\"color\":%u,\"hp\":%d,\"ar\":%d,\"x\":%.4f,\"y\":%.4f,\"d\":%.1f,\"car\":%d,\"seat\":%u}",
            first ? "" : ",", pid, JsonEscape(name).c_str(), color, hp, ar, nx, ny, dist, inCar ? 1 : 0, slot.seatedSeatId);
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

void ClearCheckpointState() {
    if (gCheckpoint.active) {
        CCheckpoints::DeleteCP(CP_MARKER_ID, 2);
        if (gCheckpoint.blipHandle >= 0) {
            CRadar::ClearBlip(gCheckpoint.blipHandle);
            gCheckpoint.blipHandle = -1;
        }
        gCheckpoint.active = false;
        js_mp_checkpoint(0, 0, 0, 0, 0, 0, 0);
    }
}

void ClearRaceCheckpointState() {
    if (gRaceCheckpoint.active) {
        CCheckpoints::DeleteCP(RCP_MARKER_ID, gRaceCheckpoint.type);
        if (gRaceCheckpoint.blipHandle >= 0) {
            CRadar::ClearBlip(gRaceCheckpoint.blipHandle);
            gRaceCheckpoint.blipHandle = -1;
        }
        gRaceCheckpoint.active = false;
        if (!gCheckpoint.active) js_mp_checkpoint(0, 1, 0, 0, 0, 0, 0);
    }
}

void ProjectAndNotifyBullet(const samp::BulletData &b) {
    if (RsGlobal.screenWidth <= 0 || RsGlobal.screenHeight <= 0) return;
    RwV3d s1{}, s2{};
    float w1 = 0, h1 = 0, w2 = 0, h2 = 0;
    CVector p1(b.origin[0], b.origin[1], b.origin[2]);
    CVector p2(b.hitPos[0], b.hitPos[1], b.hitPos[2]);
    bool ok1 = CSprite::CalcScreenCoors(p1, &s1, &w1, &h1, true, true);
    bool ok2 = CSprite::CalcScreenCoors(p2, &s2, &w2, &h2, true, true);
    float sw = static_cast<float>(RsGlobal.screenWidth);
    float sh = static_cast<float>(RsGlobal.screenHeight);
    if (ok1 && ok2) {
        js_mp_bullet_tracer(s1.x / sw, s1.y / sh, s2.x / sw, s2.y / sh, b.hitType, b.weaponId);
    } else if (ok2) {
        js_mp_bullet_tracer(0.5f, 0.55f, s2.x / sw, s2.y / sh, b.hitType, b.weaponId);
    } else {
        js_mp_bullet_tracer(0.5f, 0.5f, 0.52f, 0.48f, b.hitType, b.weaponId);
    }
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
    cb.onLocalSkin = [](uint32_t skin) {
        gDesiredLocalSkin = static_cast<int32_t>(skin);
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
        slot.inSeatId = p.seatId;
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
        slot.inSeatId = 0;
        slot.targetPos[0] = p.pos[0];
        slot.targetPos[1] = p.pos[1];
        slot.targetPos[2] = p.pos[2];
        slot.targetAngle = p.angle;
        slot.vel[0] = p.vel[0];
        slot.vel[1] = p.vel[1];
        slot.vel[2] = p.vel[2];
        slot.keys = p.keys;
        slot.weaponId = p.weapon;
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
    cb.onRemoteEnterVehicle = [](uint16_t pid, uint16_t vid, uint8_t passenger) {
        auto it = gRemotePeds.find(pid);
        if (it != gRemotePeds.end()) {
            it->second.inVehicleId = vid;
            it->second.inSeatId = passenger ? 1 : 0;
        }
    };
    cb.onRemoteExitVehicle = [](uint16_t pid, uint16_t) {
        auto it = gRemotePeds.find(pid);
        if (it != gRemotePeds.end()) {
            it->second.inVehicleId = 0;
            it->second.inSeatId = 0;
        }
    };
    cb.onVehicleSync = [](const samp::RemotePlayer &driver, const samp::RemoteVehicle &v) {
        auto &pslot = gRemotePeds[driver.id];
        if (!pslot.ped && !pslot.pendingSpawn) {
            pslot.modelId = SafeRemotePedModel(driver.skin);
            pslot.pendingSpawn = true;
        }
        pslot.inVehicleId = v.id;
        pslot.inSeatId = 0;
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
    cb.onPassengerSync = [](const samp::PassengerData &ps) {
        ++gPassengerRxCount;
        auto &pslot = gRemotePeds[ps.playerId];
        if (!pslot.ped && !pslot.pendingSpawn) {
            auto pit = gClient.players().find(ps.playerId);
            pslot.modelId = SafeRemotePedModel(pit != gClient.players().end() ? pit->second.skin : 105);
            pslot.pendingSpawn = true;
        }
        pslot.inVehicleId = ps.vehicleId;
        pslot.inSeatId = ps.seatId > 0 ? ps.seatId : 1;
        pslot.targetPos[0] = ps.pos[0];
        pslot.targetPos[1] = ps.pos[1];
        pslot.targetPos[2] = ps.pos[2];
        pslot.weaponId = ps.weaponId;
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
        if ((TheCamera.GetPosition() - pos).MagnitudeSqr() > 22500.0f) CStreaming::LoadScene(pos);
        TheCamera.SetCamPositionForFixedMode(pos, CVector(0.0f, 0.0f, 0.0f));
        TheCamera.PersistPosition(true);
    };
    cb.onCameraLookAt = [](float x, float y, float z) {
        TheCamera.TakeControlNoEntity(CVector(x, y, z), CCamera::TRANS_JUMP_CUT, 1);
        TheCamera.PersistLookAt(true);
    };
    cb.onCameraBehind = []() { RestoreCameraBehindPlayer(); };
    cb.onInterpolateCamera = [](bool isPos, float fx, float fy, float fz,
                                float tx, float ty, float tz, uint32_t timeMs, uint8_t cut) {
        CVector from(fx, fy, fz), to(tx, ty, tz);
        float dur = static_cast<float>(timeMs > 0 ? timeMs : 1);
        bool smooth = (cut == 1);
        if (isPos) {
            if ((TheCamera.GetPosition() - from).MagnitudeSqr() > 22500.0f) CStreaming::LoadScene(from);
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
    };
    cb.onObjectCreate = [](const samp::WorldObject &obj) {
        auto &slot = gWorldObjs[obj.id];
        DestroyWorldObj(slot);
        slot.info = obj;
        slot.pendingSpawn = true;
        slot.moving = false;
        slot.attachPlayerId = 0xFFFF;
        slot.materials.clear();
        slot.materialsDirty = false;
    };
    cb.onObjectSetPos = [](uint16_t id, float x, float y, float z) {
        auto it = gWorldObjs.find(id);
        if (it == gWorldObjs.end()) return;
        it->second.info.pos[0] = x;
        it->second.info.pos[1] = y;
        it->second.info.pos[2] = z;
        it->second.moving = false;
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
    cb.onMoveObject = [](const samp::ObjectMoveData &mv) {
        auto it = gWorldObjs.find(mv.objectId);
        if (it == gWorldObjs.end()) return;
        auto &slot = it->second;
        slot.moving = (mv.speed > 0.0001f);
        std::memcpy(slot.moveStartPos, mv.curPos, sizeof(mv.curPos));
        std::memcpy(slot.moveTargetPos, mv.targetPos, sizeof(mv.targetPos));
        std::memcpy(slot.moveStartRot, slot.info.rot, sizeof(slot.info.rot));
        std::memcpy(slot.moveTargetRot, mv.targetRot, sizeof(mv.targetRot));
        slot.moveHasRot = (mv.targetRot[0] > -999.0f || mv.targetRot[1] > -999.0f || mv.targetRot[2] > -999.0f);
        slot.moveSpeed = mv.speed;
        slot.moveStartMs = static_cast<uint32_t>(emscripten_get_now());
        ++gMoveObjectCount;
        std::fprintf(stderr, "[samp_mp] MoveObject id=%u speed=%.2f to (%.1f, %.1f, %.1f)\n",
                     mv.objectId, mv.speed, mv.targetPos[0], mv.targetPos[1], mv.targetPos[2]);
    };
    cb.onStopObject = [](uint16_t id) {
        auto it = gWorldObjs.find(id);
        if (it != gWorldObjs.end()) it->second.moving = false;
    };
    cb.onSetObjectMaterial = [](const samp::ObjectMaterial &mat) {
        auto it = gWorldObjs.find(mat.objectId);
        if (it == gWorldObjs.end()) return;
        it->second.materials.push_back(mat);
        it->second.materialsDirty = true;
        if (it->second.obj) ApplyObjectMaterials(it->second);
    };
    cb.onAttachObjectToPlayer = [](uint16_t objId, uint16_t pid, float ox, float oy, float oz, float rx, float ry, float rz) {
        auto it = gWorldObjs.find(objId);
        if (it == gWorldObjs.end()) return;
        it->second.attachPlayerId = pid;
        it->second.attachPlayerOffset[0] = ox;
        it->second.attachPlayerOffset[1] = oy;
        it->second.attachPlayerOffset[2] = oz;
        it->second.attachPlayerRot[0] = rx;
        it->second.attachPlayerRot[1] = ry;
        it->second.attachPlayerRot[2] = rz;
    };
    cb.onRemoveBuilding = [](const samp::RemovedBuilding &rb) {
        gRemovedBuildings.push_back(rb);
        gRemovedEntityTotal += ApplyRemoveBuilding(rb);
    };
    cb.onTextLabelShow = [](const samp::TextLabel3D &lbl) {
        gTextLabels[lbl.id] = lbl;
        js_mp_label_set(static_cast<int>(lbl.id), lbl.color, lbl.text.c_str());
    };
    cb.onTextLabelHide = [](uint16_t id) {
        gTextLabels.erase(id);
        js_mp_label_remove(static_cast<int>(id));
    };
    cb.onPickupCreate = [](const samp::WorldPickup &pk) {
        auto &slot = gWorldPickups[pk.id];
        DestroyWorldPickup(slot);
        slot.info = pk;
        slot.pendingSpawn = true;
        slot.lastTouchMs = 0;
    };
    cb.onPickupDestroy = [](int32_t id) {
        auto it = gWorldPickups.find(id);
        if (it != gWorldPickups.end()) {
            DestroyWorldPickup(it->second);
            gWorldPickups.erase(it);
        }
    };
    cb.onCustomModelDef = [](const samp::CustomModelDef &def) {
        gCustomModels[def.newId].def = def;
        TryFinalizeCustomModels();
    };
    cb.onCustomModelUrl = [](uint8_t fileType, uint32_t checksum, const std::string &url) {
        js_mp_fetch_artwork(static_cast<int>(fileType), checksum, url.c_str());
    };

    // --- Mốc 1 Callbacks ---
    cb.onSetCheckpoint = [](float x, float y, float z, float size) {
        ClearCheckpointState();
        gCheckpoint.active = true;
        gCheckpoint.pos[0] = x; gCheckpoint.pos[1] = y; gCheckpoint.pos[2] = z;
        gCheckpoint.size = size > 0.5f ? size : 3.0f;
        CVector pos(x, y, z), dir(0, 0, 1);
        CCheckpoints::PlaceMarker(CP_MARKER_ID, 2, pos, dir, gCheckpoint.size, 255, 40, 40, 220, 1024, 0.05f, 0);
        gCheckpoint.blipHandle = CRadar::SetCoordBlip(BLIPTYPE_COORDS, pos, 0xFF0000FF, BLIPDISPLAY_BOTH, nullptr);
        std::fprintf(stderr, "[samp_mp] SetCheckpoint (%.1f, %.1f, %.1f) r=%.1f\n", x, y, z, gCheckpoint.size);
    };
    cb.onDisableCheckpoint = []() { ClearCheckpointState(); };
    cb.onSetRaceCheckpoint = [](uint8_t type, float x, float y, float z, float nx, float ny, float nz, float size) {
        ClearRaceCheckpointState();
        gRaceCheckpoint.active = true;
        gRaceCheckpoint.type = type;
        gRaceCheckpoint.pos[0] = x; gRaceCheckpoint.pos[1] = y; gRaceCheckpoint.pos[2] = z;
        gRaceCheckpoint.nextPos[0] = nx; gRaceCheckpoint.nextPos[1] = ny; gRaceCheckpoint.nextPos[2] = nz;
        gRaceCheckpoint.size = size > 0.5f ? size : 5.0f;
        CVector pos(x, y, z), dir(nx - x, ny - y, nz - z);
        if (dir.MagnitudeSqr() > 0.01f) dir.Normalise();
        CCheckpoints::PlaceMarker(RCP_MARKER_ID, type, pos, dir, gRaceCheckpoint.size, 255, 60, 60, 230, 1024, 0.05f, 0);
        gRaceCheckpoint.blipHandle = CRadar::SetCoordBlip(BLIPTYPE_COORDS, pos, 0xFF0000FF, BLIPDISPLAY_BOTH, nullptr);
    };
    cb.onDisableRaceCheckpoint = []() { ClearRaceCheckpointState(); };
    cb.onToggleControllable = [](bool controllable) {
        gControlsFrozen = !controllable;
        if (CPad *pad = CPad::GetPad(0)) {
            if (gControlsFrozen) pad->DisableControlsScript();
            else pad->EnableControlsScript();
        }
        std::fprintf(stderr, "[samp_mp] TogglePlayerControllable=%d\n", controllable ? 1 : 0);
    };
    cb.onSetPlayerHealth = [](float health) {
        gPendingHealth = health;
        gHasPendingHealth = true;
        if (CPlayerPed *p = FindPlayerPed()) {
            p->m_nHealth = health;
            gHasPendingHealth = false;
        }
        std::fprintf(stderr, "[samp_mp] SetPlayerHealth=%.1f\n", health);
    };
    cb.onSetPlayerArmour = [](float armour) {
        gPendingArmour = armour;
        gHasPendingArmour = true;
        if (CPlayerPed *p = FindPlayerPed()) {
            p->m_nArmour = armour;
            gHasPendingArmour = false;
        }
        std::fprintf(stderr, "[samp_mp] SetPlayerArmour=%.1f\n", armour);
    };
    cb.onSetVehicleHealth = [](uint16_t vid, float health) {
        auto it = gRemoteVehs.find(vid);
        if (it != gRemoteVehs.end()) {
            it->second.info.health = health;
            if (it->second.veh) it->second.veh->m_nHealth = health;
        }
    };
    cb.onRemoveFromVehicle = []() {
        gPendingPutVeh.active = false;
        if (CPlayerPed *p = FindPlayerPed()) {
            if (p->m_nPedFlags.bInVehicle && p->m_pMyVehicle) {
                CTaskSimpleCarSetPedOut out(p->m_pMyVehicle, 0, false);
                out.ProcessPed(p);
            }
        }
        if (gLocalVehicleId != 0) {
            gClient.sendExitVehicle(gLocalVehicleId);
            gLocalVehicleId = 0;
            gLocalSeatId = 0;
        }
    };
    cb.onSetVehicleParams = [](const samp::VehicleParams &params) {
        auto it = gRemoteVehs.find(params.vehicleId);
        if (it != gRemoteVehs.end()) {
            it->second.params = params;
            it->second.hasParams = true;
            if (it->second.veh) ApplyVehicleParams(it->second.veh, params);
        }
    };
    cb.onGameText = [](uint32_t style, uint32_t timeMs, const std::string &text) {
        ++gGameTextCount;
        gLastGameText = text;
        js_mp_gametext(style, timeMs, text.c_str());
    };
    cb.onApplyAnimation = [](const samp::AnimRequest &anim) {
        if (anim.entityId == gClient.localPlayerId()) {
            gPendingLocalAnim = anim;
            gHasPendingLocalAnim = true;
        } else {
            auto it = gRemotePeds.find(anim.entityId);
            if (it != gRemotePeds.end()) {
                it->second.pendingAnim = anim;
                it->second.hasPendingAnim = true;
                it->second.customAnimUntilMs = static_cast<uint32_t>(emscripten_get_now()) + (anim.timeMs > 0 ? anim.timeMs : 60000u);
            }
        }
    };
    cb.onClearAnimations = [](uint16_t pid) {
        if (pid == gClient.localPlayerId()) {
            gHasPendingLocalAnim = false;
            ClearPedAnimation(FindPlayerPed());
        } else {
            auto it = gRemotePeds.find(pid);
            if (it != gRemotePeds.end()) {
                it->second.hasPendingAnim = false;
                it->second.customAnimUntilMs = 0;
                ClearPedAnimation(it->second.ped);
            }
        }
    };
    cb.onSetSpecialAction = [](uint8_t action) {
        gLocalSpecialAction = action;
        if (action == 0) {
            ClearPedAnimation(FindPlayerPed());
        } else if (action == 10) {  // HANDS_UP
            gPendingLocalAnim = {gClient.localPlayerId(), "PED", "handsup", 4.1f, false, false, false, true, 0};
            gHasPendingLocalAnim = true;
        } else if (action >= 5 && action <= 8) {  // DANCE1..4
            gPendingLocalAnim = {gClient.localPlayerId(), "DANCING", "DAN_Loop_A", 4.1f, true, false, false, false, 0};
            gHasPendingLocalAnim = true;
        } else if (action == 11) {  // USECELLPHONE
            gPendingLocalAnim = {gClient.localPlayerId(), "PED", "phone_talk", 4.1f, true, false, false, false, 0};
            gHasPendingLocalAnim = true;
        }
    };
    cb.onActorShow = [](const samp::WorldActor &actor) {
        auto &slot = gWorldActors[actor.id];
        DestroyWorldActor(slot);
        slot.info = actor;
        slot.pendingSpawn = true;
        slot.hasPendingAnim = false;
    };
    cb.onActorHide = [](uint16_t actorId) {
        auto it = gWorldActors.find(actorId);
        if (it != gWorldActors.end()) {
            DestroyWorldActor(it->second);
            gWorldActors.erase(it);
        }
    };
    cb.onActorApplyAnim = [](const samp::AnimRequest &anim) {
        auto it = gWorldActors.find(anim.entityId);
        if (it != gWorldActors.end()) {
            it->second.pendingAnim = anim;
            it->second.hasPendingAnim = true;
        }
    };
    cb.onActorClearAnim = [](uint16_t actorId) {
        auto it = gWorldActors.find(actorId);
        if (it != gWorldActors.end()) {
            it->second.hasPendingAnim = false;
            ClearPedAnimation(it->second.ped);
        }
    };
    cb.onAttachedObject = [](const samp::AttachedObjectInfo &ao) {
        uint64_t k = AttachedKey(ao.playerId, ao.index);
        if (!ao.create) {
            auto it = gAttachedObjs.find(k);
            if (it != gAttachedObjs.end()) {
                DestroyAttachedObj(it->second);
                gAttachedObjs.erase(it);
            }
            return;
        }
        auto &slot = gAttachedObjs[k];
        DestroyAttachedObj(slot);
        slot.info = ao;
        slot.pendingSpawn = true;
    };
    cb.onClientCheck = [](uint8_t type, uint32_t addr, uint16_t, uint16_t) {
        ++gClientCheckCount;
        // Clean PC client response compatible with Nex-AC (type 0x48/0x02/0x05/0x46/0x47 -> 0x00)
        uint8_t result = 0;
        gClient.sendClientCheckResponse(type, addr, result);
        std::fprintf(stderr, "[samp_mp] ClientCheck type=0x%02x addr=0x%08x -> reply=%u (count=%u)\n",
                     type, addr, result, gClientCheckCount);
    };

    // --- Mốc 2 Callbacks ---
    cb.onGiveWeapon = [](uint32_t weaponId, uint32_t ammo) {
        gPendingWeapons.push_back({weaponId, ammo});
    };
    cb.onResetWeapons = []() {
        gPendingWeapons.clear();
        if (CPlayerPed *p = FindPlayerPed()) p->ClearWeapons();
    };
    cb.onSetArmedWeapon = [](uint32_t weaponId) {
        if (CPlayerPed *p = FindPlayerPed()) {
            if (weaponId < 47) p->SetCurrentWeapon(static_cast<eWeaponType>(weaponId));
        }
    };
    cb.onAimSync = [](const samp::AimData &) {
        ++gAimRxCount;
    };
    cb.onBulletSync = [](const samp::BulletData &b) {
        ++gBulletRxCount;
        ProjectAndNotifyBullet(b);
    };
    cb.onPlayAudioStream = [](const std::string &url, float x, float y, float z, float dist, bool usePos) {
        gAudioActive = true;
        js_mp_audio_play(url.c_str(), x, y, z, dist, usePos ? 1 : 0);
    };
    cb.onStopAudioStream = []() {
        gAudioActive = false;
        js_mp_audio_stop();
    };
    cb.onVehicleDamageStatus = [](const samp::VehicleDamage &dmg) {
        auto it = gRemoteVehs.find(dmg.vehicleId);
        if (it != gRemoteVehs.end()) {
            it->second.damage = dmg;
            it->second.hasDamage = true;
            if (it->second.veh) ApplyVehicleDamage(it->second.veh, dmg);
        }
    };
    cb.onGangZoneShow = [](const samp::GangZoneInfo &gz) {
        gGangZones[gz.id] = gz;
        js_mp_gangzone(1, gz.id, gz.minX, gz.minY, gz.maxX, gz.maxY, gz.colorAbgr);
    };
    cb.onGangZoneHide = [](int16_t id) {
        gGangZones.erase(id);
        js_mp_gangzone(0, id, 0, 0, 0, 0, 0);
    };
    cb.onGangZoneFlash = [](int16_t id, uint32_t abgr) {
        js_mp_gangzone(2, id, 0, 0, 0, 0, abgr);
    };
    cb.onGangZoneStopFlash = [](int16_t id) {
        js_mp_gangzone(3, id, 0, 0, 0, 0, 0);
    };
    cb.onMapIconSet = [](const samp::MapIconInfo &icon) {
        auto it = gMapIconBlips.find(icon.id);
        if (it != gMapIconBlips.end() && it->second >= 0) CRadar::ClearBlip(it->second);
        int32_t h = CRadar::SetCoordBlip(BLIPTYPE_COORDS, CVector(icon.pos[0], icon.pos[1], icon.pos[2]),
                                         icon.colorRgba, BLIPDISPLAY_BOTH, nullptr);
        if (h >= 0 && icon.type > 0) CRadar::SetBlipSprite(h, icon.type);
        gMapIconBlips[icon.id] = h;
    };
    cb.onMapIconRemove = [](uint8_t id) {
        auto it = gMapIconBlips.find(id);
        if (it != gMapIconBlips.end()) {
            if (it->second >= 0) CRadar::ClearBlip(it->second);
            gMapIconBlips.erase(it);
        }
    };
    cb.onTextDrawShow = [](const samp::TextDrawInfo &td) {
        gTextDraws[td.id] = td;
        js_mp_textdraw_show(td.id, td.posX, td.posY, td.letterX, td.letterY,
                            td.letterColorAbgr, td.boxColorAbgr, td.flags, td.style, td.text.c_str());
    };
    cb.onTextDrawHide = [](uint16_t id) {
        gTextDraws.erase(id);
        js_mp_textdraw_hide(id);
    };
    cb.onTextDrawSetString = [](uint16_t id, const std::string &text) {
        auto it = gTextDraws.find(id);
        if (it != gTextDraws.end()) it->second.text = text;
        js_mp_textdraw_text(id, text.c_str());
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
    TryFinalizeCustomModels();

    // Maintain freeze state
    if (CPad *pad = CPad::GetPad(0)) {
        if (gControlsFrozen) pad->DisableControlsScript();
    }

    CPlayerPed *player = FindPlayerPed();
    if (player && gHasPendingHealth) {
        player->m_nHealth = gPendingHealth;
        gHasPendingHealth = false;
    }
    if (player && gHasPendingArmour) {
        player->m_nArmour = gPendingArmour;
        gHasPendingArmour = false;
    }
    if (player && gHasPendingLocalAnim) {
        if (ApplyPedAnimation(player, gPendingLocalAnim)) {
            gHasPendingLocalAnim = false;
        }
    }

    // Stream & apply pending weapons (RPC 22)
    if (player && !gPendingWeapons.empty()) {
        std::vector<PendingWeaponGive> remaining;
        for (const auto &w : gPendingWeapons) {
            if (w.weaponId >= 47) continue;
            eWeaponType wt = static_cast<eWeaponType>(w.weaponId);
            CWeaponInfo *wi = CWeaponInfo::GetWeaponInfo(wt, 1);
            int32 model1 = wi ? wi->GetModelId() : -1;
            int32 model2 = wi ? wi->GetModelId2() : -1;
            bool ready = true;
            if (model1 > 0 && !CStreaming::HasModelLoaded(model1)) {
                CStreaming::RequestModel(model1, STRFLAG_DONTDELETE);
                ready = false;
            }
            if (model2 > 0 && !CStreaming::HasModelLoaded(model2)) {
                CStreaming::RequestModel(model2, STRFLAG_DONTDELETE);
                ready = false;
            }
            if (!ready) {
                remaining.push_back(w);
            } else {
                player->GiveWeapon(wt, w.ammo, false);
                player->SetCurrentWeapon(wt);
                std::fprintf(stderr, "[samp_mp] gave weapon id=%u ammo=%u\n", w.weaponId, w.ammo);
            }
        }
        gPendingWeapons = std::move(remaining);
    }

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
    }

    // PutPlayerInVehicle (supports both driver seat 0 and passenger seat >= 1)
    if (player && gPendingPutVeh.active) {
        auto vit = gRemoteVehs.find(gPendingPutVeh.vehicleId);
        if (vit != gRemoteVehs.end() && vit->second.veh) {
            uint16_t vid = gPendingPutVeh.vehicleId;
            uint8_t seat = gPendingPutVeh.seatId;
            gPendingPutVeh.active = false;
            CVehicle *veh = vit->second.veh;
            if (player->m_nPedFlags.bInVehicle && player->m_pMyVehicle) {
                CTaskSimpleCarSetPedOut out(player->m_pMyVehicle, 0, false);
                out.ProcessPed(player);
            }
            if (seat == 0) {
                CTaskSimpleCarSetPedInAsDriver task(veh, nullptr);
                task.SetIsWarpingPedIntoCar();
                task.ProcessPed(player);
            } else {
                int seatIdx = static_cast<int>(seat) - 1;
                int targetDoor = CCarEnterExit::ComputeTargetDoorToEnterAsPassenger(*veh, seatIdx);
                CTaskSimpleCarSetPedInAsPassenger task(veh, targetDoor, nullptr);
                task.SetIsWarpingPedIntoCar();
                task.ProcessPed(player);
            }
            gLocalVehicleId = vid;
            gLocalSeatId = seat;
            gClient.sendEnterVehicle(vid, seat > 0 ? 1 : 0);
            std::fprintf(stderr, "[samp_mp] warped local player into vehicle id=%u seat=%u\n", vid, seat);
        }
    }

    if (player && gClient.state() == samp::ConnState::Spawned) {
        ApplyDesiredLocalSkin(player);
    }

    // Stream, spawn, move, and attach server objects
    int objStreamBudget = 32;
    for (auto &kv : gWorldObjs) {
        auto &slot = kv.second;
        if (slot.pendingSpawn) {
            TrySpawnWorldObj(slot, objStreamBudget);
            continue;
        }
        if (!slot.obj) continue;
        if (slot.materialsDirty) ApplyObjectMaterials(slot);

        // MoveObject (99) linear interpolation
        if (slot.moving) {
            float dx = slot.moveTargetPos[0] - slot.moveStartPos[0];
            float dy = slot.moveTargetPos[1] - slot.moveStartPos[1];
            float dz = slot.moveTargetPos[2] - slot.moveStartPos[2];
            float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            float elapsed = static_cast<float>(nowMs - slot.moveStartMs) * 0.001f;
            float t = (dist < 0.001f) ? 1.0f : std::min(1.0f, (slot.moveSpeed * elapsed) / dist);
            slot.info.pos[0] = slot.moveStartPos[0] + dx * t;
            slot.info.pos[1] = slot.moveStartPos[1] + dy * t;
            slot.info.pos[2] = slot.moveStartPos[2] + dz * t;
            slot.obj->SetPosition(slot.info.pos[0], slot.info.pos[1], slot.info.pos[2]);
            if (slot.moveHasRot) {
                for (int i = 0; i < 3; ++i) {
                    if (slot.moveTargetRot[i] > -999.0f) {
                        slot.info.rot[i] = slot.moveStartRot[i] + (slot.moveTargetRot[i] - slot.moveStartRot[i]) * t;
                    }
                }
                slot.obj->SetOrientation(slot.info.rot[0] * DEG_TO_RAD,
                                         slot.info.rot[1] * DEG_TO_RAD,
                                         slot.info.rot[2] * DEG_TO_RAD);
            }
            slot.obj->UpdateRwMatrix();
            slot.obj->UpdateRwFrame();
            if (t >= 1.0f) slot.moving = false;
        }

        // AttachObjectToVehicle (RPC 44) or AttachObjectToPlayer (RPC 75)
        if (slot.info.attachVehicleId != 0xFFFF) {
            auto vit = gRemoteVehs.find(slot.info.attachVehicleId);
            if (vit != gRemoteVehs.end() && vit->second.veh) {
                CMatrix m = vit->second.veh->GetMatrix();
                CVector off(slot.info.attachOffset[0], slot.info.attachOffset[1], slot.info.attachOffset[2]);
                CVector worldPos = m * off;
                slot.obj->SetPosition(worldPos);
                slot.obj->SetOrientation(slot.info.attachRot[0] * DEG_TO_RAD,
                                         slot.info.attachRot[1] * DEG_TO_RAD,
                                         (slot.info.attachRot[2] * DEG_TO_RAD) + vit->second.veh->GetHeading());
                slot.obj->UpdateRwMatrix();
                slot.obj->UpdateRwFrame();
            }
        } else if (slot.attachPlayerId != 0xFFFF) {
            if (CPed *parent = FindPedByPlayerId(slot.attachPlayerId)) {
                CMatrix m = parent->GetMatrix();
                CVector off(slot.attachPlayerOffset[0], slot.attachPlayerOffset[1], slot.attachPlayerOffset[2]);
                slot.obj->SetPosition(m * off);
                slot.obj->SetOrientation(slot.attachPlayerRot[0] * DEG_TO_RAD,
                                         slot.attachPlayerRot[1] * DEG_TO_RAD,
                                         (slot.attachPlayerRot[2] * DEG_TO_RAD) + parent->m_fCurrentHeading);
                slot.obj->UpdateRwMatrix();
                slot.obj->UpdateRwFrame();
            }
        }
    }

    // Stream & spawn server pickups + detect local player touch
    int pickupStreamBudget = 8;
    CVector localPos = player ? player->GetPosition() : CVector(0, 0, 0);
    for (auto &kv : gWorldPickups) {
        auto &slot = kv.second;
        if (slot.pendingSpawn) {
            TrySpawnWorldPickup(slot, pickupStreamBudget);
        } else if (player && gClient.state() == samp::ConnState::Spawned && slot.handle >= 0) {
            float dx = localPos.x - slot.info.pos[0];
            float dy = localPos.y - slot.info.pos[1];
            float dz = localPos.z - slot.info.pos[2];
            if (dx * dx + dy * dy + dz * dz < 2.25f && (nowMs - slot.lastTouchMs) > 1500) {
                slot.lastTouchMs = nowMs;
                gClient.sendPickedUpPickup(slot.info.id);
            }
        }
    }

    // Stream, spawn & animate server actors (171/172/173/174)
    for (auto &kv : gWorldActors) {
        auto &slot = kv.second;
        if (slot.pendingSpawn) {
            TrySpawnWorldActor(slot);
        } else if (slot.ped && slot.hasPendingAnim) {
            if (ApplyPedAnimation(slot.ped, slot.pendingAnim)) {
                slot.hasPendingAnim = false;
            }
        }
    }

    // Stream, spawn & track SetPlayerAttachedObject (113)
    int attachBudget = 8;
    for (auto &kv : gAttachedObjs) {
        auto &slot = kv.second;
        if (slot.pendingSpawn) {
            TrySpawnAttachedObj(slot, attachBudget);
            continue;
        }
        if (!slot.obj) continue;
        CPed *parent = FindPedByPlayerId(slot.info.playerId);
        if (!parent) continue;
        RwV3d bonePos = {parent->GetPosition().x, parent->GetPosition().y, parent->GetPosition().z + 0.5f};
        parent->GetTransformedBonePosition(bonePos, SampBoneToGtaBone(slot.info.bone), false);
        CVector off(slot.info.offset[0], slot.info.offset[1], slot.info.offset[2]);
        CVector worldPos(bonePos.x + off.x, bonePos.y + off.y, bonePos.z + off.z);
        slot.obj->SetPosition(worldPos);
        slot.obj->SetOrientation(slot.info.rot[0] * DEG_TO_RAD,
                                 slot.info.rot[1] * DEG_TO_RAD,
                                 (slot.info.rot[2] * DEG_TO_RAD) + parent->m_fCurrentHeading);
        slot.obj->UpdateRwMatrix();
        slot.obj->UpdateRwFrame();
    }

    // Spawn & interpolate streamed server vehicles
    for (auto &kv : gRemoteVehs) {
        auto &slot = kv.second;
        if (slot.pendingSpawn) {
            TrySpawnRemoteVeh(slot);
        } else if (slot.veh && slot.hasRemoteSync &&
                   !(kv.first == gLocalVehicleId && gLocalSeatId == 0)) {
            // Apply remote driver sync whenever local player is NOT the driver (including when local player is passenger!)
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

    // Spawn, seat, animate, and interpolate remote players
    for (auto &kv : gRemotePeds) {
        auto &slot = kv.second;
        if (slot.pendingSpawn) {
            TrySpawnRemotePed(slot);
        } else if (slot.ped) {
            UpdateRemotePedVehicleSeat(slot);
            if (slot.hasPendingAnim) {
                if (ApplyPedAnimation(slot.ped, slot.pendingAnim)) {
                    slot.hasPendingAnim = false;
                }
            }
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

                // Sync remote ped walk/run/sprint animation from OnFootSync velocity & keys
                if (nowMs > slot.customAnimUntilMs && slot.ped->GetRwObject()) {
                    float spd = std::sqrt(slot.vel[0] * slot.vel[0] + slot.vel[1] * slot.vel[1]);
                    float stepDist = std::sqrt(dx * dx + dy * dy);
                    float eff = std::max(spd, stepDist * 0.15f);
                    AnimationId desired = ANIM_STD_IDLE;
                    if (eff > 0.13f || ((slot.keys & 8) != 0 && eff > 0.04f)) desired = ANIM_STD_RUNFAST;
                    else if (eff > 0.055f) desired = ANIM_STD_RUN;
                    else if (eff > 0.012f) desired = ANIM_STD_WALK;
                    if (desired != slot.lastLocomotionAnim) {
                        slot.lastLocomotionAnim = desired;
                        CAnimManager::BlendAnimation(
                            reinterpret_cast<RpClump *>(slot.ped->GetRwObject()),
                            slot.ped->m_motionAnimGroup, desired, 4.0f);
                    }
                }
            }
        }
    }

    // Update checkpoint HUD distance
    if (player) {
        if (gCheckpoint.active) {
            float d = (localPos - CVector(gCheckpoint.pos[0], gCheckpoint.pos[1], gCheckpoint.pos[2])).Magnitude();
            js_mp_checkpoint(1, 0, gCheckpoint.pos[0], gCheckpoint.pos[1], gCheckpoint.pos[2], gCheckpoint.size, d);
        } else if (gRaceCheckpoint.active) {
            float d = (localPos - CVector(gRaceCheckpoint.pos[0], gRaceCheckpoint.pos[1], gRaceCheckpoint.pos[2])).Magnitude();
            js_mp_checkpoint(1, 1, gRaceCheckpoint.pos[0], gRaceCheckpoint.pos[1], gRaceCheckpoint.pos[2], gRaceCheckpoint.size, d);
        }
    }

    // Detect local player vehicle state + send OnFoot (207), InCar (200), Passenger (211), Aim (203), Bullet (206)
    if (player && gClient.state() == samp::ConnState::Spawned) {
        uint16_t curVehId = 0;
        uint8_t curSeatId = 0;
        if (player->m_nPedFlags.bInVehicle && player->m_pMyVehicle) {
            curVehId = FindServerVehicleId(player->m_pMyVehicle);
            if (curVehId != 0) {
                if (player->m_pMyVehicle->pDriver == player) curSeatId = 0;
                else curSeatId = gLocalSeatId > 0 ? gLocalSeatId : 1;
            }
        }
        if (curVehId != gLocalVehicleId) {
            if (gLocalVehicleId != 0) gClient.sendExitVehicle(gLocalVehicleId);
            if (curVehId != 0) gClient.sendEnterVehicle(curVehId, curSeatId > 0 ? 1 : 0);
            gLocalVehicleId = curVehId;
            gLocalSeatId = curSeatId;
        }

        CWeapon *wep = player->GetWeapon();
        uint8_t curWepId = wep ? static_cast<uint8_t>(wep->m_eWeaponType) : 0;

        // Detect live weapon firing -> send BulletSync (206)
        if (wep && curWepId >= 22 && curWepId <= 38) {
            bool firingNow = (wep->m_eState == WEAPONSTATE_FIRING) ||
                             (gPrevWeaponAmmo > 0 && wep->m_nAmmoTotal < gPrevWeaponAmmo);
            if (firingNow && !gPrevWeaponFiring) {
                samp::BulletData b;
                CVector camPos = TheCamera.GetPosition();
                CVector camFwd = TheCamera.GetForward();
                CVector origin = player->GetPosition() + CVector(0, 0, 0.6f);
                CVector hitPos = origin + camFwd * 40.0f;
                b.hitType = 0;
                b.hitId = 0xFFFF;
                b.origin[0] = origin.x; b.origin[1] = origin.y; b.origin[2] = origin.z;
                b.hitPos[0] = hitPos.x; b.hitPos[1] = hitPos.y; b.hitPos[2] = hitPos.z;
                b.offset[0] = hitPos.x; b.offset[1] = hitPos.y; b.offset[2] = hitPos.z;
                b.weaponId = curWepId;
                gClient.sendBulletSync(b);
                ++gBulletTxCount;
                ProjectAndNotifyBullet(b);
                (void)camPos;
            }
            gPrevWeaponFiring = firingNow;
            gPrevWeaponAmmo = wep->m_nAmmoTotal;
        } else {
            gPrevWeaponFiring = false;
            gPrevWeaponAmmo = -1;
        }

        if (nowMs - gLastSyncSentMs >= 40) {
            gLastSyncSentMs = nowMs;
            uint8_t hp = static_cast<uint8_t>(player->m_nHealth < 0 ? 0 : (player->m_nHealth > 100 ? 100 : player->m_nHealth));
            uint8_t ar = static_cast<uint8_t>(player->m_nArmour < 0 ? 0 : (player->m_nArmour > 100 ? 100 : player->m_nArmour));

            if (gLocalVehicleId != 0 && player->m_nPedFlags.bInVehicle && player->m_pMyVehicle) {
                CVehicle *veh = player->m_pMyVehicle;
                CVector pos = veh->GetPosition();
                if (gLocalSeatId > 0 && veh->pDriver != player) {
                    samp::PassengerData ps;
                    ps.vehicleId = gLocalVehicleId;
                    ps.seatId = gLocalSeatId;
                    ps.weaponId = curWepId;
                    ps.health = hp;
                    ps.armour = ar;
                    ps.pos[0] = pos.x; ps.pos[1] = pos.y; ps.pos[2] = pos.z;
                    gClient.sendPassengerSync(ps);
                    ++gPassengerTxCount;
                } else {
                    samp::InCarData ic;
                    ic.vehicleId = gLocalVehicleId;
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
                    ic.weapon = curWepId;
                    gClient.sendInCarSync(ic);
                }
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
                s.weapon = curWepId;
                s.specialAction = gLocalSpecialAction;
                gClient.sendOnFootSync(s);
            }
        }

        // Send AimSync (203) at ~8 Hz
        if (nowMs - gLastAimSentMs >= 125) {
            gLastAimSentMs = nowMs;
            samp::AimData aim;
            CVector camPos = TheCamera.GetPosition();
            CVector camFwd = TheCamera.GetForward();
            aim.camMode = (curWepId >= 22) ? 7 : 4;
            aim.front[0] = camFwd.x; aim.front[1] = camFwd.y; aim.front[2] = camFwd.z;
            aim.camPos[0] = camPos.x; aim.camPos[1] = camPos.y; aim.camPos[2] = camPos.z;
            aim.aimZ = 0.0f;
            aim.zoomWepState = (wep && wep->m_eState == WEAPONSTATE_FIRING) ? 0xC0 : 0x00;
            aim.aspectRatio = 0x55;
            gClient.sendAimSync(aim);
        }
    }

    UpdateNametags();
    Update3DTextLabels();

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

EMSCRIPTEN_KEEPALIVE void SampWebOnArtworkData(int fileType, uint32_t checksum, const uint8_t *data, int len) {
    if (!data || len <= 0 || len > 16 * 1024 * 1024) return;
    bool isTxd = (fileType == 2);
    for (const auto &kv : gCustomModels) {
        if (kv.second.def.txdChecksum == checksum) { isTxd = true; break; }
        if (kv.second.def.dffChecksum == checksum) { isTxd = false; break; }
    }
    if (isTxd) gArtworkTxd[checksum].assign(data, data + len);
    else gArtworkDff[checksum].assign(data, data + len);
}

// Fire a weapon shot toward a target entity/point (sends real BulletSync 206 + GiveTakeDamage 115)
EMSCRIPTEN_KEEPALIVE void SampWebFireShot(int hitType, int hitId, float hx, float hy, float hz, int weaponId, float damage) {
    CPlayerPed *player = FindPlayerPed();
    if (!player || gClient.state() < samp::ConnState::Spawned) return;
    CVector origin = player->GetPosition() + CVector(0, 0, 0.55f);
    uint8_t wep = weaponId > 0 ? static_cast<uint8_t>(weaponId)
                               : (player->GetWeapon() ? static_cast<uint8_t>(player->GetWeapon()->m_eWeaponType) : 24);
    samp::BulletData b;
    b.shooterId = gClient.localPlayerId();
    b.hitType = static_cast<uint8_t>(hitType);
    b.hitId = static_cast<uint16_t>(hitId);
    b.origin[0] = origin.x; b.origin[1] = origin.y; b.origin[2] = origin.z;
    b.hitPos[0] = hx; b.hitPos[1] = hy; b.hitPos[2] = hz;
    if (hitType == 1) {
        auto it = gRemotePeds.find(static_cast<uint16_t>(hitId));
        if (it != gRemotePeds.end() && it->second.ped) {
            CVector tp = it->second.ped->GetPosition();
            b.hitPos[0] = tp.x; b.hitPos[1] = tp.y; b.hitPos[2] = tp.z + 0.3f;
            b.offset[0] = 0.0f; b.offset[1] = 0.0f; b.offset[2] = 0.3f;
        }
    } else {
        b.offset[0] = hx; b.offset[1] = hy; b.offset[2] = hz;
    }
    b.weaponId = wep;
    gClient.sendBulletSync(b);
    ++gBulletTxCount;
    ProjectAndNotifyBullet(b);
    if (hitType == 1 && hitId >= 0 && damage > 0.0f) {
        gClient.sendGiveTakeDamage(false, static_cast<uint16_t>(hitId), damage, wep, 3);
    }
}

// Move local player (or driven vehicle) by delta (dx, dy, dz) for deterministic E2E testing
EMSCRIPTEN_KEEPALIVE void SampWebMoveLocal(float dx, float dy, float dz) {
    CPlayerPed *player = FindPlayerPed();
    if (!player) return;
    if (gLocalVehicleId != 0 && gLocalSeatId == 0 && player->m_nPedFlags.bInVehicle && player->m_pMyVehicle) {
        CVector p = player->m_pMyVehicle->GetPosition();
        player->m_pMyVehicle->SetPosition(p.x + dx, p.y + dy, p.z + dz);
        player->m_pMyVehicle->SetMoveSpeed(CVector(dx * 0.1f, dy * 0.1f, 0.0f));
    } else if (!gControlsFrozen) {
        CVector p = player->GetPosition();
        player->SetPosition(p.x + dx, p.y + dy, p.z + dz);
    }
}

EMSCRIPTEN_KEEPALIVE const char *SampWebGetDebugState() {
    CPlayerPed *player = FindPlayerPed();
    float hp = player ? player->m_nHealth : 0.0f;
    float ar = player ? player->m_nArmour : 0.0f;
    CVector pos = player ? player->GetPosition() : CVector(0, 0, 0);
    int wep = (player && player->GetWeapon()) ? static_cast<int>(player->GetWeapon()->m_eWeaponType) : 0;
    int ammo = (player && player->GetWeapon()) ? player->GetWeapon()->m_nAmmoTotal : 0;
    uint32_t movingObjs = 0;
    for (const auto &kv : gWorldObjs) if (kv.second.moving) ++movingObjs;

    std::string remotePedsJson = "[";
    bool first = true;
    for (const auto &kv : gRemotePeds) {
        char pbuf[160];
        std::snprintf(pbuf, sizeof(pbuf), "%s{\"id\":%u,\"veh\":%u,\"seat\":%u,\"spawned\":%d}",
                      first ? "" : ",", kv.first, kv.second.seatedVehicleId, kv.second.seatedSeatId,
                      kv.second.ped ? 1 : 0);
        remotePedsJson += pbuf;
        first = false;
    }
    remotePedsJson += "]";

    char buf[1536];
    std::snprintf(
        buf, sizeof(buf),
        "{\"state\":%d,\"playerId\":%u,\"hp\":%.1f,\"ar\":%.1f,\"x\":%.2f,\"y\":%.2f,\"z\":%.2f,"
        "\"frozen\":%d,\"vehId\":%u,\"seatId\":%u,\"weapon\":%d,\"ammo\":%d,"
        "\"cpActive\":%d,\"rcpActive\":%d,\"actors\":%u,\"attached\":%u,\"objects\":%u,"
        "\"movingObjs\":%u,\"moveObjCount\":%u,\"matCount\":%u,\"gangZones\":%zu,\"mapIcons\":%zu,"
        "\"textDraws\":%zu,\"audioActive\":%d,\"clientChecks\":%u,\"animCount\":%u,"
        "\"passengerRx\":%u,\"passengerTx\":%u,\"aimRx\":%u,\"bulletRx\":%u,\"bulletTx\":%u,"
        "\"gameTextCount\":%u,\"lastGameText\":\"%s\",\"customModels\":%u,\"customModelsTotal\":%zu,"
        "\"remotePeds\":%s}",
        static_cast<int>(gClient.state()), gClient.localPlayerId(), hp, ar, pos.x, pos.y, pos.z,
        gControlsFrozen ? 1 : 0, gLocalVehicleId, gLocalSeatId, wep, ammo,
        gCheckpoint.active ? 1 : 0, gRaceCheckpoint.active ? 1 : 0, gSpawnedActorCount, gSpawnedAttachedCount,
        gSpawnedObjectCount, movingObjs, gMoveObjectCount, gMaterialAppliedCount, gGangZones.size(),
        gMapIconBlips.size(), gTextDraws.size(), gAudioActive ? 1 : 0, gClientCheckCount, gAnimAppliedCount,
        gPassengerRxCount, gPassengerTxCount, gAimRxCount, gBulletRxCount, gBulletTxCount,
        gGameTextCount, JsonEscape(gLastGameText).c_str(), gLoadedCustomModelCount, gCustomModels.size(),
        remotePedsJson.c_str());
    gDebugJsonBuf = buf;
    return gDebugJsonBuf.c_str();
}

}  // extern "C"
