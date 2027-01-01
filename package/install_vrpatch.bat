@echo off
setlocal
cd /d "%~dp0"
echo PMR VR Fix 1.8 - install
echo.
rem Extracted into a subfolder of x64? Then put the files where they belong.
if exist "ProjectMotorRacingGame.exe" goto here
if not exist "..\ProjectMotorRacingGame.exe" goto wrongfolder
if not exist "pmr_vr_fix.dll" goto nofix
copy /y "pmr_vr_fix.dll" "..\pmr_vr_fix.dll" >nul
copy /y "uninstall_vrpatch.bat" "..\uninstall_vrpatch.bat" >nul
copy /y "install_vrpatch.bat" "..\install_vrpatch.bat" >nul
copy /y "pmr_vr_fix_default.ini" "..\pmr_vr_fix_default.ini" >nul
cd ..
:here
if not exist "pmr_vr_fix.dll" goto nofix
if not exist "openxr_loader.dll" goto noloader

rem The fix and mods based on it (e.g. PMR Quad Views) pass the calls on to openxr_loader_orig.dll,
rem the game's own loader (about 420 KB) does not contain that name.
set NEW=0
set CUR=0
for %%F in ("pmr_vr_fix.dll") do set NEW=%%~zF
for %%F in ("openxr_loader.dll") do set CUR=%%~zF
attrib -r "openxr_loader.dll"
if exist "openxr_loader_orig.dll" attrib -r "openxr_loader_orig.dll"
if %CUR% LSS 400000 goto update
findstr /m /c:"openxr_loader_orig" "openxr_loader.dll" >nul 2>nul
if not errorlevel 1 goto update

rem openxr_loader.dll is the game's own file: keep it as openxr_loader_orig.dll
if exist "openxr_loader_orig.dll" move /y "openxr_loader_orig.dll" "openxr_loader_old.dll" >nul
move /y "openxr_loader.dll" "openxr_loader_orig.dll" >nul
if exist "openxr_loader.dll" goto locked
goto docopy

:update
if not exist "openxr_loader_orig.dll" goto noorig

:docopy
copy /y "pmr_vr_fix.dll" "openxr_loader.dll" >nul
if errorlevel 1 goto locked
set CUR=0
for %%F in ("openxr_loader.dll") do set CUR=%%~zF
if not "%CUR%"=="%NEW%" goto locked
if exist "pmr_vr_fix.ini" echo Your settings were kept.
if not exist "pmr_vr_fix.ini" copy "pmr_vr_fix_default.ini" "pmr_vr_fix.ini" >nul
echo Done. The fix is installed.
echo Please use it offline only and run uninstall_vrpatch.bat before you race online.
goto end

:wrongfolder
echo Please extract all files into the x64 folder of the game first, for example:
echo   ...\steamapps\common\Project Motor Racing\x64
echo ProjectMotorRacingGame.exe was not found here. Nothing was changed.
goto end
:nofix
echo pmr_vr_fix.dll is missing here. Nothing was changed.
goto end
:noloader
echo openxr_loader.dll is missing. Please verify the game files in Steam first.
goto end
:noorig
echo openxr_loader_orig.dll is missing. Please delete openxr_loader.dll,
echo verify the game files in Steam and run install_vrpatch.bat again.
goto end
:locked
if not exist "openxr_loader.dll" if exist "openxr_loader_orig.dll" move /y "openxr_loader_orig.dll" "openxr_loader.dll" >nul
echo Could not write the file. Close the game and try again.
:end
echo.
pause
