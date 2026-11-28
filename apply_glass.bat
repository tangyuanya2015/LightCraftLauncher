@echo off
cd /d "%~dp0"
echo Waiting for LightCraftLauncher to exit...
:wait
tasklist /FI "IMAGENAME eq LightCraftLauncher.exe" 2>NUL | find /I "LightCraftLauncher.exe" >NUL
if errorlevel 1 goto replace
timeout /t 1 /nobreak >nul
goto wait
:replace
copy /Y LightCraftLauncher.new.exe LightCraftLauncher.exe >nul
if errorlevel 1 goto fail
del LightCraftLauncher.new.exe >nul 2>&1
echo Updated. Launching LightCraftLauncher...
start "" LightCraftLauncher.exe
exit /b 0
:fail
echo Failed to replace. Please copy LightCraftLauncher.new.exe over LightCraftLauncher.exe manually.
pause
exit /b 1
