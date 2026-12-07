@echo off
setlocal
call "%~dp0..\vcvars.cmd" amd64 >nul
if errorlevel 1 exit /b 1
mt.exe -nologo -manifest "%~1" -outputresource:"%~2";1
exit /b %errorlevel%
