@echo off
rem Builds WayRemove for one architecture into build\WayRemove\<arch>: WaymarkWayRemove.exe (administrator) and
rem WaymarkWayRemove-preview.exe (asInvoker, read-only), after the core tests.
rem Usage: build-wayremove.cmd X64^|X86
setlocal
cd /d "%~dp0"
set "ARCH=%~1"
if /i "%ARCH%"=="X64" (set "VCARCH=amd64") else if /i "%ARCH%"=="X86" (set "VCARCH=x86") else (exit /b 2)
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" %VCARCH% >nul
if not "%errorlevel%"=="0" exit /b 1
set "OUT=build\WayRemove\%ARCH%"
if not exist "%OUT%" mkdir "%OUT%"
call "%~dp0tools\release\build-identity.cmd" || exit /b 1
rc /nologo %WAYMARK_IDENTITY_RC% /I resources /D WAYMARK_APP_ICON=\"icons/shadow.ico\" /D "WAYMARK_APP_NAME=\"WayRemove\"" /fo "%OUT%\wayremove.res" resources\app-icons.rc
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /MT /W4 /WX /I"Apps\startup-process" /Fo"%OUT%\wayremove_core-tests.obj" /Fe"%OUT%\wayremove_core-tests.exe" tests\wayremove_core_tests.cpp /link advapi32.lib
if errorlevel 1 exit /b 1
"%OUT%\wayremove_core-tests.exe"
if not "%errorlevel%"=="0" exit /b 1
set "STARTUP=Apps\startup-process"
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /c /Fo"%OUT%\\" ^
 "%STARTUP%\registry\startup_registry.cpp" "%STARTUP%\folders\startup_folders.cpp" "%STARTUP%\services\startup_services.cpp"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /I"%STARTUP%" /Fo"%OUT%\wayremove.obj" src\wayremove.cpp "%OUT%\wayremove.res" "%OUT%\startup_registry.obj" "%OUT%\startup_folders.obj" "%OUT%\startup_services.obj" /link uuid.lib /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkWayRemove.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /DWAYREMOVE_PREVIEW /I"%STARTUP%" /Fo"%OUT%\wayremove-preview.obj" src\wayremove.cpp "%OUT%\wayremove.res" "%OUT%\startup_registry.obj" "%OUT%\startup_folders.obj" "%OUT%\startup_services.obj" /link uuid.lib /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkWayRemove-preview.exe"
exit /b %errorlevel%
