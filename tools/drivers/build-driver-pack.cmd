@echo off
setlocal
py -3 -B -I "%~dp0..\prepare_network_driver_catalog.py" %*
exit /b %errorlevel%
