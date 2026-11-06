@echo off
rem Builds the GCC release with the tests and runs them. Arguments go to ctest:
rem   test.cmd -R package     only the tests with "package" in the name
setlocal
cd /d "%~dp0"
cmake --preset gcc-release || exit /b 1
cmake --build --preset gcc-release || exit /b 1
ctest --preset gcc-release %* || exit /b 1
