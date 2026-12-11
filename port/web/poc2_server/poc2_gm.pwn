#include <open.mp>

main() {}

public OnGameModeInit()
{
    SetGameModeText("sa_modern Web PoC2");
    UsePlayerPedAnims();
    SetWeather(1);
    SetWorldTime(12);

    AddPlayerClass(0, 2495.0, -1686.0, 13.8, 0.0, WEAPON_FIST, 0, WEAPON_FIST, 0, WEAPON_FIST, 0);
    AddPlayerClass(107, 2498.0, -1686.0, 13.8, 0.0, WEAPON_FIST, 0, WEAPON_FIST, 0, WEAPON_FIST, 0);

    // Classic Grove Street vehicles so clients immediately see server-streamed vehicles
    CreateVehicle(411, 2485.5, -1670.5, 13.5, 90.0, 86, 1, -1);   // Infernus (Grove green)
    CreateVehicle(567, 2504.5, -1671.0, 13.5, 180.0, 86, 86, -1); // Savanna (Grove green)
    CreateVehicle(522, 2491.0, -1680.5, 13.5, 45.0, 86, 1, -1);   // NRG-500
    print("[poc2_gm] Initialised Grove Street PoC2 gamemode (3 vehicles).");
    return 1;
}

public OnPlayerConnect(playerid)
{
    new name[MAX_PLAYER_NAME], msg[144];
    GetPlayerName(playerid, name, sizeof(name));
    format(msg, sizeof(msg), "{22C55E}[open.mp] {FFFFFF}%s (ID %d) joined Grove Street!", name, playerid);
    SendClientMessageToAll(0xFFFFFFFF, msg);
    printf("[poc2_gm] OnPlayerConnect: %s (id=%d)", name, playerid);

    // Spawn players 3m apart in Grove Street cul-de-sac so they immediately see each other
    new skin = (playerid % 2 == 0) ? 0 : 107;
    new Float:x = 2495.0 + float(playerid) * 3.0;
    new Float:y = -1686.0;
    SetSpawnInfo(playerid, 0, skin, x, y, 13.8, 0.0, WEAPON_FIST, 0, WEAPON_FIST, 0, WEAPON_FIST, 0);
    SpawnPlayer(playerid);
    return 1;
}

public OnPlayerSpawn(playerid)
{
    new name[MAX_PLAYER_NAME];
    GetPlayerName(playerid, name, sizeof(name));
    printf("[poc2_gm] OnPlayerSpawn: %s (id=%d)", name, playerid);
    SendClientMessage(playerid, 0x38BDF8FF, "Welcome to Grove Street (sa_modern Web <-> open.mp)! Press T to chat, /pos for coords.");
    return 1;
}

public OnPlayerText(playerid, text[])
{
    new name[MAX_PLAYER_NAME], msg[144];
    GetPlayerName(playerid, name, sizeof(name));
    printf("[poc2_gm] Chat <%s>: %s", name, text);
    format(msg, sizeof(msg), "{FBBF24}%s (%d): {FFFFFF}%s", name, playerid, text);
    SendClientMessageToAll(0xFFFFFFFF, msg);
    return 0;
}

public OnPlayerCommandText(playerid, cmdtext[])
{
    if (strcmp(cmdtext, "/pos", true) == 0)
    {
        new Float:x, Float:y, Float:z, msg[128];
        GetPlayerPos(playerid, x, y, z);
        format(msg, sizeof(msg), "{A7F3D0}[/pos] Server sees you at (%.2f, %.2f, %.2f)", x, y, z);
        SendClientMessage(playerid, 0xA7F3D0FF, msg);
        return 1;
    }
    if (strcmp(cmdtext, "/grove", true) == 0)
    {
        SetPlayerPos(playerid, 2495.0, -1686.0, 13.8);
        SendClientMessage(playerid, 0x22C55EFF, "Teleported to Grove Street!");
        return 1;
    }
    return 0;
}

public OnPlayerDisconnect(playerid, reason)
{
    new name[MAX_PLAYER_NAME], msg[128];
    GetPlayerName(playerid, name, sizeof(name));
    format(msg, sizeof(msg), "{F87171}[open.mp] {FFFFFF}%s left (reason %d).", name, reason);
    SendClientMessageToAll(0xFFFFFFFF, msg);
    printf("[poc2_gm] OnPlayerDisconnect: %s (id=%d, reason=%d)", name, playerid, reason);
    return 1;
}
