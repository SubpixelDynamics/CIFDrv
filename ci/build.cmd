@echo off
setlocal
cd /d "%~dp0.." || exit /b 1
if not defined CIFVSDIR (
    echo Set CIFVSDIR to the root of the VC6-SP6 checkout.
    exit /b 1
)
for %%I in ("%CIFVSDIR%") do set "CIFVSDIR=%%~fI"
python "%CIFVSDIR%\ci\verify.py" || exit /b 1
python SDK\ci\verify.py || exit /b 1
cmd /d /c BUILD.BAT || exit /b 1
call ci\test.cmd vc6 || exit /b 1
for %%D in (Release225 Release226 ReleaseUT) do (
    if not exist "%%D\CIFDrv.dll" exit /b 1
    if not exist "%%D\CIFDrv.int" exit /b 1
)
exit /b 0
