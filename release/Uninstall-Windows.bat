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
rem the copy in a game folder is for that folder only, never for another copy of the game
if not defined ARG if /i "%~nx0"=="KCDDLSS-Uninstall.bat" set "ARG=%SELF%"
echo DLSS for Kingdom Come: Deliverance @VERSION@ - uninstall
call :findgame
if not defined GAME goto :nogame
echo Game folder: "%GAME%"
tasklist /fi "imagename eq KingdomCome.exe" 2>nul | find /i "KingdomCome.exe" >nul && goto :running

del /f /q "%B%\KCDDLSS.asi" "%B%\KCDDLSS.ini" "%B%\KCDDLSS.log" "%B%\KCDDLSS.prev.log" "%B%\KCDDLSS.cmd" "%B%\KCDDLSS_*.ppm" 2>nul
if exist "%B%\KCDDLSS.asi" (set "ERR=Could not delete %BN%\KCDDLSS.asi. Try right-click, Run as administrator." & goto :fail)
echo Mod: %BN%\KCDDLSS.asi and its settings removed.
rem The libraries: only copies that a version of this mod installed (either download), recognised by their size.
set "HADOPTI=" & set "LEFT="
if exist "%B%\OptiScaler.dll" set "HADOPTI=1"
for %%F in (@KNOWN_SIZES@) do for /f "tokens=1,2 delims=:" %%X in ("%%F") do call :knowndel "%%X" %%Y
if not exist "%B%\nvngx_dlss.dll" del /f /q "%B%\NVIDIA-DLSS-LICENSE.txt" 2>nul
call :owndir KCDDLSS-Licenses AMD-FidelityFX-LICENSE.txt NVIDIA-Reflex-LICENSE.txt NVIDIA-RTX-SDKs-LICENSE.txt NVIDIA-Streamline-3rd-party.txt NVIDIA-Streamline-LICENSE.txt
if not defined HADOPTI goto :optidone
if exist "%B%\OptiScaler.dll" goto :optidone
for %%F in (OptiScaler.ini OptiScaler.log libxess.dll libxess_dx11.dll libxell.dll amd_fidelityfx_dx12.dll amd_fidelityfx_upscaler_dx12.dll amd_fidelityfx_vk.dll) do del /f /q "%B%\%%F" 2>nul
call :owndir OptiScaler-Licenses DirectX_LICENSE.txt FidelityFX_v1_LICENSE.md FidelityFX_v2_LICENSE.md OptiScaler-LICENSE.txt XeSS_LICENSE.txt
call :owndir D3D12_Optiscaler D3D12Core.dll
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
if exist "%B%\dinput8.dll" for %%Z in ("%B%\dinput8.dll") do set "CUR2=%%~zZ"
set "OTHER2="
if exist "%B%\*.asi" set "OTHER2=1"
rem the loader also looks in every folder inside these three
for %%D in (scripts plugins update) do dir /s /b /a-d "%B%\%%D\*.asi" >nul 2>nul && set "OTHER2=1"
if "%CUR2%"=="%UAL_SIZE%" if not defined OTHER2 (del /f /q "%B%\dinput8.dll" 2>nul & if exist "%B%\dinput8.dll" (set "LEFT=dinput8.dll") else echo Loader: "%BN%\dinput8.dll" removed.)
if not exist "%B%\version.dll" (echo Loader: no version.dll there.& goto :done)
for %%Z in ("%B%\version.dll") do set "CUR=%%~zZ"
if not "%CUR%"=="%UAL_SIZE%" (echo Loader: "%BN%\version.dll" is not the file this mod installs. Left alone.& goto :done)
set "OTHER="
rem "if exist" with a wildcard also works under Wine's cmd (the for form did not expand there)
if exist "%B%\*.asi" set "OTHER=1"
rem the loader also looks in every folder inside these three
for %%D in (scripts plugins update) do dir /s /b /a-d "%B%\%%D\*.asi" >nul 2>nul && set "OTHER=1"
if defined OTHER (echo Loader: another .asi plugin is still in "%BN%". version.dll left in place for it.& goto :done)
del /f /q "%B%\version.dll" "%B%\Ultimate-ASI-Loader-LICENSE.txt" 2>nul
if exist "%B%\version.dll" (set "LEFT=version.dll") else echo Loader: %BN%\version.dll removed.

:done
if defined LEFT (set "ERR=Could not delete %BN%\%LEFT%: another program is using it, or there is no permission. Close it, or try right-click, Run as administrator. Then run this file again." & goto :fail)
echo.
echo Done. The game renders as before.
echo If the picture has no anti-aliasing now ^(versions up to 1.1.1 could leave it off^): Settings, Graphics, Antialiasing.
del /f /q "%GAME%\KCDDLSS-Report.bat" "%GAME%\KCDDLSS-README.txt" 2>nul
echo.
pause
if /i "%SELF%"=="%GAME%" goto :delself
del /f /q "%GAME%\KCDDLSS-Uninstall.bat" 2>nul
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

rem FOLDER FILE...: our own files in it, then the folder if it is empty. When the folder is a link, only the link goes.
:owndir
if not exist "%B%\%~1\" exit /b
set "AT="
for %%Z in ("%B%\%~1") do set "AT=%%~aZ"
if defined AT if not "%AT%"=="%AT:l=%" (rmdir "%B%\%~1" >nul 2>nul & exit /b)
for %%F in (%*) do if not exist "%B%\%~1\%%F\" del /f /q "%B%\%~1\%%F" >nul 2>nul
rmdir "%B%\%~1" >nul 2>nul
if exist "%B%\%~1\" echo   "%BN%\%~1" has other files in it. Left there.
exit /b

:knowndel
if not exist "%B%\%~1" exit /b
for %%Z in ("%B%\%~1") do set "CUR=%%~zZ"
if not "%CUR%"=="%~2" exit /b
del /f /q "%B%\%~1" 2>nul
if exist "%B%\%~1" set "LEFT=%~1"
exit /b

rem Paths go to the subroutines in variables (T, L), not as arguments: "call" expands a second time and would eat a % in a folder name.
rem Game folder search: around this file, the dragged folder, then what Steam, GOG and Epic have written down themselves.
rem Sets GAME and B, the folder in Bin that holds KingdomCome.exe (its name differs: Win64, on Epic Win64MasterMasterEpicPGO).
@KCD_FINDGAME@
