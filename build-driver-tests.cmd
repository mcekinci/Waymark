@echo off
setlocal
cd /d "%~dp0"
if /i "%~1"=="X64" (set "VCARCH=amd64") else if /i "%~1"=="X86" (set "VCARCH=x86") else (exit /b 2)
set "TESTBASE=0x10000000"
if /i "%~1"=="X64" set "TESTBASE=0x180000000"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" %VCARCH% >nul
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /MT /O1 /W4 /wd4191 /Fo"build\%~1\driver-test.obj" /Fe"build\%~1\driver-test.exe" tests\driver_path_host.cpp /link /base:%TESTBASE% /dynamicbase
exit /b %errorlevel%
