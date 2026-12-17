@echo off
setlocal
cd /d "%~dp0"
set "ARCH=%~1"
set "REVIEWOUT=%~f2"
if not defined REVIEWOUT exit /b 2
if /i "%ARCH%"=="X64" (set "VCARCH=amd64") else if /i "%ARCH%"=="X86" (set "VCARCH=x86") else (exit /b 2)
call "%~dp0tools\vcvars.cmd" %VCARCH% >nul
if errorlevel 1 exit /b 1
call "%~dp0tools\release\build-identity.cmd" || exit /b 1
set "OUT=%REVIEWOUT%\Native\%ARCH%"
if not exist "%OUT%" mkdir "%OUT%"
rem Each program embeds its own icon plus only the gallery icons it draws; Home and the PE Hub carry the whole gallery.
call :res support "Waymark Support" "" || exit /b 1
call :res windows "Waymark Windows Recovery" "117 130" || exit /b 1
call :res fixes "Waymark WayFix" "" || exit /b 1
call :res image "WayDisk" "102 107 109 124 133 134" || exit /b 1
call :res network "Waymark WayNet" "" || exit /b 1
call :res hardware "Waymark Hardware Diagnostics" "" || exit /b 1
call :res waymark "Waymark" "GALLERY" || exit /b 1
call :res events "WayLog" "101 112 123" || exit /b 1
call :res cleaner "Waymark WayClean" "" || exit /b 1
call :res privacy "Waymark WayPrivacy" "" || exit /b 1
call :res latency "Waymark WayLate" "" || exit /b 1
call :res crash "Waymark WayBSOD" "" || exit /b 1
call :res sensors "Waymark WaySense" "" || exit /b 1
call :res shadow "Waymark WayRemove" "" || exit /b 1
call :res winpe "Waymark PE Hub" "GALLERY" || exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /c src\desktop_info_core.cpp /Fo"%OUT%\desktop-provider.obj"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /wd4191 /Fo"%OUT%\home.obj" src\waymark_home.cpp "%OUT%\desktop-provider.obj" "%OUT%\waymark.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkHome.exe"
if errorlevel 1 exit /b 1
link /nologo "%OUT%\home.obj" "%OUT%\desktop-provider.obj" "%OUT%\waymark.res" /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkHome-preview.exe"
if errorlevel 1 exit /b 1
rc /nologo %WAYMARK_IDENTITY_RC% /I resources /fo "%OUT%\home-root.res" resources\root.rc
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /O1 /Os /Oi- /GS- /GR- /Zl /W4 /wd4191 /DROOT_ENTRY /DHOME_ENTRY /DNATIVE_HOME_ENTRY /Fo"%OUT%\files-home.obj" src\launch_payload.cpp /link /nodefaultlib /entry:SuiteEntry /subsystem:windows /dynamicbase /nxcompat /manifest:no /out:"%OUT%\files-home.exe" "%OUT%\home-root.res" kernel32.lib
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /Fo"%OUT%\hub.obj" src\pe_hub.cpp "%OUT%\winpe.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkPEHub.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /wd4191 /Fo"%OUT%\support.obj" src\support_tools.cpp "%OUT%\support.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkSupport.exe"
if errorlevel 1 exit /b 1
link /nologo "%OUT%\support.obj" "%OUT%\support.res" /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\support-test.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /wd4191 /Fo"%OUT%\recovery.obj" src\windows_recovery.cpp "%OUT%\windows.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkWindowsRecovery.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /Fo"%OUT%\image.obj" src\disk_image_clone.cpp "%OUT%\image.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkDiskImageClone.exe"
if errorlevel 1 exit /b 1
link /nologo "%OUT%\image.obj" "%OUT%\image.res" /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkDiskImageClone-preview.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /Fo"%OUT%\network.obj" src\network_rescue.cpp "%OUT%\network.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkNetworkRescue.exe"
if errorlevel 1 exit /b 1
link /nologo "%OUT%\network.obj" "%OUT%\network.res" /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkNetworkCatalog.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /DNETWORK_RESCUE_PREVIEW /Fo"%OUT%\network-preview.obj" src\network_rescue.cpp "%OUT%\network.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkNetworkRescue-preview.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /Fo"%OUT%\fixes.obj" src\windows_fixes.cpp "%OUT%\fixes.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkWayFix.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /DWINDOWS_FIXES_FORCE_PREVIEW /Fo"%OUT%\fixes-preview.obj" src\windows_fixes.cpp "%OUT%\fixes.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkWayFix-preview.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /Fo"%OUT%\cleaner.obj" src\temp_cleaner.cpp "%OUT%\cleaner.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkWayClean.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /Fo"%OUT%\privacy.obj" src\wayprivacy.cpp "%OUT%\privacy.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkWayPrivacy.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\wayprivacy-tests.obj" tests\wayprivacy_tests.cpp /link /subsystem:console /out:"%OUT%\wayprivacy-tests.exe"
if errorlevel 1 exit /b 1
rem WaySense: drive health logs and PawnIO need administrator; the preview shows what this user can read (asInvoker).
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /Fo"%OUT%\waysense.obj" src\waysense.cpp "%OUT%\sensors.res" /link /delayload:pdh.dll /delayload:dxgi.dll delayimp.lib /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkWaySense.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /DWAYSENSE_PREVIEW /Fo"%OUT%\waysense-preview.obj" src\waysense.cpp "%OUT%\sensors.res" /link /delayload:pdh.dll /delayload:dxgi.dll delayimp.lib /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkWaySense-preview.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /Fo"%OUT%\waysense_core-tests.obj" tests\waysense_core_tests.cpp /link /subsystem:console /out:"%OUT%\waysense_core-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /Fo"%OUT%\job_findings-tests.obj" tests\job_findings_tests.cpp /link /subsystem:console /out:"%OUT%\job_findings-tests.exe"
if errorlevel 1 exit /b 1
rem WayRemove needs administrator access to remove system-wide programs. The preview is read-only (asInvoker).
set "STARTUP=Apps\startup-process"
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /c /Fo"%OUT%\\" ^
 "%STARTUP%\registry\startup_registry.cpp" "%STARTUP%\folders\startup_folders.cpp" "%STARTUP%\services\startup_services.cpp"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /I"%STARTUP%" /Fo"%OUT%\wayremove.obj" src\wayremove.cpp "%OUT%\shadow.res" "%OUT%\startup_registry.obj" "%OUT%\startup_folders.obj" "%OUT%\startup_services.obj" /link uuid.lib /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkWayRemove.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /DWAYREMOVE_PREVIEW /I"%STARTUP%" /Fo"%OUT%\wayremove-preview.obj" src\wayremove.cpp "%OUT%\shadow.res" "%OUT%\startup_registry.obj" "%OUT%\startup_folders.obj" "%OUT%\startup_services.obj" /link uuid.lib /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkWayRemove-preview.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /I"%STARTUP%" /Fo"%OUT%\wayremove_core-tests.obj" tests\wayremove_core_tests.cpp /link /subsystem:console /out:"%OUT%\wayremove_core-tests.exe" advapi32.lib
if errorlevel 1 exit /b 1
rem WayBSOD: reads crash dumps (administrator); the preview reads with the user's rights (asInvoker).
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /Fo"%OUT%\waybsod.obj" src\waybsod.cpp "%OUT%\crash.res" /link /DELAYLOAD:wevtapi.dll delayimp.lib /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkWayBSOD.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /DWAYBSOD_PREVIEW /Fo"%OUT%\waybsod-preview.obj" src\waybsod.cpp "%OUT%\crash.res" /link /DELAYLOAD:wevtapi.dll delayimp.lib /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkWayBSOD-preview.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /Fo"%OUT%\waybsod_core-tests.obj" tests\waybsod_core_tests.cpp /link /subsystem:console /out:"%OUT%\waybsod_core-tests.exe"
if errorlevel 1 exit /b 1
rem WayLate: the real tool measures this PC (administrator); the preview replays typical data (asInvoker).
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /Fo"%OUT%\waylate.obj" src\waylate.cpp "%OUT%\latency.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkWayLate.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /DWAYLATE_FORCE_PREVIEW /Fo"%OUT%\waylate-preview.obj" src\waylate.cpp "%OUT%\latency.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkWayLate-preview.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /Fo"%OUT%\waylate_core-tests.obj" tests\waylate_core_tests.cpp /link /subsystem:console /out:"%OUT%\waylate_core-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /Fo"%OUT%\waylate_analysis-tests.obj" tests\waylate_analysis_tests.cpp /link /subsystem:console /out:"%OUT%\waylate_analysis-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /Fo"%OUT%\knowledge_base-tests.obj" tests\knowledge_base_tests.cpp /link /subsystem:console /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\knowledge_base-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /Fo"%OUT%\windows_events-tests.obj" tests\windows_events_tests.cpp /link /subsystem:console /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\windows_events-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /Fo"%OUT%\drive_history-tests.obj" tests\drive_history_tests.cpp /link /subsystem:console /out:"%OUT%\drive_history-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /Fo"%OUT%\waylate_ui-tests.obj" tests\waylate_ui_tests.cpp /link /subsystem:console /out:"%OUT%\waylate_ui-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /DTEMP_CLEANER_FORCE_PREVIEW /Fo"%OUT%\cleaner-preview.obj" src\temp_cleaner.cpp "%OUT%\cleaner.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkWayClean-preview.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\wdiag.obj" src\face_capability_guard.cpp "%OUT%\hardware.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\wdiag.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\face-test.obj" src\face_capability_guard.cpp "%OUT%\hardware.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\face-guard-test.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /Fo"%OUT%\job.obj" src\waymark_job.cpp "%OUT%\events.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkJob.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /DCOMPACT_TEST /I tests\fixtures /Fo"%OUT%\compact-bootstrap-tests.obj" src\fast_bootstrap.cpp /link /subsystem:console /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\compact-bootstrap-tests.exe"
if errorlevel 1 exit /b 1
for %%N in (FAST_SETUP FAST_UNINSTALL) do (
 cl /nologo /c /std:c++17 /utf-8 /O1 /MT /EHsc /D%%N /I tests\fixtures /Fo"%OUT%\%%N.obj" src\fast_bootstrap.cpp
 if errorlevel 1 exit /b 1
)
rem The unit tests share one set of flags: one /MP compile uses every core, then each test links on its own.
set "TESTS=imaging_scroll_paint pe_builder pe_hub_dpi imaging_small_screen support_compact_layout recovery_async_ui network_import_ui home_theme shared_theme windows_recovery windows_fixes temp_cleaner disk_image_clone native_layout home_model home_updates home_entry workspace_model home_scroll home_launch report_io image_worker_startup recovery_dpi recovery_metadata native_diagnostics physical_clone physical_clone_ui image_naming progress_card bootstrap_ui distribution waymark_job network_filter atomic_bytes app_preferences app_preferences_provider workspace_routes home_preferences waymark_preferences waymark_session desktop_preferences_schema window_bounds clone_discovery_lock drive_health"
set "SOURCES="
for %%N in (%TESTS%) do call set "SOURCES=%%SOURCES%% tests\%%N_tests.cpp"
cl /nologo /MP /c /std:c++17 /utf-8 /O1 /MT /EHsc %WAYMARK_IDENTITY_CL% /I tests\fixtures /Fo"%OUT%\\" %SOURCES%
if errorlevel 1 exit /b 1
for %%N in (%TESTS%) do (
 link /nologo "%OUT%\%%N_tests.obj" "%OUT%\desktop-provider.obj" /subsystem:console /dynamicbase /nxcompat /manifest:embed /out:"%OUT%\%%N-tests.exe" advapi32.lib
 if errorlevel 1 exit /b 1
)
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /DWAYMARK_FORCE_HC /Fo"%OUT%\drive_health-hc-tests.obj" tests\drive_health_tests.cpp /link /subsystem:console /dynamicbase /nxcompat /manifest:embed /out:"%OUT%\drive_health-hc-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /I src /Fo"%OUT%\waymon-window-tests.obj" Apps\startup-process\process-ui\window_tests.cpp /link /subsystem:console /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\waymon-window-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /Fo"%OUT%\desktop_info-tests.obj" tests\desktop_info_tests.cpp /link /subsystem:console /dynamicbase /nxcompat /manifest:embed /out:"%OUT%\desktop_info-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\progress-card-preview.obj" tests\progress_card_preview.cpp /link /subsystem:console /out:"%OUT%\progress-card-preview.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\home-launch-fixture.obj" /Fe"%OUT%\home-launch-fixture.exe" tests\home_launch_fixture.cpp /link /subsystem:windows user32.lib /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\face_status_route-tests.obj" tests\face_status_route_test.cpp /link /subsystem:console /dynamicbase /nxcompat /out:"%OUT%\face_status_route-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /Fo"%OUT%\\" src\face_original_diagnostics_ui.cpp src\face_original_diagnostics_xml.cpp src\face_original_diagnostics_runtime.cpp "%OUT%\hardware.res" /link /subsystem:windows /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkWdiag.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\\" tests\face_diagnostics_engine_tests.cpp src\face_original_diagnostics_xml.cpp /link /subsystem:console /out:"%OUT%\face-engine-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\\" tests\face_storage_tests.cpp src\face_original_diagnostics_xml.cpp /link /subsystem:console /out:"%OUT%\face-storage-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\\" tests\face_original_diagnostics_xml_test.cpp src\face_original_diagnostics_xml.cpp /link /subsystem:console /out:"%OUT%\face-xml-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /DFACE_DIAGNOSTICS_UI_TEST /Fo"%OUT%\\" src\face_original_diagnostics_ui.cpp src\face_original_diagnostics_xml.cpp tests\face_original_diagnostics_ui_fixture.cpp /link /subsystem:console /out:"%OUT%\face-ui-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\face-launch-tests.obj" tests\face_launch_payload_tests.cpp /link /subsystem:console /out:"%OUT%\face-launch-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /c /std:c++17 /O1 /Os /Oi- /GS- /GR- /Zl /W4 /wd4191 /Fo"%OUT%\wdiag-launch.obj" src\face_launch_payload.cpp
if errorlevel 1 exit /b 1
link /nologo /nodefaultlib /entry:FaceOpen /base:0 /fixed:no /dynamicbase:no /nxcompat /subsystem:windows /merge:.rdata=.text /out:"%OUT%\wdiag-launch.exe" "%OUT%\wdiag-launch.obj"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\face-restore-status.obj" tests\face_restore_status_test.cpp /link /subsystem:console /out:"%OUT%\face-restore-status.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /DNETWORK_RESCUE_TEST /Fo"%OUT%\network-tests.obj" src\network_rescue.cpp /link /subsystem:console /out:"%OUT%\network-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /DWINDOWS_FIXES_TEST /DWINDOWS_FIXES_INERT /Fo"%OUT%\windows_fixes_ui-tests.obj" src\windows_fixes.cpp /link /subsystem:console /dynamicbase /nxcompat /manifest:embed /out:"%OUT%\windows_fixes_ui-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /DTEMP_CLEANER_TEST /DTEMP_CLEANER_INERT /Fo"%OUT%\temp_cleaner_ui-tests.obj" src\temp_cleaner.cpp /link /subsystem:console /dynamicbase /nxcompat /manifest:embed /out:"%OUT%\temp_cleaner_ui-tests.exe"
if errorlevel 1 exit /b 1
set "TESTS=view_layout ui_layout suite_model storage_model session_codec progress_math navigation_model name_patterns inspection_filter computer_location folder_compare checksum_list rename_pattern production_report"
set "SOURCES="
for %%N in (%TESTS%) do call set "SOURCES=%%SOURCES%% WaymarkFiles\tests\%%N_test.cpp"
cl /nologo /MP /c /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\\" %SOURCES%
if errorlevel 1 exit /b 1
for %%N in (%TESTS%) do (
 link /nologo "%OUT%\%%N_test.obj" /subsystem:console /out:"%OUT%\%%N-test.exe"
 if errorlevel 1 exit /b 1
)
cl /nologo /c /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\guide-test-payload.obj" src\guide_payload.cpp
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\guide-tests.obj" tests\guide_payload_tests.cpp "%OUT%\guide-test-payload.obj" /link /subsystem:console /out:"%OUT%\guide-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /c /std:c++17 /O1 /Os /Oi- /GS- /GR- /Zl /W4 /wd4191 /Fo"%OUT%\guide.obj" src\guide_payload.cpp
if errorlevel 1 exit /b 1
link /nologo /nodefaultlib /entry:GuideOpen /base:0 /fixed:no /dynamicbase:no /nxcompat /subsystem:windows /merge:.rdata=.text /out:"%OUT%\guide.exe" "%OUT%\guide.obj"
exit /b %errorlevel%
:res
setlocal EnableDelayedExpansion
set "ICONS="
for %%I in (%~3) do set "ICONS=!ICONS! /D WAYMARK_ICON_%%I"
rc /nologo %WAYMARK_IDENTITY_RC% /I resources /D WAYMARK_APP_ICON=\"icons/%~1.ico\" !ICONS! /D "WAYMARK_APP_NAME=\"%~2\"" /fo "%OUT%\%~1.res" resources\app-icons.rc
exit /b !errorlevel!
