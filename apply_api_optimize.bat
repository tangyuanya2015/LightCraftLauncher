@echo off
chcp 65001 >nul
title 安装 LightCraft API / 排版流畅度优化版
cd /d "%~dp0"

echo 正在安装 API 与自定义页面排版/流畅度优化版...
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
timeout /t 2 /nobreak >nul

:replace
copy /Y "LightCraftLauncher.new.exe" "LightCraftLauncher.exe" >nul
if errorlevel 1 goto fail
echo.
echo [完成] 新版已安装。
echo 本次优化：
echo   - 自定义页面：水平/换行排版不再溢出，滚动步长随窗口缩放
echo   - 自定义页面：文字测量与命中区缓存，鼠标移动不再反复重算
echo   - 设置 API：修复插件设置死锁，慢客户端不再卡住服务，列表结果缓存
echo   - 关于页/设置页：窄窗口按钮自动折行，说明文字自适应
echo.
timeout /t 4
exit /b 0

:fail
echo.
echo [失败] 替换失败，请确认启动器已关闭。
pause
exit /b 1
