#!/bin/bash
# DLSS for Kingdom Come: Deliverance @VERSION@ - installer and uninstaller for the Mac (CrossOver).
#   bash Install-Mac.sh                       finds the game in your CrossOver bottles and installs the mod
#   bash Uninstall-Mac.sh                     takes it out again (the same script under another name)
#   Both also take: "BOTTLE NAME", or "BOTTLE NAME" "/path/to/KingdomComeDeliverance"
# What the installer does (nothing else):
#   1. Checks that the game and all CrossOver bottles are closed.
#   2. Copies install/KCDDLSS.asi, install/KCDDLSS.ini (kept if present) and install/version.dll (Ultimate ASI
#      Loader; a different version.dll already there is left alone) to Bin/Win64, next to KingdomCome.exe.
#   3. In the bottle's cxbottle.conf: graphics D3DMetal (DXMT stays if you had chosen it) and CrossOver's DLSS
#      switch on (DLSS calls then run on Apple's MetalFX).
#   4. In the bottle's registry, for KingdomCome.exe only: load version.dll from the game folder.
# The old values are kept in KCDDLSS-mac.txt in the bottle's folder; the uninstaller puts them back.
set -u

UAL_SHA=@UAL_SHA@   # install/version.dll
CXBOTTLES=${CXBOTTLES:-$HOME/Library/Application Support/CrossOver/Bottles}
EXE=KingdomCome.exe
KEY="HKCU\\Software\\Wine\\AppDefaults\\$EXE\\DllOverrides"
TAB=$(printf '\t')
SELF=$(cd "$(dirname "$0")" && pwd -P)
case $(basename "$0") in [Uu]ninstall*) MODE=uninstall;; *) MODE=install;; esac

die() { echo; echo "ERROR: $*"; echo "Nothing more was changed."; exit 1; }
sha() { shasum -a 256 "$1" | cut -d' ' -f1; }
bin_dir() {  # the folder in Bin that holds KingdomCome.exe; the known names first (Epic's, Win64), others can be backups. Epic and GOG write "bin"
  local d
  for d in "$1"/[Bb]in/Win64MasterMasterEpicPGO "$1"/[Bb]in/Win64 "$1"/[Bb]in/*; do [ -f "$d/$EXE" ] && { echo "$d"; return 0; }; done
  return 1
}
is_kcd2() {  # Kingdom Come: Deliverance II has the same folders and the same KingdomCome.exe
  case $(basename "$1" | tr '[:upper:]' '[:lower:]') in *deliverance2|*"deliverance 2"|*"deliverance ii"|*deliveranceii) return 0;; esac
  [ -d "$1/Data/Levels/trosecko" ] || [ -d "$1/data/levels/trosecko" ]
}
games() {  # bottle <tab> game folder
  local b e
  for b in "$CXBOTTLES"/*/; do
    [ -d "${b}drive_c" ] || continue
    find "${b}drive_c" -maxdepth 8 -type f -ipath "*/bin/*/$EXE" 2>/dev/null | sed 's|/[Bb]in/[^/]*/[^/]*$||' | sort -u | while IFS= read -r e; do
      bin_dir "$e" >/dev/null && ! is_kcd2 "$e" && printf '%s\t%s\n' "$(basename "$b")" "$e"; done
  done
}
conf_get() {  # value of KEY in [EnvironmentVariables], "-" when there is none
  awk -v k="\"$1\"" '/^\[/ { sec = ($0 ~ /^\[EnvironmentVariables\]/) }
    sec && index($0, k) == 1 { v = substr($0, length(k) + 1); sub(/^[ \t]*=[ \t]*"/, "", v); sub(/"[ \t\r]*$/, "", v); r = v; f = 1 }
    END { print f ? r : "-" }' "$CONF"
}
conf_set() {  # conf_set KEY VALUE: replaced or added in [EnvironmentVariables]; "-" takes the line out
  awk -v k="\"$1\"" -v v="$2" '
    function put() { if (v != "-") print k " = \"" v "\""; done = 1 }
    /^\[/ { if (sec && !done) put(); sec = ($0 ~ /^\[EnvironmentVariables\]/) }
    sec && index($0, k) == 1 { if (!done) put(); next }
    { print }
    END { if (!done && v != "-") { if (!sec) print "[EnvironmentVariables]"; put() } }' "$CONF" > "$CONF.kcdtmp" &&
    [ -s "$CONF.kcdtmp" ] && cat "$CONF.kcdtmp" > "$CONF" && rm -f "$CONF.kcdtmp" || die "$CONF could not be changed."
}

[ "$(uname -s)" = Darwin ] || [ -n "${KCD_TEST:-}" ] || die "This script is for macOS."
CXAPP=${CXAPP:-}
if [ -z "$CXAPP" ]; then for a in /Applications/CrossOver.app "$HOME/Applications/CrossOver.app"; do [ -d "$a" ] && { CXAPP=$a; break; }; done; fi
WINE="$CXAPP/Contents/SharedSupport/CrossOver/bin/wine"
[ -x "$WINE" ] || die "CrossOver was not found in the Applications folder."

BOTTLE=${1:-}; G=${2:-}
if [ -n "$G" ]; then
  G=${G%/}; bin_dir "$G" >/dev/null || die "There is no $EXE in $G/Bin."
  is_kcd2 "$G" && die "$G is Kingdom Come: Deliverance II. This mod is for the first game."
else
  L=$(games); [ -n "$BOTTLE" ] && L=$(printf '%s\n' "$L" | awk -F'\t' -v b="$BOTTLE" '$1 == b')
  [ -n "$L" ] || die "Kingdom Come: Deliverance was not found in ${BOTTLE:+the bottle \"$BOTTLE\" of }CrossOver.
Give the bottle and the game folder yourself:
  bash $(basename "$0") \"BOTTLE NAME\" \"/path/to/KingdomComeDeliverance\""
  if [ "$(printf '%s\n' "$L" | wc -l | tr -d ' ')" != 1 ]; then
    echo "The game is in more than one place:"; printf '%s\n' "$L" | sed "s/$TAB/: /"
    die "Say which one: bash $(basename "$0") \"BOTTLE NAME\" \"/path/to/KingdomComeDeliverance\""
  fi
  BOTTLE=${L%%"$TAB"*}; G=${L#*"$TAB"}
fi
B=$(bin_dir "$G"); BN=${B#"$G"/}; CONF=$CXBOTTLES/$BOTTLE/cxbottle.conf; STATE=$CXBOTTLES/$BOTTLE/KCDDLSS-mac.txt
[ -f "$CONF" ] || die "There is no bottle named \"$BOTTLE\"."
echo "Bottle: $BOTTLE"; echo "Game:   $G"
pgrep -f "[Bb]in.[^/\\]*.KingdomCome[.]exe" >/dev/null && die "The game is running. Quit it first."   # macOS shows the whole Windows path as the name
pgrep -x wineserver >/dev/null && die "A CrossOver bottle is still running. Quit Steam in it (menu Steam > Exit) and the CrossOver app,
wait a few seconds and run this again."

if [ "$MODE" = uninstall ]; then
  for f in KCDDLSS.asi KCDDLSS.ini KCDDLSS.log KCDDLSS.prev.log KCDDLSS-menu.xml KCDDLSS.cmd; do [ -e "$B/$f" ] || continue; rm -f "$B/$f" || die "Could not delete $BN/$f (no permission?)."; echo "Deleted: $f"; done
  KEEP=
  f=$({ find -L "$B" -maxdepth 1 -iname '*.asi'; find -L "$B/scripts" "$B/plugins" "$B/update" -iname '*.asi'; } 2>/dev/null | head -n 1)   # the loader also looks in every folder inside those three
  [ -n "$f" ] && KEEP="$BN still has another plugin ($(basename "$f"))"
  if [ -f "$B/version.dll" ] && [ "$(sha "$B/version.dll")" != "$UAL_SHA" ]; then KEEP="$BN/version.dll is not from this mod"; fi
  if [ -n "$KEEP" ]; then echo "Loader kept: $KEEP."
  else
    if [ -f "$B/version.dll" ]; then rm -f "$B/version.dll" || die "Could not delete $BN/version.dll (no permission?)."; echo "Deleted: version.dll"; fi
    if grep -q '^override=new$' "$STATE" 2>/dev/null; then "$WINE" --bottle "$BOTTLE" reg delete "$KEY" /v version /f >/dev/null 2>&1 && echo "Registry line removed."; fi
  fi
  if [ -f "$STATE" ]; then
    while IFS='=' read -r k v; do case $k in CX_GRAPHICS_BACKEND|D3DM_ENABLE_METALFX|DXMT_ENABLE_NVEXT)
      now=$(conf_get "$k"); set=$(sed -n "s/^set_$k=//p" "$STATE")
      if [ "$now" = "$set" ]; then conf_set "$k" "$v"; else echo "$k was changed after the installation: left alone."; fi;; esac; done < "$STATE"
    rm -f "$STATE"; echo "CrossOver's graphics settings are as before."
  fi
  echo; echo "Done. The mod is removed."; exit 0
fi

for f in KCDDLSS.asi KCDDLSS.ini version.dll; do [ -f "$SELF/install/$f" ] || die "install/$f is missing from $SELF. Extract the whole archive."; done
[ "$(sha "$SELF/install/version.dll")" = "$UAL_SHA" ] || die "install/version.dll is damaged. Download the mod again."
[ "$(uname -m)" = arm64 ] || [ -n "${KCD_TEST:-}" ] || echo "NOTE: this Mac has an Intel processor. DLSS through MetalFX was only tested on Apple silicon."
V=$(sed -n '/CFBundleShortVersionString/{n;s/.*<string>\(.*\)<\/string>.*/\1/p;}' "$CXAPP/Contents/Info.plist" 2>/dev/null)
case ${V%%.*} in ''|*[!0-9]*) ;; *) [ "${V%%.*}" -ge 26 ] || echo "NOTE: CrossOver $V is older than 26, the version this was tested with (26.3). Update it if DLSS does not start.";; esac

# 1. The mod's files
cp -X "$SELF/install/KCDDLSS.asi" "$B/KCDDLSS.asi" 2>/dev/null || cp "$SELF/install/KCDDLSS.asi" "$B/KCDDLSS.asi" || die "Could not copy KCDDLSS.asi to $B."
echo "Mod: KCDDLSS.asi copied."
if [ -f "$B/KCDDLSS.ini" ]; then echo "Settings: your KCDDLSS.ini is kept."
else cp "$SELF/install/KCDDLSS.ini" "$B/KCDDLSS.ini" || die "Could not copy KCDDLSS.ini to $B."; echo "Settings: KCDDLSS.ini copied."; fi
if [ -f "$B/version.dll" ] && [ "$(sha "$B/version.dll")" != "$UAL_SHA" ]; then echo "Loader: a different version.dll is already there. Left alone."
else cp "$SELF/install/version.dll" "$B/version.dll" || die "Could not copy version.dll to $B."; echo "Loader: version.dll copied (Ultimate ASI Loader)."; fi

# 2. CrossOver's graphics settings
OLD=$(conf_get CX_GRAPHICS_BACKEND); case $OLD in d3dmetal|dxmt) NEW=$OLD;; *) NEW=d3dmetal;; esac
FIRST=; [ -f "$STATE" ] || FIRST=1
if [ -n "$FIRST" ]; then
  { echo "# KCDDLSS: values before the installation, used by Uninstall-Mac.sh"
    for k in CX_GRAPHICS_BACKEND D3DM_ENABLE_METALFX DXMT_ENABLE_NVEXT; do echo "$k=$(conf_get "$k")"; done
    echo "set_CX_GRAPHICS_BACKEND=$NEW"; echo "set_D3DM_ENABLE_METALFX=1"; echo "set_DXMT_ENABLE_NVEXT=1"; } > "$STATE" || die "Could not write $STATE."
fi
conf_set CX_GRAPHICS_BACKEND "$NEW"; conf_set D3DM_ENABLE_METALFX 1; conf_set DXMT_ENABLE_NVEXT 1
echo "CrossOver: graphics $NEW, DLSS on."

# 3. The loader: Wine takes its own version.dll otherwise
CUR=$("$WINE" --bottle "$BOTTLE" reg query "$KEY" /v version 2>/dev/null | tr -d '\r' | awk '$1 == "version" { print $3 }')
case $CUR in
  native*) echo "Registry: version.dll is already loaded from the game folder.";;
  *) "$WINE" --bottle "$BOTTLE" reg add "$KEY" /v version /t REG_SZ /d native,builtin /f >/dev/null 2>&1 || die "The registry line for version.dll could not be written.
Set it by hand: CrossOver > the bottle > Wine Configuration > Libraries: add \"version\" (native, then builtin)."
     grep -q '^override=' "$STATE" || echo "override=new" >> "$STATE"; echo "Registry: version.dll is loaded from the game folder.";;
esac

cat <<'EOF'

Done. Start the game from Steam in the bottle as usual.
- The mod picks a mode for your screen at the first start. To change it: Settings > Advanced Graphics Settings >
  DLSS / Upscaling. On a MacBook Air, Performance gives more frames.
- The game picks "Low" by itself on a Mac: look at Settings > Graphics Settings > Overall image quality.
- For the full Retina resolution switch on "High Resolution Mode" for the bottle in CrossOver.
EOF
