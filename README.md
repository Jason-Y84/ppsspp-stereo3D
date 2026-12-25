# PPSSPP Stereo 3D

PPSSPP 的立体 3D 版本，基于上游 [PPSSPP](https://github.com/hrydgard/PPSSPP) 2.0.2。

让 PSP 游戏在 3D 显示器、AR 眼镜、VR 头显或普通屏幕上显示真正的双眼立体画面。除立体相关功能外，
模拟器本身与上游版本一致。

## 主要功能

**双眼立体画面**

左右眼在同一帧里一起画完，不需要把画面渲染两遍，所以开立体后的性能损失主要来自显存带宽，
而不是工作量翻倍。PSP 分辨率下多数设备都能跑到满帧。

**四种显示方式**

左右半宽、左右全宽、上下、红蓝。红蓝模式下，普通屏幕加一副红蓝眼镜就能看。

**分离度与会聚度可调**

分离度决定景深的程度：数值越大，前后景的视差越明显，立体感越强，过大时会重影、看着累。
会聚度决定画面往屏幕外弹出的程度：调大，更多物体浮出屏幕；调小，画面退到屏幕后面。分离度按
屏幕比例计算，同一个数值在不同游戏里表现一致。

**立体 UI**

打开后菜单、提示、触控按钮也按每只眼各画一份，戴着眼镜或头显能直接进设置调参数，不用摘下来。

**逐游戏设置**

每个游戏单独保存立体开关和参数。主菜单里改的是新游戏的默认值，游戏里改的只影响该游戏。

**AR 眼镜（Android）**

Xreal、雷鸟这类 AR 眼镜插到手机上时，系统默认只是把手机屏幕镜像过去，眼镜里看到的是同一块
画面缩小后贴在眼前。PPSSPP 可以把游戏画面直接送到眼镜那块屏幕上（图形设置里的
**External display → Show the game**），按左右全宽铺满：左半幅进左眼、右半幅进右眼，
由眼镜完成立体合成，画面是满屏的。

**Shader Hunt**

个别游戏的界面元素（血条、字幕）会跟着镜头一起产生视差，也有些场景里的东西（灯光、贴花、粒子）
被当成平面压住不动。Shader Hunt 能在游戏运行时逐个绘制调整：把该留在屏幕上的压平，把该在场景里
的拉回立体，还能让准星、名字牌跟随它们身后那个表面的深度。规则按游戏保存成文件，可以拷到其他
设备或分享给别人。

## 支持的设备

只有当前后端支持多视图渲染时才会出现立体设置，其他情况下模拟器按普通平面显示运行。

| 平台 | 后端 | 立体 | 说明 |
|---|---|---|---|
| Windows（x64 / Win32） | Vulkan | 支持 | 推荐 |
| Windows | OpenGL | 视驱动 | 需要驱动提供 `GL_OVR_multiview` |
| Windows | Direct3D 11 | 不支持 | 请改用 Vulkan 或 OpenGL |
| Android | Vulkan | 支持 | 推荐 |
| Android | OpenGL ES | 视驱动 | 需要 GLES 3 与 `GL_OVR_multiview2` |
| iOS / iPadOS | Metal | 支持 | A12 及更新的设备（iPhone XS / iPad 第 8 代起） |
| Quest 等一体机 | OpenXR 版 | 支持 | 一体机版走 VR 立体，见下文 |

macOS 上的 Metal 和 MoltenVK 后端代码同样带了立体，但本 fork 目前只构建 iOS 版，没有发布
macOS 构建，需要时请自行编译。

## 使用方法

### 1. 打开立体

设置 → 图形 → **Stereoscopic 3D** → 打开 **Stereo rendering**。

如果找不到这一栏，说明当前后端不支持：Windows 上把后端从 Direct3D 11 换成 Vulkan 或 OpenGL
（OpenGL 需要显卡驱动支持 `GL_OVR_multiview`）；Android 上也可以试 Vulkan 或 OpenGL ES，不行就
更新一次 GPU 驱动；iOS 需要 A12 及更新的设备。

### 2. 选择显示方式

在同一分组里点 **Stereo display mode**：

| 模式 | 适合的设备 |
|---|---|
| `SideBySide` | 左右分屏的 3D 显示器、AR 眼镜（默认） |
| `SideBySideFull` | 眼镜按中线对半切、每只眼占满半幅的场合 |
| `TopAndBottom` | 上下分屏的 3D 显示器或电视 |
| `RedBlue` | 普通屏幕 + 红蓝眼镜 |

### 3. 调分离度和会聚度

| 设置 | 默认 | 范围 | 作用 |
|---|---|---|---|
| Stereo separation | 0.02 | 0 – 0.1 | 景深的程度，越大立体感越强，0.02 约等于屏幕宽度的 2% |
| Stereo convergence | 4.0 | 0.1 – 5000 | 画面弹出屏幕的程度，越大越多物体浮出屏幕 |

先调分离度，调到立体感明显但不重影；再用会聚度决定画面整体往前弹出多少。两个值都实时生效，
不用重启游戏。

除了触屏，也可以用手柄调：安卓和 iOS 上连了手柄时，把焦点移到滑块上，用左右方向键增减数值；
一体机头显版还支持用手柄的扳机键直接拉动滑块，戴着设备就能调。

### 4. 戴着眼镜调设置

勾选 **Stereo UI (one copy per eye)**，菜单、提示、触控按钮都会每只眼各画一份，戴着眼镜或头显
看到的是可以正常融合的界面，调参数不用摘设备。这个开关是全局设置，主菜单里就能打开。

### 5. 左右眼反了

勾选 **Stereo swap eyes**。有的 3D 显示器或眼镜会把左右眼对调，这个开关逐游戏保存。

### 6. 每个游戏单独保存

分离度、会聚度、换眼和立体开关都是逐游戏设置。第一次在游戏里调整时会自动为该游戏建一份配置，
之后改的只写进这个游戏，不影响其他游戏。想让某个游戏回到全局默认值，用暂停菜单里的
**Delete game config**。

## 调参建议

- 分离度从默认 0.02 开始。重影、眼睛累就调小，感觉景深浅就调大。
- 会聚度决定物体弹出屏幕的程度。想让更多东西浮出屏幕就调大，想整体退到屏幕后面就调小。
- 开立体后掉帧，优先降低内部分辨率。立体本身不改渲染分辨率，只是把每帧的颜色和深度各存两份。

## AR 眼镜（Android）

1. 插上眼镜
2. 图形设置 → **External display** → **Show the game**
3. 用 **Choose the display** 直接点名那块屏幕。AR 眼镜常被系统当成普通外设，自动选择会跳过它们
4. 勾上 **Stereo UI**，菜单在眼镜里也是左右分开的

输出会按全宽左右排列，两半就是两只眼，眼镜把每半幅拉回正常比例后就是满屏的立体画面。
注意 **Play on this screen** 会把输出改回镜像，之后眼镜里只剩缩小的一份画面，需要重新执行上面
的第 2 步。

## VR 一体机（OpenXR）

一体机版本（`ppsspp-stereo3D-openxr-<version>.apk`）把游戏画面铺在一块虚拟的巨幕上，巨幕的三个
参数在 VR 设置分组里调整，逐游戏保存：

| 设置 | 默认 | 范围 | 作用 |
|---|---|---|---|
| Big screen size（巨幕尺寸） | 100% | 30 – 300% | 幕布的视觉大小 |
| Big screen distance（巨幕距离） | 4.0 m | 0.5 – 10 m | 幕布到眼睛的距离 |
| Big screen curvature（巨幕曲率） | 100% | 0 – 100% | 0 是平板幕布，100 是环绕的弧面 |

距离拉近、尺寸加大，画面占满视野，沉浸感更强；曲率让幕布两边向观众弯过来，转头看边缘时画面
不会离开视野。三个值都实时生效。

## Shader Hunt

有些游戏的界面元素（血条、字幕、名字牌）用和场景相同的透视矩阵绘制，开立体后会跟着镜头产生
视差，看着像浮在场景里，这类要压回屏幕深度；也有些场景里的东西（灯光、贴花、粒子）用正交矩阵
画，被当成平面留在了屏幕上，这类要拉回立体。Shader Hunt 两种都能调整，改动逐个绘制生效，不用
重启游戏。

打开开关后游戏画面上方显示一行读数，标出当前选中的着色器。键位：

| 键 | 作用 |
|---|---|
| `0` | 显示 / 隐藏读数 |
| `1` / `2` | 上一个 / 下一个着色器（遍历中则是上一个 / 下一个绘制） |
| `3` | 把选中着色器的信息写到文件 |
| `4` | 在顶点 / 像素着色器之间切换 |
| `5` | 让当前绘制跟随它覆盖的那个表面的深度，适合准星、名字牌 |
| `6` | 让选中的像素着色器（遍历中是当前绘制）加入立体 |
| `7` | 让选中的顶点着色器始终加入立体 |
| `8` | 把遍历中的一个绘制压平，固定在屏幕深度 |
| `9` | 进入选中像素着色器的绘制遍历，用 `1` / `2` 逐个查看 |

规则按游戏保存，位置在 PPSSPP 的 PSP 文件夹（内存棒目录，也就是 `SAVEDATA`、`SYSTEM`、`GAME`
所在的那个文件夹）下：

```
PSP/hunt/<游戏ID>/
```

`<游戏ID>` 和 `PSP/SAVEDATA/` 里的文件夹名一致，例如 `PSP/hunt/ULUS10041/`。各平台 PSP 文件夹的
默认位置：

| 平台 | 位置 |
|---|---|
| Windows | `文档\PPSSPP\PSP`（便携版是 exe 目录下的 `memstick\PSP`） |
| Android | 内部存储根目录的 `PSP`（访问受限时在 `Android/data/org.ppsspp.ppsspp/files/PSP`） |
| iOS | 「文件」App → PPSSPP → `PSP` |

文件夹在第一次按规则键时自动创建。设置里改过内存棒目录的话，以改过的目录为准。规则写进文件后
要重新进入游戏才生效；整个 `hunt` 文件夹可以拷到其他设备复用，改错了删掉对应文件即可恢复。

按键操作目前只在 Windows 版本可用。手机和一体机没有数字键，无法在设备上现场录制规则；规则文件
可以从 Windows 拷过去复用。

## 下载与构建

产物按「上游版本 + stereo3D 标记」命名：

| 构建 | 文件名 | 目录 |
|---|---|---|
| Android 普通版 | `ppsspp-stereo3D-android-<version>.apk` | `releases/android/` |
| Android 一体机版（OpenXR） | `ppsspp-stereo3D-openxr-<version>.apk` | `releases/vr/` |
| Windows（x64 + Win32 + assets） | `ppsspp-stereo3D-windows-<version>.zip` | `releases/windows/` |
| iOS（未签名，需自签） | `ppsspp-stereo3D-ios-<version>.ipa` | `releases/ios/` |

自行构建：

- Windows：用 `Windows/PPSSPP.sln`，MSBuild 编译 `PPSSPPWindows`，`x64` 和 `Win32` 各一次
- Android：`gradle :android:assembleNormalDebug`（一体机版是 `:android:assembleVrDebug`），
  需要 `-PANDROID_VERSION_CODE` / `-PANDROID_VERSION_NAME`
- iOS：只能走 CI（`.github/workflows/manual_generate_ipa.yml`），本地产出需要签名配置

各平台的完整命令、依赖和产物位置写在 [AGENTS.md](AGENTS.md) 和 [docs/building.md](docs/building.md)。

## 已知限制

- **Direct3D 11 没有立体**：请改用 Vulkan 或 OpenGL。
- **后处理滤镜**：左右分屏或上下分屏时，用户后处理链会逐眼各跑一遍；红蓝这类要在一次绘制里混合
  两眼的滤镜，和依赖上一帧的滤镜会被跳过。
- **AR 眼镜输出掉帧**：部分 Android 设备上眼镜的独立输出会掉帧，原因尚未定位。
- **Shader Hunt 目前只在 Windows 版本可用**：手机和一体机没有数字键，无法在设备上录制规则；
  规则文件可以从 Windows 拷过去复用。
- **老设备性能**：立体让颜色和深度各存两份，显存带宽紧张的设备可能掉帧，优先降内部分辨率。
- **存档兼容**：只新增了配置项，不影响存档。

## 致谢与许可

- 模拟器本体来自 [PPSSPP](https://github.com/hrydgard/PPSSPP)（Henrik Rydgård 与贡献者）。
  上游的完整发行说明见[上游 README](https://github.com/hrydgard/PPSSPP/blob/master/README.md)。

许可证与上游相同：GPL 2.0 或更新版本。
