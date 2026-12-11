#include <open.mp>

#define DIALOG_LOGIN 100
#define DIALOG_MENU  101

new gVeh[3];
new gGateObj;
new gVehAttachObj;
new gActor;
new gGangZone;
new Text:gHudTd;
new bool:gGateOpen = false;

main() {}

public OnGameModeInit()
{
    SetGameModeText("sa_modern Web M1+M2");
    UsePlayerPedAnims();
    SetWeather(1);
    SetWorldTime(12);

    AddPlayerClass(0, 2495.0, -1686.0, 13.8, 0.0, WEAPON_FIST, 0, WEAPON_FIST, 0, WEAPON_FIST, 0);
    AddPlayerClass(107, 2498.0, -1686.0, 13.8, 0.0, WEAPON_FIST, 0, WEAPON_FIST, 0, WEAPON_FIST, 0);

    gVeh[0] = CreateVehicle(411, 2486.0, -1673.0, 13.5, 270.0, 86, 1, -1);   // Infernus
    gVeh[1] = CreateVehicle(567, 2504.5, -1671.0, 13.5, 180.0, 86, 86, -1);  // Savanna
    gVeh[2] = CreateVehicle(522, 2491.0, -1680.5, 13.5, 45.0, 86, 1, -1);    // NRG-500

    gGateObj = CreateObject(980, 2497.0, -1664.0, 14.3, 0.0, 0.0, 0.0);
    SetObjectMaterial(gGateObj, 0, 19341, "egg_texts", "easter_egg01", 0xFF22C55E);

    gVehAttachObj = CreateObject(1210, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
    AttachObjectToVehicle(gVehAttachObj, gVeh[0], 0.0, 0.0, 0.85, 0.0, 0.0, 0.0);

    gActor = CreateActor(105, 2492.0, -1675.0, 13.5, 180.0);
    SetActorInvulnerable(gActor, true);

    gGangZone = GangZoneCreate(2450.0, -1720.0, 2540.0, -1640.0);

    gHudTd = TextDrawCreate(24.0, 415.0, "~y~GTAVLC~w~ Web M1+M2 ~g~READY");
    TextDrawUseBox(gHudTd, true);
    TextDrawBoxColour(gHudTd, 0x00000099);
    TextDrawLetterSize(gHudTd, 0.35, 1.25);
    TextDrawColour(gHudTd, 0xFFFFFFFF);

    print("[poc2_gm] Initialised Grove Street M1+M2 gamemode (3 vehs, gate, actor, gangzone, textdraw).");
    return 1;
}

public OnPlayerConnect(playerid)
{
    new name[MAX_PLAYER_NAME], msg[144];
    GetPlayerName(playerid, name, sizeof(name));
    SetPlayerColor(playerid, (playerid % 2 == 0) ? 0x38BDF8FF : 0xFBBF24FF);
    format(msg, sizeof(msg), "{22C55E}[open.mp] {FFFFFF}%s (ID %d) joined Grove Street!", name, playerid);
    SendClientMessageToAll(0xFFFFFFFF, msg);
    printf("[poc2_gm] OnPlayerConnect: %s (id=%d)", name, playerid);

    new skin = (playerid % 2 == 0) ? 0 : 107;
    new Float:x = 2495.0 + float(playerid) * 3.5;
    new Float:y = -1686.0;
    SetSpawnInfo(playerid, 0, skin, x, y, 13.8, 0.0, WEAPON_FIST, 0, WEAPON_FIST, 0, WEAPON_FIST, 0);
    SpawnPlayer(playerid);
    return 1;
}

public OnPlayerSpawn(playerid)
{
    new name[MAX_PLAYER_NAME];
    GetPlayerName(playerid, name, sizeof(name));
    SetPlayerHealth(playerid, 100.0);
    SetPlayerArmour(playerid, 65.0);
    printf("[poc2_gm] OnPlayerSpawn: %s (id=%d)", name, playerid);
    SendClientMessage(playerid, 0x38BDF8FF, "Welcome! Commands: /login /menu /car /pass /cp /gate /anim /wep /m1m2");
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
        if (IsPlayerInAnyVehicle(playerid))
        {
            new vid = GetPlayerVehicleID(playerid);
            GetVehiclePos(vid, x, y, z);
            format(msg, sizeof(msg), "{A7F3D0}[/pos] Veh %d (seat %d) at (%.2f, %.2f, %.2f)", vid, GetPlayerVehicleSeat(playerid), x, y, z);
        }
        else
        {
            GetPlayerPos(playerid, x, y, z);
            format(msg, sizeof(msg), "{A7F3D0}[/pos] Server sees you at (%.2f, %.2f, %.2f)", x, y, z);
        }
        SendClientMessage(playerid, 0xA7F3D0FF, msg);
        return 1;
    }
    if (strcmp(cmdtext, "/login", true) == 0)
    {
        ShowPlayerDialog(playerid, DIALOG_LOGIN, DIALOG_STYLE_PASSWORD,
            "{FBBF24}GTAVLC Web Login",
            "{FFFFFF}Chao mung den voi {22C55E}GTAVLC open.mp{FFFFFF}!\nNhap mat khau tai khoan de tiep tuc:",
            "Dang nhap", "Huy");
        return 1;
    }
    if (strcmp(cmdtext, "/menu", true) == 0)
    {
        ShowPlayerDialog(playerid, DIALOG_MENU, DIALOG_STYLE_TABLIST_HEADERS,
            "{38BDF8}Menu Xe Grove Street",
            "Loai xe\tToc do\tTrang thai\n{22C55E}Infernus\t221 km/h\tSan sang\n{FBBF24}Savanna\t173 km/h\tSan sang\n{38BDF8}NRG-500\t190 km/h\tSan sang",
            "Lai ngay", "Dong");
        return 1;
    }
    if (strcmp(cmdtext, "/car", true) == 0)
    {
        PutPlayerInVehicle(playerid, gVeh[0], 0);
        SendClientMessage(playerid, 0x22C55EFF, "[/car] Warped into Infernus (driver seat 0)!");
        return 1;
    }
    if (strcmp(cmdtext, "/pass", true) == 0)
    {
        PutPlayerInVehicle(playerid, gVeh[0], 1);
        SendClientMessage(playerid, 0x22C55EFF, "[/pass] Warped into Infernus (passenger seat 1)!");
        return 1;
    }
    if (strcmp(cmdtext, "/eject", true) == 0)
    {
        RemovePlayerFromVehicle(playerid);
        SendClientMessage(playerid, 0xFBBF24FF, "[/eject] Removed from vehicle.");
        return 1;
    }
    if (strcmp(cmdtext, "/cp", true) == 0)
    {
        SetPlayerCheckpoint(playerid, 2486.0, -1668.0, 13.5, 4.0);
        GameTextForPlayer(playerid, "~y~CHECKPOINT~n~~w~GROVE STREET", 4000, 3);
        return 1;
    }
    if (strcmp(cmdtext, "/rcp", true) == 0)
    {
        SetPlayerRaceCheckpoint(playerid, 0, 2480.0, -1666.0, 13.5, 2460.0, -1666.0, 13.5, 5.0);
        return 1;
    }
    if (strcmp(cmdtext, "/nocp", true) == 0)
    {
        DisablePlayerCheckpoint(playerid);
        DisablePlayerRaceCheckpoint(playerid);
        return 1;
    }
    if (strcmp(cmdtext, "/freeze", true) == 0)
    {
        TogglePlayerControllable(playerid, false);
        return 1;
    }
    if (strcmp(cmdtext, "/unfreeze", true) == 0)
    {
        TogglePlayerControllable(playerid, true);
        return 1;
    }
    if (strcmp(cmdtext, "/hp", true) == 0)
    {
        SetPlayerHealth(playerid, 77.0);
        SetPlayerArmour(playerid, 42.0);
        SetVehicleHealth(gVeh[0], 888.0);
        return 1;
    }
    if (strcmp(cmdtext, "/vparams", true) == 0)
    {
        SetVehicleParamsEx(gVeh[0], 1, 1, 0, 0, 1, 1, 0);
        UpdateVehicleDamageStatus(gVeh[0], 1, 2, 1, 0);
        return 1;
    }
    if (strcmp(cmdtext, "/anim", true) == 0)
    {
        ApplyAnimation(playerid, "PED", "handsup", 4.1, false, false, false, true, 0, true);
        SetPlayerSpecialAction(playerid, SPECIAL_ACTION_HANDSUP);
        return 1;
    }
    if (strcmp(cmdtext, "/clearanim", true) == 0)
    {
        ClearAnimations(playerid);
        SetPlayerSpecialAction(playerid, SPECIAL_ACTION_NONE);
        return 1;
    }
    if (strcmp(cmdtext, "/gate", true) == 0)
    {
        gGateOpen = !gGateOpen;
        if (gGateOpen)
        {
            MoveObject(gGateObj, 2497.0, -1664.0, 19.5, 3.0, 0.0, 0.0, 90.0);
            SetObjectMaterial(gGateObj, 0, 19341, "egg_texts", "easter_egg01", 0xFF38BDF8);
            SendClientMessageToAll(0x38BDF8FF, "[Gate] Cong Grove Street dang mo len!");
        }
        else
        {
            StopObject(gGateObj);
            MoveObject(gGateObj, 2497.0, -1664.0, 14.3, 3.0, 0.0, 0.0, 0.0);
            SendClientMessageToAll(0xFBBF24FF, "[Gate] Cong Grove Street dang dong xuong!");
        }
        return 1;
    }
    if (strcmp(cmdtext, "/attach", true) == 0)
    {
        SetPlayerAttachedObject(playerid, 0, 1210, 6, 0.08, 0.02, 0.0, 0.0, 0.0, 0.0, 1.0, 1.0, 1.0);
        return 1;
    }
    if (strcmp(cmdtext, "/wep", true) == 0)
    {
        GivePlayerWeapon(playerid, WEAPON_DEAGLE, 50);
        SetPlayerArmedWeapon(playerid, WEAPON_DEAGLE);
        SendClientMessage(playerid, 0xFBBF24FF, "[/wep] Equipped Desert Eagle (50 ammo).");
        return 1;
    }
    if (strcmp(cmdtext, "/resetwep", true) == 0)
    {
        ResetPlayerWeapons(playerid);
        return 1;
    }
    if (strcmp(cmdtext, "/audio", true) == 0)
    {
        PlayAudioStreamForPlayer(playerid, "http://127.0.0.1/stream.mp3", 2495.0, -1686.0, 13.8, 30.0, true);
        return 1;
    }
    if (strcmp(cmdtext, "/stopaudio", true) == 0)
    {
        StopAudioStreamForPlayer(playerid);
        return 1;
    }
    if (strcmp(cmdtext, "/check", true) == 0)
    {
        SendClientCheck(playerid, 0x48, 0, 0, 2);
        return 1;
    }
    if (strcmp(cmdtext, "/m1m2", true) == 0)
    {
        SetPlayerCheckpoint(playerid, 2486.0, -1668.0, 13.5, 4.0);
        GameTextForPlayer(playerid, "~g~MOC 1 + MOC 2~n~~w~ACTIVE", 5000, 3);
        GangZoneShowForPlayer(playerid, gGangZone, 0x22C55E99);
        GangZoneFlashForPlayer(playerid, gGangZone, 0xEF444499);
        SetPlayerMapIcon(playerid, 1, 2497.0, -1664.0, 14.3, 52, 0xFFFFFFFF, MAPICON_GLOBAL);
        TextDrawShowForPlayer(playerid, gHudTd);
        TextDrawSetString(gHudTd, "~y~GTAVLC~w~ Web M1+M2 ~g~LIVE");
        SetPlayerAttachedObject(playerid, 0, 1210, 6, 0.08, 0.02, 0.0, 0.0, 0.0, 0.0, 1.0, 1.0, 1.0);
        SetVehicleParamsEx(gVeh[0], 1, 1, 0, 0, 1, 0, 0);
        UpdateVehicleDamageStatus(gVeh[0], 1, 2, 1, 0);
        ApplyAnimation(playerid, "PED", "handsup", 4.1, false, false, false, true, 0, true);
        SendClientCheck(playerid, 0x48, 0, 0, 2);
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

public OnClientCheckResponse(playerid, actionid, memaddr, retndata)
{
    new msg[128];
    printf("[poc2_gm] OnClientCheckResponse: pid=%d type=0x%x addr=0x%x ret=%d", playerid, actionid, memaddr, retndata);
    format(msg, sizeof(msg), "{22C55E}[ClientCheck] {FFFFFF}OK type=0x%x ret=%d", actionid, retndata);
    SendClientMessage(playerid, 0x22C55EFF, msg);
    return 1;
}

public OnPlayerGiveDamage(playerid, damagedid, Float:amount, WEAPON:weaponid, bodypart)
{
    if (!IsPlayerConnected(damagedid)) return 1;
    new Float:hp, Float:ar;
    GetPlayerHealth(damagedid, hp);
    GetPlayerArmour(damagedid, ar);
    new Float:rem = amount;
    if (ar > 0.0)
    {
        if (ar >= rem) { ar -= rem; rem = 0.0; }
        else { rem -= ar; ar = 0.0; }
        SetPlayerArmour(damagedid, ar);
    }
    if (rem > 0.0)
    {
        hp -= rem;
        if (hp < 10.0) hp = 10.0;
        SetPlayerHealth(damagedid, hp);
    }
    new shooter[MAX_PLAYER_NAME], victim[MAX_PLAYER_NAME], msg[144];
    GetPlayerName(playerid, shooter, sizeof(shooter));
    GetPlayerName(damagedid, victim, sizeof(victim));
    printf("[poc2_gm] OnPlayerGiveDamage: %s -> %s dmg=%.1f wep=%d -> hp=%.1f ar=%.1f",
        shooter, victim, amount, _:weaponid, hp, ar);
    format(msg, sizeof(msg), "{EF4444}[PvP] {FFFFFF}%s ban trung %s (-%.1f) -> HP %.0f / AR %.0f",
        shooter, victim, amount, hp, ar);
    SendClientMessageToAll(0xFFFFFFFF, msg);
    return 1;
}

public OnDialogResponse(playerid, dialogid, response, listitem, inputtext[])
{
    new name[MAX_PLAYER_NAME], msg[144];
    GetPlayerName(playerid, name, sizeof(name));
    printf("[poc2_gm] OnDialogResponse: %s dlg=%d resp=%d item=%d text=%s", name, dialogid, response, listitem, inputtext);
    if (dialogid == DIALOG_LOGIN)
    {
        if (response)
        {
            format(msg, sizeof(msg), "{22C55E}[Login] {FFFFFF}Dang nhap thanh cong (%s, pass len=%d)!", name, strlen(inputtext));
            SendClientMessage(playerid, 0x22C55EFF, msg);
        }
        else
        {
            SendClientMessage(playerid, 0xF87171FF, "[Login] Da huy dang nhap.");
        }
        return 1;
    }
    if (dialogid == DIALOG_MENU && response)
    {
        if (listitem >= 0 && listitem < 3)
        {
            PutPlayerInVehicle(playerid, gVeh[listitem], 0);
            format(msg, sizeof(msg), "{38BDF8}[Menu] {FFFFFF}Da len xe #%d (%s)!", gVeh[listitem], inputtext);
            SendClientMessage(playerid, 0x38BDF8FF, msg);
        }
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
