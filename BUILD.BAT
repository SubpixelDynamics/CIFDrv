@echo off
rem ============================================================================
rem  CIFDrv BUILD.BAT -- one-step VC6 command-line build, Windows 98 safe.
rem
rem  Design notes (why this script is shaped this way):
rem   - Only three short variables are ever set.  Stuffing INCLUDE, LIB and
rem     PATH with long values is what produced "Out of environment space"
rem     on Windows 98; this script cannot overflow a normal session block.
rem   - All compiler/linker flags and include paths live in the response
rem     files cl226.rsp, clut.rsp, link226.rsp and linkut.rsp, so no batch
rem     line comes anywhere near the Win98 command line length limit.
rem   - The VC6 linker needs MSPDB60.DLL, which is NOT in VC98\Bin: it lives
rem     in Visual Studio\Common\MSDev98\Bin.  This script finds it, copies
rem     it into this folder for the duration of the build (the linker also
rem     searches the current directory), and removes it again at the end.
rem
rem  If Visual Studio 6 is NOT in the standard place, edit the CIFVSDIR line
rem  below to the folder that CONTAINS VC98, and run this batch again.
rem  Nothing else in this package needs to be edited, moved or renamed.
rem ============================================================================

set CIFDONE=
set CIFTEST=x
if not "%CIFTEST%"=="x" goto envsmall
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
echo Edit this file and change the CIFVSDIR line near the top to your
echo Visual Studio 6 folder (the folder that contains VC98), then run
echo this batch again.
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
if not exist "cl226.rsp" goto nopkg
if not exist "clut.rsp" goto nopkg
if not exist "link226.rsp" goto nopkg
if not exist "linkut.rsp" goto nopkg

rem --- Include paths go into a response file, not the environment.  The
rem --- external DirectX 6 ddraw.h (SDK\DirectX) comes FIRST so DirectX 5+
rem --- DirectDraw flags (DDSCL_FPUSETUP, DDFLIP_NOVSYNC) resolve from it;
rem --- VC6's own stock ddraw.h predates DirectX 5 and is searched second.
echo /I"SDK\DirectX">VCINC.RSP
echo /I"%CIFVSDIR%\VC98\INCLUDE">>VCINC.RSP
set LIB=%CIFVSDIR%\VC98\LIB

rem --- stage MSPDB60.DLL for the linker (it searches the current dir too) ---
if exist MSPDB60.DLL del MSPDB60.DLL
set CIFMS=%CIFVSDIR%\Common\MSDev98\Bin\MSPDB60.DLL
if not exist "%CIFMS%" set CIFMS=%CIFVSDIR%\VC98\Bin\MSPDB60.DLL
if exist "%CIFMS%" copy "%CIFMS%" MSPDB60.DLL >nul
if not exist MSPDB60.DLL echo NOTE: MSPDB60.DLL not found in the Visual Studio folders.
if not exist MSPDB60.DLL echo If the linker reports it missing, copy it from
if not exist MSPDB60.DLL echo Visual Studio\Common\MSDev98\Bin into this folder.

if not exist Release226\nul mkdir Release226
if not exist ReleaseUT\nul mkdir ReleaseUT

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
copy /Y CIFDrv.int Release226\CIFDrv.int >nul
if errorlevel 1 goto end
copy /Y CIFDrv.int ReleaseUT\CIFDrv.int >nul
if errorlevel 1 goto end
set CIFDONE=1

echo ============================================================================
echo  BUILD COMPLETE.
echo  Copy Release226\CIFDrv.dll and CIFDrv.int into the Unreal System
echo  folder, and ReleaseUT\CIFDrv.dll and CIFDrv.int into the Unreal
echo  Tournament System folder.  Then select "ATI 3D CIF (Rage Pro)" in
echo  the game's video preferences, or set GameRenderDevice in the .ini.
echo  See README.md for the exact steps.
echo ============================================================================
goto end

:fail226
echo.
echo BUILD FAILED in the Unreal 226 build.  Read the compiler or linker
echo message printed above this line.  See README.md for build requirements.
goto end

:failut
echo.
echo BUILD FAILED in the Unreal Tournament build.  Read the compiler or
echo linker message printed above this line.  See README.md for build requirements.
goto end

:end
if exist MSPDB60.DLL del MSPDB60.DLL
if exist VCINC.RSP del VCINC.RSP
set CIFTEST=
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
