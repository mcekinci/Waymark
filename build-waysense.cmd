@echo off
rem Builds WaySense for one architecture into build\WaySense\<arch>: WaymarkWaySense.exe (administrator: drive health logs
rem and PawnIO need it) and WaymarkWaySense-preview.exe (asInvoker: what this user can read), after the core tests.
rem Usage: build-waysense.cmd X64^|X86 [output-directory]
setlocal
cd /d "%~dp0"
set "ARCH=%~1"
if /i "%ARCH%"=="X64" (set "VCARCH=amd64") else if /i "%ARCH%"=="X86" (set "VCARCH=x86") else (exit /b 2)
call "%~dp0tools\vcvars.cmd" %VCARCH% >nul
if not "%errorlevel%"=="0" exit /b 1
set "OUT=build\WaySense\%ARCH%"
if not "%~2"=="" set "OUT=%~2"
if not exist "%OUT%" mkdir "%OUT%"
call "%~dp0tools\release\build-identity.cmd" || exit /b 1
rc /nologo %WAYMARK_IDENTITY_RC% /I resources /D WAYMARK_APP_ICON=\"icons/sensors.ico\" /D "WAYMARK_APP_NAME=\"WaySense\"" /fo "%OUT%\waysense.res" resources\app-icons.rc
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /MT /W4 /WX /Fo"%OUT%\waysense_core-tests.obj" /Fe"%OUT%\waysense_core-tests.exe" tests\waysense_core_tests.cpp
if errorlevel 1 exit /b 1
"%OUT%\waysense_core-tests.exe"
if not "%errorlevel%"=="0" exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /MT /W4 /WX /Fo"%OUT%\waysense_board-tests.obj" /Fe"%OUT%\waysense_board-tests.exe" tests\waysense_board_tests.cpp
if errorlevel 1 exit /b 1
"%OUT%\waysense_board-tests.exe"
if not "%errorlevel%"=="0" exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /MT /W4 /WX /Fo"%OUT%\astra-nice-board-tests.obj" /Fe"%OUT%\astra-nice-board-tests.exe" tests\astra_nice_board_tests.cpp
if errorlevel 1 exit /b 1
"%OUT%\astra-nice-board-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /MT /W4 /WX /Fo"%OUT%\waysense_memory_retry-tests.obj" /Fe"%OUT%\waysense_memory_retry-tests.exe" tests\waysense_memory_retry_tests.cpp
if errorlevel 1 exit /b 1
"%OUT%\waysense_memory_retry-tests.exe"
if not "%errorlevel%"=="0" exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /Fo"%OUT%\waysense.obj" src\waysense.cpp "%OUT%\waysense.res" /link /delayload:pdh.dll /delayload:dxgi.dll delayimp.lib /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkWaySense.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /DWAYSENSE_PREVIEW /Fo"%OUT%\waysense-preview.obj" src\waysense.cpp "%OUT%\waysense.res" /link /delayload:pdh.dll /delayload:dxgi.dll delayimp.lib /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkWaySense-preview.exe"
exit /b %errorlevel%
