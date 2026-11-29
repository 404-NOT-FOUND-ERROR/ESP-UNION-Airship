# 给主 AI：CSI 可接入候选

本包固定应用 `f1a41e6516a628330bdd21ba3dbc8b31816a5efd`（1.35.2）为接入示例。主开发按自己的当前代码对照合入。独立组件不会替换当前应用，也没有设备安装步骤。

## 这一包已经准备好什么

- [运行组件](../../components/app_csi_runtime/README.md)：回调诊断、室内静止停靠的启停决策和有限流量。
- [结果解释工具](../../tools/radio_review/diagnose_csi.py)：同时接受旧空导出和带诊断的新版导出。
- `prepare_candidate.py`：从固定提交读取四个应用文件，生成隔离补丁、候选文件和 SHA-256 清单。
- `check_candidate.py`：编译固定版本的真实网络采样代码和遥控协议，加入诊断计数测试。原有启停、超时、断源、满缓存和协议测试继续执行。
- `check_s31.py`：读取现有编译数据库，复制配置到支线，编译六个 S31 对象；结果与堆栈报告留在候选目录。

## 主 AI 的接入顺序

1. **先接诊断。** 添加 `components/app_csi_runtime`。按生成补丁把回调入口、成功处理的 CSI 状态请求、活跃快照和最终封存连接到 `app_csi_diag`。网络组件将运行组件列为公开依赖，因为状态头文件引用其类型。保留当前已修复的 S31 配置读回逻辑。
2. **再做一次短录。** 同一台 S25 Edge 开热点、打开遥控页，固定主机和手机。15 秒到时导出，诊断工具判断是无回调、入口关闭还是载荷／来源不合格。活跃网页 JSON 增加三个简短字段，完整诊断留在 JSONL 结尾。
3. **然后验锁屏。** 现有网络 owner 直接发起 15 秒试录，关闭网页并锁屏。需要流量时才接 `app_csi_traffic`，取当前关联热点的 IPv4 网关为目标；先做自然接收，再单独比较有限探测。按实际应答和 CSI 原始帧判定。owner 的总停止确认包括流量收尾。
4. **最后接停靠决策。** 模式、姿态和命令 owner 提供已知状态。明确开启室内停靠后调用 arm，tick 里把开始／停止请求交给唯一网络 owner；保存或释放上一轮后才确认 idle。短预算不能续期，到期后由场景服务重新安排下一次关注。

活动检测先用真实数据回放，`baseline_ready` 在完成检测器接入前保持 false。首版目标为走近时本地醒眼，相机确认后再开口。

## 生成及复现

在独立仓库运行，路径换成当前机器的实际位置：

```powershell
python integrations/mosaico-1.35.2/prepare_candidate.py --source PATH_TO_AIRBOAT_APP --out .build/diagnostic-candidate
python integrations/mosaico-1.35.2/check_candidate.py --source PATH_TO_AIRBOAT_APP --candidate .build/diagnostic-candidate --zig PATH_TO_ZIG
python integrations/mosaico-1.35.2/check_s31.py --source PATH_TO_AIRBOAT_APP --candidate .build/diagnostic-candidate --sdk PATH_TO_PINNED_IDF
python tools/radio_review/diagnose_csi.py PATH_TO_JSONL --output NEW_DIAGNOSIS_JSON
```

输出目录用新名字。生成器只读取固定提交，不要求主开发退回旧版本。

## 结果边界

电脑与目标对象检查不代表真实无线收帧。诊断补丁已经有真实 owner 的宿主检查；流量模块和停靠状态机尚待接到当前应用并实测。完整固件大小、链接、运行堆／栈、安装和相机／语音共存由主开发按当前版本验收。用户的 1.35.2 原始导出仍为 0 帧。
