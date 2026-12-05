@echo off
rem Builds WayStart (WaymarkWayStart.exe) from the prototype sources for one architecture.
rem Usage (release.ps1): build-startup.cmd X64|X86 <output folder>
setlocal
set "SUITE=%~dp0..\.."
set "OUT=%~f2"
if "%~2"=="" exit /b 2
if /i "%~1"=="X64" (set "VCARCH=amd64") else if /i "%~1"=="X86" (set "VCARCH=x86") else (exit /b 2)
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" %VCARCH% >nul
if errorlevel 1 exit /b 1
if not exist "%OUT%" mkdir "%OUT%"
cd /d "%SUITE%\Apps\startup-process\integration"
if errorlevel 1 exit /b 1
call "%~dp0build-identity.cmd" || exit /b 1
rc /nologo %WAYMARK_IDENTITY_RC% /I "%SUITE%\resources" /D WAYMARK_APP_ICON=\"icons/startup.ico\" /fo "%OUT%\startup.res" "%SUITE%\resources\app-icons.rc"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /MT /W4 /WX /MP /utf-8 /I"%SUITE%\src" startup_main.cpp startup_sources.cpp startup_store_owner.cpp startup_action_owner.cpp startup_image_view.cpp startup_native_inspection.cpp service_eligibility.cpp profile_expansion.cpp profile_expansion_route.cpp ..\process-ui\environment_route.cpp ..\process-ui\process_environment.cpp ..\process-ui\process_snapshot.cpp ..\image-metadata\image_metadata.cpp ..\image-metadata\pe_version.cpp ..\registry-actions\startup_registry_actions.cpp ..\registry\startup_registry.cpp ..\folders\startup_folders.cpp ..\folders\startup_folder_actions.cpp ..\tasks\startup_tasks.cpp ..\tasks\startup_task_actions.cpp ..\services\startup_services.cpp ..\services\startup_service_actions.cpp "%OUT%\startup.res" /Fo"%OUT%\\" /Fe"%OUT%\WaymarkWayStart.exe" /link /subsystem:windows /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" uuid.lib
exit /b %errorlevel%
