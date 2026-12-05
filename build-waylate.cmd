@echo off
rem Builds WayLate for one architecture into build\WayLate\<arch>: WaymarkWayLate.exe (administrator, measures this PC),
rem WaymarkWayLate-preview.exe (asInvoker, replayed data) and fixtures. Usage: build-waylate.cmd X64^|X86 [check]
rem "check" also runs the read-only live check of the wake-up probe and kernel trace (needs administrator for the kernel part).
setlocal
cd /d "%~dp0"
set "ARCH=%~1"
if /i "%ARCH%"=="X64" (set "VCARCH=amd64") else if /i "%ARCH%"=="X86" (set "VCARCH=x86") else (exit /b 2)
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" %VCARCH% >nul
if errorlevel 1 exit /b 1
set "OUT=build\WayLate\%ARCH%"
if not exist "%OUT%" mkdir "%OUT%"
call "%~dp0tools\release\build-identity.cmd" || exit /b 1
rc /nologo %WAYMARK_IDENTITY_RC% /I resources /D WAYMARK_APP_ICON=\"icons/latency.ico\" /D "WAYMARK_APP_NAME=\"WayLate\"" /fo "%OUT%\waylate.res" resources\app-icons.rc
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /MT /W4 /WX /Fo"%OUT%\waylate_core-tests.obj" /Fe"%OUT%\waylate_core-tests.exe" tests\waylate_core_tests.cpp
if errorlevel 1 exit /b 1
"%OUT%\waylate_core-tests.exe"
if not "%errorlevel%"=="0" exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /MT /W4 /WX /Fo"%OUT%\waylate_analysis-tests.obj" /Fe"%OUT%\waylate_analysis-tests.exe" tests\waylate_analysis_tests.cpp
if errorlevel 1 exit /b 1
"%OUT%\waylate_analysis-tests.exe"
if not "%errorlevel%"=="0" exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /MT /W4 /WX /Fo"%OUT%\waylate_ui-tests.obj" /Fe"%OUT%\waylate_ui-tests.exe" tests\waylate_ui_tests.cpp /link /subsystem:console
if errorlevel 1 exit /b 1
"%OUT%\waylate_ui-tests.exe"
if not "%errorlevel%"=="0" exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /Fo"%OUT%\waylate.obj" src\waylate.cpp "%OUT%\waylate.res" /link /DELAYLOAD:wlanapi.dll delayimp.lib /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkWayLate.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /DWAYLATE_FORCE_PREVIEW /Fo"%OUT%\waylate-preview.obj" src\waylate.cpp "%OUT%\waylate.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkWayLate-preview.exe"
if errorlevel 1 exit /b 1
if /i not "%~2"=="check" exit /b 0
cl /nologo /std:c++17 /utf-8 /EHsc /MT /W4 /WX /Fo"%OUT%\waylate-trace-check.obj" /Fe"%OUT%\waylate-trace-check.exe" tests\waylate_trace_check.cpp
if errorlevel 1 exit /b 1
"%OUT%\waylate-trace-check.exe"
exit /b %errorlevel%
