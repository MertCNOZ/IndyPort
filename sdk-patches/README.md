# Local XboxXBERecomp changes

These patches apply to the `sdk` submodule. They are not upstream yet; apply them after cloning:

```
git -C sdk apply ../sdk-patches/0001-xdk5120-layout-guest-affinity-f3-depth.patch
```

- `xdk/5120/layout.toml`: the XDK 5120 data layouts, every value proven from this game (see `xdk5120/`).
- `runtime/kernel/kernel.h`, `threads.cpp`: `kernel::g_guest_affinity`, an opt-in host CPU mask for the threads that
  run guest code. Titles whose own locks assume the Xbox's single CPU race once their threads run in parallel.
- `runtime/app/main.cpp`: F3 (DumpThreads) scans 512 guest stack words instead of 32. Debugging aid.
- `runtime/gpu/d3d12.cpp`: frame captures also list small and XYZRHW draws' vertices as read (index + base vertex),
  the stream 0 header, and save the guest memory around XYZRHW buffers (vb_*.bin). Debugging aid.
- `runtime/xdk/d3d8.cpp`: `XBE_TRACE_VS=<hex>` logs who sets that vertex shader. Debugging aid.
- `runtime/xdk/d3d8.cpp`: `XBE_TRACE_UP`, `XBE_TRACE_ORIGIN` (`cap`: every draw of a captured frame) trace draws with the guest
  stack. Debugging aid.
- `runtime/xdk/dsound.cpp`, `runtime/audio/`: 5.1 output: DirectSound's surround 3D pass (the back pair's share of a voice,
  the distance factors), a six channel mix, XAudio2 with the device's speakers, the `audio_output` setting.
