@echo off
rem Removes the PhoneCam virtual camera and its copies in Program Files (needs administrator rights).
setlocal EnableExtensions DisableDelayedExpansion
set "PHONECAM_SELF=%~f0"

fltmc >nul 2>&1
if errorlevel 1 goto :elevate

set "LEFT="
call :remove "%ProgramFiles%\PhoneCam\filter\x64" "%SystemRoot%\System32\regsvr32.exe"
call :remove "%ProgramFiles(x86)%\PhoneCam\filter\x86" "%SystemRoot%\SysWOW64\regsvr32.exe"
if defined LEFT goto :in_use
echo PhoneCam camera removed.
pause
exit /b 0

:remove
if not exist "%~1\PhoneCamFilter.dll" goto :eof
"%~2" /u /s "%~1\PhoneCamFilter.dll"
del /f /q "%~1\PhoneCamFilter.dll" >nul 2>&1
if exist "%~1\PhoneCamFilter.dll" set "LEFT=1"
rem Remove the folders that are now empty.
rmdir "%~1" >nul 2>&1
rmdir "%~1\.." >nul 2>&1
rmdir "%~1\..\.." >nul 2>&1
goto :eof

:in_use
echo The camera is unregistered, but a filter file is still in use.
echo Close all video apps and browsers, then run unregister.cmd again.
pause
exit /b 1

:elevate
if /i "%~1"=="elevated" goto :not_admin
powershell -NoProfile -Command "Start-Process -FilePath $env:PHONECAM_SELF -ArgumentList 'elevated' -Verb RunAs"
exit /b

:not_admin
echo FAILED: administrator rights are needed. Right-click unregister.cmd and choose "Run as administrator".
pause
exit /b 1
