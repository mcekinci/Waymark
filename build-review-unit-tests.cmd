@echo off
setlocal
cd /d "%~dp0"
set "ARCH=%~1"
if /i "%ARCH%"=="X64" (set "VCARCH=amd64") else if /i "%ARCH%"=="X86" (set "VCARCH=x86") else (exit /b 2)
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" %VCARCH% >nul
if errorlevel 1 exit /b 1
set "OUT=build\ReviewFixes\Tests\%ARCH%"
if not exist "%OUT%" mkdir "%OUT%"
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
exit /b %errorlevel%
