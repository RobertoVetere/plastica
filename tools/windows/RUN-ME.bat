@echo off
rem Double-click: measures Plastica on QNX OS 8.0 with hardware virtualisation and saves plastica-results.zip
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0plastica-bench.ps1"
