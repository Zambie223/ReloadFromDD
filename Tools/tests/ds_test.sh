#!/usr/bin/env bash
# Windows dedicated server test: the server ($DS_DIR, driven through M:/Satismod/tools/ds.sh)
# loads RFDDHandsOn, one GameCopy client joins and logs its view (ds_client.txt), and this script drives the remote
# player's equipment on the server with RFDD dev commands. Output: this script's stdout plus both game logs.
# Usage: ds_test.sh <work dir for the client's exec/pid files> [linux]
#   linux: the Linux server in the EasyDDLinux WSL distro (port 7787) instead of the Windows one.
# Overrides: DS_DIR (server folder), GAMECOPY_DIR, CLIENT_USERDIR, LAUNCHER, CLIENT_SCRIPT (Windows paths).
# Exit code: 0, or 1 if the server never saw the client's switch change, the client never finished, or a reading
# differed from its expect_out.
set -u
SP="$1"
TARGET="${2:-windows}"
DS=/m/Satismod/tools/ds.sh
export DS_DIR="${DS_DIR:-M:/Satismod/PatchCheck/DS-new}"
GAMECOPY_DIR="${GAMECOPY_DIR:-M:/Satismod/GameCopy-1.2.5.1}"
CLIENT_USERDIR="${CLIENT_USERDIR:-M:/Satismod/GameCopy1251User}"
LAUNCHER="${LAUNCHER:-M:/Satismod/tools/launch_gamecopy.ps1}"
CLIENT_SCRIPT="${CLIENT_SCRIPT:-M:/Satismod/sfmod-reloadfromdd/Mods/ReloadFromDD/Tools/tests/ds_client.txt}"
FAIL=0
SAVES="$(cygpath "$LOCALAPPDATA")/FactoryGame/Saved/SaveGames"
CLIENT_SAVES=$(ls -d "$SAVES"/7656* | head -1)
wsl_run() { MSYS_NO_PATHCONV=1 wsl.exe -d EasyDDLinux -u ubuntu -- bash -c "$1" 2>&1 | tr -d '\0'; }

cmd() { echo "> $*"; LAST=$(bash "$DS" cmd "$*"); printf '%s\n' "$LAST"; }
# expect_out <text>: the last cmd's reply must contain that text (the values of the verified 2026-11-26 run).
expect_out() {
  if grep -qF -- "$1" <<<"$LAST"; then echo "expect ok: $1"; else echo "!! expect failed: $1"; FAIL=1; fi
}
# wait_ammo <on|off>: polls the server until it has the client's Ammo switch in that state, so the server-side
# reload runs on the state under test instead of on a guess at the client's clock (its t also counts API latency).
wait_ammo() {
  local i
  for i in $(seq 1 90); do
    if bash "$DS" cmd "RFDD.Status" | grep -q ": Ammo=$1,"; then echo "server has the client's Ammo=$1 (poll $i)"; return 0; fi
    sleep 2
  done
  echo "!! the server never saw the client's Ammo=$1"; FAIL=1; return 1
}
# wait_client <marker text>: until the client's script logs that marker; its own readings follow in the same frame.
# CLIENT_LOG is set once the client is launched.
wait_client() {
  local i
  for i in $(seq 1 90); do
    if grep -aqF "[script] ==== $1" "$CLIENT_LOG" 2>/dev/null; then sleep 3; echo "client logged: $1"; return 0; fi
    sleep 2
  done
  echo "!! client never logged: $1"; FAIL=1; return 1
}

if [ "$TARGET" = linux ]; then
  export DS_HOST=$(MSYS_NO_PATHCONV=1 wsl.exe -d EasyDDLinux -- hostname -I | tr -d '\0\r' | awk '{print $1}') DS_PORT=7787 DS_STATE_DIR=/m/Satismod/DedicatedServerLinuxUser
  CONNECT="$DS_HOST:7787"
  echo "== Linux server save folder before:"; wsl_run 'ls -la ~/.config/Epic/FactoryGame/Saved/SaveGames/server/'
  wsl_run "cp '/mnt/c${CLIENT_SAVES#/c}/RFDDHandsOn.sav' ~/.config/Epic/FactoryGame/Saved/SaveGames/server/RFDDHandsOn.sav"
  wsl_run 'bash /mnt/m/Satismod/tools/linux/start-linux-server.sh' | tail -2
else
  CONNECT="127.0.0.1:7777"
  SERVER_SAVES="$SAVES/server"
  echo "== server save folder before:"; ls -la "$SERVER_SAVES"
  cp "$CLIENT_SAVES/RFDDHandsOn.sav" "$SERVER_SAVES/RFDDHandsOn.sav"
  bash "$DS" start
fi
bash "$DS" wait-api >/dev/null || { echo "API did not come up"; exit 1; }
if ! bash "$DS" QueryServerState | grep -q serverGameState; then
  echo "stored token rejected; claiming"; bash "$DS" claim
fi
bash "$DS" LoadGame '{"SaveName":"RFDDHandsOn","EnableAdvancedGameSettings":false}'; echo
bash "$DS" wait-game >/dev/null || { echo "game did not start"; exit 1; }
cmd "net.AllowEncryption 1"
cmd "RFDD.Status"

echo "== launching the client"
printf '%s' "RFDD.ScriptOnLoad $CLIENT_SCRIPT,open $CONNECT" > "$SP/exec_dsclient.txt"
rm -f "$SP/exec_dsclient.txt.pid"
powershell.exe -NoProfile -Command "Start-Process powershell -WindowStyle Hidden -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File','$(cygpath -w "$LAUNCHER")','-ExecCmdsFile','$(cygpath -w "$SP")\\exec_dsclient.txt','-GameDir','$(cygpath -w "$GAMECOPY_DIR")','-UserDir','$CLIENT_USERDIR','-OffscreenSeconds','1500'"

echo "== waiting for the player"
CLIENT_LOG="$(cygpath "$CLIENT_USERDIR")/Saved/Logs/FactoryGame.log"
for i in $(seq 1 180); do
  if bash "$DS" QueryServerState | grep -q '"numConnectedPlayers":[1-9]'; then break; fi
  # Give up early if the client was refused (e.g. mismatched mod versions); the reason is in its log.
  if [ "$i" -gt 6 ] && grep -aq "PendingConnectionFailure" "$CLIENT_LOG" 2>/dev/null; then
    echo "!! client was refused:"; grep -a "NMT_Failure" "$CLIENT_LOG" | head -1 | cut -c1-240
    bash "$DS" stop; sleep 10
    [ "$TARGET" = linux ] && wsl_run 'rm -f ~/.config/Epic/FactoryGame/Saved/SaveGames/server/RFDDHandsOn.sav'
    [ "$TARGET" = windows ] && rm -f "$SERVER_SAVES/RFDDHandsOn.sav"
    [ -f "$SP/exec_dsclient.txt.pid" ] && echo "client pids: $(cat "$SP/exec_dsclient.txt.pid")"
    exit 2
  fi
  sleep 5
done
bash "$DS" QueryServerState; echo
# Wait for the client's script to start (it starts once the client's own character exists); driving earlier
# means the client misses the views it is meant to log.
for i in $(seq 1 60); do grep -aq "\[script\] started" "$CLIENT_LOG" 2>/dev/null && break; sleep 5; done
grep -a "\[script\] started" "$CLIENT_LOG" | head -1 | cut -c1-120
sleep 25   # matches the client script's first wait

cmd "RFDD.DevPlayer 0"
cmd "RFDD.InvFirst 1"

echo "== RIFLE (server-driven reload for the remote player): expect spare 40, then loaded 15, depot 25"
cmd "RFDD.Equip BP_EquipmentDescriptorRifle arms"
cmd "RFDD.Inv Desc_CartridgeStandard clear"
cmd "RFDD.Depot Desc_CartridgeStandard -100000"
cmd "RFDD.Depot Desc_CartridgeStandard 40"
cmd "RFDD.Use empty"
cmd "RFDD.Use reload"
sleep 6
cmd "RFDD.Use weapon"
expect_out "loaded 15 / 15, spare (as the weapon sees it) 25, can reload yes; Desc_CartridgeStandard_C: inventory 0, depot 25"
wait_client "DSCLIENT rifle view"

echo "== BERRIES: hand 2, depot 10; eat twice; expect hand 1, depot 9"
cmd "RFDD.Depot Desc_Berry -100000"
cmd "RFDD.Depot Desc_Berry 10"
cmd "RFDD.Equip Desc_Berry arms 2"
sleep 3
cmd "RFDD.Use eat"
cmd "RFDD.Use eat"
expect_out "After:  1 in hand; Desc_Berry_C: inventory 0, depot 9"

echo "== GAS MASK: depot 10; charge; expect depot 9"
cmd "RFDD.Inv Desc_Filter clear"
cmd "RFDD.Depot Desc_Filter -100000"
cmd "RFDD.Depot Desc_Filter 10"
cmd "RFDD.Equip BP_EquipmentDescriptorGasmask head"
sleep 3
cmd "RFDD.Use charge head"
expect_out "After: Desc_Filter_C: inventory 0, depot 9"

echo "== JETPACK: drain, then expect a refuel from the depot"
cmd "RFDD.Equip BP_EquipmentDescriptorJetPack back"
sleep 3
cmd "RFDD.Use jetpack"
cmd "RFDD.Use drain"
sleep 8
cmd "RFDD.Use jetpack"
expect_out "HUD count 814, available: Desc_Biofuel_C; Desc_Biofuel_C: inventory 0, depot 814"
wait_client "DSCLIENT jetpack view"

echo "== SERVER SWITCH: settings are per player and a dedicated server has none; expect RFDD.Set to be refused"
cmd "RFDD.Set Ammo false"
expect_out "Refused: settings are per player"

echo "== CLIENT SWITCH: the client turns its own Ammo off at its t=145; once the server has it, expect a server-driven reload to load nothing from the depot"
cmd "RFDD.Equip BP_EquipmentDescriptorRifle arms"
cmd "RFDD.Inv Desc_CartridgeStandard clear"
cmd "RFDD.Depot Desc_CartridgeStandard -100000"
cmd "RFDD.Depot Desc_CartridgeStandard 40"
wait_ammo off
cmd "RFDD.Status"
cmd "RFDD.Use empty"
cmd "RFDD.Use reload"
sleep 6
cmd "RFDD.Use weapon"
expect_out "loaded 0 / 15, spare (as the weapon sees it) 0, can reload no; Desc_CartridgeStandard_C: inventory 0, depot 40"
echo "== the client turns Ammo back on at its t=190; once the server has it, expect the next reload to load 15 (depot 25)"
wait_ammo on
cmd "RFDD.Use reload"
sleep 6
cmd "RFDD.Use weapon"
expect_out "loaded 15 / 15, spare (as the weapon sees it) 25, can reload yes; Desc_CartridgeStandard_C: inventory 0, depot 25"
cmd "RFDD.Calls"
cmd "RFDD.Status"
# The client takes its last reading at its t=235; the server stays up until the client logs its end marker.
wait_client "$(grep -E '^log ' "$(cygpath "$CLIENT_SCRIPT")" | tail -1 | cut -c5- | tr -d '\r')"

echo "== stopping the server"
bash "$DS" stop
sleep 20
if [ "$TARGET" = linux ]; then
  wsl_run 'rm -f ~/.config/Epic/FactoryGame/Saved/SaveGames/server/RFDDHandsOn.sav; ls -la ~/.config/Epic/FactoryGame/Saved/SaveGames/server/'
  echo "(autosaves named after the hands-on test session are removed by the caller)"
else
  echo "== server save folder after (anything beyond the original files is removed by the caller):"; ls -la "$SERVER_SAVES"
fi
# The client quits by itself; report it if it is still running.
[ -f "$SP/exec_dsclient.txt.pid" ] && echo "client pids: $(cat "$SP/exec_dsclient.txt.pid")"
exit $FAIL
