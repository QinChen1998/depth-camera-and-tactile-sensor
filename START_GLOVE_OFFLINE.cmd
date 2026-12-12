@echo off
if "%~1"=="" (
    "%~dp0START_RELEASE.cmd" --glove-offline
) else (
    "%~dp0START_RELEASE.cmd" --glove-offline "%~f1"
)
