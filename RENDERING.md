# Renderer constraints

## Frame submission

CIFDrv implements three render device interfaces. Unreal 225f and 226 use
`Flush()`. UT432 accepts `Flush(AllowPrecache)`.

The 225f device base occupies 160 bytes on x86. The 226 base occupies 168.
The 225f engine reads `SpanBased` where the 226 build stores
`HighDetailActors`. It also calls `SetSceneNode` in the slot occupied by
`PrecacheTexture` in 226. Keep the 225f declaration and library paired.
The 225f build inherits the older level-wide `Precache` callback.

Clip projected geometry to the viewport before submission. The CIF interface
expects screen-space vertices within its coordinate limits. Use the same
reciprocal depth for projection and perspective-correct texture coordinates.
The renderer queues draw state and geometry for submission at Unlock.
Finish queued primitives before touching storage they reference.
Replay can combine adjacent triangle lists up to the vertex pool limit.
A strip, a state change or a depth reset ends the group. Blend and depth
setters submit only changed values while the cached pair is valid. After
an error, the next setter submits both values again. Replay stops after the
last queued vertex. A trailing depth reset would start an empty pass, and
the next frame clears depth before drawing.

Untextured overlays disable sampling but can keep a pinned texture
selected. Re-enabling the same texture then needs one state write.
Unlock detaches the handle before processing pending uploads.

Recording drops an overwritten scalar state only when there is no
intervening primitive or depth reset. The surviving writes retain their
order. Tile packets own four corners per tile. By default, each tile
replays with the six triangle pointers 0, 1, 2, 0, 2, 3. The optional
native quad path falls back to triangles for the rest of the frame if
CIF rejects the selection or list. A driver can accept an operation
and still render it incorrectly.

`UseDepthQuad` affects only recorded mid-frame resets. It draws two
triangles with the depth comparison set to always, depth writes enabled
and source and destination blend factors zero and one. A rejected state
or draw falls back to RenderEnd and a DirectDraw depth clear. The recorder
invalidates draw state at every reset. The first pass always clears depth
through DirectDraw. `EarlyColorClear` requests the colour fill after staged
textures are processed in Lock. BeginPass retries a failed request and
still checks for surface restoration before replay.

Within a multi-polygon facet, the base pass can reuse a projected and
shaded vertex when two polygons reference the same engine point. The
32-slot table checks pointer identity and resets for each facet. Near-plane
intersections bypass it. A light floor of 100 skips base lighting samples.

Draw all base polygons of a facet before its fog overlay. Defer the
fog state change until the first visible ring with a nonzero RGBA
component. Fog uses ONE and INVSRCALPHA with depth writes disabled.
Nonzero RGB adds light even at zero alpha. Black with nonzero alpha
darkens the destination. Both cases must draw.

The two passes visit polygons in the same order. Up to 512 vertices can reuse projected geometry
and texture coordinates within that facet. Fog uses its own pan and scale.
Polygons crossing the near plane or exceeding the scratch space use the
regular projection path. Both paths clip to the viewport after shading.

For actor fog, reuse the projected base ring before screen clipping.
The clipping routine must leave its input unchanged. Tiles use the original
UV span on each unclipped axis and adjust only the clipped axes.

## Texture lifetime

Tests on Rage Pro with CIF 4.10.1.2640 found that registration succeeded with
host pointers even when the resulting texture rendered incorrectly. The
same data in DirectDraw video memory sampled correctly. Keep each registered
texture's storage alive until it is unregistered.

An equal-size RGB replacement can take over the old VRAM allocation
after rendering ends. If CIF refuses to unregister the old handle, leave
its contents and cache entry intact. Once CIF releases the handle, the
upload owns the block and must free it if registration fails. VQ textures
and palette-backed entries stay on their existing paths.

* Stage misses on the CPU during a frame. Register outside RenderBegin and
  RenderEnd. A first draw may have to wait for the next frame.
* Use the shared video memory arena for display-format textures. VQ index
  maps can use individual DirectDraw texture surfaces or the shared arena.
  Keep the palette and its codebook alive for the registration's lifetime.
* UT precaching only attempts available VQ sidecars. It skips requests that
  would need eviction or a delayed retry. Evict unused prefetched entries first.
* An opaque VQ texture can lack the palette information for a masked draw.
  Remove that registration from lookup and retain its storage until eviction
  while staging the replacement. Immediate destruction during this transition
  was associated with a later RenderBegin failure on driver build 2628.
* After surface loss, discard stale registrations and restore the arena before
  allowing uploads. Test on hardware before drawing timing conclusions from
  the host tests.

## Texture conversion

On x86 the renderer checks Unreal's runtime `GIsMMX` flag before using MMX.
For mips of at least 16 texels, it converts four texels at a time from
RGBA7 or RGBA8 to RGB565 or RGB1555, and from RGB565 to RGB1555. Each loop
ends with `EMMS` before returning to code that uses x87 floating point.
The scalar path handles smaller mips, leftover texels and CPUs without MMX.
Palette lookups, RGB565 copies and VQT decoding keep their existing paths.

The cache can retain one released RGB staging buffer of up to 256 KiB in
system memory. Only an exact-size request can claim it. Converted texels
overwrite the old contents and each level clears its alignment padding.
The buffer never aliases a registered VRAM block. The last packed palette
is valid only for matching source bytes, MaxColor and display format.
Display changes rebuild the cache. Unlinking a texture also invalidates
the last lookup if it pointed at that texture.

## VQT sidecars

The negative cache remembers up to 512 missing VQT keys in insertion order.
A case-insensitive hash selects a bucket. Compare the full key before
skipping a file lookup, and unlink the oldest entry before reusing its slot.

UVQConv writes a 20-byte header followed by 256 codebook entries and the
mip index maps. Each entry contains four 16-bit texels. Each byte in a map
selects a 2 by 2 block. The on-disk tag 1tqv indicates RGB565 codebook
words. The loader converts older 0tqv RGB1555 words on input. Keep the
codebook format independent of the framebuffer pixel format.

## Cycle profiling

Set these options in the game's INI file and restart the game.

```ini
[CIFDrv.CIFRenderDevice]
ProfileCycles=1
LogStatsInterval=64
```

Look for `RDTSC profiling requested, active=1` in the game log. If the engine
reports no timestamp counter, CIFDrv logs `active=0` and skips profiling.
Set `ProfileCycles=0` (the default) to stop collecting timings.

Each `CIFDrv cycles` line gives average timestamp ticks per frame over
`frames` completed intervals, ending at frame `through`. An interval runs
from one renderer Lock to the next. The reporting interval defaults to 64
frames and falls back to 256 for nonpositive values. Profiling works with
`LogStats` off.

| Fields | What they measure |
| --- | --- |
| `outside` | Gaps between timed callbacks, including engine work and profile reporting |
| `frame` | Frame management, queue replay overhead, depth resets and screen flashes |
| `world`, `fog`, `actors`, `tiles` | World surfaces, fog pass, Gouraud polygons, and tiles, lines and points |
| `light`, `fogsample` | Lightmap and fog map sampling |
| `lookup`, `stage`, `register` | Texture lookup, preparation and registration including eviction |
| `color`, `back`, `depth` | DirectDraw colour fill, back-buffer lock and unlock, and depth fill |
| `setup`, `begin`, `end` | Remaining pass setup, CIF RenderBegin and RenderEnd |
| `state`, `prim`, `flip` | CIF state changes, primitive submission and DirectDraw presentation (flip or blit) |

Each `CIFDrv submit` line breaks down one category over the same interval.
`small` covers triangle lists of one or two triangles, `large` covers
longer lists and `strip` covers strips. Together they account for `prim`.
`bind` measures texture selection and `state` covers other state calls.
`end` measures RenderEnd. `register` measures the CIF TextureReg call
inside texture registration. These measurements reuse the timestamps above.
Do not add them to the frame total.

`calls` and `verts` are totals for the interval. `ticksPerFrame` is the
average cost per frame and `peak` is the longest single call in ticks.
`CIFDrv batches` counts list submissions avoided by merging during replay.
`rgbBytes` counts staged RGB bytes including alignment and `dynamicBytes`
is the subset from realtime, changed or parametric textures. These are
interval totals, independent of whether the upload succeeds.
`reusedBlocks` counts VRAM transfers to replacement uploads, including
those that later fail registration. `sharedPoints` counts base vertices
reused within a facet. `skippedStates` counts overwritten writes removed during recording.
`depthQuads` counts successful mid-frame quad resets and `nativeTiles`
counts tiles accepted as quads. All counters reset at the interval boundary.

`CIFDrv workload` reports the number of recorded tile lists and tiles
in the interval. `tilePrimTicksPerFrame` measures their share of `prim`,
including any failed native attempts. Tile preparation remains in `tiles`.
`emptyFog` counts visible world rings omitted because the entire clipped
overlay was transparent black. `dynamicP8Bytes` is the part of
`dynamicBytes` produced from paletted textures, including alignment.
The workload counters cover the whole interval. The older frame line
shows geometry counts from a single frame.

`CIFDrv gaps` splits `outside` into average ticks per frame according to
the next timed entry. `lock` is the interval leading up to the next frame.
`world`, `actors` and `tiles` precede their respective draw callbacks.
`other` includes frame housekeeping and profiling output. A gap before
a callback does not identify the engine routine that consumed the time.

Long calls can include driver work and hardware waits. The counter cannot
separate the two.

The `presented` and `flipfail` counters cover both presentation modes.
An unsupported blit followed by a successful flip counts as one presentation.

Nested calls charge only the innermost category. Sum all fields in the
table for a full frame. Divide by the timestamp frequency in MHz for
microseconds. Driver calls can include waits. These timings include counter
overhead and use unserialized RDTSC, so compare repeated runs with profiling
off before drawing conclusions about small differences. Emulated ticks
describe the guest, not host CPU usage or physical Rage Pro performance.
