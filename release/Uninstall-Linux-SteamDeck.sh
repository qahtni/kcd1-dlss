#!/usr/bin/env bash
# DLSS for Kingdom Come: Deliverance @VERSION@ - uninstaller for Steam Deck / Linux (Proton).
#   bash KCDDLSS-Uninstall.sh                  (in the game folder, put there by the installer)
#   bash Uninstall-Linux-SteamDeck.sh [game folder] (in the extracted archive)
# What it does (nothing else):
#   1. Checks the game is closed.
#   2. Deletes Bin/Win64/KCDDLSS.asi, KCDDLSS.ini, KCDDLSS.log and the nvngx_dlss.dll this mod installed,
#      the frame generation files it installed and KCDDLSS-Licenses;
#      renames KCDGrassFix.asi.off and KCDWater.asi.off back to .asi (30 FPS Grass & Water Fix).
#   3. Deletes Bin/Win64/version.dll if it is the loader this mod installed and no other .asi
#      plugin is left there (another plugin would still need it).
#   4. If the loader was deleted: removes the line "version"="native,builtin" from the game's
#      Proton prefix and WINEDLLOVERRIDES="version=n,b" from its Steam launch options (Steam has to
#      be closed for that; backups kept). Only for the copy that Steam starts.
@OPTI@#   5. Deletes the OptiScaler files this download installed (OptiScaler.dll recognised by its
@OPTI@#      checksum, OptiScaler.ini, OptiScaler.log, the FSR / XeSS files, D3D12_Optiscaler, OptiScaler-Licenses).
set -u

if [ ! -t 1 ] && [ -z "${KDL_TERM:-}" ] && { [ -n "${DISPLAY:-}" ] || [ -n "${WAYLAND_DISPLAY:-}" ]; }; then
  command -v konsole >/dev/null && KDL_TERM=1 exec konsole --hold -e bash "$0" "$@"
  command -v xterm >/dev/null && KDL_TERM=1 exec xterm -hold -e bash "$0" "$@"
fi

UAL_SHA=@UAL_SHA@   # the version.dll this mod installs
KNOWN="@KNOWN_SHAS@"   # every library a version of this mod (either download) has installed, name:sha256
LINE='"version"="native,builtin"'
die() { echo; echo "ERROR: $*"; echo "Nothing more was changed."; exit 1; }
@KCD_COMMON@

SELF=$(cd "$(dirname "$0")" && pwd -P)
echo "DLSS for Kingdom Come: Deliverance @VERSION@ - uninstall"
[ $# = 0 ] && [ "$(basename "$0")" = KCDDLSS-Uninstall.sh ] && set -- "$SELF"   # the installed copy: only its own game folder, never another copy of the game
if [ $# -ge 1 ]; then
  is_game "$1" || die "No Kingdom Come: Deliverance in $1 (it is the folder with Bin, Data and Engine)."
  GAME=$(cd "$1" && pwd -P)
else
  mapfile -t found < <(find_game | awk '!seen[$0]++')
  [ ${#found[@]} -ge 1 ] || die "Kingdom Come: Deliverance not found. Run it with the game folder as the first argument."
  [ ${#found[@]} -eq 1 ] || die "Found more than one copy of the game. Run it with the game folder as the first argument."
  GAME=${found[0]}
fi
echo "Game folder: $GAME"
B=$(bin_dir "$GAME"); BN=${B#"$GAME"/}
pgrep -f '[K]ingdomCome\.exe' >/dev/null && die "The game is running. Close it first."

rm -f "$B/KCDDLSS.asi" "$B/KCDDLSS.ini" "$B/KCDDLSS.log" "$B/KCDDLSS.prev.log" "$B/KCDDLSS.cmd" "$B"/KCDDLSS_*.ppm || die "Could not delete the mod from $B (no permission?)."
echo "Mod: $BN/KCDDLSS.asi and its settings removed."
HADOPTI=0; [ -e "$B/OptiScaler.dll" ] && HADOPTI=1
for e in $KNOWN; do f=${e%%:*}; [ -e "$B/$f" ] && [ "$(sha "$B/$f")" = "${e#*:}" ] && { rm -f "$B/$f" || die "Could not delete $BN/$f (no permission?)."; }; done
[ -e "$B/nvngx_dlss.dll" ] || rm -f "$B/NVIDIA-DLSS-LICENSE.txt"
own_dir() {  # FOLDER FILE...: only our own files, then the folder if nothing else is in it
  local d=$B/$1 f; shift; [ -L "$d" ] && { rm -f "$d"; return 0; }   # a link: only the link goes
  [ -d "$d" ] || return 0
  for f; do rm -f "$d/$f"; done
  rmdir "$d" 2>/dev/null || echo "  $BN/$(basename "$d") has other files in it. Left there."
}
own_dir KCDDLSS-Licenses AMD-FidelityFX-LICENSE.txt NVIDIA-Reflex-LICENSE.txt NVIDIA-RTX-SDKs-LICENSE.txt NVIDIA-Streamline-3rd-party.txt NVIDIA-Streamline-LICENSE.txt
if [ $HADOPTI = 1 ] && [ ! -e "$B/OptiScaler.dll" ]; then
  rm -f "$B/OptiScaler.ini" "$B/OptiScaler.log" "$B/libxess.dll" "$B/libxess_dx11.dll" "$B/libxell.dll" "$B/amd_fidelityfx_dx12.dll" \
         "$B/amd_fidelityfx_upscaler_dx12.dll" "$B/amd_fidelityfx_vk.dll" && echo "OptiScaler: its files removed from $BN."
  own_dir OptiScaler-Licenses DirectX_LICENSE.txt FidelityFX_v1_LICENSE.md FidelityFX_v2_LICENSE.md OptiScaler-LICENSE.txt XeSS_LICENSE.txt
  own_dir D3D12_Optiscaler D3D12Core.dll
fi
echo "Libraries: DLSS and frame generation files of this mod removed from $BN."
for f in $(printf '%s\n' $KNOWN | cut -d: -f1 | sort -u); do [ -e "$B/$f" ] && echo "  $f is not a file this mod installs. Left alone."; done
for MODS in "$GAME/Mods" "$GAME/mods"; do
  [ -d "$MODS/KCDDLSS" ] && rm -rf "$MODS/KCDDLSS" && echo "Menu: Mods/KCDDLSS removed."
  [ -f "$MODS/mod_order.txt" ] && grep -qix 'KCDDLSS' "$MODS/mod_order.txt" && { grep -vix 'KCDDLSS' "$MODS/mod_order.txt" > "$MODS/mod_order.kcddlss-tmp"; mv -f "$MODS/mod_order.kcddlss-tmp" "$MODS/mod_order.txt"; }
done
if [ -e "$B/KCDGrassFix.asi.off" ] && [ ! -e "$B/KCDGrassFix.asi" ]; then mv -f "$B/KCDGrassFix.asi.off" "$B/KCDGrassFix.asi" && echo "Grass: standalone 30 FPS Grass Fix restored (KCDGrassFix.asi)."; fi
if [ -e "$B/KCDWater.asi.off" ] && [ ! -e "$B/KCDWater.asi" ]; then mv -f "$B/KCDWater.asi.off" "$B/KCDWater.asi" && echo "Water: separate water plugin restored (KCDWater.asi)."; fi
LOADER_GONE=0
if [ ! -e "$B/version.dll" ]; then
  echo "Loader: no version.dll there."; LOADER_GONE=1
elif [ "$(sha "$B/version.dll")" != "$UAL_SHA" ]; then
  echo "Loader: $BN/version.dll is not the file this mod installs. Left alone."
elif other_asi; then
  echo "Loader: another .asi plugin is still in $BN. version.dll left in place for it."
else
  rm -f "$B/version.dll" "$B/Ultimate-ASI-Loader-LICENSE.txt" || die "Could not delete $BN/version.dll (no permission?)."
  echo "Loader: $BN/version.dll removed."; LOADER_GONE=1
fi

if [ $LOADER_GONE = 1 ] && ! steam_copy; then
  echo "This copy is not started by Steam: Steam's settings are left alone. You can remove the environment variable"
  echo "WINEDLLOVERRIDES (value version=n,b) from the game's settings in Heroic or Lutris; it does nothing without the loader."
elif [ $LOADER_GONE = 1 ] && other_steam_copy; then
  echo "Steam settings: left alone, another copy of the game in Steam still has a loader and needs them."
elif [ $LOADER_GONE = 1 ] && [ -n "$(lost_steam_copy)" ]; then
  echo "Steam settings: left alone. Steam also has the game in $(lost_steam_copy | head -n 1),"
  echo "a drive that is not connected now, and a copy there may need them. Without the loader they do nothing."
elif [ $LOADER_GONE = 1 ]; then
  while IFS= read -r r; do
    [ -n "$r" ] || continue
    prefix_has "$r" || continue
    pfx=$(dirname "$r")
    for i in 1 2 3 4 5 6 7 8 9 10; do prefix_busy "$pfx" || break; sleep 1; done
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

rm -f "$GAME/KCDDLSS-Uninstall.sh" "$GAME/KCDDLSS-README.txt"
echo
echo "Done. The game renders as before."
echo "If the picture has no anti-aliasing now (versions up to 1.1.1 could leave it off): Settings, Graphics, Antialiasing."
