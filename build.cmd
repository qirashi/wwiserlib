@echo off
setlocal EnableExtensions
cd /d "%~dp0" || exit /b 1
if not "%~3"=="" goto usage
set "target=%~1"
set "mode=%~2"
if defined target goto dispatch
if defined mode goto usage

:menu
echo [0/Enter] - [Windows GCC Release]
echo.
echo Windows GCC:  [0] Release  [1] Debug
echo Windows MSVC: [2] Release  [3] Debug
echo Linux GCC:    [4] Release  [5] Debug
echo.
echo All targets:  [6] Release  [7] Package releases
echo.
set "choice=0"
set /p "choice=> "
setlocal EnableDelayedExpansion
if "!choice!"=="0" goto gcc
if "!choice!"=="1" (set "mode=debug" & goto gcc)
if "!choice!"=="2" goto msvc
if "!choice!"=="3" (set "mode=debug" & goto msvc)
if "!choice!"=="4" goto linux
if "!choice!"=="5" (set "mode=debug" & goto linux)
if "!choice!"=="6" goto all
if "!choice!"=="7" goto package
endlocal
goto menu

:dispatch
if /i "%target%"=="gcc" goto gcc
if /i "%target%"=="msvc" goto msvc
if /i "%target%"=="linux" goto linux
if defined mode goto usage
if /i "%target%"=="all" goto all
if /i "%target%"=="package" goto package

:usage
echo Usage: build.cmd [gcc ^| msvc ^| linux] [release ^| debug ^| package]
echo        build.cmd all ^| package
exit /b 1

:package
set "mode=package"
:all
for %%t in (gcc msvc linux) do call "%~f0" %%t %mode% || exit /b 1
exit /b 0

:gcc
set "target=windows-gcc"
goto build

:msvc
set "target=windows-msvc"
:build
if not defined mode set "mode=release"
cmake -Dtarget=%target% "-Dmode=%mode%" -P cmake/build.cmake
exit /b %errorlevel%

:linux
if not defined mode set "mode=release"
wsl.exe --cd "%CD%" -- sh ./build.sh "%mode%"
exit /b %errorlevel%
