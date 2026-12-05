@echo off
setlocal
cd /d "%~dp0"
set "NARCH=%~1"
set "NROOT=%~2"
if not defined NROOT set "NROOT=build\EnrichedSuite"
if /i "%NARCH%"=="X64" (set "VCARCH=amd64") else if /i "%NARCH%"=="X86" (set "VCARCH=x86") else (exit /b 2)
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" %VCARCH% >nul
if errorlevel 1 exit /b 1
if not exist "%NROOT%\Apps\Support\%NARCH%" mkdir "%NROOT%\Apps\Support\%NARCH%"
if not exist "build\%NARCH%" mkdir "build\%NARCH%"
call "%~dp0tools\release\build-identity.cmd" || exit /b 1
rc /nologo %WAYMARK_IDENTITY_RC% /I resources /D WAYMARK_APP_ICON=\"icons/network.ico\" /D WAYMARK_ICON_GALLERY /D "WAYMARK_APP_NAME=\"Waymark WayNet\"" /fo "build\%NARCH%\icons.res" resources\app-icons.rc
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /MT /O1 /W4 /Fo"build\%NARCH%\network-rescue.obj" src\network_rescue.cpp "build\%NARCH%\icons.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:no /manifestinput:resources\root.manifest /out:"%NROOT%\Apps\Support\%NARCH%\WaymarkNetworkRescue.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /MT /O1 /W4 /DNETWORK_RESCUE_TEST /Fo"build\%NARCH%\network-rescue-tests.obj" src\network_rescue.cpp /link /subsystem:console /dynamicbase /nxcompat /out:"build\%NARCH%\network-rescue-tests.exe"
if errorlevel 1 exit /b 1
"build\%NARCH%\network-rescue-tests.exe"
exit /b %errorlevel%


