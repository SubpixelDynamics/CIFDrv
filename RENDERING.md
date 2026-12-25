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
While recording, triangle fans expand directly into the unused tail of
the frame vertex array. FlushBatch commits the pending range before any
tile, strip or depth reset. Growth can relocate the array, so recording
uses offsets and replay constructs the pointer lists after recording ends.
Replay can combine adjacent triangle lists up to the vertex pool limit.
A strip, a state change or a depth reset ends the group. Blend and depth
setters submit only changed values while the cached pair is valid. After
an error, the next setter submits both values again. Replay stops after the
last queued vertex. A trailing depth reset would start an empty pass, and
the next frame clears depth before drawing.

Untextured overlays disable sampling but can keep a pinned texture
selected. Re-enabling the same texture then needs one state write.
Unlock detaches the handle before processing pending uploads.

`UseVisibilityCulling` filters triangle pointers during replay. It leaves
the recorded vertices and draw order intact. The filter needs normal
depth writes, a less-than-or-equal depth comparison, an opaque blend
and an enabled texture without masking. It bypasses tiles, strips, fog
overlays, reversed depth, missing depth buffers and depth quad mode.

The filter tracks up to four large opaque triangles in the current
depth pass. It drops a triangle only if all three vertices lie at least
two pixels inside one occluder and more than eight depth units behind
its farthest vertex. A separate test rejects triangles whose coordinates
on either axis all lie within 3/16 pixel of the same integer. This assumes
half-integer pixel centres and allows a quarter pixel for vertex snapping.
Triangle area alone never determines visibility. The feature defaults to
off because testing every eligible triangle costs CPU time.

Recording drops an overwritten scalar state only when there is no
intervening primitive or depth reset. The surviving writes retain their
order. Tile packets own four corners per tile. By default, each tile
replays with the six triangle pointers 0, 1, 2, 0, 2, 3. The optional
native quad path falls back to triangles for the rest of the frame if
CIF rejects the selection or list. A driver can accept an operation
and still render it incorrectly.

With `UseDepthQuad=0`, replay skips a depth reset if all preceding draws
since the clear explicitly disabled depth writes. It can also omit the
last reset if only near-plane HUD tiles remain, every corner has zero
depth, the comparison is LEQUAL and depth is not reversed. Unknown state
keeps the reset. A recorded state change after the boundary still runs.
The profiler reports successful skips separately for each case.

`UseDepthRanges` can avoid the first mid-frame RenderEnd, depth clear
and RenderBegin. It requires a working depth buffer with normal depth
direction and `UseDepthQuad=0`. The first scene must occupy depths
64640 through 65535. Subtracting 1024 from the next scene places its
farthest vertex at 64511 or closer. This integer translation preserves
depth differences and leaves screen tiles at zero in front.

The renderer restores the translated prefix and uses a normal clear
if it encounters near geometry below 2048, a strip, an unsupported
depth comparison, an equality test near the clear value or a tile
with varying depth. Later resets use the normal path. The frame owns
the translated vertices and consumes them once. At a successful join
the renderer skips unchanged initial states unless the visibility
filter needs those writes to reconstruct its state.

`UseDepthQuad` affects only recorded mid-frame resets. It draws two
triangles with the depth comparison set to always, depth writes enabled
and source and destination blend factors zero and one. A rejected state
or draw falls back to RenderEnd and a DirectDraw depth clear. The recorder
invalidates draw state at every reset. The first pass always clears depth
through DirectDraw. `EarlyColorClear` requests the colour fill after staged
textures are processed in Lock. In flip mode, a pending or unknown
flip status defers the clear. The early request omits DDBLT_WAIT.
BeginPass uses the usual blocking fill if necessary and still checks
for surface restoration before replay.

Within a multi-polygon facet, the base pass can reuse a projected and
shaded vertex when two polygons reference the same engine point. The
32-slot table checks pointer identity and resets for each facet. Near-plane
intersections bypass it. A light floor of 100 skips base lighting samples.

World surfaces, actors and UI tiles restore each P8 channel from the
texture's `MaxColor` after VQ or RGB palette expansion. For actors and
tiles, multiply the clamped light or tint by each channel maximum.
A missing maximum or a zero channel keeps the full 255 range. Alpha and
the separate fog overlay retain their original values.
Disabling `VQModulate` bypasses vertex colour on VQ textures.

For opaque and masked P8 surfaces with an RGBA7 lightmap, double the
light intensity after applying the light floor. If a visible vertex then
exceeds 255, draw the polygon twice at half intensity, adding the second
pass with ONE and ONE. This preserves interpolation across bright areas
at the cost of an extra draw. Restore opaque blending before the next
polygon. Translucent, modulated and highlighted surfaces keep their
original blend intensity.

With `UseAdaptiveLighting=1`, opaque lightmapped polygons covering at
least 1,024 square pixels get one extra lightmap sample at the mean of
their clipped screen vertices. Recover map coordinates from the summed
perspective attributes. If any corrected channel differs from the mean
vertex colour by at least 16, emit a fan around that point. The two extra
triangles leave the outer edges unchanged. Masked and blended surfaces
keep the original fan. `WorldGamma` uses a 256-entry curve with linear
interpolation, computed on mode setup. A value of 100 bypasses it.

`UseDetailTextures=1` draws the engine's detail map after the opaque
base and before fog. Reuse the projected fan with equal depth testing
and no depth writes. The layer fades from full strength at 96 view-space
units to zero at 380. DSTCLR and INVSRCALPHA multiply the destination by
`1 + fade * (detail - 0.5)`, leaving mid-grey neutral. If the detail map
is unavailable, the base still draws. The log reports cumulative
`refined` and `detail` polygon counts when either option is active.

Draw all base polygons of a facet before its fog overlay. Defer the
fog state change until the first visible ring with a nonzero RGBA
component. Fog uses ONE and INVSRCALPHA with depth writes disabled.
Nonzero RGB adds light even at zero alpha. Black with nonzero alpha
darkens the destination. Both cases must draw.

The two passes visit polygons in the same order. Up to 512 vertices can reuse projected geometry
and texture coordinates within that facet. Fog uses its own pan and scale.
Polygons crossing the near plane or exceeding the scratch space use the
regular projection path. Both paths clip to the viewport after shading.

For masked actors, fog tests equal depth against the surviving base fragments.
For actor fog, reuse the projected base ring before screen clipping.
The clipping routine must leave its input unchanged. Tiles use the original
UV span on each unclipped axis and adjust only the clipped axes.

## Texture lifetime

Tests on Rage Pro with CIF 4.10.1.2640 found that registration succeeded with
host pointers even when the resulting texture rendered incorrectly. The
same data in DirectDraw video memory sampled correctly. Keep each registered
texture's storage alive until it is unregistered.

An equal-size animated RGB replacement keeps the cache object, lookup
link, VRAM block and budget charge after rendering ends. The driver still
unregisters the old texture before any write and registers the new data
after upload. If CIF refuses to unregister the old handle, leave
its contents and cache entry intact. Once CIF releases the handle, the
cache removes the entry and frees its block on lock or registration failure. VQ textures
and palette-backed entries stay on their existing paths.

* Stage misses on the CPU during a frame. Register outside RenderBegin and
  RenderEnd. A first draw may have to wait for the next frame.
* Use the shared video memory arena for display-format textures. VQ index
  maps can use individual DirectDraw texture surfaces or the shared arena.
  Keep the palette and its codebook alive for the registration's lifetime.
* UT and Deus Ex precaching checks at most 64 eligible cache misses between
  renderer locks. Speculative uploads may bring total usage up to half the
  smaller of the arena size and configured budget. Draws retain the full
  budget and evict unused prefetched entries first.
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
When an ordinary mip chain ends early, average each 2x2 group in the
previous converted level. Duplicate samples on a one-texel axis. For a
masked upload, average the visible texels only and retain coverage when
at least half the group is visible. Keep supplied mip levels unchanged.

The cache can retain up to four released RGB staging buffers totalling
at most 256 KiB in system memory. Reuse requires an exact size match. Converted texels
overwrite the old contents and each level clears its alignment padding.
These buffers never alias a registered VRAM block. The last packed palette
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
`bind` measures selecting a texture. `unbind` measures clearing the selection
before releasing cached textures. Older builds included both in `bind`.
`state` covers other state calls.
`end` measures all timed RenderEnd calls. `reset` is the subset spent
ending a pass for a depth clear. Subtract its ticks from `end` to estimate
the cost of the final RenderEnd. An absent `reset` line means zero calls.
`register` measures the CIF TextureReg call
inside texture registration. These measurements reuse the timestamps above.
Do not add them to the frame total.

Each `CIFDrv pass` line groups primitive submissions by their original
source. `world` covers surfaces, `actors` covers Gouraud polygons,
`fog` covers fog overlays, `tiles` includes text and menus, and `depth`
covers depth quads. A list containing more than one source counts once
under `mixed`. Remaining primitives appear under `other`. The renderer
keeps the original batching and reuses the primitive timestamps.
`largeCalls`, `largeVerts` and `largeTicksPerFrame` are the subset for
lists with more than six vertices. Per-frame averages round down.
`RGB cache entries refreshed` counts completed in-place cache updates.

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
With early clearing enabled, `earlyFills` counts accepted requests and
`deferredFills` counts frames that need the usual clear in BeginPass.
The workload counters cover the whole interval. The older frame line
shows geometry counts from a single frame.

`CIFDrv depth ranges` counts successful joins, fallbacks and redundant
state writes avoided at a join. `CIFDrv reuse` counts reused RGB buffers,
consecutive tiles that reused state and texture scale, and constant
light or fog neighbourhoods that skipped bilinear interpolation.

`CIFDrv visibility` appears when profiling records eligible triangles.
`tested` counts those triangles, `hidden` counts depth rejections and
`noSamples` counts triangles that missed pixel centres. The two rejection
counts are disjoint. The filter runs inside `frame`, before `prim`.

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
