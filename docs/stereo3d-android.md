# Android 立体 3D：Dolphin 实现研究与 PPSSPP 落地方案

本文记录 PPSSPP 安卓端立体 3D（SBS / 上下 / 红蓝）功能的调研结论与里程碑计划。
参考实现是 `dolphin-master/`（同一工作区内的 Dolphin 源码）。

## 1. 结论摘要

1. Dolphin 的立体 3D 在几何阶段把两只眼分开：在 **投影之后、光栅化之前** 给 clip-space 的 x
   加上一个与 `w` 成正比、由会聚面偏置的偏移，再用 `gl_Layer` / multiview 把左右眼写进同一张
   两层（array）framebuffer。之后所有 framebuffer、EFB copy、纹理采样、输出合成都是按层处理。
2. 核心公式（`Source/Core/VideoCommon/GeometryShaderGen.cpp:230-241`）：

   ```hlsl
   hoffset = (eye == 0) ? cstereo.x : cstereo.y;   // ±stereo_depth，NDC 单位
   f.pos.x += hoffset * (f.pos.w - cstereo.z);     // cstereo.z = convergence（w 单位）
   ```

   除以 `w` 后是 `x_ndc += hoffset * (1 - convergence / w)`：会聚面零视差，近处出屏、远处入屏，
   视差随深度线性变化。分离度是 **NDC（屏幕比例）单位**，与分辨率、游戏世界单位无关。
3. PPSSPP 已有单遍双眼渲染的完整底座（`GPU_USE_SINGLE_PASS_STEREO` + Vulkan multiview + 两层
   framebuffer + `StereoToMono` 输出），但双眼偏移用的是 **视空间固定 IPD**，没有会聚面控制，
   观感是整幅画面后移。需要把偏移改成 Dolphin 的 clip-space 形式，再补参数、UI、2D 规则与验证。

## 2. Dolphin 的实现

### 2.1 参数模型

- `StereoMode`：`Off / SideBySide / TopAndBottom / Anaglyph / QuadBuffer / Passive`
  （`VideoConfig.h:33-41`）。
- 默认值（`Core/Config/GraphicsSettings.cpp:177-188`）：`StereoDepth = 20`、`StereoConvergence = 20`、
  `StereoConvergencePercentage = 100`。
- 单位换算（`VideoConfig.cpp:169-176`）：`stereo_depth = 20 * 100 * 0.00001 = 0.02`（NDC），
  `stereo_convergence = 20 * 100 * 0.01 = 20`（w 单位）。
- 投影矩阵 `m[14] = -1`（`VertexShaderManager.cpp:47-75`），因此 `w = -z_view`，即 w 就是到相机的
  距离（游戏单位）。

### 2.2 双眼一次画完

- 立体模式下 EFB 颜色/深度纹理为两层 `Texture_2DArray`
  （`FramebufferManager.cpp:148-165`）。
- 几何着色器 `invocations = 2`（GS instancing）或循环两次，每次按 `eye` 计算偏移并写
  `gl_Layer = eye`（`GeometryShaderGen.cpp:230-241`、`:342-353`）。
- 片元着色器用 `gl_Layer` / `layer` 选择当前眼，EFB copy、深度、纹理采样都按层取
  （`PixelShaderGen.cpp:956-969`）。
- 因此所有依赖屏幕结果的效果（EFB copy、模糊、景深、RTT）天然按眼处理，右眼不会读到左眼结果。

### 2.3 2D / 正交投影

`GeometryShaderManager.cpp:47-67`：投影类型是 `Orthographic` 时把 `stereoparams[0..1]` 直接置 0。
HUD、菜单、2D 元素因此零视差。这是 Dolphin 处理 UI 的方式，不需要额外的遮罩。

### 2.4 输出合成

`Present.cpp:874-904`：

- SideBySide / TopAndBottom：`ConvertStereoRectangle()` 得到左右（或上下）两个目标矩形，
  再对 layer 0 / layer 1 各 blit 一次（`Present.cpp:394-430`）。
- Anaglyph / Passive：后处理采样两层合成（`PostProcessing.cpp:1009-1023`）。
- QuadBuffer：GL 下分别切换左右后缓冲。

### 2.5 安卓侧门槛

`SettingsFragmentPresenter.kt:1782-1796`：桌面 GL ≥ 3.2，或 GLES ≥ 3.1 且带
`GL_ANDROID_extension_pack_es31a`（几何着色器能力），否则不显示立体菜单。
原因是一次 draw call 必须同时产生两层输出，否则要把整帧重放两遍。

## 3. PPSSPP 现有底座

| 环节 | 代码 | 说明 |
|---|---|---|
| 特性开关 | `GPU/Vulkan/GPU_Vulkan.cpp:236-247` | `bStereoRendering && multiViewSupported` → `GPU_USE_SINGLE_PASS_STEREO` + `GPU_USE_SIMPLE_STEREO_PERSPECTIVE` |
| 两层 framebuffer | `GPU/Common/FramebufferManagerCommon.cpp:4281-4287` | `GetFramebufferLayers()` 返回 2 |
| multiview 渲染 | `Common/GPU/Vulkan/VulkanRenderManager.cpp:1229-1234` | framebuffer `numLayers > 1` → render pass 加 `MULTIVIEW` |
| 逐眼采样 | `GPU/Common/FragmentShaderGenerator.cpp:45-56`、`Common/GPU/ShaderWriter.cpp:427-429` | 纹理/framebuffer 以 `sampler2DArray` 绑定，索引 `gl_ViewIndex` |
| 2D 层 | `GPU/Common/Draw2D.cpp:221-224` | Draw2D 也带 `FS_AUTO_STEREO` |
| 输出合成 | `GPU/Common/PresentationCommon.cpp:1174-1274`、`assets/shaders/stereo_sbs.fsh` | `StereoToMono` 后处理采样两层 |
| 配置 | `Core/Config.cpp:996-998` | `StereoRendering`（PER_GAME）+ `StereoToMonoShader`，默认 `RedBlue` |
| UI | `UI/DeveloperSettingsPages.cpp:552-576` | 在开发者选项，`multiViewSupported` 才显示 |

### 3.1 现有双眼偏移

`GPU/Common/VertexShaderGenerator.cpp:549-574`：

```hlsl
vec4 viewPos = vec4(mul(vec4(worldpos, 1.0), u_view).xyz, 1.0);
if (useSimpleStereo && !VR) {
  viewPos.x += (UnitsPerMeter * 0.065 * 0.5) * float(gl_ViewIndex * 2 - 1);
}
vec4 outPos = mul(u_proj, viewPos);
```

问题：

1. 偏移在投影之前（视空间 IPD），零视差面固定在无穷远，没有会聚面。
2. 单位是游戏世界单位，受 `UnitsPerMeter` 与每游戏世界尺度影响，无法跨游戏一致。
3. 没有分离度/会聚度可调、没有换眼。

### 3.2 已覆盖与未覆盖

- `through` 模式（`!useHWTransform`，`VertexShaderGenerator.cpp:513-531`）把顶点直接当 clip 坐标，
  不加偏移 —— HUD/纯 2D 天然零视差，与 Dolphin 的正交归零一致。
- spline/bezier：CPU 细分后走 through，`w` 已压平，拿不到深度视差。
- 用户后处理链：拆半输出（SideBySide / TopAndBottom）时逐眼各跑一遍，末趟直接写进该眼那半幅的
  `postEyeFramebuffers_`，最后两次 1:1 blit 摆进左右（或上下）两半；只在半屏内部合成的 shader
  （RedBlue 这类）和 `usePreviousFrame` 的链仍整体跳过，因为前者要在一次 fragment 里混合两眼、
  后者要两只眼各一套历史帧。
- 后处理滤镜的 UI 门槛（`DisplayLayoutScreen.cpp` 的 `postShadersAvailable`）：原来立体一开整行禁用，
  现在只在合成型 shader 或"跳过缓冲效果"时禁用，否则用户没法在立体下加滤镜。
- 后端：只有 Vulkan 的 `multiViewSupported` 为 true；GLES/Metal 为 false。

## 4. 差距分析

| 维度 | Dolphin | PPSSPP 现状 | 目标 |
|---|---|---|---|
| 偏移位置 | proj 之后 clip space | proj 之前 view space | 改到 clip space |
| 分离度单位 | NDC | 世界单位 | NDC |
| 会聚面 | 可调 | 无 | 可调 |
| 换眼 | 有 | 非 VR 无 | 有 |
| 输出模式 | SBS/TAB/红蓝/QuadBuffer | SBS/红蓝 | 补 TAB，默认 SBS |
| 2D 规则 | 正交归零 | through 归零 | 保持 + 逐游戏门控 |
| UI | 图形设置 | 开发者选项 | 移到图形设置 |

## 5. 设计决策

1. **偏移公式**：在 `outPos = mul(u_proj, viewPos)` 之后加

   ```hlsl
   float eyeSign = float(gl_ViewIndex) * 2.0 - 1.0;   // -1 左，+1 右
   outPos.x += eyeSign * u_stereo.x * (outPos.w - u_stereo.y);
   ```

   `u_stereo.x` = 每眼 NDC 分离度，`u_stereo.y` = 会聚面对应的 w。
2. **会聚度单位**：配置层用“深度分数 0–1”（0 = 近裁面，1 = 远裁面），CPU 端用当前
   `gstate.projMatrix` 反解出 `w_conv` 后上传。这样用户不需要按游戏调世界单位。
   实现时需按 PSP 行向量约定核对符号（`z_clip = M22*z + M32`，`w = -z`）。
3. **2D**：through 模式不加偏移；透视矩阵绘制的世界空间 HUD 通过 compat 开关逐游戏处理。
4. **后端**：一期只做 Vulkan（multiview）。GLES 整帧重放两遍代价过高，二期再评估。
5. **VR 路径不动**：`GPU_USE_VIRTUAL_REALITY` + `u_proj_lens` / `u_viewR` 保持原样。

## 6. 里程碑计划

### M1 配置与 UI

- `Core/Config.h` / `Config.cpp`：新增 `fStereoSeparation`（NDC，默认 0.02）、
  `fStereoConvergence`（0–1 深度分数，默认 0.5）、`bStereoSwapEyes`，全部 `PER_GAME`。
- `UI/Settings/GraphicsPage.cpp`：`multiViewSupported` 时显示 “Stereo rendering” 区域，
  含开关、分离度、会聚度、换眼；保留开发者入口。
- 验收：设置能保存、能实时生效（改完不重启），非 Vulkan 设备不显示。

### M2 双眼偏移数学与 uniform

- `GPU/Common/VertexShaderGenerator.cpp`：非 VR 分支改为 clip-space 偏移（公式见 §5）。
- uniform：复用 `UB_VS_VR` 的 padding 或新增 `UB_VS_STEREO`，同步
  `GPU/Vulkan/ShaderManagerVulkan.h`（`BaseBufferSize`）与 `GPU/Common/ShaderUniforms.*`。
- CPU 端由 `gstate.projMatrix` 计算 `w_conv`。
- 验收：会聚面附近左右眼重合，视差随分离度线性变化；VR 路径无变化。

### M3 输出模式

- 新增 `TopAndBottom` 的 `StereoToMono` 着色器与 `assets/shaders/defaultshaders.ini` 条目。
- 默认 `sStereoToMonoShader` 改为 `SideBySide`（3D 显示器的常见用法）。
- 换眼：`u_stereo.x` 取反。
- 验收：SBS 左右两半内容不同且各自正确；TAB 上下正确。

### M4 2D/HUD 与逐游戏门控

- 增加 compat 开关（世界空间 HUD 不加偏移/固定深度），按游戏 ID 配置。
- 验收：HUD 零视差，2D 游戏不劣化。

### M5 效果链路与性能

- 核查离屏目标是否都用 `GetFramebufferLayers()`；立体下后处理链的处理方式。
- 目标机型 60fps；给出内部分辨率建议与显存提示。
- 验收：带 RTT/bloom 的游戏两眼各自正确；帧时间不翻倍到慢动作。

### M6 验证

- 单元测试：偏移公式与 `w_conv` 反解。
- frametests：SBS 输出左右两半不同、HUD 零视差。
- `python test.py -g --graphics=software` 无非立体回归。
- 注意：改 shader 生成需确认是否要 bump `SHADER_CACHE_VERSION`（`GPU/Common/ShaderCommon.h`，GL/Vulkan/Metal 共用）。

## 7. 风险

- **Shader 缓存**：生成文本变化但 ID 不变时，磁盘缓存可能复用旧二进制，需要确认或 bump 版本。
- **VR 回归**：VR 与平面立体共用 `VS_BIT_SIMPLE_STEREO` 与 multiview，改动必须只影响非 VR 分支。
- **性能**：两层颜色/深度约翻倍带宽，低端机可能掉帧。
- **存档**：只加配置项，不涉及序列化状态，无兼容性影响。
- **上游合并**：通用逻辑只做最小改动，游戏特例走 compat/门控。

## 8. 实施状态

| 里程碑 | 状态 | 说明 |
|---|---|---|
| M1 配置与 UI | 完成 | `Core/Config.h`、`Core/Config.cpp`、`UI/Settings/GraphicsPage.cpp` |
| M2 偏移数学 | 完成，已编译 | `GPU/Common/VertexShaderGenerator.cpp`、`ShaderUniforms.*`、`GPU/Vulkan/ShaderManagerVulkan.*` |
| M3 输出模式 | 完成，已编译 | `assets/shaders/stereo_tab.fsh`、`defaultshaders.ini`、默认改为 `SideBySide` |
| M4 2D/HUD 门控 | 部分完成 | through 模式与正交投影已自动零视差；世界空间 HUD 的逐游戏开关需要目标游戏后再加 |
| M5 效果链路与性能 | 部分完成 | 静态核查：所有游戏 VFB 都用 `GetFramebufferLayers()`；读回临时 FBO 为单层（`FramebufferManagerCommon.cpp:2864`），仅影响 CPU 读回。掉帧实测未做 |
| M6 验证 | 部分完成 | `UnitTest.exe all` 通过（115 tests）；frametests 与真机待验证 |
| M7 立体 UI | 完成 | `g_Config.bStereoUI`、`ScreenManager::BeginUIView/EndUIView`、`UIContext::SetViewRect`、`EmuScreen::renderUI`、`UIScreen::render`、触摸映射 |
| M8 副屏 UI | 完成 | 副屏在画完游戏后，把游戏屏之外的 UI 层按每眼一份再画一遍（全宽 SBS，scissor 与矩阵同挤）；菜单的蓝色背景由 `BackgroundScreen`、暂停菜单的蒙版由 `Screen::renderOutputOverlay()` 补上；游戏屏自己的触摸/OSD 不搬过去 |

### 启用方式

1. 后端选 Vulkan（`multiViewSupported` 为 true 才会显示设置）。
2. Graphics 设置 → “Stereoscopic 3D” → 打开 “Stereo rendering”。
3. 输出模式在开发者选项的 “Stereo display shader”（`SideBySide` / `TopAndBottom` / `RedBlue`）。
4. 分离度 0.02 约等于 4% 屏宽的总视差（对齐 Dolphin 默认）；会聚度是会聚面到相机的距离（clip w 单位，默认 100）。
5. 想让菜单、OSD、触控按钮也进两眼（戴 AR 眼镜时调整分离/会聚）时，勾选同区域的
   “Stereo UI (one copy per eye)”。游戏输出到眼镜那块屏时，掌机上是普通菜单，眼镜里是每眼一份（见下文 M8）。

### UI 立体输出

游戏画面是 SBS，但 UI 默认只画一份、跨在两眼中间，戴上眼镜无法融合，也就没法在游戏里调设置。
立体 UI 把界面也按每眼画一遍：

- 配置：`g_Config.bStereoUI`（全局，`Core/Config.cpp` 的 `StereoUI`），图形设置 Stereoscopic 3D
  区域内勾选；`UI/NativeApp.cpp` 每帧按它决定 UI 视图数（需 `bStereoRendering`、Vulkan
  `multiViewSupported`、非 VR）。
- 绘制：`ScreenManager::BeginUIView()` 把整块 UI 挤进本眼那半幅（`toEye * ortho`，`toEye` 只在 dp 空间
  做缩放+平移），不动 viewport；`UIContext::SetViewRect()` 让 scissor 收在本眼视图内并按同样的比例缩放
  （逻辑像素坐标，由渲染管理器统一处理显示旋转）。`EmuScreen::renderUI()` 与 `UIScreen::render()` 按视图
  数各画一遍，所以游戏内菜单、设置页、游戏浏览器、OSD 都是每眼一份。布局只做一次，两眼共用。
- 纸板 VR 是例外：每眼矩形是竖的，游戏画面只按**眼宽**铺、上下留黑边，所以 UI 也用同一个缩放系数铺到
  眼宽并上下居中（`keepEyeAspect`，由 `CalculateStereoUIViews()` 给出），而不是拉满眼高——拉满需要两个
  轴不同比例，字会被横向压扁，背景封面图也会被拉成竖的。
- 输入：`ScreenManager::ProcessInputEvent()` 把触摸按所在半边反算（减偏移、除以同样的挤压比例），两半都能点。
- 限制：只拆左右（SBS）和上下（TAB）两种。`RedBlue` 这类把两眼合成一张图的 shader 例外：没有两半可拆，
  UI 仍是原位的一份（0 深度，盒子里的菜单不该有视差），但改走假红蓝的配色：`thin3d` 新增
  `FS_COLOR_2D_ANAGLYPH` / `FS_TEXTURE_COLOR_2D_ANAGLYPH` 两个 preset，按 `stereo_red_blue.fsh` 的算法
  把像素变成 `(gray, gray*GreenLevel, gray)`（`ColorPreservation`/`GreenLevel` 默认 0.5，写死在 preset 里，
  因为 preset shader 不声明 uniform）。开关是 `UIContext::SetAnaglyphUI()`，由 `ScreenManager::Render`
  在整段 UI 绘制前后打开/关闭。后端无 multiview 或 VR 模式下退回普通配色。

### 输出到 AR 眼镜（外接显示器）

眼镜插上后系统通常只是把手机画面镜像过去，app 里看到的仍旧是一块屏，SBS 会被整体缩进眼镜面板。
要真正铺满，必须让游戏画面输出到眼镜那块**独立显示输出**上（Azahar 的 "把眼镜设置为上屏" 是同一件事）：

- Graphics → **External display** 选 "Show the game"（默认值，需要 Vulkan 或 OpenGL；`app-android.cpp:635`）。
  安卓侧由 `ExternalDisplayPresentation` 建 `Presentation`，经 `NativeApp.addOutput()` 变成
  `OutputRole::Game` 的 swapchain，`EmuScreen::UpdateGameOutput()` 把游戏渲染到它自己的分辨率上。
- **Choose the display**（`SystemNotification::PICK_EXTERNAL_DISPLAY`）弹出副屏列表，忽略
  `PpssppActivity.whyNotATv()` 的自动判断，让用户直接点名。选择存在 SharedPreferences
  `ppsspp_displays/externalDisplayId`，-1 表示自动。
- 自动挑选在没有屏能过 `whyNotATv()` 时，会退一步接受"仅因为不上报 EDID 产品信息"被拒的屏
  （`isUnidentifiedScreen()`），AR 眼镜正属于这类；内置副屏和虚拟屏仍然不会被选中。
- 配套：勾 "Stereo UI" 让菜单也是 SBS；勾 "全宽 SBS" 让每眼占满半幅。眼镜按中线对半切，所以
  输出表面是 16:9 时每半正好 8:9，被眼镜拉回 16:9。

### 实测踩到的两个坑

1. **UI 没变成 SBS**：第一版在 `StereoscopicUIViews()` 里要求 `g_display.rotation == ROTATE_0`，
   而安卓 Vulkan 走 pre-rotation 时 `g_display.rotation` 常是 `ROTATE_90`，于是每帧直接退回单份 UI。
   改成在投影里做眼视图分割（视野压缩发生在旋转之前），viewport/scissor 都不用动，任何旋转下都对。
2. **全宽 SBS 没效果 / 眼镜里画面缩在中间**：一开始只改拟合宽高比（480×272 → 960×272），而
   `CalculateDisplayOutputRect()` 在 “Stretch display” 打开时会忽略宽高比，选项静默失效；改成 32:9
   横向排布后，AR 眼镜把每一半当作一整眼图像，纵向留黑边导致画面缩在眼睛中间。现在全宽模式直接
   `rc_ = frame`：两眼各占整幅输出、铺满、不留黑边，眼镜拉伸每半幅到眼睛后比例正好。
3. **UI 的宽度**：UI 视图矩形由 `StereoscopicUIViews()`（`UI/NativeApp.cpp`）算出来，和游戏画面用同一
   套布局（半宽 SBS 就是那条 16:9 居中的画面，全宽 SBS 就是整屏两半），`BeginUIView()` 把整块 UI 按同样
   的比例挤进这半幅、不再重新排版，所以每眼的 UI 和该眼画面同大小、同位置，眼镜拉伸每半幅后 UI 也回到
   手机上的尺寸。第一版在 clip 空间做挤压+平移（`ortho * squeeze * rot_matrix`），平移量的语义是 dp 而
   不是 clip，两眼不对称；现在改成 dp 空间的 `toEye * ortho`，两眼只差一个偏移。

### 副屏上的 UI（M8）

目标：戴眼镜时也能看到暂停菜单，好在游戏里调分离度。

做法：`ScreenManager::Render()` 先把"要画的屏幕"（`layers`，栈顶在前，最后一个是背景屏）收一次，供主屏和副屏
共用；副屏循环在 `renderOutput()`（画游戏）之后，把 `layers` 里除游戏屏之外的层再画一遍，每眼一份：把整块 dp
空间的 UI 用 `toEye = translate(eye.x) * scale(1/eyes, 1)` 挤进左/右半边，和游戏画面的挤压方式一致，眼镜拉回后
就是正常大小。立体没开时只画一份、不挤（`g_Config.bStereoRendering` 决定 1 还是 2 眼）。

- **游戏屏自己的 UI 不画到副屏**：`EmuScreen` 的触摸按键、OSD 不该盖在眼镜里的游戏画面上。判定用
  `renderRole() & CAN_BE_BACKGROUND`（游戏屏），**不能**用"最后一个 layer"——菜单状态下最后一个 layer 是
  `BackgroundScreen`（就是那层蓝色动态背景），按位置跳过会把背景整层丢掉。
- **scissor 必须跟矩阵一起挤**：`UIContext::ActivateTopScissor()` 的裁剪框由 `SetViewRect()` 算，所以每眼推
  `toEye * ortho` 时必须同时 `SetViewRect(该眼那半幅, 主屏像素)`。只推矩阵、viewRect 留整幅，每个 `PushScissor`
  （滚动视图、面板）的裁剪框 x 是几何的 2 倍：左眼丢掉菜单右侧、右眼丢掉左侧，看起来像"内容随机缺失"。
  循环结束后要 `SetViewRect(Bounds())` 复位，否则主屏会被裁成半屏。
- **暂停菜单的深蓝蒙版**：那层不是背景图，是 `EmuScreen::darken()`（`GetBackgroundColorWithAlpha()` 0.72 alpha）。
  副屏上游戏画面来自 `renderOutput()`（只有 `CopyDisplayToOutput`），`render()` 又整个不调，所以蒙版要由新钩子
  `Screen::renderOutputOverlay()` 在画完画面、画菜单层之前补上（`EmuScreen` 实现为调 `darken()`）。
- **同一帧把同一批屏幕画两遍**：带内部平滑状态的动画（`MovingBackground`）每帧会被推进两次，看着略快；
  其余状态（布局、视图）重复渲染是幂等的。
- 之前 1.0.10 的失败归因是错的：那次"副屏一画 UI，眼镜就缩成中间一条"其实是 `Play on this screen` 把
  `iExternalDisplay` 改成了 MIRROR（游戏没搬到副屏，眼镜只是系统镜像），和画不画 UI 无关。
- **外接输出一律全宽**：`RunPostshaderPasses()` 里
  `fullWidthStereo = useStereo && (bStereoFullWidth || hasOutputOverride_)`。眼镜/电视这种输出，两半就是两只眼，
  半幅里再压一个 16:9 只会让画面缩在眼睛中间；"全宽 SBS" 这个开关现在只决定掌机自己那份。
- **主屏在大屏上时 UI 只画一份**：`NativeApp.cpp` 的 `StereoscopicUIViews()` 在存在 `OutputRole::Game` 输出时
  直接返回 1。游戏已经在眼镜上时，掌机这块屏只剩菜单，分成左右两半反而不能读。

### Play on this screen 与副屏选择器

`g_Config.iExternalDisplay` 是全局 `CfgFlag::DEFAULT`，`Play on this screen` 按钮会把它置成
`MIRROR` 并立刻存盘，之后 `PpssppActivity.updateExternalDisplay()` 的
`"1".equals(queryConfig("externalDisplayOutput"))` 门槛就不放行，选哪块副屏都不会建输出，
眼镜退化成系统镜像——看起来和"全宽 SBS 失效"一模一样，且与立体代码无关。

更糟的是 `GraphicsPage.cpp` 里 External display 这一行 `.Visible(!SYSPROP_EXTERNAL_DISPLAY_BLOCKED)`，
AYN 这类设备上被 `isExternalDisplayBlocked()` 隐藏，用户没有入口改回来。

现在的处理：

- 选择器里点任意一块屏，都会经 `sendMessageFromJava("external_display_show_game")` →
  `UIMessage::EXTERNAL_DISPLAY_SHOW_GAME` 把设置改回 `SHOW_GAME` 并存盘，所以选择器成了唯一需要入口。
- 门槛不通过时 `updateExternalDisplay()` 会打一行
  `Not showing the game on a second display: needs the Vulkan backend and ...`，`Displays:` 之外又多一条可查的。
- 后端不是 Vulkan 时选择器开头直接 toast 说明，不再静默无事发生
  （`queryConfig("externalDisplaySupported")`）。

### 外接输出掉帧（未解决）

副屏 swapchain 试过 `MAILBOX`/`IMMEDIATE` present（想让它不参与帧节拍），结果在眼镜上副屏直接拿不到画面：
游戏回到掌机、眼镜变成系统镜像，全宽 SBS 也就无从谈起。已回退成和主 swapchain 一样的 `FIFO`
（`VulkanRenderManager::InitExtraSwapchain`），显示恢复正确。掉帧原因仍未定位，下次不要再动 present 模式，
而是给副屏那一趟 pass 加计时日志，用数字判断是填充率还是 vsync。

M2 的公式落地为：`outPos.x += float(gl_ViewIndex * 2 - 1) * u_stereoX * (outPos.w - u_stereoY)`，
`u_stereoX` 为每眼 NDC 分离度（换眼时取反），`u_stereoY` 为会聚面的 clip w，
也就是 `u_stereoY = fStereoConvergence`，一个**距离**（clip w 单位，w 基本就是视距）。

这和 Eden 的做法一致（`edensrc/shader_recompiler/ir_opt/stereo_vertex_pass.cpp:3537`：
`ratio = convergence * inv_w`、`remaining = 1 - ratio`，偏移 `separation * remaining`），
即 `x_ndc += sep * (1 - conv / w)`：会聚面处视差为 0，无穷远处视差趋于 `sep`，中间线性插值。
好处是调节会聚度等于把零视差平面在整条深度上平移，任何游戏都能明显看出来。

**踩过的三个坑**：

- 早先写成 `w = m14 / (t + m10)`、并用 `m[11] < -0.5` 判透视。那套公式只在矩阵按 OpenGL 的列向量
  布局存放时成立；PSP 的 GE 是行向量布局，4x4 里 `m[11]`/`m[14]` 的角色互换，反解出的会聚面是错的深度。
  现在判据只看"z_clip 和 w 都与 z 有关"（`|m[11]|`、`|m[14]|` 非 0），正交/through 模式仍然自动跳过
  （它们的 w 恒为 1，套用距离公式会把 HUD 撕开）。
- 把会聚度当成 0..1 的深度比例、再从投影矩阵反解 w，会让部分游戏的可调范围挤在一小段里，怎么调都没变化。
  现在直接用距离，范围 0.1..5000，默认 100，单位是 w（视距）。
- 分离度写进 UBO 后只在"变化"时才 push，一旦某次写了没 push 成功，缓冲区里已经是新值，之后再也不 push，
  GPU 就永远停在旧值。现在立体分支每次 draw 都推一遍 base 块（1.0.16）。

`StereoUpdateUniforms()` 在值变化时打一行
`Stereo: separation ..., convergence ... (proj m10 m11 m14)`，用它确认设置有没有真的到 GPU。

### 分离度和收敛度的存读

分离度、收敛度、换眼、全宽都是 `CfgFlag::PER_GAME`。但 PPSSPP 的"逐游戏"有个前提：**游戏得先有自己的
配置文件**（`PSP/SYSTEM/<游戏ID>.ini`，`Config::IsGameSpecific()` 为真）。没有这个文件时
`Config::Save()` 会把这些设置写进全局 `ppsspp.ini`，下一个游戏读到同一个值——表现就是"改一次，所有游戏共享"。

为此在两条设置上挂了 `OnChanged(&OnStereoSettingChanged)`：游戏运行中改这两个值，会先
`Config::EnsureGameConfig()`（建空文件 + 切到 game-specific 模式，空文件不会覆盖任何现值），
退出设置页时那一次 `g_Config.Save()` 就把值写进该游戏自己的 ini，并从全局 ini 里跳过它。
主菜单（没有游戏在跑，`PSP_IsInited()` 为假）改的仍然是全局默认值，作为新游戏的起点。

要让一个游戏完全回到全局默认，用暂停菜单里的 "Delete game config"；之后它再改就会重新建一份。