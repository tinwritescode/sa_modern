// Minimal SA-MP 0.3.7 / open.mp RakNet 3.62 client over abstract datagram transport
// (used with WebSocket <-> UDP relay in browser and direct UDP in native self-tests).
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace samp {

enum class ConnState {
    Disconnected,
    RequestingCookie,
    RequestingOpen,
    RequestingConnection,
    Connected,
    Joined,
    Spawned,
};

struct OnFootData {
    uint16_t lrKey = 0;
    uint16_t udKey = 0;
    uint16_t keys = 0;
    float pos[3] = {0, 0, 0};
    float quat[4] = {1, 0, 0, 0};  // w, x, y, z
    uint8_t health = 100;
    uint8_t armour = 0;
    uint8_t weapon = 0;
    uint8_t specialAction = 0;
    float vel[3] = {0, 0, 0};
    float surfOffset[3] = {0, 0, 0};
    uint16_t surfId = 0;
    uint16_t animId = 0;
    uint16_t animFlags = 0;
};

struct InCarData {
    uint16_t vehicleId = 0;
    uint16_t lrKey = 0;
    uint16_t udKey = 0;
    uint16_t keys = 0;
    float quat[4] = {1, 0, 0, 0};  // w, x, y, z
    float pos[3] = {0, 0, 0};
    float vel[3] = {0, 0, 0};
    float vehicleHealth = 1000.0f;
    uint8_t playerHealth = 100;
    uint8_t playerArmour = 0;
    uint8_t weapon = 0;
    uint8_t siren = 0;
    uint8_t landingGear = 0;
    uint16_t trailerId = 0;
    uint32_t hydraThrust = 0;
};

struct DialogInfo {
    int16_t id = -1;
    uint8_t style = 0;  // 0=MSGBOX, 1=INPUT, 2=LIST, 3=PASSWORD, 4=TABLIST, 5=TABLIST_HEADERS
    std::string title;
    std::string button1;
    std::string button2;
    std::string body;
};

struct RemotePlayer {
    uint16_t id = 0;
    std::string name;
    uint32_t color = 0xFFFFFFFF;
    uint32_t skin = 0;
    bool streamedIn = false;
    uint16_t vehicleId = 0;
    uint8_t seatId = 0;
    float pos[3] = {0, 0, 0};
    float angle = 0.0f;
    float vel[3] = {0, 0, 0};
    uint8_t health = 100;
    uint8_t armour = 0;
    uint8_t weapon = 0;
    uint8_t specialAction = 0;
    uint16_t animId = 0;
    uint16_t animFlags = 0;
    uint16_t keys = 0;
    uint32_t lastSyncMs = 0;
};

struct RemoteVehicle {
    uint16_t id = 0;
    uint32_t modelId = 411;
    float pos[3] = {0, 0, 0};
    float quat[4] = {1, 0, 0, 0};
    bool hasQuat = false;
    float angle = 0.0f;
    float vel[3] = {0, 0, 0};
    uint8_t color1 = 0;
    uint8_t color2 = 0;
    float health = 1000.0f;
    uint16_t driverId = 0xFFFF;
    uint8_t siren = 0;
};

struct SpawnInfo {
    bool valid = false;
    uint8_t team = 0;
    uint32_t skin = 0;
    float pos[3] = {2495.0f, -1686.0f, 13.8f};
    float angle = 0.0f;
};

struct WorldObject {
    uint16_t id = 0;
    uint32_t modelId = 0;
    float pos[3] = {0, 0, 0};
    float rot[3] = {0, 0, 0};  // degrees
    float drawDistance = 0.0f;
    uint16_t attachVehicleId = 0xFFFF;
    uint16_t attachObjectId = 0xFFFF;
    float attachOffset[3] = {0, 0, 0};
    float attachRot[3] = {0, 0, 0};
    bool attachSyncRot = false;
};

struct ObjectMaterial {
    uint16_t objectId = 0;
    uint8_t type = 0;  // 1 = texture/color, 2 = text
    uint8_t slot = 0;
    uint16_t modelId = 0;
    std::string txdName;
    std::string texName;
    uint32_t colorAbgr = 0;
    std::string text;
};

struct ObjectMoveData {
    uint16_t objectId = 0;
    float curPos[3] = {0, 0, 0};
    float targetPos[3] = {0, 0, 0};
    float speed = 0.0f;
    float targetRot[3] = {-1000.0f, -1000.0f, -1000.0f};
};

struct VehicleParams {
    uint16_t vehicleId = 0;
    uint8_t engine = 0;
    uint8_t lights = 0;
    uint8_t alarm = 0;
    uint8_t doors = 0;
    uint8_t bonnet = 0;
    uint8_t boot = 0;
    uint8_t objective = 0;
    uint8_t siren = 0;
    uint8_t doorDriver = 0;
    uint8_t doorPassenger = 0;
    uint8_t doorBackLeft = 0;
    uint8_t doorBackRight = 0;
    uint8_t windowDriver = 0;
    uint8_t windowPassenger = 0;
    uint8_t windowBackLeft = 0;
    uint8_t windowBackRight = 0;
};

struct VehicleDamage {
    uint16_t vehicleId = 0;
    uint32_t panels = 0;
    uint32_t doors = 0;
    uint8_t lights = 0;
    uint8_t tyres = 0;
};

struct AnimRequest {
    uint16_t entityId = 0;
    std::string lib;
    std::string name;
    float delta = 4.1f;
    bool loop = false;
    bool lockX = false;
    bool lockY = false;
    bool freeze = false;
    uint32_t timeMs = 0;
};

struct WorldActor {
    uint16_t id = 0;
    uint32_t skin = 0;
    float pos[3] = {0, 0, 0};
    float angle = 0.0f;
    float health = 100.0f;
    bool invulnerable = true;
};

struct AttachedObjectInfo {
    uint16_t playerId = 0;
    uint32_t index = 0;
    bool create = false;
    uint32_t modelId = 0;
    uint32_t bone = 0;
    float offset[3] = {0, 0, 0};
    float rot[3] = {0, 0, 0};
    float scale[3] = {1, 1, 1};
    uint32_t color1 = 0;
    uint32_t color2 = 0;
};

struct PassengerData {
    uint16_t playerId = 0;
    uint16_t vehicleId = 0;
    uint8_t seatId = 1;
    bool driveBy = false;
    bool cuffed = false;
    uint8_t weaponId = 0;
    uint8_t additionalKey = 0;
    uint8_t health = 100;
    uint8_t armour = 0;
    uint16_t lrKey = 0;
    uint16_t udKey = 0;
    uint16_t keys = 0;
    float pos[3] = {0, 0, 0};
};

struct AimData {
    uint16_t playerId = 0;
    uint8_t camMode = 4;
    float front[3] = {0, 1, 0};
    float camPos[3] = {0, 0, 0};
    float aimZ = 0.0f;
    uint8_t zoomWepState = 0;
    uint8_t aspectRatio = 0x55;
};

struct BulletData {
    uint16_t shooterId = 0;
    uint8_t hitType = 0;  // 0=NONE, 1=PLAYER, 2=VEHICLE, 3=OBJECT, 4=PLAYER_OBJECT
    uint16_t hitId = 0xFFFF;
    float origin[3] = {0, 0, 0};
    float hitPos[3] = {0, 0, 0};
    float offset[3] = {0, 0, 0};
    uint8_t weaponId = 0;
};

struct GangZoneInfo {
    int16_t id = 0;
    float minX = 0, minY = 0, maxX = 0, maxY = 0;
    uint32_t colorAbgr = 0;
};

struct MapIconInfo {
    uint8_t id = 0;
    float pos[3] = {0, 0, 0};
    uint8_t type = 0;
    uint32_t colorRgba = 0xFFFFFFFF;
    uint8_t style = 0;
};

struct TextDrawInfo {
    uint16_t id = 0;
    uint8_t flags = 0;
    float letterX = 0.4f, letterY = 1.0f;
    uint32_t letterColorAbgr = 0xFFFFFFFF;
    float textSizeX = 640.0f, textSizeY = 480.0f;
    uint32_t boxColorAbgr = 0;
    uint8_t shadow = 1;
    uint8_t outline = 0;
    uint32_t bgColorAbgr = 0xFF000000;
    uint8_t style = 1;
    uint8_t selectable = 0;
    float posX = 0.0f, posY = 0.0f;
    uint16_t model = 0;
    float rot[3] = {0, 0, 0};
    float zoom = 1.0f;
    int16_t color1 = -1, color2 = -1;
    std::string text;
};

struct RemovedBuilding {
    int32_t modelId = -1;
    float pos[3] = {0, 0, 0};
    float radius = 0.0f;
};

struct TextLabel3D {
    uint16_t id = 0;
    uint32_t color = 0xFFFFFFFF;
    float pos[3] = {0, 0, 0};
    float drawDistance = 40.0f;
    bool testLOS = false;
    uint16_t attachPlayerId = 0xFFFF;
    uint16_t attachVehicleId = 0xFFFF;
    std::string text;
};

struct WorldPickup {
    int32_t id = 0;
    int32_t modelId = 0;
    int32_t type = 0;
    float pos[3] = {0, 0, 0};
};

struct CustomModelDef {
    uint32_t poolId = 0;
    uint8_t type = 0;          // 1 = Skin, 2 = Object
    int32_t virtualWorld = -1;
    int32_t baseId = 0;
    int32_t newId = 0;
    uint32_t dffChecksum = 0;
    uint32_t txdChecksum = 0;
    uint32_t dffSize = 0;
    uint32_t txdSize = 0;
};

struct Callbacks {
    std::function<void(const uint8_t *data, size_t len)> sendRawDatagram;
    std::function<void(uint32_t rgba, const std::string &text)> onChatMessage;
    std::function<void(const std::string &status)> onStateChange;
    std::function<void(float x, float y, float z, float angle, bool hasAngle)> onLocalTeleport;
    std::function<void(uint32_t skin)> onLocalSkin;
    std::function<void(uint8_t weather)> onWeather;
    std::function<void(uint8_t hour, uint8_t minute)> onTime;
    std::function<void(const RemotePlayer &p)> onPlayerStreamIn;
    std::function<void(uint16_t playerId)> onPlayerStreamOut;
    std::function<void(const RemotePlayer &p)> onPlayerSync;
    std::function<void(const RemoteVehicle &v)> onVehicleStreamIn;
    std::function<void(uint16_t vehicleId)> onVehicleStreamOut;
    std::function<void(const RemotePlayer &driver, const RemoteVehicle &v)> onVehicleSync;
    std::function<void(uint16_t playerId, uint16_t vehicleId, uint8_t passenger)> onRemoteEnterVehicle;
    std::function<void(uint16_t playerId, uint16_t vehicleId)> onRemoteExitVehicle;
    std::function<void(uint16_t vehicleId, uint8_t seatId)> onPutLocalInVehicle;
    std::function<void(const DialogInfo &dlg)> onShowDialog;
    std::function<void(float x, float y, float z)> onCameraPos;
    std::function<void(float x, float y, float z)> onCameraLookAt;
    std::function<void()> onCameraBehind;
    std::function<void(bool isPos, float fx, float fy, float fz, float tx, float ty, float tz, uint32_t timeMs, uint8_t cut)> onInterpolateCamera;
    std::function<void(uint8_t interiorId)> onSetInterior;
    std::function<void(const WorldObject &obj)> onObjectCreate;
    std::function<void(uint16_t objectId, float x, float y, float z)> onObjectSetPos;
    std::function<void(uint16_t objectId, float rx, float ry, float rz)> onObjectSetRot;
    std::function<void(uint16_t objectId)> onObjectDestroy;
    std::function<void(const RemovedBuilding &rb)> onRemoveBuilding;
    std::function<void(const TextLabel3D &label)> onTextLabelShow;
    std::function<void(uint16_t labelId)> onTextLabelHide;
    std::function<void(const WorldPickup &pickup)> onPickupCreate;
    std::function<void(int32_t pickupId)> onPickupDestroy;
    std::function<void(const CustomModelDef &def)> onCustomModelDef;
    std::function<void(uint8_t fileType, uint32_t checksum, const std::string &url)> onCustomModelUrl;
    // Mốc 1: Gameplay, state, animations, dynamic objects, actors, passenger, attached, anticheat
    std::function<void(float x, float y, float z, float size)> onSetCheckpoint;
    std::function<void()> onDisableCheckpoint;
    std::function<void(uint8_t type, float x, float y, float z, float nx, float ny, float nz, float size)> onSetRaceCheckpoint;
    std::function<void()> onDisableRaceCheckpoint;
    std::function<void(bool controllable)> onToggleControllable;
    std::function<void(float health)> onSetPlayerHealth;
    std::function<void(float armour)> onSetPlayerArmour;
    std::function<void(uint16_t vehicleId, float health)> onSetVehicleHealth;
    std::function<void()> onRemoveFromVehicle;
    std::function<void(const VehicleParams &params)> onSetVehicleParams;
    std::function<void(uint32_t style, uint32_t timeMs, const std::string &text)> onGameText;
    std::function<void(const AnimRequest &anim)> onApplyAnimation;
    std::function<void(uint16_t playerId)> onClearAnimations;
    std::function<void(uint8_t action)> onSetSpecialAction;
    std::function<void(const ObjectMoveData &mv)> onMoveObject;
    std::function<void(uint16_t objectId)> onStopObject;
    std::function<void(const ObjectMaterial &mat)> onSetObjectMaterial;
    std::function<void(uint16_t objectId, uint16_t playerId, float ox, float oy, float oz, float rx, float ry, float rz)> onAttachObjectToPlayer;
    std::function<void(const WorldActor &actor)> onActorShow;
    std::function<void(uint16_t actorId)> onActorHide;
    std::function<void(const AnimRequest &anim)> onActorApplyAnim;
    std::function<void(uint16_t actorId)> onActorClearAnim;
    std::function<void(const PassengerData &ps)> onPassengerSync;
    std::function<void(const AttachedObjectInfo &ao)> onAttachedObject;
    std::function<void(uint8_t type, uint32_t addr, uint16_t offset, uint16_t count)> onClientCheck;
    // Mốc 2: Combat / PvP & Auxiliaries
    std::function<void(uint32_t weaponId, uint32_t ammo)> onGiveWeapon;
    std::function<void()> onResetWeapons;
    std::function<void(uint32_t weaponId)> onSetArmedWeapon;
    std::function<void(const AimData &aim)> onAimSync;
    std::function<void(const BulletData &bullet)> onBulletSync;
    std::function<void(const std::string &url, float x, float y, float z, float dist, bool usePos)> onPlayAudioStream;
    std::function<void()> onStopAudioStream;
    std::function<void(const VehicleDamage &dmg)> onVehicleDamageStatus;
    std::function<void(const GangZoneInfo &gz)> onGangZoneShow;
    std::function<void(int16_t id)> onGangZoneHide;
    std::function<void(int16_t id, uint32_t colorAbgr)> onGangZoneFlash;
    std::function<void(int16_t id)> onGangZoneStopFlash;
    std::function<void(const MapIconInfo &icon)> onMapIconSet;
    std::function<void(uint8_t id)> onMapIconRemove;
    std::function<void(const TextDrawInfo &td)> onTextDrawShow;
    std::function<void(uint16_t id)> onTextDrawHide;
    std::function<void(uint16_t id, const std::string &text)> onTextDrawSetString;
    std::function<void(uint8_t rpcId)> onUnhandledRpc;
};

// Pure crypto helpers exposed for unit testing.
bool EncryptSampDatagram(const uint8_t *src, size_t len, uint16_t serverPort, uint8_t *out);
bool GenerateSampAuthResponse(const char *challenge, size_t len, char out[41]);

class RakNetClient {
public:
    void setCallbacks(Callbacks cb) { cb_ = std::move(cb); }

    void connect(const std::string &nickname, uint16_t serverPort, const std::string &password = "", bool useDL = false);
    void disconnect();

    // Feed one raw incoming UDP datagram received from WebSocket relay (or UDP socket).
    void onRawDatagram(const uint8_t *data, size_t len, uint32_t nowMs);

    // Periodic tick (handles handshake retries, ACKs, keepalive pings).
    void tick(uint32_t nowMs);

    // Gameplay outbound APIs (active once state() >= ConnState::Spawned).
    void sendOnFootSync(const OnFootData &sync);
    void sendInCarSync(const InCarData &sync);
    void sendPassengerSync(const PassengerData &sync);
    void sendAimSync(const AimData &aim);
    void sendBulletSync(const BulletData &bullet);
    void sendGiveTakeDamage(bool taking, uint16_t playerId, float damage, uint32_t weaponId, uint32_t bodyPart);
    void sendClientCheckResponse(uint8_t type, uint32_t addr, uint8_t result);
    void sendVehicleDamageStatus(const VehicleDamage &dmg);
    void sendEnterVehicle(uint16_t vehicleId, uint8_t passenger = 0);
    void sendExitVehicle(uint16_t vehicleId);
    void sendDialogResponse(int16_t dialogId, uint8_t response, int16_t listItem, const std::string &inputText);
    void sendPickedUpPickup(int32_t pickupId);
    void sendChat(const std::string &text);
    void sendCommand(const std::string &cmd);
    void requestClass(uint16_t classId);
    void requestSpawn();
    void sendSpawn();

    ConnState state() const { return state_; }
    uint16_t localPlayerId() const { return localPlayerId_; }
    const std::string &nickname() const { return nickname_; }
    const SpawnInfo &spawnInfo() const { return spawnInfo_; }
    const std::map<uint16_t, RemotePlayer> &players() const { return players_; }
    const std::map<uint16_t, RemoteVehicle> &vehicles() const { return vehicles_; }
    const std::map<uint8_t, uint32_t> &rpcStats() const { return rpcCounts_; }
    uint32_t customModelCount() const { return customModelCount_; }

private:
    struct SplitAssembly {
        uint32_t count = 0;
        uint32_t received = 0;
        std::vector<std::vector<uint8_t>> chunks;
    };

    void setState(ConnState s, const char *label);
    void sendEncrypted(const uint8_t *plain, size_t len);
    void sendOpenConnRequest(uint16_t cookie);
    void sendPacket(const uint8_t *payload, size_t bitLen, uint8_t reliability, uint8_t channel = 0);
    void sendRpc(uint8_t rpcId, const uint8_t *payload, size_t bitLen);
    void flushAcks();
    void handleInternalMessage(const uint8_t *data, size_t bitLen, uint32_t nowMs);
    void handleRpc(uint8_t rpcId, const uint8_t *data, size_t bitLen, uint32_t nowMs);
    void handleFootSync(const uint8_t *data, size_t bitLen, uint32_t nowMs);
    void handleVehicleSync(const uint8_t *data, size_t bitLen, uint32_t nowMs);
    void handlePassengerSync(const uint8_t *data, size_t bitLen, uint32_t nowMs);
    void handleAimSync(const uint8_t *data, size_t bitLen, uint32_t nowMs);
    void handleBulletSync(const uint8_t *data, size_t bitLen, uint32_t nowMs);

    Callbacks cb_;
    ConnState state_ = ConnState::Disconnected;
    std::string nickname_ = "WebPlayer";
    std::string password_;
    uint16_t serverPort_ = 7777;
    uint16_t cookie_ = 0;
    uint16_t localPlayerId_ = 0;
    uint32_t challenge_ = 0;
    uint16_t nextMsgNum_ = 0;
    uint16_t nextOrderIdx_[32] = {};
    uint32_t lastHandshakeMs_ = 0;
    uint32_t lastPingMs_ = 0;
    uint32_t lastAckFlushMs_ = 0;
    bool useDL_ = false;
    bool finishDownloadSent_ = false;
    bool spectating_ = false;
    uint32_t initGameMs_ = 0;
    uint32_t customModelCount_ = 0;
    uint32_t lastModelReqMs_ = 0;
    bool spawnRequested_ = false;
    SpawnInfo spawnInfo_;
    std::vector<uint16_t> pendingAcks_;
    std::map<uint16_t, SplitAssembly> splitPackets_;
    std::map<uint16_t, RemotePlayer> players_;
    std::map<uint16_t, RemoteVehicle> vehicles_;
    std::map<uint8_t, uint32_t> rpcCounts_;
    std::set<uint32_t> requestedDffs_;
    std::set<uint32_t> requestedTxds_;
};

}  // namespace samp
