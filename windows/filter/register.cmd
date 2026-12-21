@echo off
rem Installs the PhoneCam virtual camera for 64-bit and 32-bit programs: copies the two filter DLLs
rem to Program Files and registers them there, so this folder may be moved or deleted afterwards.
rem Needs administrator rights and asks for them.
setlocal EnableExtensions DisableDelayedExpansion
set "PHONECAM_SELF=%~f0"
set "HERE=%~dp0"
set "CLSID={D9CE2A4D-D6D3-4F7C-9B73-5E262521EF68}"
set "CATEGORY={860BB310-5D01-11d0-BD3B-00A0C911CE86}"

powershell -NoProfile -Command "$s=[IO.Path]::GetFullPath($env:PHONECAM_SELF); $t=[IO.Path]::GetFullPath($env:TEMP).TrimEnd('\')+'\'; if ($s.StartsWith($t,[StringComparison]::OrdinalIgnoreCase)) { exit 1 }"
if errorlevel 1 goto :in_temp

rem fltmc works without the Server service, unlike "net session".
fltmc >nul 2>&1
if errorlevel 1 goto :elevate

call :install "%HERE%filter\x64\PhoneCamFilter.dll" "%ProgramFiles%\PhoneCam\filter\x64" "%SystemRoot%\System32\regsvr32.exe" 64
if errorlevel 1 goto :failed
call :install "%HERE%filter\x86\PhoneCamFilter.dll" "%ProgramFiles(x86)%\PhoneCam\filter\x86" "%SystemRoot%\SysWOW64\regsvr32.exe" 32
if errorlevel 1 goto :failed

echo.
echo Done. PhoneCam is installed; pick "PhoneCam" as the camera.
echo Fully close and reopen browsers and video apps (Chrome and Edge keep their camera list until restarted).
pause
exit /b 0

:install
if not exist "%~1" goto :missing
if not exist "%~2\" mkdir "%~2"
copy /y "%~1" "%~2\PhoneCamFilter.dll" >nul 2>&1
if errorlevel 1 goto :copy_failed
"%~3" /s "%~2\PhoneCamFilter.dll"
if errorlevel 1 goto :register_failed
reg query "HKCR\CLSID\%CLSID%\InprocServer32" /ve /reg:%4 >nul 2>&1
if errorlevel 1 goto :register_failed
reg query "HKCR\CLSID\%CATEGORY%\Instance\PhoneCam" /v CLSID /reg:%4 >nul 2>&1
if errorlevel 1 goto :register_failed
echo Installed the %4-bit camera filter
exit /b 0

:missing
echo FAILED: missing "%~1". Unzip the whole folder first.
exit /b 1
:copy_failed
echo FAILED: could not copy the %4-bit filter. Close all video apps and browsers, then run register.cmd again.
exit /b 1
:register_failed
echo FAILED: Windows did not register the %4-bit filter.
exit /b 1

:in_temp
echo Unzip the whole folder first, then run register.cmd from there.
pause
exit /b 1

:elevate
if /i "%~1"=="elevated" goto :not_admin
powershell -NoProfile -Command "Start-Process -FilePath $env:PHONECAM_SELF -ArgumentList 'elevated' -Verb RunAs"
exit /b

:not_admin
echo FAILED: administrator rights are needed. Right-click register.cmd and choose "Run as administrator".
pause
exit /b 1

:failed
echo.
echo Something failed; see the message above.
pause
exit /b 1
