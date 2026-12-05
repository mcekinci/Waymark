@echo off
setlocal
cd /d "%~dp0"
set "ARCH=%~1"
set "OUT=%~f2"
set "HOME_FEATURES="
if /i "%~3"=="--native-processes" set "HOME_FEATURES=/DWAYMARK_NATIVE_PROCESSES"
if not defined OUT exit /b 2
if /i "%ARCH%"=="X64" (set "VCARCH=amd64") else if /i "%ARCH%"=="X86" (set "VCARCH=x86") else (exit /b 2)
if exist "%OUT%" exit /b 2
mkdir "%OUT%"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" %VCARCH% >nul
if errorlevel 1 exit /b 1
cl /nologo %HOME_FEATURES% /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /WX /c src\desktop_info_core.cpp /Fo"%OUT%\desktop-provider.obj"
if errorlevel 1 exit /b 1
for %%N in (home_scroll home_launch home_theme pixel_test native_diagnostics) do (
 cl /nologo %HOME_FEATURES% /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\%%N-tests.obj" /Fe"%OUT%\%%N-tests.exe" tests\%%N_tests.cpp "%OUT%\desktop-provider.obj" /link /subsystem:console /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'"
 if errorlevel 1 exit /b 1
)
cl /nologo %HOME_FEATURES% /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\home-launch-fixture.obj" /Fe"%OUT%\home-launch-fixture.exe" tests\home_launch_fixture.cpp /link /subsystem:windows user32.lib /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'"
if errorlevel 1 exit /b 1
"%OUT%\home_theme-tests.exe" > "%OUT%\theme-tests.log"
if not "%errorlevel%"=="0" exit /b 1
"%OUT%\home_scroll-tests.exe" > "%OUT%\scroll-tests.log"
if not "%errorlevel%"=="0" exit /b 1
"%OUT%\pixel_test-tests.exe" > "%OUT%\pixel-tests.log"
if not "%errorlevel%"=="0" exit /b 1
"%OUT%\native_diagnostics-tests.exe" > "%OUT%\native-diagnostics-tests.log"
if not "%errorlevel%"=="0" exit /b 1
python tools\check_home_launches.py --bin "%OUT%" --arch %ARCH% > "%OUT%\launch-tests.log"
if not "%errorlevel%"=="0" exit /b 1
cl /nologo %HOME_FEATURES% /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\workspace-model-tests.obj" /Fe"%OUT%\workspace-model-tests.exe" tests\workspace_model_tests.cpp /link /subsystem:console
if errorlevel 1 exit /b 1
"%OUT%\workspace-model-tests.exe" > "%OUT%\tests.log"
if not "%errorlevel%"=="0" exit /b 1
cl /nologo %HOME_FEATURES% /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\home-model-tests.obj" /Fe"%OUT%\home-model-tests.exe" tests\home_model_tests.cpp /link /subsystem:console
if errorlevel 1 exit /b 1
"%OUT%\home-model-tests.exe" >> "%OUT%\tests.log"
if not "%errorlevel%"=="0" exit /b 1
cl /nologo %HOME_FEATURES% /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\home-entry-tests.obj" /Fe"%OUT%\home-entry-tests.exe" tests\home_entry_tests.cpp /link /subsystem:console
if errorlevel 1 exit /b 1
"%OUT%\home-entry-tests.exe" >> "%OUT%\tests.log"
if not "%errorlevel%"=="0" exit /b 1
cl /nologo %HOME_FEATURES% /std:c++17 /utf-8 /O1 /MT /EHsc /Fo"%OUT%\auto-launcher-tests.obj" /Fe"%OUT%\auto-launcher-tests.exe" tests\auto_launcher_test.cpp /link /subsystem:console
if errorlevel 1 exit /b 1
"%OUT%\auto-launcher-tests.exe" >> "%OUT%\tests.log"
if not "%errorlevel%"=="0" exit /b 1
call "%~dp0tools\release\build-identity.cmd" || exit /b 1
rc /nologo %WAYMARK_IDENTITY_RC% /I resources /D WAYMARK_ICON_GALLERY /fo "%OUT%\home.res" resources\app-icons.rc
if errorlevel 1 exit /b 1
cl /nologo %HOME_FEATURES% /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /wd4191 /Fo"%OUT%\home.obj" src\waymark_home.cpp "%OUT%\desktop-provider.obj" "%OUT%\home.res" /link /subsystem:windows /delayload:winhttp.dll /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='requireAdministrator' uiAccess='false'" /out:"%OUT%\WaymarkHome.exe"
if errorlevel 1 exit /b 1
link /nologo "%OUT%\home.obj" "%OUT%\desktop-provider.obj" "%OUT%\home.res" /subsystem:windows /delayload:winhttp.dll /dynamicbase /nxcompat /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'" /out:"%OUT%\WaymarkHome-preview.exe"
if errorlevel 1 exit /b 1
rc /nologo %WAYMARK_IDENTITY_RC% /I resources /fo "%OUT%\home-root.res" resources\root.rc
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /O1 /Os /Oi- /GS- /GR- /Zl /DROOT_ENTRY /DHOME_ENTRY /DNATIVE_HOME_ENTRY /Fo"%OUT%\files-home.obj" src\launch_payload.cpp /link /nodefaultlib /entry:SuiteEntry /subsystem:windows /dynamicbase /nxcompat /manifest:no /out:"%OUT%\files-home.exe" "%OUT%\home-root.res" kernel32.lib
if errorlevel 1 exit /b 1
rem The bootstrap self-test needs the headers of an old packed build; the release checks packing through verify-packed.py instead.
if not exist build\ReviewRelease19Packed\ (
 echo SKIP bootstrap self-test: build\ReviewRelease19Packed is missing; the release verifies packing with verify-packed.py
 exit /b 0
)
cl /nologo %HOME_FEATURES% /std:c++17 /utf-8 /O1 /MT /EHsc /W4 /wd4191 /DCOMPACT_TEST /I build\ReviewRelease19Packed /Fo"%OUT%\bootstrap-tests.obj" /Fe"%OUT%\bootstrap-tests.exe" src\fast_bootstrap.cpp /link /subsystem:console /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'"
if errorlevel 1 exit /b 1
"%OUT%\bootstrap-tests.exe" --self-test >> "%OUT%\tests.log"
exit /b %errorlevel%
