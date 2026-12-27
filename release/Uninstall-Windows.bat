@echo off
setlocal EnableExtensions DisableDelayedExpansion
rem DLSS for Kingdom Come: Deliverance @VERSION@ - uninstaller for Windows.
rem Works from the game folder (the installer leaves a copy there as KCDDLSS-Uninstall.bat)
rem or from the extracted archive (it then finds the game the same way the installer does; or drag
rem the game folder onto this file).
rem What it does:
rem   1. Deletes Bin\Win64\KCDDLSS.asi, KCDDLSS.ini, KCDDLSS.log, KCDDLSS_*.ppm, KCDDLSS-Licenses and the
rem      DLSS, frame generation and OptiScaler files that a version of this mod installed (recognised
rem      by their size; your own versions of them stay).
rem   2. Renames KCDGrassFix.asi.off and KCDWater.asi.off back to .asi (the 30 FPS Grass and Water Fix).
rem   3. Deletes Bin\Win64\version.dll if it is the loader this mod installed and no other .asi
rem      plugin is left in Bin\Win64 (another plugin would still need it).
rem   4. Deletes KCDDLSS-Uninstall.bat, KCDDLSS-Report.bat and KCDDLSS-README.txt from the game folder.
rem The game's own settings stay as they are.
title DLSS for Kingdom Come: Deliverance - uninstall
set "UAL_SIZE=@UAL_SIZE@"
set "SELF=%~dp0"
set "SELF=%SELF:~0,-1%"
set "ARG=%~1"
echo DLSS for Kingdom Come: Deliverance @VERSION@ - uninstall
call :findgame
if not defined GAME goto :nogame
echo Game folder: "%GAME%"
tasklist /fi "imagename eq KingdomCome.exe" 2>nul | find /i "KingdomCome.exe" >nul && goto :running

del /q "%B%\KCDDLSS.asi" "%B%\KCDDLSS.ini" "%B%\KCDDLSS.log" "%B%\KCDDLSS.cmd" "%B%\KCDDLSS_*.ppm" 2>nul
if exist "%B%\KCDDLSS.asi" (set "ERR=Could not delete %BN%\KCDDLSS.asi. Try right-click, Run as administrator." & goto :fail)
echo Mod: %BN%\KCDDLSS.asi and its settings removed.
rem The libraries: only copies that a version of this mod installed (either download), recognised by their size.
set "HADOPTI="
if exist "%B%\OptiScaler.dll" set "HADOPTI=1"
for %%F in (@KNOWN_SIZES@) do for /f "tokens=1,2 delims=:" %%X in ("%%F") do call :knowndel "%%X" %%Y
if not exist "%B%\nvngx_dlss.dll" del /q "%B%\NVIDIA-DLSS-LICENSE.txt" 2>nul
if exist "%B%\KCDDLSS-Licenses" rmdir /s /q "%B%\KCDDLSS-Licenses"
if not defined HADOPTI goto :optidone
if exist "%B%\OptiScaler.dll" goto :optidone
for %%F in (OptiScaler.ini OptiScaler.log libxess.dll libxess_dx11.dll libxell.dll amd_fidelityfx_dx12.dll amd_fidelityfx_upscaler_dx12.dll amd_fidelityfx_vk.dll) do del /q "%B%\%%F" 2>nul
if exist "%B%\OptiScaler-Licenses" rmdir /s /q "%B%\OptiScaler-Licenses"
if exist "%B%\D3D12_Optiscaler" rmdir /s /q "%B%\D3D12_Optiscaler"
echo OptiScaler: its files removed from %BN%.
:optidone
echo Libraries: DLSS and frame generation files of this mod removed from %BN%.
for %%F in (nvngx_dlss.dll nvngx_dlssg.dll OptiScaler.dll sl.interposer.dll sl.common.dll sl.dlss_g.dll sl.reflex.dll sl.pcl.dll amd_fidelityfx_framegeneration_dx12.dll) do if exist "%B%\%%F" echo   %%F is not a file this mod installs. Left alone.
if exist "%GAME%\Mods\KCDDLSS" rmdir /s /q "%GAME%\Mods\KCDDLSS" && echo Menu: Mods\KCDDLSS removed.
rem Only a list that names this mod is written again. (findstr cannot open a file when the path has letters outside English: the list then stays as it is.)
if exist "%GAME%\Mods\mod_order.txt" (findstr /i /x "KCDDLSS" "%GAME%\Mods\mod_order.txt" >nul 2>nul && (findstr /v /i /x "KCDDLSS" "%GAME%\Mods\mod_order.txt" > "%GAME%\Mods\mod_order.kcddlss-tmp" & move /y "%GAME%\Mods\mod_order.kcddlss-tmp" "%GAME%\Mods\mod_order.txt" >nul))
if exist "%B%\KCDGrassFix.asi.off" if not exist "%B%\KCDGrassFix.asi" ren "%B%\KCDGrassFix.asi.off" "KCDGrassFix.asi" && echo Grass: standalone 30 FPS Grass Fix restored ^(KCDGrassFix.asi^).
if exist "%B%\KCDWater.asi.off" if not exist "%B%\KCDWater.asi" ren "%B%\KCDWater.asi.off" "KCDWater.asi" && echo Water: separate water plugin restored ^(KCDWater.asi^).
set "CUR2="
if exist "%B%\dinput8.dll" call :size "%B%\dinput8.dll" CUR2
set "OTHER2="
if exist "%B%\*.asi" set "OTHER2=1"
if "%CUR2%"=="%UAL_SIZE%" if not defined OTHER2 del /q "%B%\dinput8.dll" 2>nul & echo Loader: %BN%\dinput8.dll removed.
if not exist "%B%\version.dll" (echo Loader: no version.dll there.& goto :done)
call :size "%B%\version.dll" CUR
if not "%CUR%"=="%UAL_SIZE%" (echo Loader: %BN%\version.dll is not the file this mod installs. Left alone.& goto :done)
set "OTHER="
rem "if exist" with a wildcard also works under Wine's cmd (the for form did not expand there)
if exist "%B%\*.asi" set "OTHER=1"
if exist "%B%\scripts\*.asi" set "OTHER=1"
if exist "%B%\plugins\*.asi" set "OTHER=1"
if defined OTHER (echo Loader: another .asi plugin is still in %BN%. version.dll left in place for it.& goto :done)
del /q "%B%\version.dll" "%B%\Ultimate-ASI-Loader-LICENSE.txt" 2>nul
echo Loader: %BN%\version.dll removed.

:done
echo.
echo Done. The game renders as before.
echo If the picture has no anti-aliasing now ^(versions up to 1.1.1 could leave it off^): Settings, Graphics, Antialiasing.
del /q "%GAME%\KCDDLSS-Report.bat" "%GAME%\KCDDLSS-README.txt" 2>nul
echo.
pause
if /i "%SELF%"=="%GAME%" goto :delself
del /q "%GAME%\KCDDLSS-Uninstall.bat" 2>nul
exit /b 0
:delself
(goto) 2>nul & del /q "%~f0"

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
echo.
pause
exit /b 1

:size
set "%~2=%~z1"
exit /b
:knowndel
if not exist "%B%\%~1" exit /b
call :size "%B%\%~1" CUR
if "%CUR%"=="%~2" del /q "%B%\%~1" 2>nul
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
