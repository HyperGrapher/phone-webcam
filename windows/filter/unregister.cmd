@echo off
rem Removes the PhoneCam virtual camera registration (needs administrator rights).
setlocal
net session >nul 2>&1
if errorlevel 1 (
  powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
  exit /b
)
set "HERE=%~dp0"
if exist "%HERE%filter\x64\PhoneCamFilter.dll" "%SystemRoot%\System32\regsvr32.exe" /u /s "%HERE%filter\x64\PhoneCamFilter.dll"
if exist "%HERE%filter\x86\PhoneCamFilter.dll" if exist "%SystemRoot%\SysWOW64\regsvr32.exe" "%SystemRoot%\SysWOW64\regsvr32.exe" /u /s "%HERE%filter\x86\PhoneCamFilter.dll"
echo PhoneCam camera unregistered. Close video apps that were using it.
pause
