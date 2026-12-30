:findgame
set "GAME=" & set "B="
rem a dragged folder counts alone: if it is not the game, no other copy may get changed in its place
if not defined ARG goto :around
set "T=%ARG%" & call :trydir
rem the uninstaller in the game folder gives its own folder: only that one, not a game in a folder above it
if /i "%ARG%"=="%SELF%" exit /b
set "T=%ARG%\.." & call :trydir
set "T=%ARG%\..\.." & call :trydir
set "T=%ARG%\..\..\.." & call :trydir
exit /b
:around
set "T=%SELF%\..\.." & call :trydir
set "T=%SELF%\.." & call :trydir
set "T=%SELF%" & call :trydir
if defined GAME exit /b
set "STEAM="
for /f "tokens=2,*" %%A in ('reg query "HKCU\Software\Valve\Steam" /v SteamPath 2^>nul ^| find /i "SteamPath"') do set "STEAM=%%B"
rem Run as administrator with another account: that account has no Steam settings of its own.
if not defined STEAM for /f "tokens=2,*" %%A in ('reg query "HKLM\SOFTWARE\WOW6432Node\Valve\Steam" /v InstallPath 2^>nul ^| find /i "InstallPath"') do set "STEAM=%%B"
if not defined STEAM set "STEAM=%ProgramFiles(x86)%\Steam"
set "STEAM=%STEAM:/=\%"
set "L=%STEAM%" & call :trylib
rem Steam writes this file in UTF-8: without the code page a library in a folder with letters like u-umlaut is not found.
set "CP="
for /f "tokens=2 delims=:." %%C in ('chcp') do set "CP=%%C"
chcp 65001 >nul 2>nul
if exist "%STEAM%\steamapps\libraryfolders.vdf" for /f usebackq^ tokens^=2^,4^ delims^=^" %%A in ("%STEAM%\steamapps\libraryfolders.vdf") do if /i "%%A"=="path" (set "L=%%B" & call :trylib)
if defined CP chcp %CP% >nul 2>nul
if defined GAME exit /b
rem GOG: the folder of every installed game is in the registry
for %%K in ("HKLM\SOFTWARE\WOW6432Node\GOG.com\Games" "HKLM\SOFTWARE\GOG.com\Games") do for /f "tokens=2,*" %%A in ('reg query %%K /s /v path 2^>nul ^| find "REG_SZ"') do (set "T=%%B" & call :trydir)
if defined GAME exit /b
rem Epic: one text file per installed game, with a line  "InstallLocation": "D:\\Games\\KingdomComeDeliverance",
if defined CP chcp 65001 >nul 2>nul
for %%F in ("%ProgramData%\Epic\EpicGamesLauncher\Data\Manifests\*.item") do for /f "tokens=2,3 delims=:" %%A in ('findstr /i "InstallLocation" "%%~fF" 2^>nul') do (set "L=%%A:%%B" & call :tryepic)
if defined CP chcp %CP% >nul 2>nul
if defined GAME exit /b
set "T=%ProgramFiles(x86)%\GOG Galaxy\Games\Kingdom Come Deliverance" & call :trydir
set "T=%ProgramFiles%\Epic Games\KingdomComeDeliverance" & call :trydir
exit /b
:trylib
if defined GAME exit /b
set "L=%L:\\=\%"
set "T=%L%\steamapps\common\KingdomComeDeliverance" & call :trydir
exit /b
:tryepic
set "L=%L:"=%"
if "%L:~-1%"=="," set "L=%L:~0,-1%"
for /f "tokens=*" %%P in ("%L%") do set "L=%%P"
set "L=%L:\\=\%"
set "T=%L%" & call :trydir
exit /b
rem Any folder in Bin with KingdomCome.exe counts. With more than one the known names win: Epic's (some players have a
rem copy of it named Win64, but Epic starts its own), then Win64 (the others are backups such as "Win64 - Copy").
:trydir
if defined GAME exit /b
for %%V in ("%T%") do set "T=%%~fV"
rem Kingdom Come: Deliverance II has the same folders and the same KingdomCome.exe.
if exist "%T%\Data\Levels\trosecko\" exit /b
set "N=%T%"
if /i "%N:~-8%"=="\Content" set "N=%N:~0,-8%"
if /i "%N:~-12%"=="Deliverance2" exit /b
if /i "%N:~-13%"=="Deliverance 2" exit /b
if /i "%N:~-13%"=="DeliveranceII" exit /b
if /i "%N:~-14%"=="Deliverance II" exit /b
if exist "%T%\Bin\Win64MasterMasterEpicPGO\KingdomCome.exe" set "B=%T%\Bin\Win64MasterMasterEpicPGO"
if not defined B if exist "%T%\Bin\Win64\KingdomCome.exe" set "B=%T%\Bin\Win64"
if not defined B for /d %%V in ("%T%\Bin\*") do if exist "%%~fV\KingdomCome.exe" set "B=%%~fV"
if not defined B exit /b
set "GAME=%T%"
for %%V in ("%B%") do (set "B=%%~fV" & set "BN=Bin\%%~nxV")
exit /b
