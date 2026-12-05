@echo off
rem Builds WayBSOD for one architecture into build\WayBSOD\<arch>: WaymarkWayBSOD.exe (administrator: crash dumps are
rem readable by administrators) and WaymarkWayBSOD-preview.exe (asInvoker, same reading with this user's rights), after the
rem core tests. Usage: build-waybsod.cmd X64^|X86 [local]   "local" also prints what it reads from this PC's own dumps.
setlocal
cd /d "%~dp0"
set "ARCH=%~1"
if /i "%ARCH%"=="X64" (set "VCARCH=amd64") else if /i "%ARCH%"=="X86" (set "VCARCH=x86") else (exit /b 2)
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" %VCARCH% >nul
if not "%errorlevel%"=="0" exit /b 1
set "OUT=build\WayBSOD\%ARCH%"
if not exist "%OUT%" mkdir "%OUT%"
call "%~dp0tools\release\build-identity.cmd" || exit /b 1
rc /nologo %WAYMARK_IDENTITY_RC% /I resources /D WAYMARK_APP_ICON=\"icons/crash.ico\" /D "WAYMARK_APP_NAME=\"WayBSOD\"" /fo "%OUT%\waybsod.res" resources\app-icons.rc
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /MT /W4 /WX /Fo"%OUT%\waybsod_core-tests.obj" /Fe"%OUT%\waybsod_core-tests.exe" tests\waybsod_core_tests.cpp
if errorlevel 1 exit /b 1
"%OUT%\waybsod_core-tests.exe"
if not "%errorlevel%"=="0" exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /Fo"%OUT%\waybsod.obj" src\waybsod.cpp "%OUT%\waybsod.res" /link /DELAYLOAD:wevtapi.dll delayimp.lib /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkWayBSOD.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /DWAYBSOD_PREVIEW /Fo"%OUT%\waybsod-preview.obj" src\waybsod.cpp "%OUT%\waybsod.res" /link /DELAYLOAD:wevtapi.dll delayimp.lib /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkWayBSOD-preview.exe"
if errorlevel 1 exit /b 1
if /i not "%~2"=="local" exit /b 0
cl /nologo /std:c++17 /utf-8 /EHsc /MT /W4 /WX /Fo"%OUT%\waybsod-local.obj" /Fe"%OUT%\waybsod-local-check.exe" tests\waybsod_local_check.cpp
if errorlevel 1 exit /b 1
"%OUT%\waybsod-local-check.exe"
exit /b %errorlevel%
