@echo off
cd /d "%~dp0"
set PYTHONUTF8=1
set PY=runtime\python.exe
if not exist "%PY%" set PY=python
"%PY%" plush.py doctor
echo.
echo Running the self-test, about one minute ...
"%PY%" -W ignore tests\test_kit.py
pause
