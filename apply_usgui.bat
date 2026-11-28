@echo off
chcp 65001 >nul
title 安装 LightCraft 自定义主页版本
cd /d "%~dp0"

echo 正在安装带 USGUI 自定义主页的新启动器...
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
echo [警告] 启动器仍在运行，强制关闭...
taskkill /F /IM LightCraftLauncher.exe >NUL 2>&1
taskkill /F /IM LightCraftLauncher.new.exe >NUL 2>&1
timeout /t 2 /nobreak >nul

:replace
copy /Y "LightCraftLauncher.new.exe" "LightCraftLauncher.exe" >nul
if errorlevel 1 goto fail
del "LightCraftLauncher.new.exe" >nul
echo.
echo [完成] 新版已安装（含 USGUI 自定义主页）。
echo 启动器启动后会自动创建 USGUI 目录和示例页面。
echo 语法文档：docs\USGUI_API.md
echo.
timeout /t 3
exit /b 0

:fail
echo.
echo [失败] 替换失败，请确认启动器已关闭。
pause
exit /b 1
