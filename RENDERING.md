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

Draw all base polygons of a facet before its fog overlay. Both passes walk
the same polygons in order. Up to 512 vertices can reuse projected geometry
and texture coordinates within that facet. Fog uses its own pan and scale.
Polygons crossing the near plane or exceeding the scratch space use the
regular projection path. Both paths clip to the viewport after shading.

## Texture lifetime

Tests on Rage Pro with CIF 4.10.1.2640 found that registration succeeded with
host pointers even when the resulting texture rendered incorrectly. The
same data in DirectDraw video memory sampled correctly. Keep each registered
texture's storage alive until it is unregistered.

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

The `presented` and `flipfail` counters cover both presentation modes.
An unsupported blit followed by a successful flip counts as one presentation.

Nested calls charge only the innermost category. Sum all fields in the
table for a full frame. Divide by the timestamp frequency in MHz for
microseconds. Driver calls can include waits. These timings include counter
overhead and use unserialized RDTSC, so compare repeated runs with profiling
off before drawing conclusions about small differences. Emulated ticks
describe the guest, not host CPU usage or physical Rage Pro performance.
