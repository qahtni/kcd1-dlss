sha() { sha256sum "$1" | cut -d' ' -f1; }
sub() { find -L "$1" -maxdepth 1 -type d -iname "$2" 2>/dev/null | head -n 1; }   # folder by name, any case (GOG has "bin")
bin_dir() {  # the folder in Bin that holds KingdomCome.exe (its name differs: Win64, on Epic Win64MasterMasterEpicPGO)
  # more than one: the known names win, Epic's first (some have a copy of it named Win64); the others are backups
  local b l; b=$(sub "$1" bin); [ -n "$b" ] || return 1
  l=$(find -L "$b" -mindepth 2 -maxdepth 2 -type f -iname kingdomcome.exe -printf '%h\n' 2>/dev/null | sort); [ -n "$l" ] || return 1
  { grep -i '/win64mastermasterepicpgo$' <<< "$l"; grep -i '/win64$' <<< "$l"; echo "$l"; } | head -n 1
}
is_kcd2() {  # Kingdom Come: Deliverance II has the same folders and the same KingdomCome.exe
  local n; n=$(cd "$1" 2>/dev/null && pwd -P) || return 1; n=${n%/[Cc]ontent}; n=$(basename "$n" | tr '[:upper:]' '[:lower:]')
  case $n in *deliverance2|*"deliverance 2"|*"deliverance ii"|*deliveranceii) return 0;; esac
  [ -n "$(find -L "$1" -maxdepth 3 -type d -ipath '*/data/levels/trosecko' 2>/dev/null | head -n 1)" ]
}
is_game() { @ENGINE_CHECK@bin_dir "$1" >/dev/null && ! is_kcd2 "$1"; }
heroic_dirs() {  # install folders of the Epic and GOG games in Heroic (native and Flatpak)
  local c
  for c in "$HOME/.config/heroic" "$HOME/.var/app/com.heroicgameslauncher.hgl/config/heroic"; do
    for c in "$c/legendaryConfig/legendary/installed.json" "$c/gog_store/installed.json"; do
      [ -f "$c" ] || continue   # python3 also reads letters written as \u00f6; without it the plain text has to do
      python3 -I -c 'import json, sys
def walk(x):
    if isinstance(x, dict):
        if isinstance(x.get("install_path"), str): print(x["install_path"])
        for v in x.values(): walk(v)
    elif isinstance(x, list):
        for v in x: walk(v)
sys.stdout.reconfigure(encoding="utf-8", errors="surrogateescape")
walk(json.load(open(sys.argv[1], encoding="utf-8")))' "$c" 2>/dev/null ||
        grep -oE '"install_path"[[:space:]]*:[[:space:]]*"[^"]+"' "$c" | sed 's/^.*:[[:space:]]*"//; s/"$//'
    done
  done
}
steam_libs() {  # every Steam library folder, one per line
  local r
  for r in "$HOME/.local/share/Steam" "$HOME/.steam/steam" "$HOME/.steam/root" \
           "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam" "$HOME/.var/app/com.valvesoftware.Steam/data/Steam"; do
    [ -d "$r/steamapps" ] || continue
    echo "$r"; sed -n 's/^[[:space:]]*"path"[[:space:]]*"\(.*\)"[[:space:]]*$/\1/p' "$r/steamapps/libraryfolders.vdf" 2>/dev/null
  done
}
find_game() {  # candidate game folders, one per line
  local d lib
  for d in @SELF_ORDER@; do is_game "$d" && { (cd "$d" && pwd -P); return; }; done
  steam_libs | while IFS= read -r lib; do d=$lib/steamapps/common/KingdomComeDeliverance; is_game "$d" && (cd "$d" && pwd -P); done
  heroic_dirs | while IFS= read -r d; do is_game "$d" && (cd "$d" && pwd -P); done
  find -H "$HOME/Games" -maxdepth 9 -type f -ipath '*/bin/*/kingdomcome.exe' -printf '%h\n' 2>/dev/null |
    while IFS= read -r d; do d=$(dirname "$(dirname "$d")"); is_game "$d" && (cd "$d" && pwd -P); done
}
steam_roots() {  # Steam installs (not libraries), each once
  local r
  for r in "$HOME/.local/share/Steam" "$HOME/.steam/steam" "$HOME/.steam/root" \
           "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam" "$HOME/.var/app/com.valvesoftware.Steam/data/Steam"; do
    [ -d "$r/userdata" ] && (cd "$r" && pwd -P)
  done | awk '!seen[$0]++'
}
user_configs() {  # every Steam user's localconfig.vdf
  local r f
  steam_roots | while IFS= read -r r; do
    for f in "$r"/userdata/*/config/localconfig.vdf; do
      [ -f "$f" ] && [ "$(basename "$(dirname "$(dirname "$f")")")" != 0 ] && echo "$(stat -c %Y "$f") $f"
    done
  done | sort -rn | cut -d' ' -f2-   # newest first: the account in use
}
steam_running() { pgrep -x steam >/dev/null; }
steam_copy() {  # is $GAME the copy that Steam starts? Steam's settings do nothing for a Heroic or Lutris copy
  local lib
  case $GAME in */[Ss]team[Aa]pps/common/[Kk]ingdom[Cc]ome[Dd]eliverance) return 0;; esac   # not a backup next to it
  while IFS= read -r lib; do
    [ "$(cd "$lib/steamapps/common/KingdomComeDeliverance" 2>/dev/null && pwd -P)" = "$GAME" ] && return 0
  done < <(steam_libs)
  return 1
}
lo_py() {  # Steam launch option editor (source: kcd1-shared/installers/launch_option.py)
  python3 -I - "$@" <<'GAF_PY'
@LAUNCH_OPTION_PY@
GAF_PY
}
wait_steam_closed() {  # 0 = Steam is closed now, 1 = the user skipped or nobody can answer
  local a i
  while steam_running; do
    echo "Steam is running. Steam saves its settings when it closes, which would undo this change."
    [ -t 0 ] || return 1
    echo "Close Steam now: Steam menu > Exit (Desktop Mode: right-click the Steam icon in the taskbar > Exit Steam)."
    read -r -p "Press Enter when Steam is closed, or type S and press Enter to skip this step: " a || return 1
    case $a in s|S) return 1;; esac
    for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do steam_running || break; sleep 1; done
  done
  return 0
}
prefix_busy() {  # is a wineserver of this prefix still alive? (it rewrites user.reg when it exits)
  local p w
  for p in $(pgrep -x wineserver); do   # Proton gives the folder with a / at the end, and maybe through a link: compare the folders, not the text
    w=$(tr '\0' '\n' < "/proc/$p/environ" 2>/dev/null | sed -n 's/^WINEPREFIX=//p' | head -n 1)
    [ -n "$w" ] && [ "$w" -ef "$1" ] && return 0
  done
  return 1
}
other_asi() {  # is another .asi plugin left next to the game, so that the loader is still needed? A folder that cannot be read counts as yes
  local d l   # the loader also looks in every folder inside scripts, plugins and update, in any case (Scripts)
  l=$(find -L "$B" -maxdepth 1 -iname '*.asi' 2>/dev/null) || return 0
  [ -n "$l" ] && return 0
  while IFS= read -r d; do
    [ -n "$d" ] || continue
    l=$(find -L "$d" -iname '*.asi' 2>/dev/null) || return 0
    [ -n "$l" ] && return 0
  done < <(find -L "$B" -mindepth 1 -maxdepth 1 -type d \( -iname scripts -o -iname plugins -o -iname update \) 2>/dev/null)
  return 1
}
other_steam_copy() {  # does another Steam copy of the game have a loader (native and Flatpak Steam, two libraries)? It needs the same Steam settings
  local lib d b
  while IFS= read -r lib; do
    d=$(cd "$lib/steamapps/common/KingdomComeDeliverance" 2>/dev/null && pwd -P) || continue
    [ "$d" = "$GAME" ] && continue
    b=$(bin_dir "$d") && [ -e "$b/version.dll" ] && return 0
  done < <(steam_libs)
  return 1
}
lost_steam_copy() {  # Steam libraries that hold the game by Steam's own list, but are not there now (SD card, external drive), one per line
  local r
  for r in "$HOME/.local/share/Steam" "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam" "$HOME/.var/app/com.valvesoftware.Steam/data/Steam"; do
    sed -n -e 's/^[[:space:]]*"path"[[:space:]]*"\(.*\)"[[:space:]]*$/p\1/p' -e 's/^[[:space:]]*"379430"[[:space:]]*"[^"]*"[[:space:]]*$/g/p' "$r/steamapps/libraryfolders.vdf" 2>/dev/null
  done | awk '/^p/ {p = substr($0, 2)} $0 == "g" && !seen[p]++ {print p}' | while IFS= read -r r; do [ -d "$r/steamapps" ] || echo "$r"; done
}
prefix_has() {  # is the line $LINE in the DLL override list for all programs of this user.reg?
  LC_ALL=C awk -v line="$LINE" '/^\[/ {f = /^\[Software\\\\Wine\\\\DllOverrides\]/} f && $0 == line {ok=1} END {exit !ok}' "$1"
}
