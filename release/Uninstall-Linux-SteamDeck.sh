#!/usr/bin/env bash
# DLSS for Kingdom Come: Deliverance @VERSION@ - uninstaller for Steam Deck / Linux (Proton).
#   bash KCDDLSS-Uninstall.sh                  (in the game folder, put there by the installer)
#   bash Uninstall-Linux-SteamDeck.sh [game folder] (in the extracted archive)
# What it does (nothing else):
#   1. Checks the game is closed.
#   2. Deletes Bin/Win64/KCDDLSS.asi, KCDDLSS.ini, KCDDLSS.log and the nvngx_dlss.dll this mod installed,
#      the frame generation files it installed and KCDDLSS-Licenses;
#      renames KCDGrassFix.asi.off back to KCDGrassFix.asi (standalone 30 FPS Grass Fix).
#   3. Deletes Bin/Win64/version.dll if it is the loader this mod installed and no other .asi
#      plugin is left there (another plugin would still need it).
#   4. If the loader was deleted: removes the line "version"="native,builtin" from the game's
#      Proton prefix and WINEDLLOVERRIDES="version=n,b" from its Steam launch options (Steam has to
#      be closed for that; backups kept).
@OPTI@#   5. Deletes the OptiScaler files this download installed (OptiScaler.dll recognised by its
@OPTI@#      checksum, OptiScaler.ini, OptiScaler.log, the FSR / XeSS files, D3D12_Optiscaler, OptiScaler-Licenses).
set -u

if [ ! -t 1 ] && [ -z "${KDL_TERM:-}" ] && { [ -n "${DISPLAY:-}" ] || [ -n "${WAYLAND_DISPLAY:-}" ]; }; then
  command -v konsole >/dev/null && KDL_TERM=1 exec konsole --hold -e bash "$0" "$@"
  command -v xterm >/dev/null && KDL_TERM=1 exec xterm -hold -e bash "$0" "$@"
fi

UAL_SHA=@UAL_SHA@   # the version.dll this mod installs
DLSS_SHA=@DLSS_SHA@   # the nvngx_dlss.dll this mod installs
FG_SHAS="@FG_SHAS@"   # the frame generation files this mod installs, name:sha256
@OPTI@OPTI_SHA=@OPTI_SHA@   # the OptiScaler.dll this mod installs
LINE='"version"="native,builtin"'
die() { echo; echo "ERROR: $*"; echo "Nothing more was changed."; exit 1; }
sha() { sha256sum "$1" | cut -d' ' -f1; }
is_game() { [ -f "$1/Bin/Win64/KingdomCome.exe" ]; }
steam_libs() {
  local r
  for r in "$HOME/.local/share/Steam" "$HOME/.steam/steam" "$HOME/.steam/root" \
           "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam" "$HOME/.var/app/com.valvesoftware.Steam/data/Steam"; do
    [ -d "$r/steamapps" ] || continue
    echo "$r"; sed -n 's/^[[:space:]]*"path"[[:space:]]*"\(.*\)"[[:space:]]*$/\1/p' "$r/steamapps/libraryfolders.vdf" 2>/dev/null
  done
}
find_game() {
  local d lib
  for d in "$SELF" "$SELF/../.."; do is_game "$d" && { (cd "$d" && pwd -P); return; }; done
  steam_libs | while IFS= read -r lib; do d=$lib/steamapps/common/KingdomComeDeliverance; is_game "$d" && (cd "$d" && pwd -P); done
  find "$HOME/Games" -maxdepth 6 -type f -path '*/Bin/Win64/KingdomCome.exe' 2>/dev/null | sed 's|/Bin/Win64/KingdomCome.exe$||'
}
steam_roots() {
  local r
  for r in "$HOME/.local/share/Steam" "$HOME/.steam/steam" "$HOME/.steam/root" \
           "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam" "$HOME/.var/app/com.valvesoftware.Steam/data/Steam"; do
    [ -d "$r/userdata" ] && (cd "$r" && pwd -P)
  done | awk '!seen[$0]++'
}
user_configs() {
  local r f
  steam_roots | while IFS= read -r r; do
    for f in "$r"/userdata/*/config/localconfig.vdf; do
      [ -f "$f" ] && [ "$(basename "$(dirname "$(dirname "$f")")")" != 0 ] && echo "$(stat -c %Y "$f") $f"
    done
  done | sort -rn | cut -d' ' -f2-   # newest first: the account in use
}
steam_running() { pgrep -x steam >/dev/null; }
lo_py() {  # Steam launch option editor (source: tools/release/launch_option.py)
  python3 -I - "$@" <<'GAF_PY'
@LAUNCH_OPTION_PY@
GAF_PY
}
wait_steam_closed() {
  local a i
  while steam_running; do
    echo "Steam is running. Steam saves its settings when it closes, which would undo this change."
    [ -t 0 ] || return 1
    echo "Close Steam now: Steam menu > Exit (Desktop Mode: right-click the Steam icon in the taskbar > Exit Steam)."
    read -r -p "Press Enter when Steam is closed, or type S and press Enter to skip this step: " a || return 1
    case $a in s|S) return 1;; esac
    for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do steam_running || break; read -r -t 1 _ < /dev/null; done
  done
  return 0
}
prefix_busy() {
  local p
  for p in $(pgrep -x wineserver); do
    tr '\0' '\n' < "/proc/$p/environ" 2>/dev/null | grep -qxF "WINEPREFIX=$1" && return 0
  done
  return 1
}

SELF=$(cd "$(dirname "$0")" && pwd -P)
echo "DLSS for Kingdom Come: Deliverance @VERSION@ - uninstall"
if [ $# -ge 1 ]; then
  is_game "$1" || die "No Kingdom Come: Deliverance in $1 (it needs Bin/Win64/KingdomCome.exe)."
  GAME=$(cd "$1" && pwd -P)
else
  mapfile -t found < <(find_game | awk '!seen[$0]++')
  [ ${#found[@]} -ge 1 ] || die "Kingdom Come: Deliverance not found. Run it with the game folder as the first argument."
  [ ${#found[@]} -eq 1 ] || die "Found more than one copy of the game. Run it with the game folder as the first argument."
  GAME=${found[0]}
fi
echo "Game folder: $GAME"
B=$GAME/Bin/Win64
pgrep -f '[K]ingdomCome\.exe' >/dev/null && die "The game is running. Close it first."

rm -f "$B/KCDDLSS.asi" "$B/KCDDLSS.ini" "$B/KCDDLSS.log" "$B/KCDDLSS.cmd" "$B"/KCDDLSS_*.ppm && echo "Mod: Bin/Win64/KCDDLSS.asi and its settings removed."
if [ -e "$B/nvngx_dlss.dll" ]; then
  if [ "$(sha "$B/nvngx_dlss.dll")" = "$DLSS_SHA" ]; then rm -f "$B/nvngx_dlss.dll" "$B/NVIDIA-DLSS-LICENSE.txt" && echo "DLSS: Bin/Win64/nvngx_dlss.dll removed."
  else echo "DLSS: Bin/Win64/nvngx_dlss.dll is not the file this mod installs. Left alone."; fi
fi
for e in $FG_SHAS; do f=${e%%:*}; [ -e "$B/$f" ] || continue
  if [ "$(sha "$B/$f")" = "${e#*:}" ]; then rm -f "$B/$f"; else echo "Frame generation: Bin/Win64/$f is not the file this mod installs. Left alone."; fi
done
rm -rf "$B/KCDDLSS-Licenses"; echo "Frame generation: its files removed from Bin/Win64."
@OPTI@if [ -e "$B/OptiScaler.dll" ]; then
@OPTI@  if [ "$(sha "$B/OptiScaler.dll")" = "$OPTI_SHA" ]; then
@OPTI@    rm -rf "$B/OptiScaler.dll" "$B/OptiScaler.ini" "$B/OptiScaler.log" "$B/libxess.dll" "$B/libxess_dx11.dll" "$B/libxell.dll" \
@OPTI@           "$B/amd_fidelityfx_dx12.dll" "$B/amd_fidelityfx_upscaler_dx12.dll" "$B/amd_fidelityfx_vk.dll" "$B/OptiScaler-Licenses" "$B/D3D12_Optiscaler" &&
@OPTI@      echo "OptiScaler: its files removed from Bin/Win64."
@OPTI@  else echo "OptiScaler: Bin/Win64/OptiScaler.dll is not the file this mod installs. Left alone."; fi
@OPTI@fi
for MODS in "$GAME/Mods" "$GAME/mods"; do
  [ -d "$MODS/KCDDLSS" ] && rm -rf "$MODS/KCDDLSS" && echo "Menu: Mods/KCDDLSS removed."
  [ -f "$MODS/mod_order.txt" ] && grep -qix 'KCDDLSS' "$MODS/mod_order.txt" && { grep -vix 'KCDDLSS' "$MODS/mod_order.txt" > "$MODS/mod_order.kcddlss-tmp"; mv -f "$MODS/mod_order.kcddlss-tmp" "$MODS/mod_order.txt"; }
done
if [ -e "$B/KCDGrassFix.asi.off" ] && [ ! -e "$B/KCDGrassFix.asi" ]; then mv -f "$B/KCDGrassFix.asi.off" "$B/KCDGrassFix.asi" && echo "Grass: standalone 30 FPS Grass Fix restored (KCDGrassFix.asi)."; fi
LOADER_GONE=0
if [ ! -e "$B/version.dll" ]; then
  echo "Loader: no version.dll there."; LOADER_GONE=1
elif [ "$(sha "$B/version.dll")" != "$UAL_SHA" ]; then
  echo "Loader: Bin/Win64/version.dll is not the file this mod installs. Left alone."
elif [ -n "$(find "$B" "$B/scripts" "$B/plugins" -maxdepth 1 -iname '*.asi' 2>/dev/null | head -n 1)" ]; then
  echo "Loader: another .asi plugin is still in Bin/Win64. version.dll left in place for it."
else
  rm -f "$B/version.dll" "$B/Ultimate-ASI-Loader-LICENSE.txt" && echo "Loader: Bin/Win64/version.dll removed."; LOADER_GONE=1
fi

if [ $LOADER_GONE = 1 ]; then
  while IFS= read -r r; do
    [ -n "$r" ] || continue
    LC_ALL=C grep -qxF "$LINE" "$r" || continue
    pfx=$(dirname "$r")
    for i in 1 2 3 4 5 6 7 8 9 10; do prefix_busy "$pfx" || break; read -r -t 1 _ < /dev/null; done
    prefix_busy "$pfx" && die "Proton is still running for this game. Wait a few seconds and run this again."
    cp -p "$r" "$r.kcddlss-backup" || die "Could not back up $r."
    LC_ALL=C awk -v line="$LINE" '
      /^\[Software\\\\Wine\\\\DllOverrides\]/ {f=1}
      f && /^$/ {f=0}
      f && $0 == line {next}
      {print}' "$r.kcddlss-backup" > "$r.kcddlss-tmp" && mv -f "$r.kcddlss-tmp" "$r" ||
      die "Could not edit $r (backup: $r.kcddlss-backup)."
    echo "Proton prefix: override removed (backup: user.reg.kcddlss-backup)."
  done < <(steam_libs | while IFS= read -r lib; do
             r=$lib/steamapps/compatdata/379430/pfx/user.reg; [ -f "$r" ] && echo "$(cd "$(dirname "$r")" && pwd -P)/user.reg"
           done | awk '!seen[$0]++')
  mapfile -t cfgs < <(user_configs)
  if [ ${#cfgs[@]} -gt 0 ] && command -v python3 >/dev/null && { lo_py check "${cfgs[@]}"; [ $? = 3 ]; }; then
    echo "Steam launch option: not set, nothing to remove."
  elif [ ${#cfgs[@]} -gt 0 ]; then
    if ! command -v python3 >/dev/null || ! wait_steam_closed; then
      echo "Steam launch option: not changed. Remove WINEDLLOVERRIDES=\"version=n,b\" from the game's launch options"
      echo "yourself (Properties > General > Launch Options). Left in place it does nothing without the loader."
    else
      echo "Steam launch option:"
      lo_py remove "${cfgs[@]}"
    fi
  fi
fi

rm -f "$GAME/KCDDLSS-Uninstall.sh"
echo
echo "Done. The game renders as before (its own TAA and upscaling settings apply again)."
