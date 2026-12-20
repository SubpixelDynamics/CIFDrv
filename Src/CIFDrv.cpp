/*=============================================================================
	CIFDrv.cpp: CIF renderer DLL package glue.

	UE1 native renderer DLLs register exactly like Epic's own OpenGLDrv
	(ut432pubsrc OpenGLDrv/Src/OpenGlDrv.cpp): the package implementation
	macro in one small module, the class implementation elsewhere.

	    IMPLEMENT_PACKAGE(CIFDrv);

	The engine finds the device from the game .ini:

	    [Engine.Engine]
	    GameRenderDevice=CIFDrv.CIFRenderDevice

	and binds it through the autoclass export that IMPLEMENT_CLASS emits.
=============================================================================*/

#include "CIFDrv.h"

IMPLEMENT_PACKAGE(CIFDrv);
