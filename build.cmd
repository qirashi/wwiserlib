@echo off
rem Release build with GCC, without the tests (test.cmd runs them). Installs a clean copy into build\release:
rem   LICENSE, include\wwiser\*.h, lib\libwwiser.a, lib\cmake\wwiser, bin\wwiser-dump.exe, bin\wwiser-pck.exe
setlocal
cd /d "%~dp0"
cmake --preset gcc-release || exit /b 1
cmake --build --preset gcc-release --target wwiser wwiser-dump wwiser-pck || exit /b 1
if exist build\release rmdir /s /q build\release
cmake --install build\gcc-release --prefix build\release --strip || exit /b 1
echo Release: %~dp0build\release
