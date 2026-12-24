@echo off
rem Double click: opens the SkyLyrics setup menu (install, update, remove).
title SkyLyrics
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0setup.ps1"
if not exist "%~dp0setup.ps1" echo Extract the whole zip first, then start SkyLyrics.cmd from the extracted folder.
if not "%errorlevel%"=="0" pause
