@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" amd64 >nul
if errorlevel 1 exit /b 1
mt.exe -nologo -manifest "%~1" -outputresource:"%~2";1
exit /b %errorlevel%
