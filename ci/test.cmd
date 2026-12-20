@echo off
setlocal
set "PYTHONOPTIMIZE="
cd /d "%~dp0.." || exit /b 1
if /i "%~1"=="vc6" goto legacy
if not "%~1"=="" exit /b 1
call ci\vs2022.cmd || exit /b 1
python ci\test.py
exit /b %errorlevel%
:legacy
if not defined CIFVSDIR exit /b 1
call "%CIFVSDIR%\activate.cmd" || exit /b 1
python ci\test.py vc6
exit /b %errorlevel%
