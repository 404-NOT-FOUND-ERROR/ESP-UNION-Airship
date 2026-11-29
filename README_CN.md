# 悠米一号 · UNION NO.1

**一只会聊天、会看你，也会用眼神和身体表达心情的奇幻飞天宠物。**

[English](README.md) · [当前进度](docs/STATUS.md) · [技术结构](docs/ARCHITECTURE.md) · [后续路线](docs/ROADMAP.zh-CN.md) · [构建指南](docs/BUILD.md)

悠米一号基于 ESP-Mosaico，面向居家陪伴和轻度散步。它有点好奇、有点黏人，也爱自己玩。叫一声“小酥肉”，就能聊天、拍照、约好散步时间，或放一首歌看它跳舞。

<p align="center"><img src="docs/media/union-no1.png" alt="悠米一号实物原型" width="500"></p>

## 现在能体验什么

| 体验 | 实现方式 |
| --- | --- |
| **有表情的聊天** | 小智对话与 WakeNet 唤醒连接聆听、思考和 29 个表情语义。 |
| **用身体表达心情** | 四段编排表演、稀疏的闲时玩耍和三首歌的舞谱，把眼神与转向、升降、前后动作组合起来。 |
| **对真实世界作出反应** | 相机识人、IMU 感知晃动、气压计观察相对高度，接入人物跟踪、晃晃求安慰和运动控制。 |
| **留下共同生活的片段** | 语音拍照、活动备注和回顾传到已配对手机；散步邀请可以接受、拒绝或约到稍后，计时工具可复用。 |
| **手机随时接管** | 局域网 HTML 提供手控、表情和动作调用，并支持重连；P1 平板展示语音、表情与硬件遥测。 |

![Square Pop 表情合集](docs/media/square-pop-sheet.png)

**Square Pop 表情组：** 21 段动画、29 个语义入口、480 × 480，带完整进入与收尾转场。表情、对话和身体各有节奏：说话时可以继续换表情，当前身体动作继续做完，期间到来的身体动作直接丢弃。

## 技术怎么连起来

```mermaid
flowchart LR
    V[语音 / 触摸] --> X[小智对话与工具调用]
    X --> R[语义回应]
    R --> E[Square Pop 表情]
    R --> A[动作仲裁]
    C[相机 / 人物跟踪] --> F[视觉跟随]
    F --> A
    A --> FC[姿态与相对高度控制]
    I[BMI270 + BMP581] --> FC
    FC --> M[M1转向 · M2升降 · M3前后]
    P[已配对手机 / P1平板] <--> T[局域网控制与遥测]
    T <--> R
    T <--> FC
```

音频、相机、显示、网络和电机输出各由单一模块管理。感知结果以带时间戳的快照进入控制，电机指令按有效期执行。语义决定表达，飞控把表达转换成真实身体动作。[阅读技术结构 →](docs/ARCHITECTURE.md)

## 当前阶段

**固件 1.54.0** 已完成 ESP32-S31 完整构建，并于 2026 年 11 月 27 日通过 Mosaico 官方更新、实时固件指纹核对与健康启动检查。

| 成果 | 当前状态 |
| --- | --- |
| 语音、唤醒词、Square Pop、拍照、活动手账、邀请与计时 | 已有分轮实机验收记录 |
| 三路电机、手控、SG90 舵机与音乐播放 | 已有实机操作记录，继续调完整气球的动作幅度 |
| 反馈驱动的动作表演、视觉跟随和 BMP581 恢复 | 主机回归通过；当前带动力跟随和总线长时间稳定性待验 |
| P1 平板遥测 | 已合入并安装；下一步进行电脑、主机和平板同热点联测 |
| N1 / CSI | 热点采样与导出已实现；CSI 为默认关闭的实验采样支线 |

[进度与验收状态](docs/STATUS.md) · [1.54.0 构建和安装记录](docs/evidence/1.54.0.json)

## 仓库内容

| 目录 | 内容 |
| --- | --- |
| [固件](firmware/mosaico-vibe/projects/airboat_baseline) | AirBoat 应用、组件测试及固定版本的 Mosaico 工作区 |
| [表情库](expression-library) | Square Pop 资源、制作工具和交互预览 |
| [P1 平板](experience/p1-tablet) | 场景体验、表情节点图与硬件遥测视图 |
| [无线感知实验](experiments/radio-perception-wifi-detect) | 热点/CSI 采样、回放与分析 |
| [硬件](hardware/README.md) | 电机方向、传感器总线、舵机及供电接线 |

![P1 场景和硬件遥测预览](docs/media/p1-hardware-overview.png)

图中为 P1 场景预览；真实热点联测进展记录在状态页。

## 运行与预览

从[构建与预览指南](docs/BUILD.md)开始。固件固定 ESP-IDF `7b9cc1ac79f865983f59bb8ff3ff43eb74ff1dbe`，目标为 `esp32s31`，设备更新使用 Mosaico 官方 CLI。

```sh
git clone https://github.com/404-NOT-FOUND-ERROR/ESP-UNION-Airship.git
cd ESP-UNION-Airship
python -m http.server 8000
```

浏览器打开 `http://localhost:8000/expression-library/docs/product/expression-square-review.html` 预览表情。P1 启动步骤见[平板操作卡](experience/p1-tablet/TABLET-START.zh-CN.md)。

## 接下来

先完成系留跟随和传感器长时间检查，再打磨“自己玩被发现”、落后与重逢、散步改约和照片手账。还可尝试出门仪式、十分钟散步契约、合影导演和漂浮节拍游戏。[路线图](docs/ROADMAP.zh-CN.md)列出体验效果、硬件依据、技术路径和完成信号。

## 致谢与许可

项目基于 [ESP-Mosaico](https://github.com/esp-mosaico/esp-mosaico-vibe)、小智、ESP-SR、ESP-DL 和 Bosch SensorAPI，并参考 [ESP-AirPuff](https://gitee.com/esp-friends/esp-airpuff)。根目录沿用 MIT 许可；组件源码、字体、表情参考和音乐保留各自许可，见[第三方说明](docs/THIRD_PARTY.md)。
