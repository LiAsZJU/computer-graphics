# 天际线 SKYLINE

计算机图形学课程项目。浏览器使用 **WebGL 2、Three.js 和 GLSL** 绘制阿尔卑斯山地形与 F-22A。「自由飞行」可以在三处地形上空练习机动。「雪脊回旋」用 60 个圆环串起约 43.9 公里的山谷、雪脊与垂直折返，展示三维变换、跟随相机、实时着色和碰撞检测。

**[飞行动作手册 · PDF](docs/flight-guide.pdf)**　·　**[图形学设计说明 · PDF](docs/ridge.pdf)**　·　[在线阅读与源码索引](docs/ridge.md)　·　[素材来源](preview/credits.html)

## 本地运行

准备 Node.js 20 或更高版本、npm 和支持 WebGL 2 的浏览器。已有项目时直接在根目录执行最后两条命令。

```bash
git clone https://github.com/LiAsZJU/computer-graphics.git
cd computer-graphics
npm ci
npm run preview
```

打开 [场景预览](http://127.0.0.1:8733/)，拖动环绕战机，滚轮缩放，双击或按 `R` 复位。右上角可打开[动作手册](http://127.0.0.1:8733/guide.html)或选择飞行方式。

- [自由飞行](http://127.0.0.1:8733/?mode=free) 按当前地图起飞，无圆环和计时。触地或越界后可切换视角查看航迹，按 `R` 重飞。
- [雪脊回旋](http://127.0.0.1:8733/?mode=ridge) 固定在马特洪峰地图。进入准备页后按 `Enter` 起飞。

左下角保留三个场景观察点。[马特洪峰](http://127.0.0.1:8733/) 适合看岩壁、机身反射和舵面，[普拉斯穆兰湖](http://127.0.0.1:8733/?map=placemoulin) 适合看水面和林地，[劳特布龙嫩](http://127.0.0.1:8733/?map=lauterbrunnen) 展示另一组峡谷地形。

## 飞行操作

| 操作 | 控制 |
| --- | --- |
| 拉杆 / 推杆 | ↑ / ↓ 或 `W` / `S` |
| 左转 / 右转 | ← / → 或 `A` / `D`，配合拉杆收紧转弯 |
| 左滚 / 右滚 / 改平 | 按住 `Q` / `E`，松开保持姿态，按 `F` 改平 |
| 加力 / 减速 | 按住 `Shift` / `B` |
| 追尾、座舱、航迹 | 空格循环切换，在航迹视角拖动可旋转观察 |
| 暂停或继续 / 从头重飞 / 返回预览 | `P` / `R` / `Esc` |

鼠标或触屏也可以拖动操纵。飞行中点右上角「?」会暂停并打开手册，回到游戏后按 `P` 继续。

### 第一次练动作

在马特洪峰自由飞行起点，先不加力。单按 `E` 约 2.4 秒做横滚，再按 `R` 重飞，同时按住 ↑ 和 `E` 约 2.2 秒做桶滚。每次做完按 `P` 暂停，按两次空格观察直线和螺旋航迹的区别。筋斗、破 S、英麦曼和翼翻折返等动作的按键顺序与图解见[飞行动作手册](docs/flight-guide.pdf)。

### 穿环提示

先把白点移进虚线圆，出环后再按下一个环调整航向。第 4 至 7 环依次鼓励侧飞、倒飞、侧飞和正飞。姿态只影响加分。低空会预警，触地、越界或漏环会罚时并从上一环重试。

![第 4 环前的侧飞与翼尖轨迹](docs/ridge/knife.png)

## 代码与验证

| 内容 | 入口 |
| --- | --- |
| 资源加载、场景与渲染循环 | [main.js](preview/main.js) |
| 高程网格、分块细节层级、光照、水体、树木 | [terrain.js](preview/terrain.js) |
| 舵面局部变换、双发尾焰与热扰动 | [flight.js](preview/flight.js) |
| 飞行姿态、相机与航迹 | [ridge/flight.js](preview/ridge/flight.js)、[ridge/view.js](preview/ridge/view.js) |
| 环面网格、着色器、投影引导 | [hoop.js](preview/ridge/hoop.js)、[ridge-view.js](preview/ridge/ridge-view.js) |
| 环心数据、连续穿环检测与判分 | [route.js](preview/ridge/route.js)、[collision.js](preview/ridge/collision.js)、[race.js](preview/ridge/race.js) |
| 机翼凝结、翼尖轨迹 | [vapor.js](preview/ridge/vapor.js)、[trails.js](preview/ridge/trails.js) |

运行 `npm test` 检查网格、运动、相机、碰撞及整条路线。运行 `npm run build` 重新生成 `dist/`，将整个目录放到静态 HTTP 服务即可访问。直接双击 HTML 无法正常加载地形和模型。运行时资源均在本地，无需地图服务密钥。

## 素材来源

战机基于 Yi Tsung Lee（WTigerTw）的 [Low poly 1:1 USAF F22A Raptor](https://sketchfab.com/3d-models/low-poly-11-usaf-f22a-raptor-ea657ca469424ad68c4b9e013b993c46) 修改。地形与影像来自 ©swisstopo、Mapzen、EOX 和 ESA WorldCover，晴天环境及岩石材质来自 Poly Haven。各项素材的来源、修改内容和许可链接见 [素材署名页](preview/credits.html)。
