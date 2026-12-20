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

## VQT sidecars

UVQConv writes a 20-byte header followed by 256 codebook entries and the
mip index maps. Each entry contains four 16-bit texels. Each byte in a map
selects a 2 by 2 block. The on-disk tag 1tqv indicates RGB565 codebook
words. The loader converts older 0tqv RGB1555 words on input. Keep the
codebook format independent of the framebuffer pixel format.
