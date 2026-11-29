# ESP-Based CSI Perception & Wi-Fi Detection

[English](#english) | [简体中文](#简体中文)

<a id="english"></a>
## English

An experimental ESP32-S31 project for fixed-dock Wi-Fi CSI activity sensing and phone-hotspot RSSI trend research. It includes bounded capture components, offline validation and replay tools, simulated examples, and a staged plan for real-data and power evaluation.

### Start here

- [Development roadmap](docs/DEVELOPMENT_PLAN.md): stages, estimated effort, dependencies, and exit criteria.
- [简体中文完整路线](docs/DEVELOPMENT_PLAN.zh-CN.md): stage-by-stage work and acceptance signals.
- [Architecture](docs/ARCHITECTURE.md): data flow, component boundaries, and integration contract.
- [Power plan](docs/POWER_PLAN.md): bounded CSI windows and whole-device measurement.
- [Reproduce desktop checks](docs/TESTING.md).
- [Dated validation record](docs/VALIDATION.md).
- [First real N1 export review](docs/FIELD_NOTES/2026-11-22-n1-run6.md).
- [Six labeled N1 trials and controls](docs/FIELD_NOTES/2026-11-22-n1-labelled.md).
- [First indoor CSI trial and integration checklist](docs/CSI_DESK_TRIAL.zh-CN.md).
- [CSI runtime candidate and integration](integrations/mosaico-1.35.2/README.md): receive diagnostics, indoor-dock scheduling and bounded traffic.
- [Open the simulated report](examples/report/report.html).
- [Interactive stage map](docs/index.html): browse each phase, input requirement, and completion signal.

### Current package

| Area | Included | Evidence boundary |
| --- | --- | --- |
| N1 hotspot | Bounded recorder and relative RSSI trend | Six real captures show the baseline weakens on both walking away and stationary occlusion; treat RSSI as supporting context for vision |
| R1 CSI | S31 LLTF8 configuration adapter, bounded callback queue, JSONL encoder and quality analyzer | Host tests and fixed-SDK translation-unit checks in the source package; real payload layout and packet rate remain to be measured |
| Offline review | HTML report for N1 JSON and R1 CSI JSONL | Browser-tested with simulated data |
| Power-aware sensing | Design for CSI-off-by-default and bounded observation windows | Design only; no power-saving percentage is claimed |

All included capture files are synthetic fixtures and explicitly marked `simulated=true`. They test parsing, replay and presentation; they are not radio measurements. This repository delivers reusable components and research tools; application integration is stage 1 of the roadmap.

### Development sequence

```mermaid
flowchart LR
  A[Desktop fixtures and analyzers complete] --> B[Current integration and export contract]
  B --> C[N1 labeled phone-hotspot trials]
  B --> D[R1 CSI format and packet-rate trials]
  C --> E[Offline detector comparison]
  D --> E
  E --> F[Bounded CSI observation windows]
  F --> G[Power and coexistence comparison]
  G --> H[Docked companion demo]
```

![Interactive development roadmap](docs/assets/roadmap-desktop.png)

The demo now prioritizes the [indoor CSI trial](docs/CSI_DESK_TRIAL.zh-CN.md). Outdoor RSSI validation is deferred. See the [full roadmap](docs/DEVELOPMENT_PLAN.md) for gates and estimates. Estimates are engineering effort, not calendar commitments; single-device access and real-data quality set the pace.

### License

Repository documentation and project glue use the repository [MIT License](LICENSE). Imported radio components and their tests retain their Apache-2.0 SPDX notices; see [LICENSES/Apache-2.0.txt](LICENSES/Apache-2.0.txt) and [source manifest](docs/source-manifest.json).

---

<a id="简体中文"></a>
## 简体中文

这是一个面向 ESP32-S31 的无线感知实验项目，研究两条能力：停靠时通过 Wi-Fi CSI 察觉环境活动，以及外出时用手机热点 RSSI 趋势辅助判断联系变远或恢复。仓库包含有界采集组件、离线校验与回放、模拟样例，以及逐阶段的真实数据和功耗验证路线。

### 从这里开始

- [开发管线](docs/DEVELOPMENT_PLAN.zh-CN.md)：每阶段预计投入、前置条件、技术路径和完成标准。
- [可视化路线](docs/index.html)：逐步查看目标、前置条件和完成信号。
- [软件架构](docs/ARCHITECTURE.md)：数据流、模块边界与集成约定。
- [功耗方案](docs/POWER_PLAN.md)：CSI 限时观察和整机功耗测量。
- [电脑端复现检查](docs/TESTING.md)。
- [本轮验证记录](docs/VALIDATION.md)。
- [第一份真机 N1 导出分析](docs/FIELD_NOTES/2026-11-22-n1-run6.md)。
- [六组实测结论与补测](docs/FIELD_NOTES/2026-11-22-n1-labelled.md)。
- [桌面 CSI 首轮采样与接入检查](docs/CSI_DESK_TRIAL.zh-CN.md)。
- [CSI 运行候选与主 AI 接入](integrations/mosaico-1.35.2/README.md)：接收诊断、室内停靠启停与有限流量。
- [打开模拟数据报告](examples/report/report.html)。

![N1 and R1 simulated replay report](docs/assets/report-desktop.png)

*The report screenshot uses simulated data.*

### 当前包含什么

| 模块 | 仓库内容 | 证据边界 |
| --- | --- | --- |
| N1 热点 | 有界记录器和相对 RSSI 趋势 | 六组实测：单用 RSSI 难区分走远与原地遮挡，作为视觉的辅助线索 |
| R1 CSI | S31 LLTF8 配置适配、有界回调队列、JSONL 编码和质量分析 | 源码包包含电脑检查与固定 SDK 编译单元检查；真实载荷格式和包率待测 |
| 离线报告 | 读取 N1 JSON 与 R1 CSI JSONL 的交互报告 | 已用模拟数据通过浏览器检查 |
| 功耗感知 | CSI 默认关闭与限时观察设计 | 目前是设计，尚无省电百分比结论 |

仓库内的采集文件均为模拟样例，并明确标注 `simulated=true`。它们用于检查解析、趋势回放和报告交互，不代表真实无线结果。本项目提供可移植组件与研究资料，完整应用接入按第 1 阶段推进。

### 开发顺序

电脑端工具和 N1 首轮六组带标签的实测分析已完成。室外 RSSI 复测暂缓，Demo 优先做桌面 CSI：先接通启停和导出，采安静、人走动、主机移动三种对照。拿到真实帧后再看活动识别效果；限时观察和整机功耗分别验证。

完整阶段、时间估计和验收门槛见[开发管线](docs/DEVELOPMENT_PLAN.zh-CN.md)。时间是工程投入估算，不是日历承诺；进度取决于单台设备的测试窗口和真实数据质量。

### 许可证

仓库文档和项目辅助代码采用 [MIT License](LICENSE)。迁入的无线组件与测试保留 Apache-2.0 SPDX 标记，见 [LICENSES/Apache-2.0.txt](LICENSES/Apache-2.0.txt) 与[源码清单](docs/source-manifest.json)。
