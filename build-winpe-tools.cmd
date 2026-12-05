@echo off
setlocal
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" amd64 >nul
if errorlevel 1 exit /b 1
if not exist "build\WinPE" mkdir "build\WinPE"
call "%~dp0tools\release\build-identity.cmd" || exit /b 1
rc /nologo %WAYMARK_IDENTITY_RC% /I resources /D WAYMARK_APP_ICON=\"icons/winpe.ico\" /D WAYMARK_ICON_GALLERY /D "WAYMARK_APP_NAME=\"Waymark PE Hub\"" /fo "build\WinPE\hub-icons.res" resources\app-icons.rc
if errorlevel 1 exit /b 1
cl /nologo /utf-8 /std:c++17 /MT /EHsc /O2 /W4 /Fo"build\WinPE\pe-hub.obj" src\pe_hub.cpp "build\WinPE\hub-icons.res" /link /subsystem:windows /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"build\WinPE\WaymarkPE.exe"
if errorlevel 1 exit /b 1
call build-network-rescue.cmd X64 build\WinPE\Network
exit /b %errorlevel%
