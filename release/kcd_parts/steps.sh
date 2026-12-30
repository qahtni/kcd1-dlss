# Choice of the game folder and the Proton setting for the loader (version.dll). Goes after common.sh; needs die().
LINE='"version"="native,builtin"'
pick_game() {  # sets GAME, B, BN, E, MODS from the first argument or the search
  local found i n d
  GAME=   # not one from the environment
  if [ $# -ge 1 ]; then
    for d in "$1" "$1/.." "$1/../.."; do is_game "$d" && { GAME=$(cd "$d" && pwd -P); break; }; done
    [ -n "${GAME:-}" ] || die "No Kingdom Come: Deliverance in $1. It is the folder that holds Bin, Data and Engine."
  else
    mapfile -t found < <(find_game | awk '!seen[$0]++')
    if [ ${#found[@]} -eq 0 ]; then
      die "Kingdom Come: Deliverance not found. Run it with the game folder:
  bash $(basename "$0") \"/path/to/KingdomComeDeliverance\""
    elif [ ${#found[@]} -eq 1 ]; then
      GAME=${found[0]}
    else
      echo "Found more than one copy of the game:"; for i in "${!found[@]}"; do echo "  $((i + 1))) ${found[$i]}"; done
      [ -t 0 ] || die "Run it again with the game folder as the first argument."
      read -r -p "Which one? Number: " n
      [[ "$n" =~ ^[0-9]+$ ]] && [ "$n" -ge 1 ] && [ "$n" -le ${#found[@]} ] || die "No such number."
      GAME=${found[$((n - 1))]}
    fi
  fi
  echo "Game folder: $GAME"
  B=$(bin_dir "$GAME"); BN=${B#"$GAME"/}; E=$(sub "$GAME" engine)
  MODS=$(sub "$GAME" mods); [ -n "$MODS" ] || MODS=$GAME/Mods
}
prefixes() {  # user.reg of the game's Steam Proton prefix(es)
  steam_libs | while IFS= read -r lib; do
    r=$lib/steamapps/compatdata/379430/pfx/user.reg; [ -f "$r" ] && echo "$(cd "$(dirname "$r")" && pwd -P)/user.reg"
  done | awk '!seen[$0]++'
}
is_steam_game() { steam_copy; }
wait_prefix() {
  local i
  for i in 1 2 3 4 5 6 7 8 9 10; do prefix_busy "$1" || return 0; sleep 1; done
  prefix_busy "$1" && die "Proton is still running for this game. Wait a few seconds and run this again."
}
prefix_add() {  # "version"="native,builtin" in the DLL overrides of every prefix; PFX=1 = it is set in one of them
  local r
  PFXSEEN=0
  while IFS= read -r r; do
    [ -n "$r" ] || continue
    PFXSEEN=1; wait_prefix "$(dirname "$r")"
    if prefix_has "$r"; then
      echo "Proton prefix: override already set."; PFX=1; continue
    fi
    if LC_ALL=C awk '/^\[Software\\\\Wine\\\\DllOverrides\]/ {f=1; next} f && /^$/ {f=0} f && /^"\*?version"=/ {found=1} END {exit !found}' "$r"; then
      echo "Proton prefix: a different setting for version.dll is already there. Left alone: $r"; continue
    fi
    LC_ALL=C grep -q '^\[Software\\\\Wine\\\\DllOverrides\]' "$r" || { echo "Proton prefix: no DLL override list in $r. Left alone."; continue; }
    cp -p "$r" "$r.@KCD_MOD@-backup" || die "Could not back up $r."
    LC_ALL=C awk -v line="$LINE" '
      /^\[Software\\\\Wine\\\\DllOverrides\]/ {f=1}
      f && /^$/ {print line; f=0}
      {print}
      END {if (f) print line}' "$r.@KCD_MOD@-backup" > "$r.@KCD_MOD@-tmp" && mv -f "$r.@KCD_MOD@-tmp" "$r" ||
      die "Could not edit $r (backup: $r.@KCD_MOD@-backup)."
    echo "Proton prefix: override added (backup: user.reg.@KCD_MOD@-backup)."; PFX=1
  done < <(prefixes)
  [ $PFXSEEN = 1 ] || echo "Proton prefix: none found for this game yet (it appears after the first start)."
  return 0
}
prefix_remove() {
  local r
  while IFS= read -r r; do
    [ -n "$r" ] || continue
    prefix_has "$r" || continue
    wait_prefix "$(dirname "$r")"
    cp -p "$r" "$r.@KCD_MOD@-backup" || die "Could not back up $r."
    LC_ALL=C awk -v line="$LINE" '
      /^\[Software\\\\Wine\\\\DllOverrides\]/ {f=1}
      f && /^$/ {f=0}
      f && $0 == line {next}
      {print}' "$r.@KCD_MOD@-backup" > "$r.@KCD_MOD@-tmp" && mv -f "$r.@KCD_MOD@-tmp" "$r" || die "Could not edit $r (backup: $r.@KCD_MOD@-backup)."
    echo "Proton prefix: override removed (backup: user.reg.@KCD_MOD@-backup)."
  done < <(prefixes)
}
