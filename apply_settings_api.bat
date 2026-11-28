@echo off
chcp 65001 >nul
title 安装 LightCraft 设置 API 版本
cd /d "%~dp0"

echo 正在安装带设置 API 的新启动器...
echo 如果启动器还开着，会等待它退出（最多 30 秒）。
echo.

set /a n=0
:wait
tasklist /FI "IMAGENAME eq LightCraftLauncher.exe" 2>NUL | find /I "LightCraftLauncher.exe" >NUL
if errorlevel 1 goto replace
set /a n+=1
if %n% GEQ 30 goto force
timeout /t 1 /nobreak >nul
goto wait

:force
echo [警告] 启动器仍在运行，强制关闭它...
taskkill /F /IM LightCraftLauncher.exe >NUL 2>&1
taskkill /F /IM LightCraftLauncher.new.exe >NUL 2>&1
timeout /t 2 /nobreak >nul

:replace
copy /Y "LightCraftLauncher.new.exe" "LightCraftLauncher.exe" >nul
if errorlevel 1 goto fail
del "LightCraftLauncher.new.exe" >nul
echo.
echo [完成] 新版本已安装（含设置 API）。
echo 本机端点将在启动后监听 127.0.0.1:18990
echo 接口文档见 docs\SETTINGS_API.md
echo.
timeout /t 3
exit /b 0

:fail
echo.
echo [失败] 替换失败，请确认启动器已关闭。
pause
exit /b 1
