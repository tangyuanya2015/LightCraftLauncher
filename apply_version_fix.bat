@echo off
chcp 65001 >nul
title 安装 LightCraft 新版本
cd /d "%~dp0"

echo 正在安装带版本修复的新启动器...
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
timeout /t 2 /nobreak >nul

:replace
copy /Y "LightCraftLauncher.new.exe" "LightCraftLauncher.exe" >nul
if errorlevel 1 goto fail
del "LightCraftLauncher.new.exe" >nul
if not exist version.txt echo 5.0.0 > version.txt
echo.
echo [完成] 新版本已安装。当前版本：
type version.txt
echo.
echo 现在可以点“检查更新”测试了。
timeout /t 3
exit /b 0

:fail
echo.
echo [失败] 替换失败，请确认 LightCraftLauncher.exe 未被占用。
pause
exit /b 1
