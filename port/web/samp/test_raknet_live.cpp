// Self-check for SA-MP / open.mp RakNet client (Mốc 1 + Mốc 2):
// 1. Offline unit tests (SHA-1 auth vectors, BitStream, EncryptSampDatagram).
// 2. Optional live test (--live <udp_port>) connecting two clients to a real omp-server
//    running poc2_gm.amx and verifying EVERY Mốc 1 + Mốc 2 RPC & Sync packet end-to-end.
#include "raknet_client.h"
#include "samp_bitstream.h"

#include <arpa/inet.h>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

static uint32_t nowMs() {
    using namespace std::chrono;
    static const auto t0 = steady_clock::now();
    return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now() - t0).count());
}

static void runUnitTests() {
    char resp[41];
    assert(samp::GenerateSampAuthResponse("6C407EC29DE59E2", 15, resp));
    assert(std::strcmp(resp, "D9412F235647BAA582089C6F66817F8B8811C057") == 0);
    assert(samp::GenerateSampAuthResponse("277C2AD934406F33", 16, resp));
    assert(std::strcmp(resp, "132770E4744F6E78F2CBB4D3F3638EC05D7EA79D") == 0);

    samp::BitStream bs;
    bs.writeBit(true);
    bs.writeCompressedU16(0);
    bs.writeCompressedU16(12);
    bs.writeCompressedU16(4096);
    bs.writeCompressedU32(123456);
    bs.write(uint16_t(5));
    bs.writeBits(reinterpret_cast<const uint8_t *>("hello"), 40, true);
    samp::BitStream rd(bs.data(), bs.bytesUsed());
    bool b = false;
    uint16_t a = 99, c = 99, d = 99;
    uint32_t e = 0;
    std::string s16;
    assert(rd.readBit(b) && b == true);
    assert(rd.readCompressedU16(a) && a == 0);
    assert(rd.readCompressedU16(c) && c == 12);
    assert(rd.readCompressedU16(d) && d == 4096);
    assert(rd.readCompressedU32(e) && e == 123456);
    assert(rd.readDynStr16(s16) && s16 == "hello");

    uint8_t plain[3] = {24, 0, 0};
    uint8_t enc[8] = {};
    assert(samp::EncryptSampDatagram(plain, 3, 7777, enc));
    assert(enc[0] == (24 & 0xAA));
    std::printf("[PASS] Unit tests: SHA-1 auth vectors, BitStream (incl. DynStr16), EncryptSampDatagram\n");
}

static int makeUdpSocket(uint16_t targetPort) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    assert(fd >= 0);
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(targetPort);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    assert(connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0);
    return fd;
}

struct LiveFlags {
    bool chatB = false;
    bool posA = false;
    bool dialogA = false;
    bool inCarB = false;
    bool passengerA = false;
    bool aSawB = false;
    bool bSawA = false;
    bool syncAToB = false;
    int vehCountA = 0;
    // Mốc 1
    bool cpA = false;
    bool rcpA = false;
    bool disableCpA = false;
    bool freezeA = false;
    bool unfreezeA = false;
    bool setHpA = false;
    bool setArA = false;
    bool setVehHpA = false;
    bool removeFromVehB = false;
    bool vehParamsA = false;
    bool gameTextA = false;
    bool animA = false;
    bool clearAnimA = false;
    bool specialActA = false;
    bool moveObjA = false;
    bool matObjA = false;
    bool actorA = false;
    bool attachedObjA = false;
    bool clientCheckRxA = false;
    bool clientCheckAckA = false;
    // Mốc 2
    bool giveWepA = false;
    bool setArmedA = false;
    bool resetWepA = false;
    bool aimSyncB = false;
    bool bulletSyncB = false;
    bool pvpDamageB = false;
    bool audioPlayA = false;
    bool audioStopA = false;
    bool vehAttachObjA = false;
    bool vehDamageA = false;
    bool gangZoneShowA = false;
    bool gangZoneFlashA = false;
    bool mapIconA = false;
    bool textDrawShowA = false;
    bool textDrawTextA = false;
};

int main(int argc, char **argv) {
    runUnitTests();
    if (argc < 3 || std::strcmp(argv[1], "--live") != 0) {
        return 0;
    }

    uint16_t port = static_cast<uint16_t>(std::atoi(argv[2]));
    int fdA = makeUdpSocket(port);
    int fdB = makeUdpSocket(port);

    samp::RakNetClient cliA, cliB;
    LiveFlags f;

    auto setup = [&](samp::RakNetClient &cli, int fd, const char *tag) {
        bool isA = (std::strcmp(tag, "A") == 0);
        samp::Callbacks cb;
        cb.sendRawDatagram = [fd](const uint8_t *d, size_t n) { send(fd, d, n, 0); };
        cb.onStateChange = [tag](const std::string &s) { std::printf("[%s] state: %s\n", tag, s.c_str()); };
        cb.onChatMessage = [tag, isA, &f](uint32_t, const std::string &m) {
            std::printf("[%s] chat: %s\n", tag, m.c_str());
            if (!isA && m.find("Hello open.mp from Web M1M2") != std::string::npos) f.chatB = true;
            if (isA && m.find("[/pos]") != std::string::npos) f.posA = true;
            if (isA && m.find("Dang nhap thanh cong") != std::string::npos) f.dialogA = true;
            if (isA && m.find("[ClientCheck] ") != std::string::npos) f.clientCheckAckA = true;
            if (!isA && m.find("[PvP] ") != std::string::npos) f.pvpDamageB = true;
        };
        cb.onShowDialog = [&cli](const samp::DialogInfo &dlg) {
            if (dlg.id == 100 && dlg.body.find("GTAVLC") != std::string::npos) {
                cli.sendDialogResponse(dlg.id, 1, -1, "secret123");
            }
        };
        cb.onVehicleSync = [isA, &f](const samp::RemotePlayer &, const samp::RemoteVehicle &v) {
            if (!isA && v.id == 1 && v.pos[0] > 2490.0f) f.inCarB = true;
        };
        cb.onPassengerSync = [isA, &f](const samp::PassengerData &ps) {
            std::printf("[%s] PassengerSync pid=%u vid=%u seat=%u hp=%u ar=%u\n",
                        isA ? "A" : "B", ps.playerId, ps.vehicleId, ps.seatId, ps.health, ps.armour);
            if (isA && ps.vehicleId == 1 && ps.seatId == 1) f.passengerA = true;
        };
        cb.onPlayerStreamIn = [isA, &f](const samp::RemotePlayer &) {
            if (isA) f.aSawB = true; else f.bSawA = true;
        };
        cb.onPlayerSync = [isA, &f](const samp::RemotePlayer &p) {
            if (!isA && p.pos[0] > 2496.0f) f.syncAToB = true;
        };
        cb.onVehicleStreamIn = [isA, &f](const samp::RemoteVehicle &) {
            if (isA) f.vehCountA++;
        };
        cb.onObjectCreate = [isA, &f](const samp::WorldObject &o) {
            if (isA && o.attachVehicleId == 1) f.vehAttachObjA = true;
        };
        cb.onSetCheckpoint = [isA, &f](float, float, float, float sz) {
            if (isA && sz >= 3.5f) f.cpA = true;
        };
        cb.onSetRaceCheckpoint = [isA, &f](uint8_t, float, float, float, float, float, float, float sz) {
            if (isA && sz >= 4.5f) f.rcpA = true;
        };
        cb.onDisableCheckpoint = [isA, &f]() { if (isA) f.disableCpA = true; };
        cb.onToggleControllable = [isA, &f](bool c) {
            if (isA) { if (!c) f.freezeA = true; else f.unfreezeA = true; }
        };
        cb.onSetPlayerHealth = [isA, &f](float hp) {
            if (isA && std::fabs(hp - 77.0f) < 1.0f) f.setHpA = true;
        };
        cb.onSetPlayerArmour = [isA, &f](float ar) {
            if (isA && std::fabs(ar - 42.0f) < 1.0f) f.setArA = true;
        };
        cb.onSetVehicleHealth = [isA, &f](uint16_t vid, float hp) {
            if (isA && vid == 1 && std::fabs(hp - 888.0f) < 1.0f) f.setVehHpA = true;
        };
        cb.onRemoveFromVehicle = [isA, &f]() { if (!isA) f.removeFromVehB = true; };
        cb.onSetVehicleParams = [isA, &f](const samp::VehicleParams &p) {
            if (isA && p.vehicleId == 1 && p.engine == 1 && p.lights == 1) f.vehParamsA = true;
        };
        cb.onGameText = [isA, &f](uint32_t, uint32_t, const std::string &t) {
            if (isA && t.find("MOC 1") != std::string::npos) f.gameTextA = true;
        };
        cb.onApplyAnimation = [isA, &f](const samp::AnimRequest &a) {
            if (isA && a.lib == "PED" && a.name == "handsup") f.animA = true;
        };
        cb.onClearAnimations = [isA, &f](uint16_t) { if (isA) f.clearAnimA = true; };
        cb.onSetSpecialAction = [isA, &f](uint8_t act) { if (isA && act == 10) f.specialActA = true; };
        cb.onMoveObject = [isA, &f](const samp::ObjectMoveData &mv) {
            if (isA && mv.speed > 1.0f) f.moveObjA = true;
        };
        cb.onSetObjectMaterial = [isA, &f](const samp::ObjectMaterial &m) {
            if (isA && m.type == 1 && m.modelId == 19341) f.matObjA = true;
        };
        cb.onActorShow = [isA, &f](const samp::WorldActor &a) {
            if (isA && a.skin == 105) f.actorA = true;
        };
        cb.onAttachedObject = [isA, &f](const samp::AttachedObjectInfo &ao) {
            if (isA && ao.create && ao.modelId == 1210) f.attachedObjA = true;
        };
        cb.onClientCheck = [isA, &cli, &f](uint8_t type, uint32_t addr, uint16_t, uint16_t) {
            if (isA) f.clientCheckRxA = true;
            cli.sendClientCheckResponse(type, addr, 0);
        };
        cb.onGiveWeapon = [isA, &f](uint32_t wep, uint32_t ammo) {
            if (isA && wep == 24 && ammo == 50) f.giveWepA = true;
        };
        cb.onSetArmedWeapon = [isA, &f](uint32_t wep) { if (isA && wep == 24) f.setArmedA = true; };
        cb.onResetWeapons = [isA, &f]() { if (isA) f.resetWepA = true; };
        cb.onAimSync = [isA, &f](const samp::AimData &) { if (!isA) f.aimSyncB = true; };
        cb.onBulletSync = [isA, &f](const samp::BulletData &b) {
            std::printf("[%s] BulletSync shooter=%u hitType=%u hitId=%u wep=%u\n",
                        isA ? "A" : "B", b.shooterId, b.hitType, b.hitId, b.weaponId);
            if (!isA && b.weaponId == 24) f.bulletSyncB = true;
        };
        cb.onPlayAudioStream = [isA, &f](const std::string &u, float, float, float, float, bool) {
            if (isA && u.find("stream.mp3") != std::string::npos) f.audioPlayA = true;
        };
        cb.onStopAudioStream = [isA, &f]() { if (isA) f.audioStopA = true; };
        cb.onVehicleDamageStatus = [isA, &f](const samp::VehicleDamage &d) {
            if (isA && d.vehicleId == 1 && d.panels == 1 && d.doors == 2) f.vehDamageA = true;
        };
        cb.onGangZoneShow = [isA, &f](const samp::GangZoneInfo &) { if (isA) f.gangZoneShowA = true; };
        cb.onGangZoneFlash = [isA, &f](int16_t, uint32_t) { if (isA) f.gangZoneFlashA = true; };
        cb.onMapIconSet = [isA, &f](const samp::MapIconInfo &ic) { if (isA && ic.type == 52) f.mapIconA = true; };
        cb.onTextDrawShow = [isA, &f](const samp::TextDrawInfo &td) {
            if (isA && td.text.find("GTAVLC") != std::string::npos) f.textDrawShowA = true;
        };
        cb.onTextDrawSetString = [isA, &f](uint16_t, const std::string &t) {
            if (isA && t.find("LIVE") != std::string::npos) f.textDrawTextA = true;
        };
        cli.setCallbacks(std::move(cb));
    };

    setup(cliA, fdA, "A");
    setup(cliB, fdB, "B");
    cliA.connect("Player_Chrome", port);
    cliB.connect("Player_Safari", port);

    int phase = 0;
    uint32_t start = nowMs();
    uint32_t lastSync = 0;
    uint32_t lastAim = 0;
    uint32_t phaseMs = 0;
    bool inCar = false;
    bool bPassenger = false;

    while (nowMs() - start < 14000) {
        uint32_t t = nowMs();
        uint8_t buf[2048];
        for (;;) {
            ssize_t n = recv(fdA, buf, sizeof(buf), 0);
            if (n <= 0) break;
            cliA.onRawDatagram(buf, static_cast<size_t>(n), t);
        }
        for (;;) {
            ssize_t n = recv(fdB, buf, sizeof(buf), 0);
            if (n <= 0) break;
            cliB.onRawDatagram(buf, static_cast<size_t>(n), t);
        }
        cliA.tick(t);
        cliB.tick(t);

        if (cliA.state() == samp::ConnState::Spawned && cliB.state() == samp::ConnState::Spawned) {
            if (phase == 0) { phase = 1; phaseMs = t; }

            if (t - lastSync >= 50) {
                lastSync = t;
                if (inCar) {
                    samp::InCarData ic;
                    ic.vehicleId = 1;
                    ic.pos[0] = 2492.5f; ic.pos[1] = -1673.0f; ic.pos[2] = 13.5f;
                    ic.vel[0] = 0.25f;
                    cliA.sendInCarSync(ic);
                } else {
                    samp::OnFootData sA;
                    sA.pos[0] = 2497.5f; sA.pos[1] = -1685.0f; sA.pos[2] = 13.8f;
                    sA.weapon = 24;
                    cliA.sendOnFootSync(sA);
                }
                if (bPassenger) {
                    samp::PassengerData ps;
                    ps.vehicleId = 1;
                    ps.seatId = 1;
                    ps.health = 100;
                    ps.armour = 65;
                    ps.pos[0] = 2492.5f; ps.pos[1] = -1673.0f; ps.pos[2] = 13.5f;
                    cliB.sendPassengerSync(ps);
                } else {
                    samp::OnFootData sB;
                    sB.pos[0] = 2498.5f; sB.pos[1] = -1686.0f; sB.pos[2] = 13.8f;
                    cliB.sendOnFootSync(sB);
                }
            }
            if (t - lastAim >= 150) {
                lastAim = t;
                samp::AimData aim;
                aim.camMode = 7;
                aim.front[0] = 1.0f; aim.front[1] = 0.0f; aim.front[2] = 0.0f;
                aim.camPos[0] = 2497.0f; aim.camPos[1] = -1685.0f; aim.camPos[2] = 14.4f;
                cliA.sendAimSync(aim);
            }

            if (phase == 1 && t - phaseMs > 600) {
                phase = 2; phaseMs = t;
                cliA.sendChat("Hello open.mp from Web M1M2!");
                cliA.sendCommand("/pos");
                cliA.sendCommand("/login");
                cliA.sendCommand("/m1m2");
                cliA.sendCommand("/rcp");
                cliA.sendCommand("/freeze");
                cliA.sendCommand("/hp");
                cliA.sendCommand("/anim");
                cliA.sendCommand("/gate");
                cliA.sendCommand("/wep");
                cliA.sendCommand("/audio");
            } else if (phase == 2 && t - phaseMs > 900) {
                phase = 3; phaseMs = t;
                // Shoot from A -> B while on foot!
                samp::BulletData b;
                b.hitType = 1;
                b.hitId = cliB.localPlayerId();
                b.origin[0] = 2497.5f; b.origin[1] = -1685.0f; b.origin[2] = 14.3f;
                b.hitPos[0] = 2498.5f; b.hitPos[1] = -1686.0f; b.hitPos[2] = 14.1f;
                b.offset[0] = 0.0f; b.offset[1] = 0.0f; b.offset[2] = 0.3f;
                b.weaponId = 24;
                cliA.sendBulletSync(b);
                cliA.sendGiveTakeDamage(false, cliB.localPlayerId(), 35.0f, 24, 3);
                // Toggle states & enter vehicle together (driver A + passenger B)
                cliA.sendCommand("/nocp");
                cliA.sendCommand("/unfreeze");
                cliA.sendCommand("/clearanim");
                cliA.sendCommand("/stopaudio");
                cliA.sendCommand("/resetwep");
                cliA.sendCommand("/car");
                cliB.sendCommand("/pass");
                inCar = true;
                bPassenger = true;
                cliA.sendEnterVehicle(1, 0);
                cliB.sendEnterVehicle(1, 1);
            } else if (phase == 3 && t - phaseMs > 1200) {
                phase = 4; phaseMs = t;
                cliB.sendCommand("/eject");
            }
        }

        bool allDone = f.chatB && f.posA && f.dialogA && f.inCarB && f.passengerA &&
                       f.aSawB && f.bSawA && f.syncAToB && f.vehCountA >= 3 &&
                       f.cpA && f.rcpA && f.disableCpA && f.freezeA && f.unfreezeA &&
                       f.setHpA && f.setArA && f.setVehHpA && f.removeFromVehB &&
                       f.vehParamsA && f.gameTextA && f.animA && f.clearAnimA && f.specialActA &&
                       f.moveObjA && f.matObjA && f.actorA && f.attachedObjA &&
                       f.clientCheckRxA && f.clientCheckAckA &&
                       f.giveWepA && f.setArmedA && f.resetWepA &&
                       f.aimSyncB && f.bulletSyncB && f.pvpDamageB &&
                       f.audioPlayA && f.audioStopA && f.vehAttachObjA && f.vehDamageA &&
                       f.gangZoneShowA && f.gangZoneFlashA && f.mapIconA &&
                       f.textDrawShowA && f.textDrawTextA;
        if (allDone) break;
        usleep(10000);
    }

    cliA.disconnect();
    cliB.disconnect();
    close(fdA);
    close(fdB);

    std::printf(
        "M1: cp=%d rcp=%d nocp=%d frz=%d unfrz=%d hp=%d ar=%d vhp=%d eject=%d vpar=%d gt=%d anim=%d clranim=%d sa=%d move=%d mat=%d act=%d att=%d pass=%d ccRx=%d ccAck=%d\n"
        "M2: wep=%d arm=%d rst=%d aim=%d bul=%d dmg=%d aud=%d stopAud=%d vatt=%d vdmg=%d gz=%d gzf=%d icon=%d td=%d tdTxt=%d\n"
        "Core: chatB=%d posA=%d dlg=%d inCar=%d aSawB=%d bSawA=%d syncAToB=%d vehA=%d\n",
        f.cpA, f.rcpA, f.disableCpA, f.freezeA, f.unfreezeA, f.setHpA, f.setArA, f.setVehHpA,
        f.removeFromVehB, f.vehParamsA, f.gameTextA, f.animA, f.clearAnimA, f.specialActA,
        f.moveObjA, f.matObjA, f.actorA, f.attachedObjA, f.passengerA, f.clientCheckRxA, f.clientCheckAckA,
        f.giveWepA, f.setArmedA, f.resetWepA, f.aimSyncB, f.bulletSyncB, f.pvpDamageB,
        f.audioPlayA, f.audioStopA, f.vehAttachObjA, f.vehDamageA, f.gangZoneShowA, f.gangZoneFlashA,
        f.mapIconA, f.textDrawShowA, f.textDrawTextA,
        f.chatB, f.posA, f.dialogA, f.inCarB, f.aSawB, f.bSawA, f.syncAToB, f.vehCountA);

    assert(f.chatB && f.posA && f.dialogA && f.inCarB && f.passengerA);
    assert(f.aSawB && f.bSawA && f.syncAToB && f.vehCountA >= 3);
    assert(f.cpA && f.rcpA && f.disableCpA && f.freezeA && f.unfreezeA);
    assert(f.setHpA && f.setArA && f.setVehHpA && f.removeFromVehB && f.vehParamsA && f.gameTextA);
    assert(f.animA && f.clearAnimA && f.specialActA && f.moveObjA && f.matObjA);
    assert(f.actorA && f.attachedObjA && f.clientCheckRxA && f.clientCheckAckA);
    assert(f.giveWepA && f.setArmedA && f.resetWepA && f.aimSyncB && f.bulletSyncB && f.pvpDamageB);
    assert(f.audioPlayA && f.audioStopA && f.vehAttachObjA && f.vehDamageA);
    assert(f.gangZoneShowA && f.gangZoneFlashA && f.mapIconA && f.textDrawShowA && f.textDrawTextA);
    std::printf("[PASS] Live 2-client open.mp Mốc 1 + Mốc 2 full protocol verification passed (43/43 checks)!\n");
    return 0;
}
