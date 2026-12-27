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
call :size "%SELF%\install\KCDDLSS.asi" SZ
if not "%SZ%"=="%ASI_SIZE%" (set "ERR=install\KCDDLSS.asi is damaged. Download the mod again." & goto :fail)
call :size "%SELF%\install\version.dll" SZ
if not "%SZ%"=="%UAL_SIZE%" (set "ERR=install\version.dll is damaged. Download the mod again." & goto :fail)
@STD@call :size "%SELF%\install\nvngx_dlss.dll" SZ
@STD@if not "%SZ%"=="%DLSS_SIZE%" (set "ERR=install\nvngx_dlss.dll is damaged. Download the mod again." & goto :fail)
@OPTI@call :size "%SELF%\install\OptiScaler\OptiScaler.dll" SZ
@OPTI@if not "%SZ%"=="%OPTI_SIZE%" (set "ERR=install\OptiScaler\OptiScaler.dll is damaged. Download the mod again." & goto :fail)

@STD@call :gpucheck
copy /y /b "%SELF%\install\KCDDLSS.asi" "%B%\KCDDLSS.asi" >nul || goto :copyfail
set "COPIED=1"
del /q "%B%\KCDDLSS.log" 2>nul
echo Mod: %BN%\KCDDLSS.asi copied.
if exist "%B%\KCDDLSS.ini" (
  echo Settings: %BN%\KCDDLSS.ini is already there. Kept ^(delete it to get the defaults^).
) else (
  copy /y "%SELF%\install\KCDDLSS.ini" "%B%\KCDDLSS.ini" >nul || goto :copyfail
  echo Settings: %BN%\KCDDLSS.ini copied.
)
@STD@rem A library an older version of this mod installed is replaced. One that no version installed is your own and stays.
@STD@set "CUR="
@STD@if exist "%B%\nvngx_dlss.dll" call :size "%B%\nvngx_dlss.dll" CUR
@STD@set "KN=1"
@STD@if defined CUR call :known nvngx_dlss.dll %CUR%
@STD@if not defined KN (echo DLSS: %BN%\nvngx_dlss.dll is already there and is your own version. Kept.& goto :dlssdone)
@STD@set "DLSSNEW=1"
@STD@copy /y /b "%SELF%\install\nvngx_dlss.dll" "%B%\nvngx_dlss.dll" >nul || goto :copyfail
@STD@set "DLSSNEW="
@STD@copy /y "%SELF%\install\NVIDIA-DLSS-LICENSE.txt" "%B%\NVIDIA-DLSS-LICENSE.txt" >nul 2>nul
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
@OPTI@if exist "%B%\OptiScaler.dll" call :size "%B%\OptiScaler.dll" CUR
@OPTI@set "KN=1"
@OPTI@if defined CUR call :known OptiScaler.dll %CUR%
@OPTI@if not defined KN goto :optiforeign
@OPTI@for %%F in (OptiScaler.dll libxess.dll libxess_dx11.dll libxell.dll amd_fidelityfx_dx12.dll amd_fidelityfx_upscaler_dx12.dll amd_fidelityfx_vk.dll) do copy /y /b "%SELF%\install\OptiScaler\%%F" "%B%\%%F" >nul || goto :copyfail
@OPTI@if not exist "%B%\D3D12_Optiscaler" mkdir "%B%\D3D12_Optiscaler"
@OPTI@copy /y /b "%SELF%\install\OptiScaler\D3D12_Optiscaler\D3D12Core.dll" "%B%\D3D12_Optiscaler\D3D12Core.dll" >nul || goto :copyfail
@OPTI@if not exist "%B%\OptiScaler.ini" copy /y "%SELF%\install\OptiScaler\OptiScaler.ini" "%B%\OptiScaler.ini" >nul
@OPTI@rem OptiScaler.ini (also a kept one): GPU spoofing off. With it on, OptiScaler 0.9.4 can hang at start when another game in the same Steam library has DLSS.
@OPTI@set "OINI=%B%\OptiScaler.ini"
@OPTI@powershell -NoProfile -ExecutionPolicy Bypass -Command "$ErrorActionPreference='Stop'; $f=$env:OINI; $t=@([IO.File]::ReadAllLines($f) | ForEach-Object { $_ -replace '^\s*(Dxgi|StreamlineSpoofing)\s*=.*$', '${1}=false' }); [IO.File]::WriteAllLines($f, $t); if ([IO.File]::ReadAllLines($f) -match '^Dxgi=false') { exit 5 }" >nul 2>&1
@OPTI@if "%ERRORLEVEL%"=="5" (echo Settings: OptiScaler.ini set to Dxgi=false and StreamlineSpoofing=false ^(GPU spoofing off^).) else echo Settings: could not edit OptiScaler.ini. Set Dxgi=false and StreamlineSpoofing=false in %BN%\OptiScaler.ini yourself.
@OPTI@if not exist "%B%\OptiScaler-Licenses" mkdir "%B%\OptiScaler-Licenses"
@OPTI@copy /y "%SELF%\install\OptiScaler\Licenses\*.*" "%B%\OptiScaler-Licenses" >nul 2>nul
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
copy /y "%SELF%\install\FrameGeneration\Licenses\*.*" "%B%\KCDDLSS-Licenses" >nul 2>nul
echo Frame generation: its files are in %BN%. It is off until you switch it on in the game's menu.
rem The loader goes in twice: on some PCs another program loads the Windows version.dll first and ours is skipped
rem (no KCDDLSS.log, no error). The game also asks for dinput8.dll by name, so the same file under that name is the fallback.
set "CUR2="
if exist "%B%\dinput8.dll" call :size "%B%\dinput8.dll" CUR2
if not defined CUR2 copy /y /b "%SELF%\install\version.dll" "%B%\dinput8.dll" >nul && echo Loader: %BN%\dinput8.dll copied, a second copy of the loader.
if defined CUR2 if "%CUR2%"=="%UAL_SIZE%" copy /y /b "%SELF%\install\version.dll" "%B%\dinput8.dll" >nul
if defined CUR2 if not "%CUR2%"=="%UAL_SIZE%" echo Loader: %BN%\dinput8.dll is already there and is a different file. Left alone.
set "CUR="
if exist "%B%\version.dll" call :size "%B%\version.dll" CUR
if defined CUR if not "%CUR%"=="%UAL_SIZE%" goto :foreign
copy /y /b "%SELF%\install\version.dll" "%B%\version.dll" >nul || goto :copyfail
copy /y "%SELF%\install\Ultimate-ASI-Loader-LICENSE.txt" "%B%\Ultimate-ASI-Loader-LICENSE.txt" >nul 2>nul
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

copy /y "%SELF%\Uninstall-Windows.bat" "%GAME%\KCDDLSS-Uninstall.bat" >nul && echo Uninstaller copied to the game folder: KCDDLSS-Uninstall.bat
copy /y "%SELF%\Report-Windows.bat" "%GAME%\KCDDLSS-Report.bat" >nul 2>nul
copy /y "%SELF%\README.txt" "%GAME%\KCDDLSS-README.txt" >nul 2>nul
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
if exist "%B%\nvngx_dlss.dll" call :size "%B%\nvngx_dlss.dll" CUR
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

:size
set "%~2=%~z1"
exit /b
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
:fgcheck
set "SZ="
if exist "%SELF%\install\FrameGeneration\%~1" call :size "%SELF%\install\FrameGeneration\%~1" SZ
if not "%SZ%"=="%~2" set "BAD=%~1"
exit /b
:fgcopy
set "K=%~1"
if exist "%B%\%~1" if /i not "%K:~0,3%"=="sl." if /i not "%K%"=="nvngx_dlssg.dll" (echo Frame generation: %BN%\%~1 is already there. Kept.& exit /b)
copy /y /b "%SELF%\install\FrameGeneration\%~1" "%B%\%~1" >nul || (set "FGERR=1" & del /q "%B%\%~1" 2>nul)
exit /b

rem Game folder search: around this file, the dragged folder, then what Steam, GOG and Epic have written down themselves.
rem Sets GAME and B, the folder in Bin that holds KingdomCome.exe (its name differs: Win64, on Epic Win64MasterMasterEpicPGO).
:findgame
set "GAME=" & set "B="
call :trydir "%SELF%\..\.."
if defined GAME exit /b
call :trydir "%SELF%"
if defined ARG for %%S in ("" "\.." "\..\.." "\..\..\..") do call :trydir "%ARG%%%~S"
if defined GAME exit /b
set "STEAM="
for /f "tokens=2,*" %%A in ('reg query "HKCU\Software\Valve\Steam" /v SteamPath 2^>nul ^| find /i "SteamPath"') do set "STEAM=%%B"
if not defined STEAM set "STEAM=%ProgramFiles(x86)%\Steam"
set "STEAM=%STEAM:/=\%"
call :trylib "%STEAM%"
rem Steam writes this file in UTF-8: without the code page a library in a folder with letters like u-umlaut is not found.
set "CP="
for /f "tokens=2 delims=:." %%C in ('chcp') do set "CP=%%C"
chcp 65001 >nul 2>nul
if exist "%STEAM%\steamapps\libraryfolders.vdf" for /f usebackq^ tokens^=2^,4^ delims^=^" %%A in ("%STEAM%\steamapps\libraryfolders.vdf") do if /i "%%A"=="path" call :trylib "%%B"
if defined CP chcp %CP% >nul 2>nul
if defined GAME exit /b
rem GOG: the folder of every installed game is in the registry
for %%K in ("HKLM\SOFTWARE\WOW6432Node\GOG.com\Games" "HKLM\SOFTWARE\GOG.com\Games") do for /f "tokens=2,*" %%A in ('reg query %%K /s /v path 2^>nul ^| find "REG_SZ"') do call :trydir "%%B"
if defined GAME exit /b
rem Epic: one text file per installed game, with a line  "InstallLocation": "D:\\Games\\KingdomComeDeliverance",
if defined CP chcp 65001 >nul 2>nul
for %%F in ("%ProgramData%\Epic\EpicGamesLauncher\Data\Manifests\*.item") do for /f "tokens=2,3 delims=:" %%A in ('findstr /i "InstallLocation" "%%~fF" 2^>nul') do (set "L=%%A:%%B" & call :tryepic)
if defined CP chcp %CP% >nul 2>nul
if defined GAME exit /b
call :trydir "%ProgramFiles(x86)%\GOG Galaxy\Games\Kingdom Come Deliverance"
call :trydir "%ProgramFiles%\Epic Games\KingdomComeDeliverance"
exit /b
:trylib
if defined GAME exit /b
set "L=%~1"
set "L=%L:\\=\%"
call :trydir "%L%\steamapps\common\KingdomComeDeliverance"
exit /b
:tryepic
set "L=%L:"=%"
set "L=%L:,=%"
for /f "tokens=*" %%P in ("%L%") do set "L=%%P"
set "L=%L:\\=\%"
call :trydir "%L%"
exit /b
rem Any folder in Bin with KingdomCome.exe counts. With more than one the known names win: Epic's (some players have a
rem copy of it named Win64, but Epic starts its own), then Win64 (the others are backups such as "Win64 - Copy").
:trydir
if defined GAME exit /b
if exist "%~1\Bin\Win64MasterMasterEpicPGO\KingdomCome.exe" set "B=%~f1\Bin\Win64MasterMasterEpicPGO"
if not defined B if exist "%~1\Bin\Win64\KingdomCome.exe" set "B=%~f1\Bin\Win64"
if not defined B for /d %%V in ("%~1\Bin\*") do if exist "%%~fV\KingdomCome.exe" set "B=%%~fV"
if not defined B exit /b
set "GAME=%~f1"
for %%V in ("%B%") do set "BN=Bin\%%~nxV"
exit /b
