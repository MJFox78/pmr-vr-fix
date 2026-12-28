@echo off
rem Needs Python and Zig 0.17:  pip install ziglang
setlocal
cd /d "%~dp0"
if not exist dist mkdir dist
cd src
python -m ziglang cc -target x86_64-windows-gnu -O2 -s -shared -o ..\dist\pmr_vr_fix.dll pmr_vr_fix.c loader.def v.rc -luser32 -lgdi32
if errorlevel 1 goto failed
cd ..
copy /y package\*.* dist >nul
copy /y LICENSE dist\LICENSE_vrpatch.txt >nul
copy /y LICENSE_quadviews.txt dist >nul
echo Done. The files are in the folder dist.
goto end
:failed
echo The build failed.
:end
pause
