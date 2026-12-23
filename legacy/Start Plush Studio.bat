@echo off
cd /d "%~dp0"
set PYTHONUTF8=1
set PY=runtime\python.exe
if not exist "%PY%" set PY=python
"%PY%" plush.py studio
if errorlevel 1 (
  echo.
  echo The studio could not start. See "If something goes wrong" in README.md
  pause
)
