# 引擎特性测试场景

本目录存放 Blender 程序化生成的特性测试 GLB。每个文件都是自包含的
`vk_renderer --model` 资产：网格、PNG 贴图、相机、`KHR_lights_punctual`
光源（以及动画场景的动画片段）全部内嵌，不依赖 `.vkrscene`。

生成脚本是唯一真源：`tools/feature_scene/generate.py`。

| 文件 | 用途 |
| --- | --- |
| `materials.glb` | PBR 材质、贴图、alpha、双面、清漆、透射近似、自发光、无光照材质 |
| `geometry.glb` | 平滑/平面法线、负缩放镜像、实例共享、嵌套变换、多材质网格、细几何 |
| `lighting.glb` | 方向光、点光、聚光、范围衰减、40 灯超簇回退；Cluster A/B 对比 |
| `shadows_post.glb` | 三级级联阴影、Bloom、AO、曝光/ACES、细栅栏（TAA） |
| `animation.glb` | 单个 `FeatureLoop` 动画片段：平移/旋转/缩放/嵌套钟摆 |
| `reference/` | 人工审阅过的参考截图（1280×720，`--no-taa --capture`） |

## 快速开始

```powershell
# 交互查看（F1 切 UI，Animation 窗口按 Play 播放动画，C 切 FPS 相机）
.\build\win-clang-debug\vk_renderer.exe --model assets/feature_test/materials.glb
.\build\win-clang-debug\vk_renderer.exe --model assets/feature_test/lighting.glb --no-clustered-lights

# 单张无 UI 截图（截图写到当前目录的 screenshot_ui_0.ppm）
.\build\win-clang-debug\vk_renderer.exe --model assets/feature_test/materials.glb `
  --no-ui --frames 40 --capture --no-taa --debug-view 2
```

批量截图（自动转换 PPM → PNG，默认输出到 `build/feature_shots/`）：

```powershell
.\tools\feature_scene\capture.ps1
.\tools\feature_scene\capture.ps1 -Only materials,geometry,lighting,shadows_post_cascades,animation_t1
```

重新生成、结构校验：

```powershell
& 'D:\Programs\Blender\blender.exe' --background --factory-startup `
  --python tools/feature_scene/generate.py -- --out assets/feature_test
python tools/feature_scene\validate.py --dir assets/feature_test
```

CMake 检测到 Python 时，`ctest` 会自动运行同一校验（测试名 `vkr_feature_assets`）。

`generate.py` 可选 `--only <scene...>`、`--save-blend --blend-dir <dir>`；
`.blend` 默认不入库，需要手工编辑时再生成。

## 测试矩阵

### `materials.glb`

| 编号 | 内容 | 期望与检查方式 |
| --- | --- | --- |
| M01 | 5×5 金属度×粗糙度球阵：列 metallic `0 / .25 / .5 / .75 / 1`，行 roughness 从前到后 `0.05 → 1.0` | `--debug-view 3` 应按列变亮（metallic）；`--debug-view 4` 应按行变化（roughness）；主视图反射从锐利到模糊 |
| M02 | 5 个深色介质球，specular factor `0 / .25 / .5 / .75 / 1` | 高光由完全消失到完整增强，`KHR_materials_specular` |
| M03 | 3 个深红球，clearcoat weight `0.3 / 0.7 / 1.0`，coat roughness `.03 / .18 / .50` | 清漆高光加宽，`KHR_materials_clearcoat` |
| M04 | 透射玻璃球 + 单面/双面弯曲薄壳 | 玻璃走透射近似（alpha blend，非真实折射）；单面壳背面剔除，双面壳可见内壁；`KHR_materials_transmission/ior` |
| M05 | 带倒角方块：PNG 棋盘基色 + 切线空间法线 + 打包 ORM（AO/粗糙度/金属度） | `--debug-view 1..4` 分别看到基色、法线扰动、金属度格、粗糙度/AO 纹路；ORM 合并为一张图 |
| M06 | 法线贴图球 | 法线细节清晰、无接缝；`--debug-view 2` 最易检查 |
| M07 | Alpha Mask 镂空卡片（圆环/菱形） | 透出后方背板，硬边裁切；`doubleSided` |
| M08 | 两张重叠的 Alpha Blend 渐变条纹片 | 叠加混色、无深度写入；用于观察混合排序 |
| M09 | `KHR_materials_unlit` 金色圆环 | 不受光照/阴影影响，颜色恒定 |
| M10 | 自发光贴图面板，`emissiveStrength = 8` | 图案自发光并产生 Bloom 光晕 |

`--debug-view 1` 基色、`2` 世界法线、`3` 金属度、`4` 粗糙度。

### `geometry.glb`

| 编号 | 内容 | 期望 |
| --- | --- | --- |
| G01 | 平滑球 / 16 段平面着色球 / 方块 | 平滑球无面片感，平面球和方块保持硬边 |
| G02 | 拉伸的 `F` 与其 `scale.x = -1` 副本 | 两个 F 均完整、法线与背面剔除正常（镜像由负行列式处理） |
| G03 | 12 个 Suzanne 节点共享同一个 mesh | 引擎只上传/存储一份几何，实例各自变换；GLB 中该 mesh 被 12 个节点引用 |
| G04 | 5 级父子链，每级局部平移 + 绕 Y 旋转 | 链沿弧线弯曲上升，父变换正确传播 |
| G05 | 27 个小方块合并为一个网格、4 个材质槽 | 单个 mesh 拆成 4 个 primitive，颜色分布正确 |
| G06 | 11 根 14 mm 细条栅栏 + 3 个 36 mm 小方块 | 细几何不消失、不闪烁；测试剔除包围盒与光栅化精度 |

### `lighting.glb`

共 51 盏 `KHR_lights_punctual` 光源：**1 directional + 47 point + 3 spot**。

| 编号 | 内容 | 期望 |
| --- | --- | --- |
| Sun_Dim | 弱方向光 | 提供基础明暗和淡阴影，让局部光主导画面 |
| L03 | 3 盏聚光（暖/冷/粉）照向三块哑光背板，内外锥 `13/26`、`9/21`、`17/32°` | 光斑中心到边缘平滑衰减；锥外无漏光 |
| L02 | 6 盏红/橙/黄绿/绿/青/紫点光，range 5.2 | 白球和地面出现对应颜色的高光与环境染色 |
| L04 | 绿色点光 range 3.5 m；白柱距离 `0.8 / 1.6 / 2.4 / 3.2 / 4.0 m` | 亮度按平方反比衰减，最后一根柱子超出 range 后基本不受光 |
| L05 | 40 盏点光集中在一根 0.28 m 半径 × 0.95 m 高的螺旋灯柱上，range 1.1 m | 影响球共同覆盖同一批 cluster 单元，单 cluster 必然超过 32 盏灯，触发 sentinel 全量遍历回退；灯柱应保持完整彩色点光 |

**Cluster A/B**：同一相机分别运行默认与 `--no-clustered-lights`，预期逐像素一致
（当前参考截图在 1280×720 下 diff 为 0）。该场景同时用于发现 spot cone-AABB
剔除的边界错误。

### `shadows_post.glb`

相机近裁剪面设为 2.5 m，使前排测试台落入 cascade 0、走廊中段落入 cascade 1、
远端落入 cascade 2。

| 编号 | 内容 | 期望与检查方式 |
| --- | --- | --- |
| S01 | 沿 y = 3.2 → 20 m 布置的 10 根方柱、偏移顶块、球和薄鳍片 | 三级级联均出现正确阴影、无接缝/漂浮；`--debug-view 6` 三等分面板（红=级联0、绿=1、蓝=2）都应有几何 |
| P01 | 5 块 HDR 自发光板，强度 `2 / 4 / 8 / 16 / 32` | 从左到右 Bloom 逐渐增强；色相准确 |
| P02 | 灰色 Π 形桥、双柱、夹缝球、台阶 | 窄缝与接触处 AO 变暗（可用 UI 关闭 AO 对比） |
| P03 | 8 级线性灰阶 + 6 个高饱和色块 | 暗部可辨、亮部不过曝；ACES 下色块色相正常 |
| P04 | 12 mm 细竖条栅栏 | 静态下可检查 TAA 是否改善细条闪烁；批处理截图带 `--no-taa`，交互模式直接观察 |

### `animation.glb`

单个 glTF 动画片段 **`FeatureLoop`**，4.0 s @ 30 fps，121 个采样（LINEAR）：

| 编号 | 通道 | 运动 |
| --- | --- | --- |
| A01 | `A01_TranslateSphere` translation | 金色球在搁板上左右匀速往返（-0.8 m ↔ +0.8 m），首尾无缝 |
| A02 | `A02_RotateTorus` rotation | 倾斜 65° 的金环绕世界 Z 匀速旋转 360° |
| A03 | `A03_ScaleSphere` scale | 青色清漆球缩放 `1.0 → 1.34 → 1.0 → 0.66 → 1.0` |
| A04 | `A04_PendulumPivot` rotation + 子节点 `Arm`/`Bob` | 枢轴 ±38° 正弦摆动，摆杆和摆球无独立动画，仅靠父子层级跟随 |

用法：

```powershell
# 静态姿势（viewer 默认暂停动画，--anim-time 设定采样时刻）
vk_renderer.exe --model assets/feature_test/animation.glb --anim-time 0
vk_renderer.exe --model assets/feature_test/animation.glb --anim-time 1
# 实时播放：在 UI 的 Animation 窗口按 Play（循环默认开启）
```

`reference/animation_t0..t3.png` 对应 `--anim-time 0/1/2/3`，可对照参考截图检查
四个阶段：往返位置、金环朝向、缩放大小和钟摆左右极值。

## glTF 光源导入约定

- 读取 `KHR_lights_punctual` 的 `directional` / `point` / `spot`，挂到实例化后的节点实体
  上，组件直接复用 `DirectionalLight` / `PointLight` / `SpotLight`，因此 Inspector
  可直接编辑，`RenderSync` 无需特殊分支。
- 点光、聚光位置/朝向由节点 `WorldTransform` 驱动，节点动画同样生效；聚光沿局部 `-Z`。
- 方向光从节点世界朝向换算为现有方位角/仰角（`+Z` 为指向光源方向），只在 prefab
  实例化时换算一次，因此动画方向光暂不支持。
- `range` 缺失时使用 `kDefaultLocalLightRangeMeters = 20 m`，避免引擎裁剪/聚簇缺少边界。
- `DirectionalLight` 组件没有颜色字段，方向光的 glTF `color` 目前被忽略；本目录所有
  Sun 均为白色。
- Prefab 自带光源不写入 `.vkrscene`，重新加载时由 GLB 重新创建，不会重复。

## 已知边界（不作为失败项）

- 透射（M04）是加载器近似处理：`transmissionFactor >= 0.9` 的不透明材质转为 alpha blend
  且不透明度乘 0.35，没有折射/吸收。
- 局部点光/聚光没有阴影；M04/M08 的 alpha blend 采用 CPU 排序的透明队列，没有逐像素
  OIT。
- 动态物体与透明没有逐物体 motion vector，TAA 下运动球/环可能轻微拖影。
- 本目录贴图一律为 PNG；未引入 KTX2/BasisU/BC7/ASTC。单层 PNG 由引擎在加载时自动
  生成 mip。
- Blender 导出器会给出 ORM 图像被多个节点引用以及 `use_nodes` 弃用的提示，属于预期
  警告。

## 参考截图说明

`reference/` 由 `tools/feature_scene/capture.ps1` 的同一组参数生成，固定为
`--no-ui --capture --no-taa --frames 40`（需要 TAA 时交互查看）。材质调试视图关闭了
光照与后处理；`shadows_post_cascades.png` 为 `--debug-view 6`。参考图用于人工比对
画面回归，不作为逐像素自动门禁。
