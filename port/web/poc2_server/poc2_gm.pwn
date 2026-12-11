#include <open.mp>

#define DIALOG_LOGIN 100
#define DIALOG_MENU  101

new gVeh[3];

main() {}

public OnGameModeInit()
{
    SetGameModeText("sa_modern Web PoC2+");
    UsePlayerPedAnims();
    SetWeather(1);
    SetWorldTime(12);

    AddPlayerClass(0, 2495.0, -1686.0, 13.8, 0.0, WEAPON_FIST, 0, WEAPON_FIST, 0, WEAPON_FIST, 0);
    AddPlayerClass(107, 2498.0, -1686.0, 13.8, 0.0, WEAPON_FIST, 0, WEAPON_FIST, 0, WEAPON_FIST, 0);

    gVeh[0] = CreateVehicle(411, 2486.0, -1673.0, 13.5, 270.0, 86, 1, -1);   // Infernus (facing east along cul-de-sac)
    gVeh[1] = CreateVehicle(567, 2504.5, -1671.0, 13.5, 180.0, 86, 86, -1);  // Savanna
    gVeh[2] = CreateVehicle(522, 2491.0, -1680.5, 13.5, 45.0, 86, 1, -1);    // NRG-500
    print("[poc2_gm] Initialised Grove Street PoC2+ gamemode (3 vehicles + dialogs).");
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
    SendClientMessage(playerid, 0x38BDF8FF, "Welcome! Press T: /login, /menu, /car, /pos");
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
            format(msg, sizeof(msg), "{A7F3D0}[/pos] Driving veh %d at (%.2f, %.2f, %.2f)", vid, x, y, z);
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
        SendClientMessage(playerid, 0x22C55EFF, "[/car] Warped into Infernus (veh 1)!");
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
