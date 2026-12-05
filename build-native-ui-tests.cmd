@echo off
setlocal
cd /d "%~dp0"
set "UIARCH=%~1"
if /i "%UIARCH%"=="X64" (set "VCARCH=amd64") else if /i "%UIARCH%"=="X86" (set "VCARCH=x86") else (exit /b 2)
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" %VCARCH% >nul
if errorlevel 1 exit /b 1
if not exist "build\Support\%UIARCH%" mkdir "build\Support\%UIARCH%"
cl /nologo /std:c++17 /EHsc /MT /W4 /Fo"build\Support\%UIARCH%\native-layout-tests.obj" tests\native_layout_tests.cpp /link /out:"build\Support\%UIARCH%\native-layout-tests.exe"
if errorlevel 1 exit /b 1
"build\Support\%UIARCH%\native-layout-tests.exe"
exit /b %errorlevel%
