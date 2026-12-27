@echo off
setlocal
if not defined DCTS_MOTION_PYTHON for %%I in (python.exe) do set "DCTS_MOTION_PYTHON=%%~$PATH:I"
set "RV_TEST_OFFLINE_ONLY=1"
if "%~1"=="" (
    call "%~dp0START_RELEASE.cmd" --motion-offline
) else if "%~2"=="" (
    call "%~dp0START_RELEASE.cmd" --motion-offline "%~f1"
) else (
    call "%~dp0START_RELEASE.cmd" --motion-offline "%~f1" "%~f2"
)
endlocal
