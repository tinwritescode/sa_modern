// Self-check for SA-MP / open.mp RakNet client:
// 1. Offline unit tests (SHA-1 auth vector from openmultiplayer/RakNet, encryption, BitStream).
// 2. Optional live test (--live <udp_port>) connecting two clients to a real omp-server.
#include "raknet_client.h"
#include "samp_bitstream.h"

#include <arpa/inet.h>
#include <cassert>
#include <chrono>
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
    // Authoritative AuthTable[0] vector from openmultiplayer/RakNet/SAMPRakNet.cpp
    char resp[41];
    assert(samp::GenerateSampAuthResponse("6C407EC29DE59E2", 15, resp));
    assert(std::strcmp(resp, "D9412F235647BAA582089C6F66817F8B8811C057") == 0);

    // Authoritative AuthTable[1] vector
    assert(samp::GenerateSampAuthResponse("277C2AD934406F33", 16, resp));
    assert(std::strcmp(resp, "132770E4744F6E78F2CBB4D3F3638EC05D7EA79D") == 0);

    // BitStream compressed U16 / U32 round-trip
    samp::BitStream bs;
    bs.writeBit(true);
    bs.writeCompressedU16(0);
    bs.writeCompressedU16(12);
    bs.writeCompressedU16(4096);
    bs.writeCompressedU32(123456);
    samp::BitStream rd(bs.data(), bs.bytesUsed());
    bool b = false;
    uint16_t a = 99, c = 99, d = 99;
    uint32_t e = 0;
    assert(rd.readBit(b) && b == true);
    assert(rd.readCompressedU16(a) && a == 0);
    assert(rd.readCompressedU16(c) && c == 12);
    assert(rd.readCompressedU16(d) && d == 4096);
    assert(rd.readCompressedU32(e) && e == 123456);

    // Encryption check (checksum + length)
    uint8_t plain[3] = {24, 0, 0};
    uint8_t enc[8] = {};
    assert(samp::EncryptSampDatagram(plain, 3, 7777, enc));
    assert(enc[0] == (24 & 0xAA));
    std::printf("[PASS] Unit tests: SHA-1 auth vectors, BitStream, EncryptSampDatagram\n");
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

int main(int argc, char **argv) {
    runUnitTests();
    if (argc < 3 || std::strcmp(argv[1], "--live") != 0) {
        return 0;
    }

    uint16_t port = static_cast<uint16_t>(std::atoi(argv[2]));
    int fdA = makeUdpSocket(port);
    int fdB = makeUdpSocket(port);

    samp::RakNetClient cliA, cliB;
    bool chatReceivedByB = false;
    bool posReplyReceivedByA = false;
    bool dialogShownAndAccepted = false;
    bool inCarSyncFromAToB = false;
    bool aSawB = false, bSawA = false;
    bool syncFromAToB = false;
    int vehCountA = 0;

    auto setup = [&](samp::RakNetClient &cli, int fd, const char *tag) {
        samp::Callbacks cb;
        cb.sendRawDatagram = [fd](const uint8_t *d, size_t n) { send(fd, d, n, 0); };
        cb.onStateChange = [tag](const std::string &s) { std::printf("[%s] state: %s\n", tag, s.c_str()); };
        cb.onChatMessage = [tag, &chatReceivedByB, &posReplyReceivedByA, &dialogShownAndAccepted](uint32_t, const std::string &m) {
            std::printf("[%s] chat: %s\n", tag, m.c_str());
            if (std::strcmp(tag, "B") == 0 && m.find("Hello open.mp from Web PoC2") != std::string::npos)
                chatReceivedByB = true;
            if (std::strcmp(tag, "A") == 0 && m.find("[/pos]") != std::string::npos)
                posReplyReceivedByA = true;
            if (std::strcmp(tag, "A") == 0 && m.find("Dang nhap thanh cong") != std::string::npos)
                dialogShownAndAccepted = true;
        };
        cb.onShowDialog = [tag, &cli](const samp::DialogInfo &dlg) {
            std::printf("[%s] dialog id=%d style=%u title=%s body=%s\n",
                        tag, dlg.id, dlg.style, dlg.title.c_str(), dlg.body.c_str());
            if (dlg.id == 100 && dlg.body.find("GTAVLC") != std::string::npos) {
                cli.sendDialogResponse(dlg.id, 1, -1, "secret123");
            }
        };
        cb.onVehicleSync = [tag, &inCarSyncFromAToB](const samp::RemotePlayer &p, const samp::RemoteVehicle &v) {
            if (std::strcmp(tag, "B") == 0 && v.id == 1 && v.pos[0] > 2490.0f) {
                std::printf("[%s] in-car sync driver=%u veh=%u pos=(%.1f, %.1f, %.1f)\n",
                            tag, p.id, v.id, v.pos[0], v.pos[1], v.pos[2]);
                inCarSyncFromAToB = true;
            }
        };
        cb.onPlayerStreamIn = [tag, &aSawB, &bSawA](const samp::RemotePlayer &p) {
            std::printf("[%s] stream-in player %u (%s) skin=%u at (%.1f, %.1f, %.1f)\n",
                        tag, p.id, p.name.c_str(), p.skin, p.pos[0], p.pos[1], p.pos[2]);
            if (std::strcmp(tag, "A") == 0) aSawB = true;
            if (std::strcmp(tag, "B") == 0) bSawA = true;
        };
        cb.onPlayerSync = [tag, &syncFromAToB](const samp::RemotePlayer &p) {
            if (std::strcmp(tag, "B") == 0 && p.pos[0] > 2496.0f) syncFromAToB = true;
        };
        cb.onVehicleStreamIn = [tag, &vehCountA](const samp::RemoteVehicle &v) {
            if (std::strcmp(tag, "A") == 0) vehCountA++;
            std::printf("[%s] stream-in vehicle %u model=%u at (%.1f, %.1f, %.1f)\n",
                        tag, v.id, v.modelId, v.pos[0], v.pos[1], v.pos[2]);
        };
        cli.setCallbacks(std::move(cb));
    };

    setup(cliA, fdA, "A");
    setup(cliB, fdB, "B");
    cliA.connect("Player_Chrome", port);
    cliB.connect("Player_Safari", port);

    bool sentChat = false;
    bool enteredCar = false;
    uint32_t start = nowMs();
    uint32_t lastSync = 0;
    while (nowMs() - start < 9000) {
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
            if (t - lastSync >= 50) {
                lastSync = t;
                if (enteredCar) {
                    samp::InCarData ic;
                    ic.vehicleId = 1;
                    ic.pos[0] = 2492.5f; ic.pos[1] = -1673.0f; ic.pos[2] = 13.5f;
                    ic.vel[0] = 0.25f;
                    cliA.sendInCarSync(ic);
                } else {
                    samp::OnFootData sA;
                    sA.pos[0] = 2497.5f; sA.pos[1] = -1685.0f; sA.pos[2] = 13.8f;
                    cliA.sendOnFootSync(sA);
                }
                samp::OnFootData sB;
                sB.pos[0] = 2498.5f; sB.pos[1] = -1686.0f; sB.pos[2] = 13.8f;
                cliB.sendOnFootSync(sB);
            }
            if (!sentChat && t - start > 1500) {
                sentChat = true;
                cliA.sendChat("Hello open.mp from Web PoC2!");
                cliA.sendCommand("/pos");
                cliA.sendCommand("/login");
            }
            if (!enteredCar && syncFromAToB && t - start > 2200) {
                enteredCar = true;
                cliA.sendEnterVehicle(1, 0);
            }
        }
        if (chatReceivedByB && posReplyReceivedByA && dialogShownAndAccepted &&
            inCarSyncFromAToB && aSawB && bSawA && syncFromAToB && vehCountA >= 3) {
            break;
        }
        usleep(10000);
    }

    cliA.disconnect();
    cliB.disconnect();
    close(fdA);
    close(fdB);

    std::printf("Summary: chatB=%d posA=%d dlg=%d inCar=%d aSawB=%d bSawA=%d syncAToB=%d vehA=%d\n",
                chatReceivedByB, posReplyReceivedByA, dialogShownAndAccepted, inCarSyncFromAToB,
                aSawB, bSawA, syncFromAToB, vehCountA);
    assert(chatReceivedByB && posReplyReceivedByA && dialogShownAndAccepted &&
           inCarSyncFromAToB && aSawB && bSawA && syncFromAToB && vehCountA >= 3);
    std::printf("[PASS] Live 2-client open.mp RakNet + Dialog + InCarSync verification passed!\n");
    return 0;
}
