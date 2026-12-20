@echo off
rem Build from the CIFDrv root. Keep command lines and the environment
rem small for Windows 98. Set CIFVSDIR to the folder containing VC98.
if "%OS%"=="Windows_NT" setlocal
set CIFDONE=
set CIFSTAGE=start
if not "%CIFSTAGE%"=="start" goto envsmall
rem A caller can select a side-by-side toolchain before invoking BUILD.BAT.
if "%CIFVSDIR%"=="" goto detectvc
if exist "%CIFVSDIR%\VC98\Bin\CL.EXE" goto havevc
echo CIFVSDIR does not contain a VC98 compiler.
goto end
:detectvc
set CIFVSDIR=C:\Program Files (x86)\Microsoft Visual Studio
if exist "%CIFVSDIR%\VC98\Bin\CL.EXE" goto havevc
set CIFVSDIR=C:\Program Files\Microsoft Visual Studio
if exist "%CIFVSDIR%\VC98\Bin\CL.EXE" goto havevc
set CIFVSDIR=D:\Program Files\Microsoft Visual Studio
if exist "%CIFVSDIR%\VC98\Bin\CL.EXE" goto havevc
set CIFVSDIR=E:\Program Files\Microsoft Visual Studio
if exist "%CIFVSDIR%\VC98\Bin\CL.EXE" goto havevc
set CIFVSDIR=C:\Microsoft Visual Studio
if exist "%CIFVSDIR%\VC98\Bin\CL.EXE" goto havevc
echo.
echo BUILD.BAT: cannot find CL.EXE in any VC98\Bin folder.
echo Set CIFVSDIR to the folder containing VC98 and try again.
goto end

:envsmall
echo.
echo BUILD.BAT: this command session ran out of environment space.  The
echo environment block is a small fixed-size area; it is not related to
echo how much RAM the machine has.  Fix: open the MS-DOS Prompt window,
echo click its Properties, on the Memory tab set "Initial environment"
echo to 4096, click OK, then run this batch again from that window.
goto end

:nopkg
echo.
echo BUILD.BAT: package files not found.  CD to the folder that contains
echo this BUILD.BAT (the folder that also contains Src, Inc and SDK) and
echo run it from there.
goto end

:havevc
echo Using Visual C++ from %CIFVSDIR%
if not exist "Src\CIFDrv.cpp" goto nopkg
if not exist "Src\CifDDraw.cpp" goto nopkg
if not exist "Src\CifRender.cpp" goto nopkg
if not exist "Src\CifTextureCache.cpp" goto nopkg
if not exist "cl225.rsp" goto nopkg
if not exist "link225.rsp" goto nopkg
if not exist "cl226.rsp" goto nopkg
if not exist "clut.rsp" goto nopkg
if not exist "link226.rsp" goto nopkg
if not exist "linkut.rsp" goto nopkg

rem --- Include paths go into a response file, not the environment.  The
rem --- external DirectX 6 ddraw.h (SDK\DirectX) comes FIRST so DirectX 5+
rem --- DirectDraw flags (DDSCL_FPUSETUP, DDFLIP_NOVSYNC) resolve from it;
rem --- VC6's own stock ddraw.h predates DirectX 5 and is searched second.
set CIFSTAGE=includes
echo /I"SDK\DirectX">VCINC.RSP
echo /I"%CIFVSDIR%\VC98\INCLUDE">>VCINC.RSP
set LIB=%CIFVSDIR%\VC98\LIB

rem Preserve an existing local DLL. Only remove a copy staged by this run.
if exist MSPDB60.DLL goto ready
set CIFMS=%CIFVSDIR%\Common\MSDev98\Bin\MSPDB60.DLL
if not exist "%CIFMS%" set CIFMS=%CIFVSDIR%\VC98\Bin\MSPDB60.DLL
if not exist "%CIFMS%" goto ready
copy "%CIFMS%" MSPDB60.DLL >nul
if errorlevel 1 goto end
set CIFSTAGE=staged
:ready
if not exist Release225\nul mkdir Release225
if not exist Release226\nul mkdir Release226
if not exist ReleaseUT\nul mkdir ReleaseUT

echo ============================================================================
echo  Building Release225\CIFDrv.dll for Unreal 225f
echo ============================================================================
if exist Release225\CIFDrv.dll del Release225\CIFDrv.dll
echo Compiling Src\CIFDrv.cpp ...
"%CIFVSDIR%\VC98\Bin\CL.EXE" @VCINC.RSP @cl225.rsp /c Src\CIFDrv.cpp
if errorlevel 1 goto fail225
echo Compiling Src\CifDDraw.cpp ...
"%CIFVSDIR%\VC98\Bin\CL.EXE" @VCINC.RSP @cl225.rsp /c Src\CifDDraw.cpp
if errorlevel 1 goto fail225
echo Compiling Src\CifRender.cpp ...
"%CIFVSDIR%\VC98\Bin\CL.EXE" @VCINC.RSP @cl225.rsp /c Src\CifRender.cpp
if errorlevel 1 goto fail225
echo Compiling Src\CifTextureCache.cpp ...
"%CIFVSDIR%\VC98\Bin\CL.EXE" @VCINC.RSP @cl225.rsp /c Src\CifTextureCache.cpp
if errorlevel 1 goto fail225
echo Linking Release225\CIFDrv.dll ...
"%CIFVSDIR%\VC98\Bin\LINK.EXE" @link225.rsp
if errorlevel 1 goto fail225
if exist CIFDrv.obj del CIFDrv.obj
if exist CifDDraw.obj del CifDDraw.obj
if exist CifRender.obj del CifRender.obj
if exist CifTextureCache.obj del CifTextureCache.obj
echo Release225\CIFDrv.dll built OK.

echo ============================================================================
echo  Building Release226\CIFDrv.dll for Unreal 226 Gold
echo ============================================================================
if exist Release226\CIFDrv.dll del Release226\CIFDrv.dll
echo Compiling Src\CIFDrv.cpp ...
"%CIFVSDIR%\VC98\Bin\CL.EXE" @VCINC.RSP @cl226.rsp /c Src\CIFDrv.cpp
if errorlevel 1 goto fail226
echo Compiling Src\CifDDraw.cpp ...
"%CIFVSDIR%\VC98\Bin\CL.EXE" @VCINC.RSP @cl226.rsp /c Src\CifDDraw.cpp
if errorlevel 1 goto fail226
echo Compiling Src\CifRender.cpp ...
"%CIFVSDIR%\VC98\Bin\CL.EXE" @VCINC.RSP @cl226.rsp /c Src\CifRender.cpp
if errorlevel 1 goto fail226
echo Compiling Src\CifTextureCache.cpp ...
"%CIFVSDIR%\VC98\Bin\CL.EXE" @VCINC.RSP @cl226.rsp /c Src\CifTextureCache.cpp
if errorlevel 1 goto fail226
echo Linking Release226\CIFDrv.dll ...
"%CIFVSDIR%\VC98\Bin\LINK.EXE" @link226.rsp
if errorlevel 1 goto fail226
if exist CIFDrv.obj del CIFDrv.obj
if exist CifDDraw.obj del CifDDraw.obj
if exist CifRender.obj del CifRender.obj
if exist CifTextureCache.obj del CifTextureCache.obj
echo Release226\CIFDrv.dll built OK.

echo ============================================================================
echo  Building ReleaseUT\CIFDrv.dll for Unreal Tournament
echo ============================================================================
if exist ReleaseUT\CIFDrv.dll del ReleaseUT\CIFDrv.dll
echo Compiling Src\CIFDrv.cpp ...
"%CIFVSDIR%\VC98\Bin\CL.EXE" @VCINC.RSP @clut.rsp /c Src\CIFDrv.cpp
if errorlevel 1 goto failut
echo Compiling Src\CifDDraw.cpp ...
"%CIFVSDIR%\VC98\Bin\CL.EXE" @VCINC.RSP @clut.rsp /c Src\CifDDraw.cpp
if errorlevel 1 goto failut
echo Compiling Src\CifRender.cpp ...
"%CIFVSDIR%\VC98\Bin\CL.EXE" @VCINC.RSP @clut.rsp /c Src\CifRender.cpp
if errorlevel 1 goto failut
echo Compiling Src\CifTextureCache.cpp ...
"%CIFVSDIR%\VC98\Bin\CL.EXE" @VCINC.RSP @clut.rsp /c Src\CifTextureCache.cpp
if errorlevel 1 goto failut
echo Linking ReleaseUT\CIFDrv.dll ...
"%CIFVSDIR%\VC98\Bin\LINK.EXE" @linkut.rsp
if errorlevel 1 goto failut
if exist CIFDrv.obj del CIFDrv.obj
if exist CifDDraw.obj del CifDDraw.obj
if exist CifRender.obj del CifRender.obj
if exist CifTextureCache.obj del CifTextureCache.obj
echo ReleaseUT\CIFDrv.dll built OK.
copy /Y CIFDrv.int Release225\CIFDrv.int >nul
if errorlevel 1 goto end
copy /Y CIFDrv.int Release226\CIFDrv.int >nul
if errorlevel 1 goto end
copy /Y CIFDrv.int ReleaseUT\CIFDrv.int >nul
if errorlevel 1 goto end
set CIFDONE=1

echo ============================================================================
echo  BUILD COMPLETE.
echo  Choose Release225 for Unreal 225f, Release226 for Unreal 226,
echo  or ReleaseUT for Unreal Tournament. Copy CIFDrv.dll and CIFDrv.int
echo  from that directory into the game's System directory.
echo  See README.md for the exact steps.
echo ============================================================================
goto end

:fail225
echo BUILD FAILED in the Unreal 225f build. See BUILDING.md for build requirements.
goto end

:fail226
echo.
echo BUILD FAILED in the Unreal 226 build.  Read the compiler or linker
echo message printed above this line.  See BUILDING.md for build requirements.
goto end

:failut
echo.
echo BUILD FAILED in the Unreal Tournament build.  Read the compiler or
echo linker message printed above this line.  See BUILDING.md for build requirements.
goto end

:end
if "%CIFSTAGE%"=="staged" if exist MSPDB60.DLL del MSPDB60.DLL
if "%CIFSTAGE%"=="staged" set CIFSTAGE=includes
if "%CIFSTAGE%"=="includes" if exist VCINC.RSP del VCINC.RSP
set CIFSTAGE=
set CIFVSDIR=
set CIFMS=
set LIB=
echo.
if "%OS%"=="Windows_NT" goto ntend
pause
goto done
:ntend
if "%CIFDONE%"=="1" exit /b 0
exit /b 1
:done
