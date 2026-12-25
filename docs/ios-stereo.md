# iOS stereo (Metal) milestone plan

The side-by-side stereo this fork adds exists only on the Vulkan backend. `GPU_USE_SINGLE_PASS_STEREO`
is set in `GPU/Vulkan/GPU_Vulkan.cpp` and drives two-layer framebuffers, `gl_ViewIndex` in the vertex
and fragment generators, and the stereo copy in `PresentationCommon`. iOS builds use Metal only, and
[docs/metal-backend.md](metal-backend.md) records that stereo was deliberately left out of it, so an
iOS build today is a plain mono PPSSPP - the hunt keys toggle their rule files but change nothing on
screen.

The target is an iPhone. The store build already proves the emulator runs there, so nothing below is
about getting PPSSPP itself to work; a build that boots into a game is a precondition, not a test.

This is the plan for bringing the same picture to Metal. Nothing here changes the Vulkan path, so
macOS keeps working stereo as long as it renders with Vulkan (MoltenVK); the two backends share only
`GPU/Common`, and every change there has to keep the mono path intact.

## Progress

| | State | Where |
|---|---|---|
| M0 phone build, open questions | questions answered, `manual_generate_ipa.yml` builds | "What the code says" below |
| M1 flag and uniforms | done | `GPU/Metal/GPU_Metal.mm:182`, `ShaderManagerMetal.mm:91-111` |
| M2 two-layer framebuffers | done | `thin3d_metal.mm:1025-1068` (array textures), `:1293-1305` (sliced reads) |
| M3 render pass layers | works on a device | `MetalRecordedPass::layers`, `renderTargetArrayLength`, view mask at `METAL_VIEW_MASK_BUFFER_INDEX` |
| M4 the stereo picture | works on a device, parallax correct | no generator change needed, see below |
| M5 hunt rules | rule files load; the keys have no iOS input path | `DrawEngineMetal.mm` `BeginFrame`, the `ShaderHunt::Skip` check in `updatePipeline` |
| M6 depth and performance | depth sample wired, unverified; two-layer cost fine on a phone | `GPU_Metal::EndHostFrame`, `SampleSceneDepth` |

The build from `dca5360` (2026-12-25, `v2.0.2-139-gdca5360`) boots on an iPhone with stereo on, plays
several games at an acceptable frame rate, and shows correct parallax; the separation and convergence
settings take effect. The `memstick/PSP/hunt/<GAMEID>/` rules recorded on Windows are found there too,
since that path is backend-independent - the rules load, but nothing on iOS can press `6`, `8`, `9` or
`5`. Hunt is driven by key events and iOS has no keyboard, the same as Android, so a rule can only be
recorded on a desktop today; driving it from the soft keyboard is a separate question, filed under
"what M5 still needs" rather than a gap in the Metal backend.

### Upstream's own Metal stereo, merged 2026-12-24

Upstream 2.0.2 got stereo on Metal too, with layered rendering, so the two implementations met in the
merge of `6b88fce`. What was taken from each:

- **The plumbing is upstream's**: `MetalRenderManager` (recorded pass layers, `renderTargetArrayLength`,
  the multiview view mask), `thin3d_metal.mm` (array textures, layer views, the multiview vertex
  function chosen per pipeline), and the cache version, which is now the shared `SHADER_CACHE_VERSION`
  in `GPU/Common/ShaderCommon.h` (71 here, upstream's 70 plus this fork's extra shader ID bits).
- **The stereo itself is still ours**: `StereoUpdateUniforms` with the separation and convergence,
  `ShaderHunt`'s per-draw keys, and `UB_VS_VR`'s `stereoX`/`stereoY`/`stereoDepth` (144 bytes). Upstream's
  version offsets the two eye views in world space instead, which is a different picture.
- `caps_.multiViewSupported` is upstream's `SupportsAppleFamily(MTLGPUFamilyApple5)` (A12). The Apple4
  gate described in M1 below was our guess and was never verified on a device; upstream tested layered
  rendering and needs Apple5. An older iPhone therefore stays mono, with the setting hidden.

M2 made the textures two-layer but the render passes still bind one slice per pass, so with the flag on
a game draws to layer 0 only and presents the left eye twice. M3 is what the picture needs first.

How M3 and M4 ended up working, in this copy of SPIRV-Cross: with `multiview` on it does not emit
`[[amplification_id]]`. It keeps `gl_ViewIndex` in the vertex shader by smuggling the view index in the
instance index (`spirv_msl.cpp:16046-16058`), writes it out as `render_target_array_index`, and reads it
back in the fragment shader. So the host has to bind a two-word view mask at MSL buffer 24
(`{ firstView, viewCount }`), set `renderTargetArrayLength = 2`, and draw one instance per layer - no
`u_stereoEye` uniform and no generator change. `MetalPipeline::GetPSO` picks a vertex function
translated with multiview whenever the target has more than one layer (or the fragment reads the view
index), which is why every draw in a stereo pass writes both layers.

## Settle these before writing code

Both need a Mac, and both decide the shape of a later milestone:

1. **Does SPIRV-Cross turn `gl_ViewIndex` into MSL?** Metal generates Vulkan GLSL and translates it
   (`Common/GPU/Metal/thin3d_metal.mm:456`, `GPU/Metal/ShaderManagerMetal.mm:31-40`), so the stereo
   code in `VertexShaderGenerator.cpp:566` and `:1020` is already generated for it. If the translation
   emits `[[amplification_id]]`, the generators need no change at all. If it does not, the fallback is a
   `u_stereoEye` uniform that the second pass sets to 1.
2. **Does the scaled depth readback work on Metal?** `ShaderHunt::SampleSceneDepth()` asks for a 24x24
   grid, which goes through `FramebufferManagerCommon::ReadbackDepthbuffer`, and Metal's
   `BlitFramebuffer` refuses to scale (`thin3d_metal.mm:1138-1141`). Unscaled depth readback does work
   (`thin3d_metal.mm:1143-1228`, `MTLBlitOptionDepthFromDepthStencil`). If the scaled path fails, read
   the full size and downsample on the CPU.

### What the code says

1. **No, `gl_ViewIndex` is not a constant in the shader.** `TranslateVulkanGLSLToMSL` leaves `multiview` off
   (`MetalRenderManager.mm:126-138`), so SPIRV-Cross replaces the builtin with the constant 0 ("when not
   running under a multiview render pass, ViewIndex is 0"). Turning it on does not produce
   `[[amplification_id]]` in this copy: it puts the view index in the instance index instead
   (`spirv_msl.cpp:16046-16058`) and the vertex shader writes `render_target_array_index` from it. The
   generators therefore need no change, but the draws have to run once per layer and the view mask has to
   be bound - see the M3/M4 note below. This is also why M2's two-layer framebuffer showed the left eye
   only.
2. **The scaled path doesn't blit.** `ReadbackDepthbuffer` reads the framebuffer directly only at its
   own size; a scaled read draws the depth-download shader into a temp framebuffer and copies that back
   unscaled (`DepthBufferCommon.cpp:190-249`), which is a path Metal already has. What is left to check
   on a device is that the download shader compiles for Metal and gets the depth texture, which is what
   M6 does with `ShaderHunt::SampleSceneDepth()`. Note the extra cost of the two-layer depth texture.

## M0 - A phone build that boots

- `./b-ios.sh` builds the device package, `./b-ios-simulator.sh` the simulator one
  (`CONFIGURATION=Release` for speed). The device script wants `ldid`, `dpkg` and `sudo`; trim those
  steps if unsigned output is all that is needed.
- Install it on the iPhone and get into a game. Only this fork's own build is in question here.
- Answer the two questions above.

Done when: the fork's build boots into a game on an iPhone, and both open questions are answered in
writing in this file.

## M1 - Feature flag and uniforms

- `GPU/Metal/GPU_Metal.mm`: set `GPU_USE_SINGLE_PASS_STEREO | GPU_USE_SIMPLE_STEREO_PERSPECTIVE` when
  the stereo setting is on. The flag name says "single pass"; a two-pass implementation reuses it
  anyway because `GetFramebufferLayers()`, `ShaderId.cpp:98` and `PresentationCommon` all key off it.
  Comment the mismatch.
- `GPU/Metal/ShaderManagerMetal.h:113-114`: add `UB_VS_VR ub_vr_{}` directly after `ub_base_`, with
  the same `static_assert(offsetof(...) == sizeof(UB_VS_FS_Base))` that `ShaderManagerVulkan.cpp:181-182`
  uses, and grow the buffer by `sizeof(UB_VS_VR)` under the flag.
- Call `StereoUpdateUniforms` (`GPU/Common/ShaderUniforms.cpp:282`) from Metal's uniform update, with
  the same arguments the Vulkan backend passes.
- `Common/GPU/Metal/thin3d_metal.mm`: `caps_.multiViewSupported` was hardcoded false, which hid the
  whole feature on iOS: the Stereoscopic 3D section of the graphics settings, `StereoscopicUIViews()`
  and `WantStereoPresentation()` all read that flag, so there was no way to even turn it on. It is now
  `SupportsAppleFamily(MTLGPUFamilyApple5)`, which is where layered rendering starts (see the merge
  section above), and that is what writing `render_target_array_index` from the vertex shader needs.

Done when: with the flag on, the readout still renders correctly and a log line shows the separation
reaching the shader. The picture is still mono at this point.

## M2 - Two-layer framebuffers

- `Common/GPU/Metal/thin3d_metal.mm:1024-1071`: drop `_dbg_assert_(desc.numLayers == 1)`, create
  `MTLTextureType2DArray` colour and depth textures for `numLayers == 2` (MSAA array likewise).
- `MetalFramebuffer` (`:363-413`): replace the hardcoded `layers_ = 1`, and add `allLayersView` plus
  `layerViews[2]`, mirroring Vulkan's `texAllLayersView` / `texLayerViews`.
- `BindFramebufferAsTexture` (`:1266-1279`) ignores its layer argument today; make `Draw::ALL_LAYERS`
  bind the array view and 0/1 bind the slice.
- `BindFramebufferAsRenderTarget` (`:1240-1264`) and `BindFramebufferSamplesAsTexture` (`:1281-1287`)
  need the same treatment.

Done when: a game boots with the flag off, and with the flag on renders from layer 0 only.

## M3 - Render pass layers

- `Common/GPU/Metal/MetalRenderManager.h:99-114`: `MetalRenderPassDesc` gains the layer count.
- `ReplayPass` (`MetalRenderManager.mm:1214-1290`): attachments use the slice views and
  `renderTargetArrayLength = 2` (single pass) or the amplification count (two eyes in one encode).
- `BindRenderPass` / `StartRenderPass` (`:559-582`, `:613-641`) record it, and `MergeSteps`
  (`:1162-1212`) must include the layer in its merge key, or the two eyes' passes get merged.

Done when: with the flag on, one draw writes both layers and both are readable back.

## M4 - The stereo picture

- If M0 question 1 says yes, this milestone is only the render pass work from M3.
- If it says no, generate `u_stereoEye` in the vertex and fragment generators behind a Metal-language
  condition and encode each eye with the sign flipped.
- `PresentationCommon` is shared and should produce the SBS copy unchanged: `WantStereoPresentation`,
  `CalculateStereoUIViews`, `stereoPipeline_`, and `BindSource` with `ALL_LAYERS`
  (`GPU/Common/PresentationCommon.cpp:359-364`, `:247-267`, `:788-815`).

Done when: the picture is two half-width views with correct parallax, and HUD and text stay at screen
depth.

## M5 - Hunt rules on iOS

- The rule files live under `memstick/PSP/hunt/<GAMEID>/` and are backend-independent; this milestone
  is about checking that the keys produce the same effect they do on Windows.
- `6` / `8` on a selected shader (whole PS or VS), the walk inside `9`, and `5` for one draw following
  the scene depth.

Done when: a rule recorded on iOS reproduces on Windows and the other way round, for the same game.
The depth key depends on M0 question 2.

## M6 - Depth and performance

- Implement whichever readback path M0 question 2 pointed at, then check `SampleSceneDepth` gets a
  non-zero `valid` count on a real scene.
- Measure the two-pass cost. A PSP-resolution scene leaves room on any recent iPhone; this milestone
  is what says whether it is enough.
- Bump `SHADER_CACHE_VERSION` in `GPU/Common/ShaderCommon.h`. Enabling the flag adds
  `VS_BIT_SIMPLE_STEREO` to the vertex shader key, and the on-disk caches (OpenGL, Vulkan and Metal
  alike) store raw key bits with nothing to tell the layouts apart. The merge already took it to 71.

Done when: a game with an icon following the scene depth runs at a playable frame rate on the iPhone.

## Risks

- **Pass merging.** The Metal render manager merges passes aggressively; two eyes on two layers must
  not merge into one encode unless the layer count is part of the key.
- **Shader cache.** See M6. Skipping the bump gives shaders precompiled for keys that now mean
  something else.
- **MSAA and depth memoryless.** The depth texture is memoryless in the mono path; a two-layer depth
  texture may not be, and the extra memory is the thing to watch on older devices.
- **Shared code.** Every change under `GPU/Common` is compiled for Vulkan, D3D11, GLES and Metal. Keep
  the stereo branches behind the flag so a mono build never sees them.
