@echo off
setlocal
cd /d "%~dp0"
echo PMR VR Fix 1.7 - uninstall
echo.
if not exist "ProjectMotorRacingGame.exe" if exist "..\ProjectMotorRacingGame.exe" cd ..
if not exist "openxr_loader_orig.dll" goto nothing
if not exist "openxr_loader.dll" goto restore
rem The fix and mods based on it (e.g. PMR Quad Views) pass the calls on to openxr_loader_orig.dll,
rem the game's own loader (about 420 KB) does not contain that name.
set CUR=0
for %%F in ("openxr_loader.dll") do set CUR=%%~zF
if %CUR% LSS 400000 goto restore
findstr /m /c:"openxr_loader_orig" "openxr_loader.dll" >nul 2>nul
if not errorlevel 1 goto restore
echo openxr_loader.dll is already the game's own file, probably after a game update.
attrib -r "openxr_loader_orig.dll"
move /y "openxr_loader_orig.dll" "openxr_loader_old.dll" >nul
echo The old copy is now openxr_loader_old.dll. The fix is not installed.
goto end

:restore
attrib -r "openxr_loader_orig.dll"
if exist "openxr_loader.dll" attrib -r "openxr_loader.dll"
move /y "openxr_loader_orig.dll" "openxr_loader.dll" >nul
if exist "openxr_loader_orig.dll" goto locked
echo Done. The original file is back.
goto end

:nothing
echo openxr_loader_orig.dll was not found, so there is nothing to restore.
goto end
:locked
echo Could not write the file. Close the game and try again.
:end
echo.
pause
