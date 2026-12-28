# 天际线 SKYLINE

在浏览器里驾驶一架深灰色双发 F-22A，穿越马特洪峰周边的山谷、冰川和湖泊。项目使用 **Three.js、WebGL 2 和 GLSL** 绘制真实地形，采用带惯性和地形避让的简化飞行模型。场景、操控和渲染都在浏览器内运行，无需后端或地图服务密钥。

## 本地运行

准备 Node.js 20 或更高版本、npm 和支持 WebGL 2 的浏览器。

```bash
git clone https://github.com/LiAsZJU/computer-graphics.git
cd computer-graphics
npm ci
npm run preview
```

打开 [本地预览](http://127.0.0.1:8733/)，拖动环绕战机，滚轮缩放，双击或按 `R` 复位。点击「开始飞行」或按 `Enter` 从马特洪峰东北侧进入飞行，初始海拔 3,450 米，航向约 225°。

在预览页左下角切换起点，也可以直接打开以下地址。

| 起点 | 场景特点 |
| --- | --- |
| [马特洪峰，默认](http://127.0.0.1:8733/) | 迎向主峰，适合观察山脊、岩壁和地形避让 |
| [普拉斯穆兰湖](http://127.0.0.1:8733/?map=placemoulin) | 与马特洪峰共用地形，从湖边进入，适合检查水面反射和林地 |
| [劳特布龙嫩](http://127.0.0.1:8733/?map=lauterbrunnen) | 独立的瑞士峡谷地形，适合测试低空转向和跟随相机 |

运行 `npm run build` 会重新生成 `dist/`，包含网页、打包脚本和全部场景资源。将整个目录部署到静态 HTTP 服务即可。开发时使用 `npm run preview`，直接双击 HTML 无法正常加载地形和模型。

## 飞行操作

| 操作 | 控制 |
| --- | --- |
| 抬头 / 低头 | `W` / `S` 或 ↑ / ↓ |
| 左倾转弯 / 右倾转弯 | `A` / `D` 或 ← / → |
| 加力 | 按住 `Shift` 或「加力」按钮 |
| 桶滚 | `R` 或轻点画布 |
| 切换追尾、座舱、俯视 | 空格 |
| 暂停 / 继续 | `P` |
| 返回预览 | `Enter` |

鼠标或触屏也可以拖动操纵。仪表显示空速（节）、航向（度）、海拔与离地高度（米）。接近山体时系统辅助爬升，接近飞行边界时自动回转。

## 代码从哪里看

三维应用位于 [`preview/`](preview/)。从 [`main.js`](preview/main.js) 的 `preview()` 读起，它根据起点并行加载地形、贴图、天空和战机，再建立场景并绑定输入。

| 开发任务 | 入口 |
| --- | --- |
| 场景初始化、材质、键鼠与触屏输入、仪表 | [`main.js`](preview/main.js) 的 `preview()`、`draw()`、`fly()` |
| 起点、速度、转向手感、避障 | [`flight.js`](preview/flight.js) 的 `launch()`、`steer()`、`advance()` |
| 舵面、相机、双发尾焰 | [`flight.js`](preview/flight.js) 的 `controlSurfaces()`、`follow()`、`burners()` |
| 地形网格、光照、水体、树木 | [`terrain.js`](preview/terrain.js) 的 `landscape()`、`forest()` 及内嵌 GLSL |
| 页面和仪表样式 | [`index.html`](preview/index.html)、[`scene.css`](preview/scene.css) |
| 静态构建 | [`build.mjs`](build.mjs)，使用 esbuild 打包 JavaScript 并复制资源 |

一次飞行帧中，`fly()` 读取输入，`advance()` 更新速度、姿态和位置，并调用地形提供的 `elevation(x, z)` 查询地面高度。舵面、相机、阴影和尾焰读取同一份飞行状态。最后，`draw()` 按相机位置更新地形细节和树木，再渲染画面。

### 地形与坐标

- 场景以米为单位，X 轴向东，Y 轴向上，Z 轴向南。马特洪峰地图覆盖约 **100 × 100 公里**，以瑞士 LV95 坐标 (2617000, 1092000) 为原点，飞离原点 44 公里后触发自动回转。
- [`assets/matterhorn/`](preview/assets/matterhorn/) 存放预处理资源。`alps.bin` 是 2497 × 2497 的 Uint16 高程网格，数值除以 8 得到海拔米数。中心网格间距 5 米，向外围逐渐变稀。修改网格时需要让渲染和 `elevation()` 使用相同的采样坐标与三角形划分。
- 地表融合航拍图、卫星底图和近景岩石纹理。`cover.webp` 的 RGBA 通道依次表示水体、草地、树木和地面高度，用于布置植被、混合材质和估算湖面反射。

### 飞行与机体

- 操纵输入经过死区、响应曲线和临界阻尼处理。转向时保留角速度，倾斜角影响航向变化。平飞约 430 节，加力后逐渐升至 760 节。系统沿航向每隔 20 米采样，预判未来约 3.5 秒的地形。
- [`f22a.glb`](preview/assets/f22a.glb) 包含加厚的机身和机翼、双圆喷口与独立舵面。更换模型时保留 `F-22A`、`Canopy`、`NozzleL/R` 和左右 `Aileron`、`Flaperon`、`Stabilator`、`Rudder` 节点。副翼、襟副翼和方向舵的局部铰链轴来自节点的 `userData.hinge`。
- 机身采用 PBR 材质，结合晴天 HDR 环境、太阳方向光、半球光和动态阴影。场景初始化时生成一次环境反射贴图。双发尾焰共用一个局部体积，着色器沿视线采样发光气流，并折射机尾背景来表现热扰动。

### 性能取舍

地形按块切换细节层级，距相机 2.1 公里内使用精细网格，18.5 公里以外的地块停止绘制。树木使用实例化渲染，马特洪峰地图只更新相机周围约 4.48 公里见方的林区。画布限制在约 280 万像素以内，静止预览按需重绘。

这些策略控制每帧绘制量。当前地图的高程和贴图仍在进入场景时加载，扩大地图时也要单独评估首次加载时间和内存占用。

## 素材来源

战机基于 Yi Tsung Lee（WTigerTw）的 [Low poly 1:1 USAF F22A Raptor](https://sketchfab.com/3d-models/low-poly-11-usaf-f22a-raptor-ea657ca469424ad68c4b9e013b993c46) 修改。地形与影像来自 ©swisstopo、Mapzen、EOX 和 ESA WorldCover，晴天环境及岩石材质来自 Poly Haven。各项素材的来源、修改内容和许可链接见 [素材署名页](preview/credits.html)。
