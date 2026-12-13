---
name: shader-tagging
description: 在模拟器里实现"运行时给着色器打标记、按键即生效、落盘后可跨平台复用"的机制（本项目里就是 5=保持平面 / 6=强制偏移）。用于把某个着色器排除或纳入某条渲染效果（立体偏移、后处理、深度处理等），而无需改代码。包含数据结构、按键交互、OSD 读数、接管线的方式、可移植键与全部已知陷阱。
---

# 着色器运行时标记机制（tagging）

目标：用户在游戏里一边看画面，一边把某个着色器"点掉"或"点名"，立刻看到结果；规则写进文本文件，
下次启动继续有效；拷到别的平台（同源码编译）不需要重做。

本项目里的具体形态：`5` = 这个顶点着色器**不要**偏移（gate），`6` = 这个像素着色器**要**偏移（opt-in）。

## 1. 数据结构

两组**只存键的集合**，各对应一个文件：

| 集合 | 含义 | 文件 |
|---|---|---|
| `gates` | 顶点着色器：不要应用该效果 | `<psp>/hunt/<GAMEID>/gates.txt` |
| `psStereo` | 像素着色器：强制应用该效果 | `<psp>/hunt/<GAMEID>/ps_stereo.txt` |
| `vsStereo` | 顶点着色器：强制应用该效果（粒度更细） | `<psp>/hunt/<GAMEID>/vs_stereo.txt` |
| `psFlat` | 像素着色器：即使顶点着色器要偏移，这一个也保持平面 | `<psp>/hunt/<GAMEID>/ps_flat.txt` |
| `psSig` | 像素着色器 + **绘制状态签名**：只让这一种画法保持平面 | `<psp>/hunt/<GAMEID>/ps_sig.txt` |
| `psSigStereo` | 像素着色器 + 绘制状态签名：只让这一种画法强制偏移 | `<psp>/hunt/<GAMEID>/ps_sig_stereo.txt` |

存盘格式：纯文本，一行一个 16 位十六进制键，无表头无注释。空文件 = 空集合（不是错误）。

目录在 memstick 的 `PSP/hunt/` 下，和 `SAVEDATA`、`SYSTEM` 这些并列，每个游戏一个以 DiscID 命名的子目录
（没有 DiscID 时用 `none`）。键只对产生它的那个游戏有意义，分目录才不会让第二个游戏的规则覆盖第一个。

```cpp
static std::string GameSuffix() {
	const std::string id = g_paramSFO.GetDiscID();
	return id.empty() ? std::string("none") : id;
}

static Path HuntDir() { return GetSysDirectory(DIRECTORY_PSP) / "hunt" / GameSuffix(); }
static Path GatesPath() { return HuntDir() / "gates.txt"; }

// 惰性加载：每个进程只读一次，用 loaded 标志守住
static void LoadIds(const Path &path, bool *loaded, std::vector<uint64_t> *list, const char *what) {
	if (*loaded) return;
	*loaded = true;
	std::string text;
	if (!File::ReadTextFileToString(path, &text)) return;
	// 逐行 strtoull(line.c_str(), nullptr, 16)
}

static void SaveIds(const Path &path, const std::vector<uint64_t> &list) {
	File::CreateFullPath(path.NaivePath());   // 注意：传目录，不要传文件路径
	std::string text;
	for (uint64_t id : list) text += StringFromFormat("%016llX\n", (unsigned long long)id);
	File::WriteStringToFile(true, text, path);   // 失败要 WARN，不要静默
}
```

**切换语义**（不是"设置取真"）：

```cpp
static bool ToggleId(std::vector<uint64_t> *list, uint64_t key) {
	auto it = std::find(list->begin(), list->end(), key);
	if (it == list->end()) { list->push_back(key); return true; }   // 加入，返回 true
	list->erase(it);                                                // 已存在则删除
	return false;
}
```

查表：

```cpp
bool GateVs(uint64_t vsId) {
	LoadIds(GatesPath(), &gatesLoaded, &gates, "gated vertex shaders");
	return std::find(gates.begin(), gates.end(), PortableVSKey(vsId)) != gates.end();
}
```

## 2. 键必须可移植（最容易做错的一步）

**不要直接存着色器 ID 的原始值**。位域 ID 里混着"本机 GPU 能力 / 驱动 workaround"的位，
同一个 draw 在两台设备上会算出不同的 ID，规则就跨不了平台。

做法：定义一份设备位掩码，**存盘和查表都用同一个变换**。

```cpp
// 顶点：这些位来自 GPU 能力而非游戏状态
static constexpr uint64_t VS_BIT_DEVICE_MASK =
	VS_BIT_FS_MINMAX_DISCARD | VS_BIT_FS_DEPTH_CLAMP | VS_BIT_LIGHT_UBERSHADER |
	VS_BIT_VERTEX_RANGE_CULLING | VS_BIT_SCREEN_LINEAR;

// 像素：纹理 clamp、blend/logic op 替换、stencil→alpha、framebuffer fetch、厂商 workaround
static constexpr uint64_t FS_BIT_DEVICE_MASK = ...;

static inline uint64_t PortableVSKey(uint64_t id) { return id & ~VS_BIT_DEVICE_MASK; }
static inline uint64_t PortableFSKey(uint64_t id) { return id & ~FS_BIT_DEVICE_MASK; }
```

原则：

- **只保留游戏状态**（through/HW、UV 生成、光照、混合、alpha test、深度测试…）；
- 凡是 `gstate_c.Use(GPU_USE_*)` 或 device caps 决定的位，全部剔掉；
- 若目标模拟器的着色器是游戏自带的（哈希可算），直接用**着色器二进制哈希**做键，
  天然跨平台，不需要掩码。

## 3. 按键与 OSD

按键（数字键盘也要映射，避免依赖键盘布局）：

| 键 | 作用 |
|---|---|
| `0` | 开关覆盖层；打开时**不选中任何着色器**（画面不变） |
| `1` / `2` | 前/后轮询；到头回绕并让轮次 `R` +1 |
| `3` | dump 选中着色器的源码/反汇编到 `<hunt>/<vs\|ps>_<key>.glsl/.txt` |
| `4` | 在顶点 / 像素之间切换 |
| `5` | 顶点：加入/移出 `gates`（保持平面） |
| `6` | 像素：加入/移出 `psStereo`（强制应用）；在 `9` 的遍历模式里则是"把当前这一种 draw 强制偏移" |
| `7` | 顶点：加入/移出 `vsStereo`（强制应用，粒度比 `6` 细） |
| `8` | 像素：加入/移出 `psFlat`（保持平面）；在 `9` 的遍历模式里则是"把当前这一种 draw 保持平面" |
| `9` | 像素：进入/退出**draw 遍历模式**（同 PS 的每一种 draw 状态依次被跳过，`1`/`2` 切换） |

优先级（后判定者胜）：`psSig` > `psFlat` > `vsStereo` > `psStereo` > 默认判据（透视/2D）。

### 状态签名（`9` 键）

着色器这一层有时分不开：文字和粒子共用同一个 PS，一个该动、一个该平。它们能分的是**绘制状态**：

```
签名 = 混合方程 | 源混合因子 | 目标混合因子 | 深度测试 | 深度写入 | 深度比较 | 剔除 | 贴图格式 | alpha test
```

`9` 的做法不是"抓最近的样本"（那样同一个 PS 每帧都画的两批永远只会命中后画的那一批），而是**遍历**：

1. 按 `9` 进入遍历模式，标签显示 `| WALK 1/3 vs01A2 1A2C00F1`；
2. 当前选中的那种 draw **被跳过不画**，所以画面上会少一样东西——一眼就能确认"是不是它"；
3. 按 `1`/`2` 换下一种，直到消失的正是要保平的那个；
4. 按 `8` 把这一种 draw 标成平面（标签出现 `FLAT`），或按 `6` 把它拉进偏移（标签出现 `STEREO`）；
5. 再按 `9` 退出遍历。

两个方向用的是同一把键（`vs` + `ps` + 状态签名），所以能"同一个 PS 里，文字保持平面、粒子强制偏移"。
两条规则互斥：给某个 draw 加了 `ps_sig_stereo.txt` 就把 `ps_sig.txt` 里的同一条删掉，反之亦然。
注意 `5` 的 gate 是在**编译期**把顶点着色器里的偏移代码删掉，所以被 gate 的 VS 上，按 `6` 不会有效果，
要先按 `5` 取消 gate。

列表由 `Skip()` 收集（每个 draw 必经此处），并且**用上一帧的列表做本帧的判定**：当前帧边判定边收集到
另一份列表，下一帧开头交换。这一点是必须的——如果本帧收集的列表就用来判定，那么"判定某个 draw"总是
发生"把该 draw 记进列表"之前，索引永远落在列表末尾之外，任何 draw 都不会被跳过（这就是最初的实现
看起来"skip 完全不生效"的原因）。用上一帧的列表同时解决了另一个问题：列表里只会是画面上真的在画的
东西，不会是用户早已离开的场景留下的状态。

`Skip()` 必须**每个 draw 都调用一次**，不能只在重建 pipeline 时调用：文字和粒子只差贴图时
pipeline 是同一个，第二次 draw 根本不会走到"重建 pipeline"那段代码，于是从来没被跳过。

`1`/`2` 在非遍历模式下仍然是切换着色器，互不冲突。

同一着色器同时在"要"和"不要"两个列表里时，加入新列表会把旧列表里的同名键删掉，避免自相矛盾。

OSD 单行标签，格式固定：

```
HUNT <VS|PS> <i>/<n> R<round> id=<16 hex>[ GATE][ STEREO] SKIP
```

- `GATE` / `STEREO` 表示"该键在对应集合里"；
- `SKIP` 表示**当前选中的这个着色器被排除绘制**——这是定位手段，但也意味着
  "选中时效果消失"是正常的，验证效果要在不选中它的状态下看。

实现要点：

- 列表每次打开/轮询都重新从 `gpu->DebugGetShaderIDs(type)` 取（游戏会随时编译新着色器）；
- 选中索引超出范围时钳到最后一个；
- 键值从 `DebugGetShaderIDs` 拿到的是**8 字节原始数据**，不是文本，用 memcpy 取 64 位。

## 4. 接到渲染管线（两个钩子）

**钩子 A：让"不要应用"生效（gate）**
在计算顶点着色器 ID 的地方清掉对应功能位，这样会编译出不带该效果代码的变体：

```cpp
if (id.Bit(VS_BIT_SIMPLE_STEREO) && (!useHWTransform || ShaderHunt::GateVs(id.ToUint64()))) {
	id.SetBit(VS_BIT_SIMPLE_STEREO, false);
}
```

**钩子 B：让"强制应用"生效（opt-in）**
在每个 draw 决定 uniform 的地方查像素着色器白名单；命中就给真实参数，否则给 0：

```cpp
const bool hwTransform = lastVSID_.Bit(VS_BIT_USE_HW_TRANSFORM);
const bool psWantsStereo = ShaderHunt::PsWantsStereo(lastFSID_.ToUint64());
StereoUpdateUniforms(&uniforms_->ub_vr, hwTransform, psWantsStereo);
dirty |= DIRTY_BASE_UNIFORMS;   // 必须每次 draw 都推，不能只在"值变化"时推
```

两条钩子的分工：**A 决定着色器里有没有这段代码，B 决定这次 draw 的参数是不是 0**。
只做 A 会导致"取消标记后要重编译"，只做 B 会导致"某些路径压根没代码"。

## 5. 陷阱清单（按踩过的顺序）

1. **`CreateFullPath` 传了文件路径** → 生成一个同名*目录*，之后写文件全部失败，
   而且 OSD 上标记还在（因为内存里已生效），极难发现。传目录，并在写失败时打 WARN。
2. **0 字节文件是正常的**，表示集合为空；不要据此判断"没生成"。
3. **文件只在进程启动时读一次**：手工改文件必须重启；用按键改是即时生效。
4. **目录必须先存在**：只拷文件过去时，目标机器的 `hunt/<GAMEID>` 目录要手工建好。
5. **规则必须按游戏隔离**：不同游戏命中同一个键会互相影响，共用一个文件时后一个游戏的写入
   会覆盖前一个。按 DiscID 分目录（本项目做法），键就只对它自己的游戏生效。
6. **键依赖代码里的位布局**：以后增删 ID 位会让旧规则全部失效（方向是"不生效"，不会乱套）。
7. **`5` 只作用于顶点着色器**、**`6` 只作用于像素着色器**，按错模式要给出提示（写日志/OSD）。
8. **要确认效果是否真的送出去**，在 OSD 上给出"这个着色器有没有该功能位"的状态位
   （例如 `SB1/SB0`），否则用户只能靠肉眼猜；调试完再把它去掉。
9. **调试显示要分层**：常驻的只有"选中/标记"状态；"这一帧最后一个 draw 用了什么"这类
   每帧变化的信息没必要常驻，排查完就删。

## 6. 移植到其它模拟器

| 环节 | 需要换成什么 |
|---|---|
| 键 | 有游戏着色器二进制的（Yuzu/Eden 系）：直接用它做键；自己生成着色器的：按第 2 节掩码 |
| 枚举 | 后端的 "列出已编译着色器 + 取源码/反汇编" 接口 |
| 钩子 A | 在"是否生成该效果代码"的判定处查集合 |
| 钩子 B | 在每 draw 的 uniform/push constant 更新处查集合 |
| 交互 | 应用层的按键回调 + 一行文本覆盖层即可，不需要改后端 |

## 7. 验收

- 按 `0` 后能看到形如 `HUNT VS 3/12 R0 id=... GATE SKIP` 的一行；
- 按 `5`/`6` 后：OSD 标记出现、文件内容立刻变化（非 0 字节）、画面即时变化；
- 再按一次：标记消失、文件回到空（或少了那一行）、画面恢复；
- 重启后标记仍生效；
- 把文件拷到同源码编译的其它平台：无需重新标记即生效。