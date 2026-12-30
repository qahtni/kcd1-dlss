#!/bin/bash
# test.sh: every offline check of the plugin in one command (no game, no GPU, about 45 s; everything after the build runs in parallel). Run before every install.
#   ./test.sh          all steps          ./test.sh -v    also print each step's full output
# Steps: 1 build (both plugins, no new warnings)  2 address table vs the stock Steam DLL (python)  3 resolver test (wine)
#        4 unit test: parsers, ini, masked compare, every shader through D3DCompile (wine)
#        5 host test: the SHIPPED release and debug plugins install themselves into the real WHGame.dll image (wine), log checked
#        6 hot-reload swap test, when tools/asi-hot is there
#        7 Mac paths: test/mac_test.c (wine; with DXMT's NGX code when work/mac/ngxtest is there) and the host test with MacMode = 1
#        8 test/dcs_test.c: SwapDeviceContextState for DXMT before 0.81, on a real D3D11 device (wine + xvfb-run), against Wine's own
#        9 water/test_blend.c: the ripple blend at 23 frame rates, against the game's own step rule
# Cannot test: the picture, the GPU driver / DLSS itself, other store builds of the game (no DLL here). See test/README.md.
set -u
cd "$(dirname "$0")"
V=0; [ "${1:-}" = "-v" ] && V=1
DLL=${WHGAME_DLL:?set WHGAME_DLL to the path of your own stock Steam 1.9.8 WHGame.dll}
T=test/tmp; mkdir -p $T; fails=0; export WINEDEBUG=-all
step() {  # step NAME CMD...: run, print one line, keep the output in test/tmp/NAME.log
  local name=$1; shift; local t0=$(date +%s.%N)
  if "$@" > $T/$name.log 2>&1; then printf 'ok    %-9s %5.1fs  %s\n' "$name" "$(echo "$(date +%s.%N) - $t0" | bc)" "$(grep -E '^ok|passed|resolved|OK' $T/$name.log | tail -1 | cut -c1-90)"
  else fails=$((fails+1)); printf 'FAIL  %-9s (output: %s)\n' "$name" "$T/$name.log"; grep -E 'FAIL|rror|warning' $T/$name.log | head -8 | cut -c1-200; fi
  [ $V = 1 ] && cat $T/$name.log
  return 0
}
s_build() {
  ./build.sh > $T/build.out 2>&1 || { tail -5 $T/build.out; return 1; }
  # the two known warnings (unused parameters of ngx_log_cb) are allowed, anything else fails
  local w; w=$(grep -c 'warning:' $T/build.out); local k; k=$(grep 'warning:' $T/build.out | grep -c "unused parameter ‘\(message\|level\)’")
  [ "$w" = "$k" ] || { grep 'warning:' $T/build.out | grep -v "unused parameter ‘\(message\|level\)’"; echo "FAIL new warnings"; return 1; }
  echo "ok both plugins built, $w known warnings, release $(sha256sum out/KCDDLSS.asi | cut -c1-12)"
}
s_table() { python3 addr_check.py addr_sig.h "$DLL" --steam; }
s_blend() { cc -O2 -o $T/test_blend water/test_blend.c -lm && $T/test_blend; }
s_resolver() { x86_64-w64-mingw32-gcc -O2 -o $T/addr_test.exe addr_test.c && wine $T/addr_test.exe "$(winepath -w "$DLL")"; }
s_unit() {   # unit_test, then game_test (console, profile and options page of the game, imitated)
  local t bad=0; for t in unit game; do
    x86_64-w64-mingw32-gcc -DKCDDLSS_DEBUG -Os -ffreestanding -fno-builtin -fno-stack-protector -fno-strict-aliasing -fasynchronous-unwind-tables \
      -fno-tree-loop-distribute-patterns -mno-stack-arg-probe -nostdlib -nostartfiles -Wl,-e,${t}_entry -I. -isystem ffx -o $T/${t}_test.exe test/${t}_test.c out/fgsl.o out/water.o \
      -lkernel32 -ladvapi32 -luser32 || return 1
    mkdir -p $T/$t; ( cd $T/$t && rm -f KCDDLSS.ini && timeout 120 wine ../${t}_test.exe ) || bad=1
  done
  return $bad
}
s_mac() {
  local n=../../work/mac/ngxtest
  x86_64-w64-mingw32-gcc -DKCDDLSS_DEBUG -Os -ffreestanding -fno-builtin -fno-stack-protector -fno-strict-aliasing -fasynchronous-unwind-tables \
    -fno-tree-loop-distribute-patterns -mno-stack-arg-probe -nostdlib -nostartfiles -Wl,-e,mac_entry -I. -isystem ffx -o $T/mac_test.exe test/mac_test.c out/fgsl.o out/water.o \
    -lkernel32 -ladvapi32 -luser32 || return 1
  mkdir -p $T/mac; [ -x $n/build.sh ] && { $n/build.sh && cp $n/nvngx.dll $T/mac/ || return 1; }
  ( cd $T/mac && timeout 120 wine ../mac_test.exe )
}
s_dcs() {   # a real D3D11 device (wined3d) on a virtual display: dcs_test, then gpu_test
  command -v xvfb-run >/dev/null || { echo "ok skipped: no xvfb-run"; return 0; }
  local t; for t in dcs gpu; do
    x86_64-w64-mingw32-gcc -DKCDDLSS_DEBUG -Os -ffreestanding -fno-builtin -fno-stack-protector -fno-strict-aliasing -fasynchronous-unwind-tables \
      -fno-tree-loop-distribute-patterns -mno-stack-arg-probe -nostdlib -nostartfiles -Wl,-e,${t}_entry -I. -isystem ffx -o $T/${t}_test.exe test/${t}_test.c out/fgsl.o out/water.o \
      -lkernel32 -ladvapi32 -luser32 || return 1
  done
  mkdir -p $T/dcs; cp ../../work/mac/dxmt072/d3d11-crossover.dll $T/dcs/ 2>/dev/null
  # its own Wine folder: the other steps' Wine session runs without a display, and programs that join it get none either
  local p=/mnt/cache2/kcd-mac/wine-dcs r bad=0; [ -d /mnt/cache2 ] || p=$PWD/$T/dcs/prefix; mkdir -p "$(dirname "$p")"   # 1.2 GB, made again when it is gone
  for t in dcs gpu proxy; do   # proxy = gpu_test through a wrapped context, as with ReShade
    local e=$t a=; [ $t = proxy ] && { e=gpu; a=proxy; }
    ( cd $T/dcs && WINEPREFIX=$p WINEDLLOVERRIDES="mscoree,mshtml=" timeout 100 xvfb-run -a -s "-screen 0 640x480x24" wine ../${e}_test.exe $a ) > $T/$t.out 2>&1; r=$?
    cat $T/$t.out
    # A crash, missing report or failed assertion must all fail the step.
    if [ "$r" != 0 ] || ! grep -q "^ok    $e test: [1-9][0-9]* checks passed" "$T/$t.out" || grep -q '^FAIL' "$T/$t.out"; then
      echo "$t exited $r, expected a complete passing report"
      bad=1
    fi
  done
  return $bad
}
s_hostmac() {
  local d=$T/host-macmode; mkdir -p $d; x86_64-w64-mingw32-gcc -O2 -o $d/host_test.exe test/host_test.c || return 1
  cp out/KCDDLSS.asi $d/KCDDLSS.asi; printf 'Mode = Performance\r\nGIFullRes = 2\r\nInventoryFix = 0\r\nSharpness = 0.5\r\nFrameGeneration = 2\r\nMacMode = 1\r\n' > $d/KCDDLSS.ini
  { grep -v '^+water:' test/checks.txt; echo; echo '+water: not tested on a Mac: ripples unchanged'; echo '-water: hook installed'; echo '+mac: running on macOS (Linux'; echo '+mac: frame generation is not available on a Mac: off'; echo '-CRASH'; } > $d/checks.txt
  ( cd $d && timeout 120 wine ./host_test.exe . "$(winepath -w "$DLL")" checks.txt )
}
s_host() {  # s_host release|debug
  local d=$T/host-$1 asi=out/KCDDLSS.asi; [ "$1" = debug ] && asi=out/KCDDLSS-debug.asi
  mkdir -p $d; x86_64-w64-mingw32-gcc -O2 -o $d/host_test.exe test/host_test.c || return 1
  cp $asi $d/KCDDLSS.asi; printf 'Mode = Performance\r\nGIFullRes = 2\r\nInventoryFix = 0\r\nSharpness = 0.5\r\n' > $d/KCDDLSS.ini
  ( cd $d && timeout 120 wine ./host_test.exe . "$(winepath -w "$DLL")" ../../checks.txt )
}
[ -f "$DLL" ] || { echo "FAIL  stock WHGame.dll not found at $DLL"; exit 1; }
par() {  # par NAME CMD...: like step, in the background; result line and exit code go to test/tmp
  ( fails=0; step "$@" > $T/$1.line; exit $fails ) &
  pids="$pids $!"; names="$names $1"
}
pids=""; names=""
par table s_table          # these three do not need the build
par resolver s_resolver
par blend s_blend
step build s_build
par unit s_unit
par host-rel s_host release
par host-dbg s_host debug
par mac s_mac
par dcs s_dcs
par host-mac s_hostmac
if [ -x ../asi-hot/hot/test/run_test.sh ]; then par hot ../asi-hot/hot/test/run_test.sh; fi
for p in $pids; do wait $p || fails=$((fails+1)); done
for n in $names; do cat $T/$n.line; done
if [ $fails = 0 ]; then echo "ALL OK"; else echo "$fails STEP(S) FAILED"; fi
exit $fails
