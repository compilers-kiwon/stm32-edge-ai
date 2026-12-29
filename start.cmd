@echo off
chcp 65001 >nul
cd /d "%~dp0"
.venv\Scripts\python -X utf8 ui\ui.py %*
if errorlevel 1 pause
