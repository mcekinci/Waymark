@echo off
setlocal
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
if not exist "build\Diagnostic\X64" mkdir "build\Diagnostic\X64"
cl /nologo /c /std:c++17 /O1 /Os /Oi- /GS- /GR- /Zl /W4 /wd4191 /DDRIVER_SOURCE_TRACE /Fo"build\Diagnostic\X64\driver-path.obj" src\driver_path.cpp
if errorlevel 1 exit /b 1
link /nologo /nodefaultlib /entry:DriverSource /base:0 /fixed:no /dynamicbase:no /nxcompat /subsystem:windows /merge:.rdata=.text /out:"build\Diagnostic\X64\driver-path.exe" "build\Diagnostic\X64\driver-path.obj"
exit /b %errorlevel%
