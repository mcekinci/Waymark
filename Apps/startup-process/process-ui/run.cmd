@echo off
setlocal EnableDelayedExpansion
if /I "%~1"=="arm64" goto arm64
if /I not "%~1"=="amd64" if /I not "%~1"=="x86" exit /b 2
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" %1 >nul
if not "%errorlevel%"=="0" exit /b 1
cd /d "%~dp0"
if not exist "build-%1" mkdir "build-%1"
if /I "%~2"=="worker" goto worker
if /I "%~2"=="action" goto action
rem The integrity test opens the worker beside it and checks it against the generated hash, so it needs the same generate and staging check as a full run.
set "generate="
if "%~2"=="" set "generate=1"
if /I "%~2"=="environment_integrity" set "generate=1"
if defined generate (
 python environment_build.py generate
 if errorlevel 1 goto failed
)
set "matched="
for %%T in (controller layout window sample service_rows connections details clipboard snapshot environment environment_wire environment_integrity environment_profile search verdicts groups) do (
 set "selected="
 if "%~2"=="" set "selected=1"
 if /I "%~2"=="%%T" set "selected=1"
 if defined selected (
  set "matched=1"
  cl /nologo /std:c++17 /EHsc /MT /W4 /WX /utf-8 /I"..\..\..\src" %%T_tests.cpp /Fo"build-%1\%%T-test.obj" /Fe"build-%1\%%T-tests.exe" /link /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'"
  if errorlevel 1 goto failed
  if not errorlevel 0 goto failed
  "build-%1\%%T-tests.exe"
  if errorlevel 1 goto failed
  if not errorlevel 0 goto failed
 )
)
if not defined matched exit /b 2
if not "%~2"=="" exit /b 0
call :action %1
if not "%errorlevel%"=="0" exit /b 1
:app
call "%~dp0..\..\..\tools\release\build-identity.cmd" || exit /b 1
rc /nologo %WAYMARK_IDENTITY_RC% /I "..\..\..\resources" /D WAYMARK_APP_ICON=\"icons/analyzer.ico\" /fo "build-%1\app.res" "..\..\..\resources\app-icons.rc"
if not "%errorlevel%"=="0" exit /b 1
rem Compile actual sampler UI; execute only the forced synthetic preview in development.
cl /nologo /std:c++17 /EHsc /MT /W4 /WX /utf-8 /I"..\..\..\src" process_main.cpp process_details.cpp process_connections.cpp process_snapshot.cpp process_environment.cpp process_extras.cpp environment_route.cpp ..\process-provider\process_provider.cpp ..\services\startup_services.cpp "build-%1\app.res" /Fo"build-%1\\" /Fe"build-%1\WaymarkProcesses.exe" /link /subsystem:windows /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'"
if not "%errorlevel%"=="0" exit /b 1
cl /nologo /std:c++17 /EHsc /MT /W4 /WX /utf-8 /I"..\..\..\src" /DPROCESSES_FORCE_PREVIEW /c process_main.cpp /Fo"build-%1\preview.obj"
if not "%errorlevel%"=="0" exit /b 1
link /nologo "build-%1\preview.obj" "build-%1\process_provider.obj" "build-%1\process_details.obj" "build-%1\process_connections.obj" "build-%1\process_snapshot.obj" "build-%1\process_environment.obj" "build-%1\environment_route.obj" "build-%1\process_extras.obj" "build-%1\startup_services.obj" "build-%1\app.res" /out:"build-%1\WaymarkProcesses-preview.exe" /subsystem:windows /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'"
exit /b %errorlevel%

:failed
exit /b 1

:action
cl /nologo /std:c++17 /EHsc /MT /W4 /WX /utf-8 extras_tests.cpp process_extras.cpp /Fo"build-%1\\" /Fe"build-%1\extras-tests.exe"
if not "%errorlevel%"=="0" exit /b 1
"build-%1\extras-tests.exe"
if not "%errorlevel%"=="0" exit /b 1
cl /nologo /std:c++17 /EHsc /MT /W4 /WX /utf-8 action_tests.cpp ..\process-provider\process_provider.cpp /Fo"build-%1\\" /Fe"build-%1\action-tests.exe" /link /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'"
if errorlevel 1 exit /b 1
"build-%1\action-tests.exe"
exit /b %errorlevel%

:worker
set "workerarch=x86"
if /I "%~1"=="amd64" set "workerarch=x64"
python environment_build.py prepare %1
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /EHsc /MT /W4 /WX /utf-8 environment_worker_main.cpp process_environment.cpp process_snapshot.cpp ..\integration\profile_expansion.cpp /Fo"build-%1\\" /Fe"build-%1\WaymarkProcessEnv-%workerarch%.exe" /link /largeaddressaware /manifest:embed /manifestuac:"level='asInvoker' uiAccess='false'"
if errorlevel 1 exit /b 1
python environment_build.py finish %1
exit /b %errorlevel%

:arm64
if not "%~2"=="" exit /b 2
cd /d "%~dp0"
call "..\..\..\tools\init-arm64-build.cmd"
if errorlevel 1 goto failed
if not exist "build-%1" mkdir "build-%1"
python environment_build.py generate
if errorlevel 1 goto failed
goto app
