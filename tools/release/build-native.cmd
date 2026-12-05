@echo off
rem Builds every native program and test for one architecture. Usage: build-native.cmd X64^|X86 work-folder
call "%~dp0..\..\build-review-native.cmd" %1 "%~2\Review"
echo exit=%errorlevel%