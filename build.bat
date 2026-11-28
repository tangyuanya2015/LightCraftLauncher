@echo off
setlocal enabledelayedexpansion
chcp 65001 >nul

set "ROOT=%~dp0"
set "OUT=%ROOT%LightCraftLauncher.exe"

rem ---------- 查找 g++ ----------
set "CXX="
where g++ >nul 2>nul && set "CXX=g++"
if not defined CXX if exist "D:\Dev-Cpp\MinGW64\bin\g++.exe"  set "CXX=D:\Dev-Cpp\MinGW64\bin\g++.exe"
if not defined CXX if exist "C:\Dev-Cpp\MinGW64\bin\g++.exe"  set "CXX=C:\Dev-Cpp\MinGW64\bin\g++.exe"
if not defined CXX if exist "C:\msys64\mingw64\bin\g++.exe"   set "CXX=C:\msys64\mingw64\bin\g++.exe"
if not defined CXX if exist "C:\msys64\ucrt64\bin\g++.exe"    set "CXX=C:\msys64\ucrt64\bin\g++.exe"
if not defined CXX if exist "C:\msys64\clang64\bin\g++.exe"   set "CXX=C:\msys64\clang64\bin\g++.exe"
if not defined CXX if exist "C:\mingw64\bin\g++.exe"          set "CXX=C:\mingw64\bin\g++.exe"
if not defined CXX if exist "C:\Program Files\mingw64\bin\g++.exe" set "CXX=C:\Program Files\mingw64\bin\g++.exe"
if not defined CXX if exist "C:\TDM-GCC-64\bin\g++.exe"       set "CXX=C:\TDM-GCC-64\bin\g++.exe"

if not defined CXX (
  echo [错误] 没有找到 g++。
  echo 请安装 Dev-C++ / MinGW-w64 / MSYS2 后重试，或将 g++ 加入 PATH。
  pause
  exit /b 1
)

echo 使用编译器: %CXX%
"%CXX%" --version

rem ---------- 选择 C++ 标准 ----------
rem 老编译器（如 Dev-C++ 自带的 TDM-GCC 4.9）不支持 c++17 也没有文件系统头文件，
rem 这种情况改用 gnu++14，src 目录下的 fscompat.h 会自动顶上。
set "STD="
for /f "tokens=1,2,3 delims=. " %%a in ('"%CXX%" -dumpversion') do (
  set "GCCMAJOR=%%a"
)
if defined GCCMAJOR if %GCCMAJOR% GEQ 8 (
  set "STD=-std=c++17"
) else (
  set "STD=-std=gnu++14"
)
echo C++ 标准: %STD%

set "SRCS="
for %%f in ("%ROOT%src\*.cpp") do set "SRCS=!SRCS! "%%f""

rem ---------- 编译图标资源（windres → app_res.o） ----------
rem 平铺写法：避免 if 块内 %VAR:~n% 展开时机问题导致 windres 检测失败
set "WINDRES="
set "RESOBJ="
if not exist "%ROOT%app.rc" goto :nores
where windres >nul 2>nul && set "WINDRES=windres"
if defined WINDRES goto :resfound
rem CXX 通常在 D:\Dev-Cpp\MinGW64\bin\g++.exe
if exist "D:\Dev-Cpp\MinGW64\bin\windres.exe" set "WINDRES=D:\Dev-Cpp\MinGW64\bin\windres.exe"
if defined WINDRES goto :resfound
if exist "C:\Dev-Cpp\MinGW64\bin\windres.exe" set "WINDRES=C:\Dev-Cpp\MinGW64\bin\windres.exe"
if defined WINDRES goto :resfound
set "WINDRES=%CXX:~0,-8%windres.exe"
if exist %WINDRES% goto :resfound
set "WINDRES="
:resfound
if not defined WINDRES (
  echo [警告] 未找到 windres.exe，跳过资源编译
  goto :nores
)
echo 正在编译图标资源（含 TNT 音效）...
"%WINDRES%" -i "%ROOT%app.rc" -o "%ROOT%app_res.o" -O coff
if errorlevel 1 (
  echo [警告] 图标资源编译失败，继续无图标编译
  goto :nores
)
set "RESOBJ=%ROOT%app_res.o"
:nores

echo 正在编译...
"%CXX%" %STD% -O2 -mwindows -Wall -fpermissive ^
  -finput-charset=UTF-8 -fexec-charset=UTF-8 ^
  -D_WIN32_WINNT=0x0601 -DWINVER=0x0601 -D_CRT_SECURE_NO_WARNINGS ^
  %SRCS% %RESOBJ% -o "%OUT%" ^
  -lgdiplus -lwinhttp -lshlwapi -lcomdlg32 -lole32 ^
  -lshell32 -lgdi32 -luser32 -lcomctl32 -loleaut32 -lwinmm -lmsimg32 ^
  -lwindowscodecs -luuid -lcrypt32 -lws2_32 ^
  -static-libgcc -static-libstdc++

if errorlevel 1 (
  echo.
  echo [编译失败]
  pause
  exit /b 1
)

echo.
echo 编译成功: %OUT%
pause
