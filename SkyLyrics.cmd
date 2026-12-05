@echo off
rem Double click: opens the SkyLyrics setup menu (install, update, remove).
title SkyLyrics
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0setup.ps1"
if errorlevel 1 pause
