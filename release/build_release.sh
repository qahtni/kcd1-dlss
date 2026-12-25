#!/usr/bin/env bash
# Builds dist/KCDDLSS-<version>.7z (the archive for Nexus / GitHub Releases).
# usage: release/build_release.sh <version> UAL_DINPUT8_DLL UAL_LICENSE NVNGX_DLSS_DLL DLSS_LICENSE
#   UAL_DINPUT8_DLL = dinput8.dll from Ultimate ASI Loader v10.0.2 (Ultimate-ASI-Loader-NoPDB_x64.zip), shipped as version.dll
#   UAL_LICENSE     = that project's LICENSE (MIT)
#   NVNGX_DLSS_DLL  = nvngx_dlss.dll (DLSS 310.x; version read from the file by the script)
#   DLSS_LICENSE    = NVIDIA RTX SDKs licence text (the DLSS SDK's LICENSE.txt)
# Needs tools/asi/out/KCDDLSS.asi (run tools/asi/build.sh first; or ASI=<file> env to use another binary), tools/windows/KCDDLSS.ini and 7z.
# Fills @VERSION@ @ASI_SHA@ @UAL_SHA@ @DLSS_SHA@ @ASI_SIZE@ @UAL_SIZE@ @DLSS_SIZE@ @DLSS_VERSION@, inlines launch_option.py.
# .bat/.ini/README get CRLF; .sh stay LF and executable.
# OptiScaler download: OPTISCALER=<folder of the extracted Optiscaler_0.9.4-final.20260718._MM.7z> (env) builds
#   dist/KCDDLSS-<version>-OptiScaler.7z instead (top folder KCDDLSS-OptiScaler): no nvngx_dlss.dll; install/OptiScaler/ =
#   OptiScaler.dll, OptiScaler.ini (Dx11Upscaler=fsr31_12, the only change), the FSR / XeSS DLLs, D3D12_Optiscaler/D3D12Core.dll, Licenses (the release's
#   AMD / Intel texts + OptiScaler's GPL-3.0 text, OPTISCALER_LICENSE env, default downloads/optiscaler-license/LICENSE).
#   Template lines starting @OPTI@ are used instead of lines starting @STD@; OPTISCALER-included.txt ships as OPTISCALER.txt.
# Frame generation (1.1.0): install/FrameGeneration/ = AMD's amd_fidelityfx_framegeneration_dx12.dll (both downloads; from the OptiScaler 0.9.4
#   archive, FG_AMD env) and, in the standard download, NVIDIA Streamline 2.14.16 (FG_SL env = folder with the SDK's bin/x64 sl.*.dll,
#   nvngx_dlssg.dll and its licence texts) + Licenses. Fills @FG_SIZES@ (name:size, .bat) and @FG_SHAS@ (name:sha256, .sh).
set -euo pipefail
[ $# -eq 5 ] || { echo "usage: $0 <version> UAL_DINPUT8_DLL UAL_LICENSE NVNGX_DLSS_DLL DLSS_LICENSE"; exit 2; }
VER=$1; UAL=$(realpath "$2"); LIC=$(realpath "$3"); DLSS=$(realpath "$4"); DLIC=$(realpath "$5")
cd "$(dirname "$0")/.."
R=release; OPTI=${OPTISCALER:-}
OPTI_FILES="OptiScaler.dll libxess.dll libxess_dx11.dll libxell.dll amd_fidelityfx_dx12.dll amd_fidelityfx_upscaler_dx12.dll amd_fidelityfx_vk.dll"
if [ -n "$OPTI" ]; then
  OPTI=$(realpath "$OPTI"); OPTI_LIC=$(realpath "${OPTISCALER_LICENSE:-downloads/optiscaler-license/LICENSE}")
  OPTI_VERSION=0.9.4; OPTI_SHA=fbfb6676b829dad7e020fb830586a16aa0ec6add78016db48ef12e2ae1803231
  [ "$(sha256sum "$OPTI/OptiScaler.dll" | cut -d' ' -f1)" = "$OPTI_SHA" ] || { echo "$OPTI/OptiScaler.dll is not OptiScaler $OPTI_VERSION"; exit 1; }
  head -2 "$OPTI_LIC" | grep -q 'GNU GENERAL PUBLIC LICENSE' || { echo "$OPTI_LIC is not the GPL text"; exit 1; }
  OPTI_SIZE=$(stat -c %s "$OPTI/OptiScaler.dll"); KEEP=@OPTI@; DROP=@STD@
  OUT=dist/KCDDLSS-$VER-OptiScaler.7z; STAGE=dist/single-optiscaler; TOP=KCDDLSS-OptiScaler
else
  OPTI_VERSION=; OPTI_SHA=; OPTI_SIZE=; KEEP=@STD@; DROP=@OPTI@
  OUT=dist/KCDDLSS-$VER.7z; STAGE=dist/single; TOP=KCDDLSS
fi
S=$STAGE/$TOP
ASI=${ASI:-tools/asi/out/KCDDLSS.asi}; DASI=${DEBUG_ASI:-tools/asi/out/KCDDLSS-debug.asi}; INI=tools/windows/KCDDLSS.ini   # ASI=path overrides the plugin binary (release builds vs. a dev build in out/)
[ -f "$ASI" ] || { echo "$ASI missing: run tools/asi/build.sh first"; exit 1; }
[ -f "$DASI" ] || { echo "$DASI missing: run tools/asi/build.sh first (debug build)"; exit 1; }
[ "$(sha256sum "$UAL" | cut -d' ' -f1)" = 57ec56390c92a18b82f58855e63c93985e254d1e29d5f75cbc28dc08f96c8a12 ] ||
  { echo "$UAL is not dinput8.dll of Ultimate ASI Loader v10.0.2 (x64)"; exit 1; }
DLSS_VERSION=$(python3 -I - "$DLSS" <<'PY'
import re,sys
b=open(sys.argv[1],'rb').read(); m=re.search(rb'F\x00i\x00l\x00e\x00V\x00e\x00r\x00s\x00i\x00o\x00n\x00(?:\x00\x00)+((?:[0-9.,]\x00)+)',b)
v=m.group(1).decode('utf-16-le').replace(',','.').split('.') if m else []
print('.'.join(v[:3]) if len(v)>=3 else 'unknown')
PY
)
FG_AMD=${FG_AMD:-work/fidelityfx-fg/amd_fidelityfx_framegeneration_dx12.dll}; FG_SL=${FG_SL:-work/streamline-2.14.16}; FG_LIC=${FG_LIC:-work/fidelityfx-fg/FidelityFX_v2_LICENSE.md}
FG_FILES=$FG_AMD; [ -n "$OPTI" ] || for f in sl.interposer sl.common sl.dlss_g sl.reflex sl.pcl nvngx_dlssg; do FG_FILES="$FG_FILES $FG_SL/$f.dll"; done
FG_SIZES=; FG_SHAS=
for f in $FG_FILES; do n=$(basename "$f"); h=$(sha256sum "$f" | cut -d' ' -f1)
  grep -qx "$n $(stat -c %s "$f") $h" "$R/known-files.txt" || { echo "$f is not listed in $R/known-files.txt"; exit 1; }
  FG_SIZES="$FG_SIZES $n:$(stat -c %s "$f")"; FG_SHAS="$FG_SHAS $n:$h"; done
FG_SIZES=${FG_SIZES# }; FG_SHAS=${FG_SHAS# }
ASI_SHA=$(sha256sum "$ASI" | cut -d' ' -f1); UAL_SHA=$(sha256sum "$UAL" | cut -d' ' -f1); DLSS_SHA=$(sha256sum "$DLSS" | cut -d' ' -f1)
# every library any release has installed (both downloads): the installers replace these, the uninstallers remove these
KNOWN_SIZES=$(awk '!/^#/ && NF==3 {printf "%s%s:%s", s, $1, $2; s=" "}' $R/known-files.txt); KNOWN_SHAS=$(awk '!/^#/ && NF==3 {printf "%s%s:%s", s, $1, $3; s=" "}' $R/known-files.txt)
grep -qx "nvngx_dlss.dll $(stat -c %s "$DLSS") $DLSS_SHA" $R/known-files.txt || { echo "$DLSS is not listed in $R/known-files.txt"; exit 1; }
[ -z "$OPTI" ] || grep -qx "OptiScaler.dll $OPTI_SIZE $OPTI_SHA" $R/known-files.txt || { echo "OptiScaler.dll is not listed in $R/known-files.txt"; exit 1; }
rm -rf "$STAGE"; mkdir -p "$S/install"
mkdir -p "$S/debug"; cp -p "$DASI" "$S/debug/KCDDLSS.asi"; cp -p "$ASI" "$S/install/KCDDLSS.asi"; cp -p "$UAL" "$S/install/version.dll"
[ -n "$OPTI" ] || cp -p "$DLSS" "$S/install/nvngx_dlss.dll"
G=$S/install/FrameGeneration; mkdir -p "$G/Licenses"; for f in $FG_FILES; do cp -p "$f" "$G/"; done
lic() { iconv -f utf-8 -t utf-8 "$1" >/dev/null 2>&1 && c=utf-8 || c=cp1252; iconv -f $c -t utf-8 "$1" | sed 's/\r$//; s/$/\r/' > "$G/Licenses/$2"; }
lic "$FG_LIC" AMD-FidelityFX-LICENSE.txt
[ -n "$OPTI" ] || { lic "$FG_SL/license.txt" NVIDIA-Streamline-LICENSE.txt; lic "$FG_SL/3rd-party-licenses.md" NVIDIA-Streamline-3rd-party.txt
  lic "$FG_SL/nvngx_dlss.license.txt" NVIDIA-RTX-SDKs-LICENSE.txt; lic "$FG_SL/reflex.license.txt" NVIDIA-Reflex-LICENSE.txt; }
sed 's/\r$//; s/$/\r/' "$INI" > "$S/install/KCDDLSS.ini"
sed 's/\r$//; s/$/\r/' "$LIC" > "$S/install/Ultimate-ASI-Loader-LICENSE.txt"
if [ -z "$OPTI" ]; then sed 's/\r$//; s/$/\r/' "$DLIC" > "$S/install/NVIDIA-DLSS-LICENSE.txt"
else
  O=$S/install/OptiScaler; mkdir -p "$O/Licenses"
  for f in $OPTI_FILES; do cp -p "$OPTI/$f" "$O/$f"; done
  mkdir -p "$O/D3D12_Optiscaler"; cp -p "$OPTI/D3D12_Optiscaler/D3D12Core.dll" "$O/D3D12_Optiscaler/D3D12Core.dll"   # user 11-09: ship it (Agility SDK, FSR 4 on Windows 10)
  python3 -I - "$OPTI/OptiScaler.ini" "$O/OptiScaler.ini" <<'PY'
import sys
s = open(sys.argv[1], 'rb').read()
old = b'\nDx11Upscaler=auto'; assert s.count(old) == 1, 'Dx11Upscaler=auto not found once'
s = s.replace(old, b'\nDx11Upscaler=fsr31_12', 1)   # FSR 3.1 via DX12: upgrades to FSR 4 on RDNA 3/4
# GPU spoofing off: KCD has no DLSS of its own to fool, and with it on OptiScaler 0.9.4 hangs at start when another game in the
# same Steam library has an nvngx_dlss.dll (CreateFileW hook re-enters its own static init; Nexus report 2026-11-15)
for old, new in ((b'\nStreamlineSpoofing=auto', b'\nStreamlineSpoofing=false'), (b'\nDxgi=auto', b'\nDxgi=false')):
    assert s.count(old) == 1, old; s = s.replace(old, new, 1)
open(sys.argv[2], 'wb').write(s)
PY
  for f in FidelityFX_v1_LICENSE.md FidelityFX_v2_LICENSE.md XeSS_LICENSE.txt DirectX_LICENSE.txt; do cp -p "$OPTI/Licenses/$f" "$O/Licenses/$f"; done
  sed 's/\r$//; s/$/\r/' "$OPTI_LIC" > "$O/Licenses/OptiScaler-LICENSE.txt"
fi
# 0.8.0: no Mods/KCDDLSS pak any more; the plugin adds the menu rows in memory (tools/asi/menu_rows.h from tools/menu-mod/MM_AdvancedGraphics.xml)
fill() { sed -e "/^$DROP/d" -e "s/^$KEEP//" "$1" | sed -e "s/@OPTI_VERSION@/$OPTI_VERSION/g; s/@OPTI_SHA@/$OPTI_SHA/; s/@OPTI_SIZE@/$OPTI_SIZE/" -e "s/@VERSION@/$VER/g; s/@ASI_SHA@/$ASI_SHA/; s/@UAL_SHA@/$UAL_SHA/; s/@DLSS_SHA@/$DLSS_SHA/; s/@ASI_SIZE@/$(stat -c %s "$ASI")/; s/@UAL_SIZE@/$(stat -c %s "$UAL")/; s/@DLSS_SIZE@/$(stat -c %s "$DLSS")/; s/@DLSS_VERSION@/$DLSS_VERSION/g; s/@FG_SIZES@/$FG_SIZES/g; s/@FG_SHAS@/$FG_SHAS/g; s/@KNOWN_SIZES@/$KNOWN_SIZES/g; s/@KNOWN_SHAS@/$KNOWN_SHAS/g"; }
for f in Install-Windows.bat Uninstall-Windows.bat Report-Windows.bat README.txt OPTISCALER.txt; do src=$f; [ -n "$OPTI" ] && [ "$f" = OPTISCALER.txt ] && src=OPTISCALER-included.txt; fill "$R/$src" | sed 's/\r$//; s/$/\r/' > "$S/$f"; done
for f in Install-Linux-SteamDeck.sh Uninstall-Linux-SteamDeck.sh; do
  fill "$R/$f" | python3 -I -c 'import sys; s=sys.stdin.read(); py=open(sys.argv[1]).read().rstrip("\n"); assert s.count("@LAUNCH_OPTION_PY@\n")==1; sys.stdout.write(s.replace("@LAUNCH_OPTION_PY@\n", py+"\n"))' "$R/launch_option.py" > "$S/$f"
  chmod 755 "$S/$f"; bash -n "$S/$f"
done
# 1.1.1: the Mac installer and uninstaller are one script, it goes by its own name (standard download only)
[ -n "$OPTI" ] || for f in Install-Mac.sh Uninstall-Mac.sh; do fill "$R/Mac.sh" > "$S/$f"; chmod 755 "$S/$f"; bash -n "$S/$f"; done
! grep -l '@[A-Z_]*@' "$S"/*.sh "$S"/*.bat "$S"/*.txt
mkdir -p dist; rm -f "$OUT"; (cd "$STAGE" && 7z a -t7z -mx=9 "$OLDPWD/$OUT" "$TOP" >/dev/null)
7z t "$OUT" >/dev/null && echo "built $OUT $(stat -c %s "$OUT") bytes, sha256 $(sha256sum "$OUT" | cut -c1-12), DLSS $DLSS_VERSION"
