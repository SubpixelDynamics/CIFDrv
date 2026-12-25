# CIFDrv

CIFDrv lets you play Unreal, Unreal Tournament and the original Deus Ex on
an ATI Rage Pro under Windows 98. It uses DirectDraw and ATI 3D CIF for
16-bit fullscreen rendering.
You need an ATI driver that provides `ATI3DCIF.DLL`.

## Download

Choose the ZIP for your game from the [latest release](https://github.com/SubpixelDynamics/CIFDrv/releases/latest).
Unreal Tournament and Deus Ex share one DLL. All three ZIPs contain files
with the same names, so check the ZIP name before extracting.
The release includes `SHA256SUMS.txt` for checking the downloads.

| Game | ZIP name starts with | Configuration file |
| --- | --- | --- |
| Original Unreal 225f (experimental) | `CIFDrv-Unreal225-` | `System\Unreal.ini` |
| Unreal Gold 226 or original Unreal 226f | `CIFDrv-Unreal226-` | `System\Unreal.ini` |
| Unreal Tournament (UT99) 432 or 436 | `CIFDrv-UT432-DeusEx-` | `System\UnrealTournament.ini` |
| Original Deus Ex 1.002f (experimental) | `CIFDrv-UT432-DeusEx-` | `System\DeusEx.ini` |

> [!WARNING]
> Use the **Unreal225** ZIP for 225f. The Unreal226 DLL can crash 225f before
> the first frame. If you upgrade from 225f to 226f, replace both renderer
> files with the ones from the **Unreal226** ZIP.

## Installation

1. Close the game. Back up the configuration file listed above and any existing
   `CIFDrv.dll` and `CIFDrv.int` files.
2. Extract `CIFDrv.dll` and `CIFDrv.int` into the game's `System` folder, beside
   `Unreal.exe`, `UnrealTournament.exe` or `DeusEx.exe`. Leave `ATI3DCIF.DLL` in place.
3. **On a 4 MB Rage Pro, use [UVQConv](https://github.com/SubpixelDynamics/UVQConv/releases/latest)
   to compress the textures before starting the game.** Follow the
   [VQ texture compression steps](#vq-texture-compression) for each game
   you install, then return here.
4. Open the configuration file and apply the settings for your game below.
   Update keys in their existing sections. Add a section only if it is missing.
5. Save the file and start the game. Look for `CIFDrv: CIF runtime ready` in
   the game log. If you have console access, enter `CIFSTATS` and look for
   a line beginning with `CIFDrv: frame=`.

### Unreal 225f, Unreal 226f and Unreal Gold 226

Use these settings in `System\Unreal.ini` for 640×480 fullscreen on a 4 MB card.
The 225f build has passed short tests of the opening flyby and Vortex2 in
86Box. A tester also ran the 225f flyby on a physical Rage Pro.

```ini
[Engine.Engine]
GameRenderDevice=CIFDrv.CIFRenderDevice

[WinDrv.WindowsClient]
StartupFullscreen=True
FullscreenColorBits=16
FullscreenViewportX=640
FullscreenViewportY=480

[CIFDrv.CIFRenderDevice]
NoVQ=0
MaxTextureCacheMB=2
```

### Unreal Tournament

Use these settings in `System\UnrealTournament.ini` for 400×300 fullscreen
on a 4 MB card. For UT 436, these settings were tested in 86Box with
compressed textures on CTF-Coret.

```ini
[Engine.Engine]
GameRenderDevice=CIFDrv.CIFRenderDevice

[WinDrv.WindowsClient]
StartupFullscreen=True
FullscreenColorBits=16
FullscreenViewportX=400
FullscreenViewportY=300

[CIFDrv.CIFRenderDevice]
NoVQ=0
MaxTextureCacheMB=3
UsePrecache=1
```

### Deus Ex 1.002f (experimental)

Use the **UT432-DeusEx** ZIP and edit `System\DeusEx.ini`. These settings
worked in Training and on Liberty Island in 86Box with Windows 98 and a
4 MB Rage Pro. A tester reached Training on a physical Rage Pro but reported
a freeze after the intro. Other Deus Ex versions remain unverified.

```ini
[Engine.Engine]
GameRenderDevice=CIFDrv.CIFRenderDevice
RenderDevice=CIFDrv.CIFRenderDevice

[WinDrv.WindowsClient]
StartupFullscreen=True
FullscreenColorBits=16
FullscreenViewportX=640
FullscreenViewportY=480

[CIFDrv.CIFRenderDevice]
NoVQ=0
VQPlace=1
MaxTextureCacheMB=2
UsePrecache=0
```

Start the game normally. Use **New Game** to play the intro and continue
to Liberty Island. Opening the intro map directly can send you back to
the menu instead. For a long black screen after the intro, check the
[VQ folder layout](#vq-texture-compression) and
[transition logging instructions](UT-Precache.txt).

Passing a mission map directly to `DeusEx.exe`
can cause a `LoadURL` crash before CIFDrv loads. To launch a specific map,
create `System\Map.txt` containing `open 00_Training.dx` or
`open 01_NYC_UNATCOIsland.dx`. Run this command from `System` to open the
map after the game initializes.

```bat
DeusEx.exe DX.dx -hax0r EXEC=Map.txt
```

## VQ texture compression

**Required on a 4 MB Rage Pro for all three games.**
CIFDrv uses the original texture when a matching `.VQT` file is missing.
Too many uncompressed textures can exhaust video memory and cause missing
or flashing textures.

1. On a modern Windows PC, download and extract [UVQConv](https://github.com/SubpixelDynamics/UVQConv/releases/latest).
2. From the extracted folder, run the converter on a copy of the game.
   Use the command for your game and adjust the path to the folder
   that contains `System` and `Textures`.

   ```bat
   UVQCONV-WIN10.BAT "D:\Games\UnrealGold"
   UVQCONV-WIN10.BAT "D:\Games\Unreal Tournament"
   UVQCONV-WIN10.BAT "D:\Games\DeusEx"
   ```

3. Check the conversion summary and review `System\UVQConv.log` for errors.
4. Create a `VQ` folder inside the Windows 98 game's `System` folder. Copy
   only the generated `.VQT` files into `System\VQ`. Keep the original
   texture packages and leave the DLL and INT in `System`.

**Upgrading an existing installation?** Files directly in `System` still
work. For Deus Ex, move the `.VQT` files into `System\VQ` with the game
closed to keep thousands of files out of the engine's package search
directory. Leaving duplicate files in `System` defeats this benefit.
CIFDrv checks `System\VQ` first, then `System` for missing files.
Look for `CIFDrv VQ: search directory` and the file count in the game log.
If you return to main-9 or earlier, put the files back in `System`.

CIFDrv always uses the original pages for Unreal font objects. If an older
converter produced font `.VQT` files, you can leave them in place. You do
not need to reconvert the game or disable VQ for other textures.

## Rage Pro settings

In Unreal Gold, enter `preferences` in the console and expand **ATI 3D CIF**
under **Advanced Options**. Install the matching `CIFDrv.int` alongside the
DLL for the page to appear. Restart the game after making changes.

You can also edit `[CIFDrv.CIFRenderDevice]` in the game's INI file while
the game is closed. Existing values override the defaults below. If you're
upgrading, remove individual keys to try their new defaults.

| Setting | Default | When to change it |
| --- | --- | --- |
| `WorldLightFloor` | 35 | Raise this percentage to reveal more shadow detail, or lower it for deeper shadows. |
| `UseLightmaps` | 1 | Disable for a full-bright lighting comparison. |
| `VolumetricLighting` | 1 | Disable to turn off fog effects. |
| `ShinySurfaces` | 1 | Disable to skip reflections on floors and mirrors. |
| `UseDither` | 1 | Leave on to reduce banding and blotchy shadows in 16-bit mode. |
| `WorldGamma` | 100 | Adjust lightmap midtones from 50 to 200. Try 115 for brighter midtones or 85 for darker ones. |
| `UseBilinear` | 0 | Enable to smooth magnified ordinary textures. |
| `UseVQBilinear` | 1 | Set to 0 for sharper VQ textures. Check for shimmer in motion. |
| `UseMipmaps` | 1 | Disable if ordinary textures look blurry or texture memory runs low. |
| `VQMips` | 0 | Enable to use available mip chains on converted textures. |
| `VQTile` | 0 | Enable to try tiled VQ index maps on your card. Turn off if textures look scrambled. |
| `VQPlace` | 1 | Use separate DirectDraw surfaces for eligible VQ textures. Set to 0 to use the shared video memory arena for all textures. |
| `MaxTextureCacheMB` | 2 | Keep this budget at 640×480 on a 4 MB board. Zero removes the soft limit. |
| `UseBlitPresent` | 0 | Enable to try copying frames to the screen if page flipping is slow on your card. |

CIFDrv restores palette colours on world surfaces, actors and UI tiles.
Existing VQ files work without reconversion. Bright
lightmapped surfaces can take an extra draw to preserve highlights.

`UseMipmaps` and `VQMips` are independent. The defaults reduce shimmer on
distant ordinary textures and keep converted VQ textures at one level.
Both filters respect engine requests for point sampling. With
`VQMips=1`, converted textures with multiple levels use mip filtering
independently of `UseMipmaps`.
If DirectDraw cannot allocate a separate surface for a VQ texture,
CIFDrv falls back to the shared arena.

`WorldLightFloor` lifts the darkest areas. `WorldGamma` then adjusts
the lighting curve before palette correction. Leave it at 100 for the
original response. The curve leaves menus, actors and fog alone.

With `UseBlitPresent=1`, look for `DirectDraw Blt succeeded` in the log.
If the driver cannot blit, CIFDrv falls back to flipping until the next
mode change or restart. `UseVSync` applies only to flips.

## Experimental rendering options

These options default to off. In Unreal Gold, enter `preferences` and open
**Advanced Options → ATI 3D CIF** to try **Use adaptive lighting** or
**Use detail textures**. Adaptive lighting requires **Use lightmaps**.
You can also enable any option below by setting it to `1` under
`[CIFDrv.CIFRenderDevice]` in the game INI. Restart the game after changes.
Compare the same scene with the option off before keeping it enabled.

| Setting | What to check |
|---|---|
| `UseAdaptiveLighting` | Samples the centre of large lightmapped polygons. Check shadow edges, coloured lighting and frame rate. |
| `UseDetailTextures` | Adds a fading detail layer on nearby opaque surfaces. Check stonework up close, texture memory use and frame rate. |
| `UseDepthRanges` | Keeps distant sky and foreground geometry in one CIF pass when their depths fit. Leave `UseDepthQuad` and `FlipZ` off. Check sky edges, portals, weapons and fog for missing pixels. |
| `UseDepthQuad` | Clears depth between scenes without ending the CIF pass. Disable it if you see colour changes or objects drawing through walls. |
| `EarlyColorClear` | Tries to clear the back buffer before recording geometry. If the flip is pending or the driver rejects the request, CIFDrv clears it before drawing. |
| `UseQuadLists` | Sends four vertices per HUD or font tile to CIF. Disable it if menus, text or HUD elements look wrong. |
| `UseVisibilityCulling` | Skips fully hidden opaque triangles and triangles that miss pixel centres. Leave `UseDepthQuad` off for this test. Check distant scenery and thin edges for holes or flicker. |

## Running in 86Box

The [unofficial 86Box Unreal CIF build 52414745 for Windows x64](https://github.com/SubpixelDynamics/86Box/releases/tag/unreal-cif-build-52414745)
includes Rage Pro emulation optimisations. Extract the entire ZIP and run
`86Box.exe` with a copy of your VM. Supply your own ROMs, Windows 98, ATI
drivers and game files. Install CIFDrv inside the guest as described above.

For the tested machine configuration and setup instructions, see the
[86Box Unreal CIF guide](https://github.com/SubpixelDynamics/86Box/blob/unreal-cif-build-52414745/UNREAL-CIF.md).

## Troubleshooting

Change these settings under `[CIFDrv.CIFRenderDevice]` and restart the game.

| Symptom | What to try |
| --- | --- |
| Textures are missing, black or flashing | Check that `NoVQ=0` and the matching `.VQT` files are in the game's `System` folder. On a 4 MB card, keep VQ enabled and [check the conversion](#vq-texture-compression). |
| UT stops while loading a map | Set `UsePrecache=0` to disable experimental texture precaching. UT may still display **PRECACHING**. See the [UT diagnostics](UT-Precache.txt) for log details. |
| Dark areas look too bright | Set `WorldLightFloor=0` to remove the minimum brightness on lightmapped surfaces. The default is `35`. |
| Volumetric fog affects performance | Set `VolumetricLighting=0` to disable the fog pass. |

For per-frame CPU timings, see [Cycle profiling](RENDERING.md#cycle-profiling).

To switch back to your previous renderer, close the game and restore the
configuration file and any CIFDrv files you backed up.

For development, see [Building and testing](BUILDING.md),
[Renderer constraints](RENDERING.md) and [Third-party dependencies](THIRD_PARTY.md).
