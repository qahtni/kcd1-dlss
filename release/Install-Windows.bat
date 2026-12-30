@echo off
setlocal EnableExtensions DisableDelayedExpansion
rem DLSS for Kingdom Come: Deliverance @VERSION@ - installer for Windows.
rem Double-click it in the extracted archive, wherever that is (for example Downloads).
rem It finds the game itself: in every Steam library, else in the GOG Galaxy and Epic default
rem folders. To pick a folder yourself, drag the game folder onto this file.
rem What it does (nothing else):
rem   1. Checks the game is closed.
@STD@rem   2. Copies install\KCDDLSS.asi (the mod), install\KCDDLSS.ini (its settings, kept if you already
@STD@rem      have one), install\nvngx_dlss.dll (NVIDIA DLSS, kept if one is already there) and
@STD@rem      install\version.dll (Ultimate ASI Loader) to Bin\Win64, next to KingdomCome.exe.
@STD@rem      A different version.dll that is already there is left alone.
@OPTI@rem   2. Copies install\KCDDLSS.asi (the mod), install\KCDDLSS.ini (its settings, kept if you already
@OPTI@rem      have one), install\version.dll (Ultimate ASI Loader) and OptiScaler (install\OptiScaler:
@OPTI@rem      OptiScaler.dll and its FSR / XeSS files; OptiScaler.ini kept if you already have one) to
@OPTI@rem      Bin\Win64, next to KingdomCome.exe, and sets NgxDll = OptiScaler.dll in KCDDLSS.ini.
@OPTI@rem      A different version.dll or OptiScaler.dll that is already there is left alone.
rem      Frame generation (install\FrameGeneration): its files go to Bin\Win64 too, their licences to
rem      Bin\Win64\KCDDLSS-Licenses. It stays off until you switch it on in the game's menu.
rem   3. Renames a standalone KCDGrassFix.asi (30 FPS Grass Fix) to KCDGrassFix.asi.off, and the
rem      KCDWater.asi of the Grass and Water Fix 1.1.0 to KCDWater.asi.off: this mod contains the
rem      same fixes. The uninstaller renames them back.
rem   4. Copies the uninstaller, the report script and the README to the game folder (KCDDLSS-*).
rem No game file is changed. The mod sets the game up itself at every start (native-resolution
rem output, TAA off, motion vectors on, full-resolution GI): no user.cfg edits needed.
title DLSS for Kingdom Come: Deliverance - install
set "ASI_SIZE=@ASI_SIZE@"
set "UAL_SIZE=@UAL_SIZE@"
set "DLSS_SIZE=@DLSS_SIZE@"
@OPTI@set "OPTI_SIZE=@OPTI_SIZE@"
set "SELF=%~dp0"
set "SELF=%SELF:~0,-1%"
set "ARG=%~1"
echo DLSS for Kingdom Come: Deliverance @VERSION@ - install
call :findgame
if not defined GAME goto :nogame
echo Game folder: "%GAME%"
tasklist /fi "imagename eq KingdomCome.exe" 2>nul | find /i "KingdomCome.exe" >nul && goto :running
@STD@for %%F in (KCDDLSS.asi KCDDLSS.ini nvngx_dlss.dll version.dll) do if not exist "%SELF%\install\%%F" (set "ERR=install\%%F is missing. Extract the whole archive first and start this file from the extracted folder, not from inside the archive window. If the file is gone again after that, your antivirus removed it." & goto :fail)
@OPTI@for %%F in (KCDDLSS.asi KCDDLSS.ini version.dll OptiScaler\OptiScaler.dll OptiScaler\OptiScaler.ini) do if not exist "%SELF%\install\%%F" (set "ERR=install\%%F is missing. Extract the whole archive first and start this file from the extracted folder, not from inside the archive window. If the file is gone again after that, your antivirus removed it." & goto :fail)
for %%F in (@FG_SIZES@) do for /f "tokens=1,2 delims=:" %%X in ("%%F") do call :fgcheck "%%X" %%Y
if defined BAD (set "ERR=install\FrameGeneration\%BAD% is missing or damaged. Extract the archive again, or download the mod again." & goto :fail)
for %%Z in ("%SELF%\install\KCDDLSS.asi") do set "SZ=%%~zZ"
if not "%SZ%"=="%ASI_SIZE%" (set "ERR=install\KCDDLSS.asi is damaged. Download the mod again." & goto :fail)
for %%Z in ("%SELF%\install\version.dll") do set "SZ=%%~zZ"
if not "%SZ%"=="%UAL_SIZE%" (set "ERR=install\version.dll is damaged. Download the mod again." & goto :fail)
@STD@for %%Z in ("%SELF%\install\nvngx_dlss.dll") do set "SZ=%%~zZ"
@STD@if not "%SZ%"=="%DLSS_SIZE%" (set "ERR=install\nvngx_dlss.dll is damaged. Download the mod again." & goto :fail)
@OPTI@for %%Z in ("%SELF%\install\OptiScaler\OptiScaler.dll") do set "SZ=%%~zZ"
@OPTI@if not "%SZ%"=="%OPTI_SIZE%" (set "ERR=install\OptiScaler\OptiScaler.dll is damaged. Download the mod again." & goto :fail)

@STD@call :gpucheck
rem Files written over: take the write protection off first (a backup copied from a CD or by some tools has it).
for %%F in (KCDDLSS.asi KCDDLSS.ini version.dll dinput8.dll nvngx_dlss.dll nvngx_dlssg.dll OptiScaler.dll OptiScaler.ini sl.interposer.dll sl.common.dll sl.dlss_g.dll sl.reflex.dll sl.pcl.dll libxess.dll libxess_dx11.dll libxell.dll amd_fidelityfx_dx12.dll amd_fidelityfx_upscaler_dx12.dll amd_fidelityfx_vk.dll KCDGrassFix.asi.off KCDWater.asi.off) do if exist "%B%\%%F" attrib -r "%B%\%%F" >nul 2>nul
set "S=%SELF%\install\KCDDLSS.asi" & set "T=%B%\KCDDLSS.asi"
call :put || goto :copyfail
set "COPIED=1"
del /q "%B%\KCDDLSS.log" 2>nul
echo Mod: %BN%\KCDDLSS.asi copied.
if exist "%B%\KCDDLSS.ini" (
  echo Settings: "%BN%\KCDDLSS.ini" is already there. Kept ^(delete it to get the defaults^).
) else (
  copy /y "%SELF%\install\KCDDLSS.ini" "%B%\KCDDLSS.ini" >nul || goto :copyfail
  echo Settings: "%BN%\KCDDLSS.ini" copied.
)
@STD@rem A library an older version of this mod installed is replaced. One that no version installed is your own and stays.
@STD@set "CUR="
@STD@if exist "%B%\nvngx_dlss.dll" for %%Z in ("%B%\nvngx_dlss.dll") do set "CUR=%%~zZ"
@STD@if "%CUR%"=="0" set "CUR="
@STD@set "KN=1"
@STD@if defined CUR call :known nvngx_dlss.dll %CUR%
@STD@if not defined KN (echo DLSS: "%BN%\nvngx_dlss.dll" is already there and is your own version. Kept.& goto :dlssdone)
@STD@set "DLSSNEW=1"
@STD@set "S=%SELF%\install\nvngx_dlss.dll" & set "T=%B%\nvngx_dlss.dll"
@STD@call :put || goto :copyfail
@STD@set "DLSSNEW="
@STD@set "S=%SELF%\install\NVIDIA-DLSS-LICENSE.txt" & set "T=%B%\NVIDIA-DLSS-LICENSE.txt"
@STD@call :put
@STD@echo DLSS: %BN%\nvngx_dlss.dll copied (NVIDIA DLSS @DLSS_VERSION@).
@STD@:dlssdone
@STD@rem Coming from the OptiScaler download: its line in the settings would keep NVIDIA DLSS switched off.
@STD@set "KINI=%B%\KCDDLSS.ini"
@STD@rem (PowerShell and not findstr: findstr cannot open a file when the path has letters outside English)
@STD@powershell -NoProfile -ExecutionPolicy Bypass -Command "$f=$env:KINI; $a=[IO.File]::ReadAllLines($f); if (-not ($a -match '^\s*NgxDll\s*=\s*OptiScaler')) { exit 0 }; [IO.File]::WriteAllLines($f, @($a | ForEach-Object { $_ -replace '^\s*(NgxDll\s*=.*)$', ';$1' })); exit 5"
@STD@if not "%ERRORLEVEL%"=="5" goto :ngxdone
@STD@echo Settings: the mod used OptiScaler until now. This download uses NVIDIA DLSS: the NgxDll line in KCDDLSS.ini is switched off.
@STD@echo           AMD, Intel or GeForce GTX card? Then install the OptiScaler download instead.
@STD@:ngxdone
@OPTI@rem OptiScaler: a different OptiScaler.dll already there is the user's own setup and stays.
@OPTI@set "CUR="
@OPTI@if exist "%B%\OptiScaler.dll" for %%Z in ("%B%\OptiScaler.dll") do set "CUR=%%~zZ"
@OPTI@if "%CUR%"=="0" set "CUR="
@OPTI@set "KN=1"
@OPTI@if defined CUR call :known OptiScaler.dll %CUR%
@OPTI@if not defined KN goto :optiforeign
@OPTI@for %%F in (OptiScaler.dll libxess.dll libxess_dx11.dll libxell.dll amd_fidelityfx_dx12.dll amd_fidelityfx_upscaler_dx12.dll amd_fidelityfx_vk.dll) do set "S=%SELF%\install\OptiScaler\%%F" & set "T=%B%\%%F" & call :put || goto :copyfail
@OPTI@if not exist "%B%\D3D12_Optiscaler" mkdir "%B%\D3D12_Optiscaler"
@OPTI@attrib -r "%B%\D3D12_Optiscaler\*.*" >nul 2>nul
@OPTI@set "S=%SELF%\install\OptiScaler\D3D12_Optiscaler\D3D12Core.dll" & set "T=%B%\D3D12_Optiscaler\D3D12Core.dll"
@OPTI@call :put || goto :copyfail
@OPTI@if not exist "%B%\OptiScaler.ini" copy /y "%SELF%\install\OptiScaler\OptiScaler.ini" "%B%\OptiScaler.ini" >nul
@OPTI@rem OptiScaler.ini (also a kept one): GPU spoofing off. With it on, OptiScaler 0.9.4 can hang at start when another game in the same Steam library has DLSS.
@OPTI@set "OINI=%B%\OptiScaler.ini"
@OPTI@powershell -NoProfile -ExecutionPolicy Bypass -Command "$ErrorActionPreference='Stop'; $f=$env:OINI; $t=@([IO.File]::ReadAllLines($f) | ForEach-Object { $_ -replace '^\s*(Dxgi|StreamlineSpoofing)\s*=.*$', '${1}=false' }); [IO.File]::WriteAllLines($f, $t); if ([IO.File]::ReadAllLines($f) -match '^Dxgi=false') { exit 5 }" >nul 2>&1
@OPTI@if "%ERRORLEVEL%"=="5" (echo Settings: OptiScaler.ini set to Dxgi=false and StreamlineSpoofing=false ^(GPU spoofing off^).) else echo Settings: could not edit OptiScaler.ini. Set Dxgi=false and StreamlineSpoofing=false in %BN%\OptiScaler.ini yourself.
@OPTI@if not exist "%B%\OptiScaler-Licenses" mkdir "%B%\OptiScaler-Licenses"
@OPTI@for %%F in ("%SELF%\install\OptiScaler\Licenses\*.*") do set "S=%%F" & set "T=%B%\OptiScaler-Licenses\%%~nxF" & call :put
@OPTI@echo OptiScaler: %BN%\OptiScaler.dll and its FSR / XeSS files copied ^(OptiScaler @OPTI_VERSION@^).
@OPTI@goto :optiini
@OPTI@:optiforeign
@OPTI@echo OptiScaler: %BN%\OptiScaler.dll is already there and is a different file. Left alone, the mod uses it.
@OPTI@:optiini
@OPTI@rem KCDDLSS.ini: NgxDll = OptiScaler.dll (the line is replaced, or added if an old ini has none)
@OPTI@set "KINI=%B%\KCDDLSS.ini"
@OPTI@powershell -NoProfile -ExecutionPolicy Bypass -Command "$ErrorActionPreference='Stop'; $f=$env:KINI; $n=0; $t=@([IO.File]::ReadAllLines($f) | ForEach-Object { if ($_ -match '^\s*NgxDll\s*=') { $n++; 'NgxDll = OptiScaler.dll' } else { $_ } }); if ($n -eq 0) { $t += 'NgxDll = OptiScaler.dll' }; [IO.File]::WriteAllLines($f, $t); if ([IO.File]::ReadAllLines($f) -match '^NgxDll = OptiScaler\.dll') { exit 5 }" >nul 2>&1
@OPTI@if "%ERRORLEVEL%"=="5" (echo Settings: KCDDLSS.ini set to NgxDll = OptiScaler.dll ^(the mod uses OptiScaler^).) else echo Settings: could not edit KCDDLSS.ini. Set the line NgxDll = OptiScaler.dll in %BN%\KCDDLSS.ini yourself.
rem Frame generation (off until switched on in the menu). An AMD library that is already there stays; NVIDIA's files belong together and must match the mod.
set "FGERR="
for %%F in (@FG_SIZES@) do for /f "tokens=1 delims=:" %%X in ("%%F") do call :fgcopy "%%X"
if defined FGERR goto :copyfail
if not exist "%B%\KCDDLSS-Licenses" mkdir "%B%\KCDDLSS-Licenses"
for %%F in ("%SELF%\install\FrameGeneration\Licenses\*.*") do set "S=%%F" & set "T=%B%\KCDDLSS-Licenses\%%~nxF" & call :put
echo Frame generation: its files are in %BN%. It is off until you switch it on in the game's menu.
rem The loader goes in twice: on some PCs another program loads the Windows version.dll first and ours is skipped
rem (no KCDDLSS.log, no error). The game also asks for dinput8.dll by name, so the same file under that name is the fallback.
set "CUR2="
if exist "%B%\dinput8.dll" for %%Z in ("%B%\dinput8.dll") do set "CUR2=%%~zZ"
if "%CUR2%"=="0" set "CUR2="
if not defined CUR2 set "S=%SELF%\install\version.dll" & set "T=%B%\dinput8.dll" & call :put && echo Loader: %BN%\dinput8.dll copied, a second copy of the loader.
if defined CUR2 if "%CUR2%"=="%UAL_SIZE%" set "S=%SELF%\install\version.dll" & set "T=%B%\dinput8.dll" & call :put
if defined CUR2 if not "%CUR2%"=="%UAL_SIZE%" echo Loader: %BN%\dinput8.dll is already there and is a different file. Left alone.
set "CUR="
if exist "%B%\version.dll" for %%Z in ("%B%\version.dll") do set "CUR=%%~zZ"
if "%CUR%"=="0" set "CUR="
if defined CUR if not "%CUR%"=="%UAL_SIZE%" goto :foreign
set "S=%SELF%\install\version.dll" & set "T=%B%\version.dll"
call :put || goto :copyfail
set "S=%SELF%\install\Ultimate-ASI-Loader-LICENSE.txt" & set "T=%B%\Ultimate-ASI-Loader-LICENSE.txt"
call :put
echo Loader: %BN%\version.dll copied (Ultimate ASI Loader).
goto :grass
:foreign
echo Loader: %BN%\version.dll is already there and is a different file. Left alone.
echo         If it is an ASI loader, the mod loads through it. Check %BN%\KCDDLSS.log after a start.
echo         No KCDDLSS.log after a start = that version.dll is not an ASI loader ^(a renamed OptiScaler or
echo         another mod^): rename it to version.dll.old and run this installer again.

:grass
if exist "%B%\KCDGrassFix.asi" (
  move /y "%B%\KCDGrassFix.asi" "%B%\KCDGrassFix.asi.off" >nul && echo Grass: standalone 30 FPS Grass Fix set aside as KCDGrassFix.asi.off ^(this mod contains it^).
)
if exist "%B%\KCDWater.asi" (
  move /y "%B%\KCDWater.asi" "%B%\KCDWater.asi.off" >nul && echo Water: separate water plugin set aside as KCDWater.asi.off ^(this mod contains it^).
)

rem Options-menu rows: since 0.8.0 the plugin adds them to the page in memory. The Mods\KCDDLSS pak of BETA 1/2 must go (it would double the rows).
if exist "%GAME%\Mods\KCDDLSS" (rmdir /s /q "%GAME%\Mods\KCDDLSS" && echo Menu: old Mods\KCDDLSS pak of BETA 1/2 removed ^(the rows now come from the plugin itself^).)
if exist "%GAME%\Mods\mod_order.txt" (findstr /i /x "KCDDLSS" "%GAME%\Mods\mod_order.txt" >nul 2>nul && (findstr /v /i /x "KCDDLSS" "%GAME%\Mods\mod_order.txt" > "%GAME%\Mods\mod_order.kcddlss-tmp" & move /y "%GAME%\Mods\mod_order.kcddlss-tmp" "%GAME%\Mods\mod_order.txt" >nul))

set "S=%SELF%\Uninstall-Windows.bat" & set "T=%GAME%\KCDDLSS-Uninstall.bat"
call :put && echo Uninstaller copied to the game folder: KCDDLSS-Uninstall.bat
set "S=%SELF%\Report-Windows.bat" & set "T=%GAME%\KCDDLSS-Report.bat"
call :put
set "S=%SELF%\README.txt" & set "T=%GAME%\KCDDLSS-README.txt"
call :put
rem An antivirus program can take a file away a moment after it was copied.
ping -n 4 127.0.0.1 >nul
for %%F in (KCDDLSS.asi version.dll) do if not exist "%B%\%%F" (set "ERR=%BN%\%%F disappeared right after it was copied: your antivirus removed it. Allow it there (or exclude the game folder), then run this installer again." & goto :fail)
echo.
echo Done. No launch options are needed on Windows. Start the game.
echo If DLSS cannot run on this PC, the game shows the reason in the top left corner for 20 seconds.
echo DLSS mode: Options ^> Advanced Graphics ^> "DLSS / Upscaling" in the game, or %BN%\KCDDLSS.ini.
echo Frame generation: the "Frame Generation" row on the same page, then restart the game.
echo Not working? Double-click KCDDLSS-Report.bat in the game folder and post the text it shows.
@STD@echo AMD / Intel GPU: see README.txt, section "FSR / XeSS through OptiScaler".
@OPTI@echo Upscaler: OptiScaler. In the game press Insert for its overlay ^(FSR or XeSS^). More: OPTISCALER.txt.
echo.
pause
exit /b 0

:copyfail
set "ERR=Could not copy into %BN% (no permission? disk full?). Try right-click, Run as administrator."
set "CUR="
if exist "%B%\nvngx_dlss.dll" for %%Z in ("%B%\nvngx_dlss.dll") do set "CUR=%%~zZ"
if "%CUR%"=="0" set "CUR="
if defined DLSSNEW if defined CUR if not "%CUR%"=="%DLSS_SIZE%" del /q "%B%\nvngx_dlss.dll" 2>nul
goto :fail
:nogame
set "ERR=Kingdom Come: Deliverance not found. Drag the game folder (the one with Bin, Data and Engine) onto this file."
goto :fail
:running
set "ERR=The game is running. Close it first."
:fail
echo.
setlocal EnableDelayedExpansion
echo ERROR: !ERR!
endlocal
if defined COPIED (echo Some files were already copied. Solve the problem, then run this installer again.) else (echo Nothing was changed.)
echo.
pause
exit /b 1

:known
set "KN="
for %%F in (@KNOWN_SIZES@) do if /i "%%F"=="%~1:%~2" set "KN=1"
exit /b
@STD@:gpucheck
@STD@set "GPU="
@STD@for /f "delims=" %%G in ('powershell -NoProfile -Command "(Get-CimInstance Win32_VideoController).Name -join ', '" 2^>nul') do set "GPU=%%G"
@STD@if not defined GPU exit /b
@STD@echo Graphics card: "%GPU%"
@STD@echo "%GPU%" | find /i "RTX" >nul && exit /b
@STD@echo NOTE: NVIDIA DLSS needs a GeForce RTX card. For this card take the OptiScaler download of the mod ^(FSR or XeSS^).
@STD@exit /b
rem S to T. An old T is deleted first, never written into: it can be a link to a file elsewhere. A folder with that name stays (del would empty it).
:put
if exist "%T%\" exit /b 1
del /f /q "%T%" >nul 2>nul
if exist "%T%" exit /b 1
copy /y /b "%S%" "%T%" >nul 2>nul
exit /b
:fgcheck
set "SZ="
if exist "%SELF%\install\FrameGeneration\%~1" for %%Z in ("%SELF%\install\FrameGeneration\%~1") do set "SZ=%%~zZ"
if not "%SZ%"=="%~2" set "BAD=%~1"
exit /b
:fgcopy
set "K=%~1"
set "CUR="
if exist "%B%\%~1" for %%Z in ("%B%\%~1") do set "CUR=%%~zZ"
if "%CUR%"=="0" set "CUR="
if defined CUR if /i not "%K:~0,3%"=="sl." if /i not "%K%"=="nvngx_dlssg.dll" (echo Frame generation: "%BN%\%~1" is already there. Kept.& exit /b)
set "S=%SELF%\install\FrameGeneration\%~1" & set "T=%B%\%~1"
call :put || (set "FGERR=1" & if not exist "%B%\%~1\" del /q "%B%\%~1" 2>nul)
exit /b

rem Paths go to the subroutines in variables (T, L), not as arguments: "call" expands a second time and would eat a % in a folder name.
rem Game folder search: around this file, the dragged folder, then what Steam, GOG and Epic have written down themselves.
rem Sets GAME and B, the folder in Bin that holds KingdomCome.exe (its name differs: Win64, on Epic Win64MasterMasterEpicPGO).
@KCD_FINDGAME@
