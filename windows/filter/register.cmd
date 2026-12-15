@echo off
rem Registers the PhoneCam virtual camera for 64-bit and 32-bit programs.
rem Needs administrator rights; asks for them if missing. The DLLs are NOT copied anywhere:
rem keep this folder where it is, or run unregister.cmd first and register again after moving it.
setlocal
net session >nul 2>&1
if errorlevel 1 (
  powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
  exit /b
)
set "HERE=%~dp0"
set FAILED=0
if exist "%HERE%filter\x64\PhoneCamFilter.dll" (
  "%SystemRoot%\System32\regsvr32.exe" /s "%HERE%filter\x64\PhoneCamFilter.dll"
  if errorlevel 1 (echo FAILED: 64-bit filter & set FAILED=1) else echo Registered 64-bit filter
) else (echo Missing filter\x64\PhoneCamFilter.dll & set FAILED=1)
if exist "%HERE%filter\x86\PhoneCamFilter.dll" (
  if exist "%SystemRoot%\SysWOW64\regsvr32.exe" (
    "%SystemRoot%\SysWOW64\regsvr32.exe" /s "%HERE%filter\x86\PhoneCamFilter.dll"
    if errorlevel 1 (echo FAILED: 32-bit filter & set FAILED=1) else echo Registered 32-bit filter
  )
)
if "%FAILED%"=="0" (echo Done. Restart your video app, then pick "PhoneCam" as the camera.) else (echo Something failed.)
pause
