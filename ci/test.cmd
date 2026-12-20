@echo off
setlocal
cd /d "%~dp0.." || exit /b 1
if /i "%~1"=="vc6" goto legacy
call ci\vs2022.cmd || exit /b 1
goto test
:legacy
if not defined CIFVSDIR exit /b 1
call "%CIFVSDIR%\activate.cmd" || exit /b 1
:test
python ci\test.py
exit /b %errorlevel%
