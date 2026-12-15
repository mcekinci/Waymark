@echo off
setlocal
cd /d "%~dp0"
set "ARCH=%~1"
if /i "%ARCH%"=="X64" (set "VCARCH=amd64") else if /i "%ARCH%"=="X86" (set "VCARCH=x86") else (exit /b 2)
call "%~dp0tools\vcvars.cmd" %VCARCH% >nul
if errorlevel 1 exit /b 1
set "OUT=build\ReviewFixes\Tests\%ARCH%"
if not "%~2"=="" set "OUT=%~2"
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /std:c++17 /utf-8 /EHsc /MT /O1 /Fo"%OUT%\astra-wayfix.obj" tests\astra_wayfix_tests.cpp /link /out:"%OUT%\astra-wayfix-tests.exe"
if errorlevel 1 exit /b 1
"%OUT%\astra-wayfix-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /MT /O1 /DWINDOWS_FIXES_TEST /DWINDOWS_FIXES_INERT /Fo"%OUT%\astra-wayfix-ui.obj" src\windows_fixes.cpp /link /out:"%OUT%\astra-wayfix-ui-tests.exe"
if errorlevel 1 exit /b 1
"%OUT%\astra-wayfix-ui-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /MT /O1 /Fo"%OUT%\image-startup.obj" tests\image_worker_startup_tests.cpp /link /out:"%OUT%\image-startup-tests.exe"
if errorlevel 1 exit /b 1
"%OUT%\image-startup-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /MT /O1 /Fo"%OUT%\report-io.obj" tests\report_io_tests.cpp /link /out:"%OUT%\report-io-tests.exe"
if errorlevel 1 exit /b 1
"%OUT%\report-io-tests.exe"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /MT /O1 /Fo"%OUT%\recovery-dpi.obj" tests\recovery_dpi_tests.cpp /link /out:"%OUT%\recovery-dpi-tests.exe"
if errorlevel 1 exit /b 1
"%OUT%\recovery-dpi-tests.exe"
if errorlevel 1 exit /b 1
for %%T in (feedback_waynet feedback_sense) do (
 cl /nologo /std:c++17 /utf-8 /EHsc /MT /O1 /Fo"%OUT%\%%T.obj" tests\%%T_tests.cpp /link /subsystem:console /out:"%OUT%\%%T-tests.exe"
 if errorlevel 1 exit /b 1
 "%OUT%\%%T-tests.exe"
 if errorlevel 1 exit /b 1
)
for %%T in (pe_builder_reconnect windows_fixes_control_set network_catalog_destination network_catalog_space) do (
 cl /nologo /std:c++17 /utf-8 /EHsc /MT /O1 /Fo"%OUT%\%%T.obj" tests\%%T_tests.cpp /link /out:"%OUT%\%%T-tests.exe"
 if errorlevel 1 exit /b 1
 "%OUT%\%%T-tests.exe"
 if errorlevel 1 exit /b 1
)
for %%T in (home memory waynet pe_builder waylate) do (
 cl /nologo /std:c++17 /utf-8 /EHsc /MT /O1 /Fo"%OUT%\astra-other-%%T.obj" tests\astra_other_%%T_tests.cpp /link /subsystem:console /out:"%OUT%\astra-other-%%T-tests.exe"
 if errorlevel 1 exit /b 1
 "%OUT%\astra-other-%%T-tests.exe"
 if errorlevel 1 exit /b 1
)
for %%T in (waynet home setup) do (
 cl /nologo /std:c++17 /utf-8 /EHsc /MT /O1 /I tests\fixtures /Fo"%OUT%\astra-nice-%%T.obj" tests\astra_nice_%%T_tests.cpp /link /subsystem:console /out:"%OUT%\astra-nice-%%T-tests.exe"
 if errorlevel 1 exit /b 1
 "%OUT%\astra-nice-%%T-tests.exe"
 if errorlevel 1 exit /b 1
)
cl /nologo /std:c++17 /utf-8 /EHsc /MT /O1 /DFACE_DIAGNOSTICS_UI_TEST /Fo"%OUT%\\" src\face_original_diagnostics_ui.cpp src\face_original_diagnostics_xml.cpp tests\face_original_diagnostics_ui_fixture.cpp /link /subsystem:console /out:"%OUT%\face-ui-tests.exe"
if errorlevel 1 exit /b 1
"%OUT%\face-ui-tests.exe"
if errorlevel 1 exit /b 1
exit /b 0
