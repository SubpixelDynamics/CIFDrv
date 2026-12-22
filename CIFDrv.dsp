# Microsoft Developer Studio Project File - Name="CIFDrv" - Package Owner=<4>
# Microsoft Developer Studio Generated Build File, Format Version 6.00
# ** DO NOT EDIT **

# TARGTYPE "Win32 (x86) Dynamic-Link Library" 0x0102

CFG=CIFDrv - Unreal 226 Release
!MESSAGE This is not a valid makefile. To build this project using NMAKE,
!MESSAGE use the Export Makefile command and run
!MESSAGE 
!MESSAGE NMAKE /f "CIFDrv.mak".
!MESSAGE 
!MESSAGE You can specify a configuration when running NMAKE
!MESSAGE by defining the macro CFG on the command line. For example:
!MESSAGE 
!MESSAGE NMAKE /f "CIFDrv.mak" CFG="CIFDrv - Unreal 226 Release"
!MESSAGE 
!MESSAGE Possible choices for configuration are:
!MESSAGE 
!MESSAGE "CIFDrv - Unreal 226 Release" (based on "Win32 (x86) Dynamic-Link Library")
!MESSAGE "CIFDrv - Unreal 226 Debug" (based on "Win32 (x86) Dynamic-Link Library")
!MESSAGE "CIFDrv - Unreal 225f Release" (based on "Win32 (x86) Dynamic-Link Library")
!MESSAGE "CIFDrv - Unreal 225f Debug" (based on "Win32 (x86) Dynamic-Link Library")
!MESSAGE "CIFDrv - UT Release" (based on "Win32 (x86) Dynamic-Link Library")
!MESSAGE "CIFDrv - UT Debug" (based on "Win32 (x86) Dynamic-Link Library")
!MESSAGE 

# Begin Project
# PROP AllowPerConfigDependencies 0
# PROP Scc_ProjName ""
# PROP Scc_LocalPath "."
CPP=cl.exe
MTL=midl.exe
RSC=rc.exe

!IF  "$(CFG)" == "CIFDrv - Unreal 226 Release"

# PROP BASE Use_MFC 0
# PROP BASE Use_Debug_Libraries 0
# PROP BASE Output_Dir "Release226"
# PROP BASE Intermediate_Dir "Release226"
# PROP BASE Target_Dir ""
# PROP Use_MFC 0
# PROP Use_Debug_Libraries 0
# PROP Output_Dir "Release226"
# PROP Intermediate_Dir "Release226"
# PROP Ignore_Export_Lib 0
# PROP Target_Dir ""
# ADD BASE CPP /nologo /Zp4 /MD /W3 /vd0 /GX /O2 /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "_MBCS" /D "_USRDLL" /FD /c
# ADD CPP /nologo /Zp4 /MD /W3 /vd0 /GX /O2 /Ob1 /I "SDK\Unreal226\Core\Inc" /I "SDK\Unreal226\Engine\Inc" /I "SDK\DirectX" /I "Inc" /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "UNICODE" /D "_UNICODE" /D "CIFDRV_ENGINE=1" /D ThisPackage=CIFDrv /FD /c
# ADD BASE MTL /nologo /D "NDEBUG" /mktyplib203 /win32
# ADD MTL /nologo /D "NDEBUG" /mktyplib203 /win32
# ADD BASE RSC /l 0x409 /d "NDEBUG"
# ADD RSC /l 0x409 /d "NDEBUG"
BSC32=bscmake.exe
# ADD BASE BSC32 /nologo
# ADD BSC32 /nologo
LINK32=link.exe
# ADD BASE LINK32 kernel32.lib user32.lib gdi32.lib /nologo /dll /machine:I386
# ADD LINK32 kernel32.lib user32.lib gdi32.lib "SDK\Unreal226\Core\Lib\Core.lib" "SDK\Unreal226\Engine\Lib\Engine.lib" /nologo /dll /machine:I386 /out:"Release226\CIFDrv.dll"

!ELSEIF  "$(CFG)" == "CIFDrv - Unreal 226 Debug"

# PROP BASE Use_MFC 0
# PROP BASE Use_Debug_Libraries 1
# PROP BASE Output_Dir "Debug226"
# PROP BASE Intermediate_Dir "Debug226"
# PROP BASE Target_Dir ""
# PROP Use_MFC 0
# PROP Use_Debug_Libraries 1
# PROP Output_Dir "Debug226"
# PROP Intermediate_Dir "Debug226"
# PROP Ignore_Export_Lib 0
# PROP Target_Dir ""
# ADD BASE CPP /nologo /Zp4 /MTd /W3 /Gm /vd0 /GX /ZI /Od /D "WIN32" /D "_DEBUG" /D "_WINDOWS" /D "_MBCS" /D "_USRDLL" /FD /GZ /c
# ADD CPP /nologo /Zp4 /MTd /W3 /Gm /vd0 /GX /ZI /Od /I "SDK\Unreal226\Core\Inc" /I "SDK\Unreal226\Engine\Inc" /I "SDK\DirectX" /I "Inc" /D "WIN32" /D "_DEBUG" /D "_WINDOWS" /D "UNICODE" /D "_UNICODE" /D "CIFDRV_ENGINE=1" /D ThisPackage=CIFDrv /FD /GZ /c
# ADD BASE MTL /nologo /D "_DEBUG" /mktyplib203 /win32
# ADD MTL /nologo /D "_DEBUG" /mktyplib203 /win32
# ADD BASE RSC /l 0x409 /d "_DEBUG"
# ADD RSC /l 0x409 /d "_DEBUG"
BSC32=bscmake.exe
# ADD BASE BSC32 /nologo
# ADD BSC32 /nologo
LINK32=link.exe
# ADD BASE LINK32 kernel32.lib user32.lib gdi32.lib /nologo /dll /debug /machine:I386 /pdbtype:sept
# ADD LINK32 kernel32.lib user32.lib gdi32.lib "SDK\Unreal226\Core\Lib\Core.lib" "SDK\Unreal226\Engine\Lib\Engine.lib" /nologo /dll /debug /machine:I386 /out:"Debug226\CIFDrv.dll" /pdbtype:sept

!ELSEIF  "$(CFG)" == "CIFDrv - Unreal 225f Release"

# PROP BASE Use_MFC 0
# PROP BASE Use_Debug_Libraries 0
# PROP BASE Output_Dir "Release225"
# PROP BASE Intermediate_Dir "Release225"
# PROP BASE Target_Dir ""
# PROP Use_MFC 0
# PROP Use_Debug_Libraries 0
# PROP Output_Dir "Release225"
# PROP Intermediate_Dir "Release225"
# PROP Ignore_Export_Lib 0
# PROP Target_Dir ""
# ADD BASE CPP /nologo /Zp4 /MD /W3 /vd0 /GX /O2 /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "_MBCS" /D "_USRDLL" /FD /c
# ADD CPP /nologo /Zp4 /MD /W3 /vd0 /GX /O2 /Ob1 /I "SDK\Unreal225\Engine\Inc" /I "SDK\Unreal226\Core\Inc" /I "SDK\Unreal226\Engine\Inc" /I "SDK\DirectX" /I "Inc" /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "UNICODE" /D "_UNICODE" /D "CIFDRV_ENGINE=225" /D ThisPackage=CIFDrv /FD /c
# ADD BASE MTL /nologo /D "NDEBUG" /mktyplib203 /win32
# ADD MTL /nologo /D "NDEBUG" /mktyplib203 /win32
# ADD BASE RSC /l 0x409 /d "NDEBUG"
# ADD RSC /l 0x409 /d "NDEBUG"
BSC32=bscmake.exe
# ADD BASE BSC32 /nologo
# ADD BSC32 /nologo
LINK32=link.exe
# ADD BASE LINK32 kernel32.lib user32.lib gdi32.lib /nologo /dll /machine:I386
# ADD LINK32 kernel32.lib user32.lib gdi32.lib "SDK\Unreal226\Core\Lib\Core.lib" "SDK\Unreal225\Engine\Lib\Engine.lib" /nologo /dll /machine:I386 /out:"Release225\CIFDrv.dll"

!ELSEIF  "$(CFG)" == "CIFDrv - Unreal 225f Debug"

# PROP BASE Use_MFC 0
# PROP BASE Use_Debug_Libraries 1
# PROP BASE Output_Dir "Debug225"
# PROP BASE Intermediate_Dir "Debug225"
# PROP BASE Target_Dir ""
# PROP Use_MFC 0
# PROP Use_Debug_Libraries 1
# PROP Output_Dir "Debug225"
# PROP Intermediate_Dir "Debug225"
# PROP Ignore_Export_Lib 0
# PROP Target_Dir ""
# ADD BASE CPP /nologo /Zp4 /MTd /W3 /Gm /vd0 /GX /ZI /Od /D "WIN32" /D "_DEBUG" /D "_WINDOWS" /D "_MBCS" /D "_USRDLL" /FD /GZ /c
# ADD CPP /nologo /Zp4 /MTd /W3 /Gm /vd0 /GX /ZI /Od /I "SDK\Unreal225\Engine\Inc" /I "SDK\Unreal226\Core\Inc" /I "SDK\Unreal226\Engine\Inc" /I "SDK\DirectX" /I "Inc" /D "WIN32" /D "_DEBUG" /D "_WINDOWS" /D "UNICODE" /D "_UNICODE" /D "CIFDRV_ENGINE=225" /D ThisPackage=CIFDrv /FD /GZ /c
# ADD BASE MTL /nologo /D "_DEBUG" /mktyplib203 /win32
# ADD MTL /nologo /D "_DEBUG" /mktyplib203 /win32
# ADD BASE RSC /l 0x409 /d "_DEBUG"
# ADD RSC /l 0x409 /d "_DEBUG"
BSC32=bscmake.exe
# ADD BASE BSC32 /nologo
# ADD BSC32 /nologo
LINK32=link.exe
# ADD BASE LINK32 kernel32.lib user32.lib gdi32.lib /nologo /dll /debug /machine:I386 /pdbtype:sept
# ADD LINK32 kernel32.lib user32.lib gdi32.lib "SDK\Unreal226\Core\Lib\Core.lib" "SDK\Unreal225\Engine\Lib\Engine.lib" /nologo /dll /debug /machine:I386 /out:"Debug225\CIFDrv.dll" /pdbtype:sept

!ELSEIF  "$(CFG)" == "CIFDrv - UT Release"

# PROP BASE Use_MFC 0
# PROP BASE Use_Debug_Libraries 0
# PROP BASE Output_Dir "ReleaseUT"
# PROP BASE Intermediate_Dir "ReleaseUT"
# PROP BASE Target_Dir ""
# PROP Use_MFC 0
# PROP Use_Debug_Libraries 0
# PROP Output_Dir "ReleaseUT"
# PROP Intermediate_Dir "ReleaseUT"
# PROP Ignore_Export_Lib 0
# PROP Target_Dir ""
# ADD BASE CPP /nologo /Zp4 /MD /W3 /vd0 /GX /O2 /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "_MBCS" /D "_USRDLL" /FD /c
# ADD CPP /nologo /Zp4 /MD /W3 /vd0 /GX /O2 /Ob1 /I "SDK\UT432\Core\Inc" /I "SDK\UT432\Engine\Inc" /I "SDK\DirectX" /I "Inc" /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "UNICODE" /D "_UNICODE" /D "CIFDRV_ENGINE=2" /D ThisPackage=CIFDrv /FD /c
# ADD BASE MTL /nologo /D "NDEBUG" /mktyplib203 /win32
# ADD MTL /nologo /D "NDEBUG" /mktyplib203 /win32
# ADD BASE RSC /l 0x409 /d "NDEBUG"
# ADD RSC /l 0x409 /d "NDEBUG"
BSC32=bscmake.exe
# ADD BASE BSC32 /nologo
# ADD BSC32 /nologo
LINK32=link.exe
# ADD BASE LINK32 kernel32.lib user32.lib gdi32.lib /nologo /dll /machine:I386
# ADD LINK32 kernel32.lib user32.lib gdi32.lib "SDK\UT432\Core\Lib\Core.lib" "SDK\UT432\Engine\Lib\Engine.lib" /nologo /dll /machine:I386 /out:"ReleaseUT\CIFDrv.dll"

!ELSEIF  "$(CFG)" == "CIFDrv - UT Debug"

# PROP BASE Use_MFC 0
# PROP BASE Use_Debug_Libraries 1
# PROP BASE Output_Dir "DebugUT"
# PROP BASE Intermediate_Dir "DebugUT"
# PROP BASE Target_Dir ""
# PROP Use_MFC 0
# PROP Use_Debug_Libraries 1
# PROP Output_Dir "DebugUT"
# PROP Intermediate_Dir "DebugUT"
# PROP Ignore_Export_Lib 0
# PROP Target_Dir ""
# ADD BASE CPP /nologo /Zp4 /MTd /W3 /Gm /vd0 /GX /ZI /Od /D "WIN32" /D "_DEBUG" /D "_WINDOWS" /D "_MBCS" /D "_USRDLL" /FD /GZ /c
# ADD CPP /nologo /Zp4 /MTd /W3 /Gm /vd0 /GX /ZI /Od /I "SDK\UT432\Core\Inc" /I "SDK\UT432\Engine\Inc" /I "SDK\DirectX" /I "Inc" /D "WIN32" /D "_DEBUG" /D "_WINDOWS" /D "UNICODE" /D "_UNICODE" /D "CIFDRV_ENGINE=2" /D ThisPackage=CIFDrv /FD /GZ /c
# ADD BASE MTL /nologo /D "_DEBUG" /mktyplib203 /win32
# ADD MTL /nologo /D "_DEBUG" /mktyplib203 /win32
# ADD BASE RSC /l 0x409 /d "_DEBUG"
# ADD RSC /l 0x409 /d "_DEBUG"
BSC32=bscmake.exe
# ADD BASE BSC32 /nologo
# ADD BSC32 /nologo
LINK32=link.exe
# ADD BASE LINK32 kernel32.lib user32.lib gdi32.lib /nologo /dll /debug /machine:I386 /pdbtype:sept
# ADD LINK32 kernel32.lib user32.lib gdi32.lib "SDK\UT432\Core\Lib\Core.lib" "SDK\UT432\Engine\Lib\Engine.lib" /nologo /dll /debug /machine:I386 /out:"DebugUT\CIFDrv.dll" /pdbtype:sept

!ENDIF 

# Begin Target

# Name "CIFDrv - Unreal 226 Release"
# Name "CIFDrv - Unreal 226 Debug"
# Name "CIFDrv - Unreal 225f Release"
# Name "CIFDrv - Unreal 225f Debug"
# Name "CIFDrv - UT Release"
# Name "CIFDrv - UT Debug"
# Begin Group "Src"

# PROP Default_Filter "cpp"
# Begin Source File

SOURCE=.\Src\CIFDrv.cpp
# End Source File
# Begin Source File

SOURCE=.\Src\CifDDraw.cpp
# End Source File
# Begin Source File

SOURCE=.\Src\CifRender.cpp
# End Source File
# Begin Source File

SOURCE=.\Src\CifTextureCache.cpp
# End Source File
# End Group
# Begin Group "Inc"

# PROP Default_Filter "h"
# Begin Source File

SOURCE=.\Inc\CifApi.h
# End Source File
# Begin Source File

SOURCE=.\Inc\CifDDraw.h
# End Source File
# Begin Source File

SOURCE=.\Inc\CifTextureCache.h
# End Source File
# Begin Source File

SOURCE=.\Inc\CifProfile.h
# End Source File
# Begin Source File

SOURCE=.\Inc\CifVisibility.h
# End Source File
# Begin Source File

SOURCE=.\Inc\CIFDrv.h
# End Source File
# End Group
# Begin Group "Package"

# PROP Default_Filter "int;txt"
# Begin Source File

SOURCE=.\CIFDrv.int
# End Source File
# End Group
# End Target
# End Project
