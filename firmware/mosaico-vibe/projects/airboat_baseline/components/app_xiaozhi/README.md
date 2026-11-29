# app_xiaozhi

AirBoat 小智协议管理器，适配固定的 Espressif `esp_xiaozhi 0.1.3~1`。
C1 提供注册、绑定、连接和 hello 音频参数检查；C2 在同一会话上连接实时语音。
C3 提供识别字幕、按本机播放推进的回答字幕和服务端情绪；2V 提供单张图片问答工具。

## 使用与依赖

### 1.39 语音设备操作

`self.device.control(operation, mode="set", value=0)` 复用现有 MCP worker，
注册 status、volume、brightness、camera、home、wake、music 和 actions。绝对音量
0–100%，亮度最终限制为5–100%；`adjust` 使用有符号百分比增量。wake
接受0/1。music选择原有演示曲或三首本地歌曲。actions切换本次开机的表情/身体动作
许可，启动前仍要通过姿态、标定和急停检查；每次启动默认关闭。status返回当前请求值，
设置回执区分已请求与异步输出/保存。歌名选择、中文理解仍需真实小智会话验收。

每轮操作带语音generation和连接身份，拒绝设备主动开场、旧轮次与取消。
4项回执缓存按完整MCP消息去重，防止同请求的相对调节重复执行。GSP通过
`app_xiaozhi_service_device()`处理1秒有界邮箱，回调只投递本地服务，不能
反向调用会话；网络线程不切页或碰硬件。邮件超时撤销，不能晚到后补执行。

相机/home/音乐的成功准入标记当前语音代次为handoff。session worker在
本轮确认语真正排空后进入COMPLETE，不自动续听；UI此后打开原预览页，或
投递本地音乐。排空前点脸、离页、新轮或失败清除排队动作。相机回执只说
已排队，不冒称已拍到图；真实采集沿原相机页状态报告。

当前取景页维持原右滑退出；音乐时麦克风/唤醒暂停，点脸一次停止，再点
一次聊天。此版没有播放中语音打断、暂停续播或蓝牙音乐，工具说明同样
声明这些边界。拍照问答、存手机照片、手账和时间工具保持原入口。

`main` 创建 `app_network` 和 `app_audio`，再调用
`app_xiaozhi_create_with_audio(network, audio, &session)`。
原 `app_xiaozhi_create(network, &session)` 保留 C1 用法。
UI 借用句柄，投递连接/语音动作并读取 published 快照。
依赖 `app_network`、`app_audio`、`app_vision`、固定官方组件、ESP timer 与 NVS；I2S 由音频 owner 创建。
服务入口为 DeskBot 同款 `https://api.tenclass.net/xiaozhi/ota/`。

## 线程与生命周期

- 单实例会话 owner，优先级 2、内部栈 12 KiB，拥有注册与传输生命周期。
  MCP 的初始化、工具调用与视觉配置由独立串行 worker 执行，详见 2V。
- 网络在线且校时完成才注册；HTTP 请求限时 10 秒，绑定/服务重试间隔 10 秒。
- 连接的 15 秒期限从传输启动后开始，超时检查重新读取单调时钟；同步注册与清理不占用新连接的期限。
- 连接回调把代次、事件、错误复制到 8 项有界队列，不调用 UI 或拆除会话。
- `STOP` 使用原子标记，优先于排队命令；当前同步请求结束后处理。
  UI 始终可以操作，最迟等待当前 10 秒请求及协议清理完成。
- STOP/断网/网络代次变化先关闭工具准入、等待当前工具退出，再拆除传输。
  清理失败保留句柄，等待 RECONNECT 重试。
- owner 拥有 MCP；官方组件借用它。组件清理完成后才销毁 MCP。
- 借用者退出后 `destroy` 等待最多 15 秒，超时保留资源与句柄。会话销毁成功后才能销毁音频与网络管理器。

## 独立身份与协议

只将官方 `board`、`mqtt`、`websocket` 映射到 `ab_board`、`ab_mqtt`、`ab_ws`，
其余命名空间拒绝。AirBoat 单独注册和绑定；DeskBot 源码与凭据保持原位置。
优先使用服务端提供的 WebSocket，否则使用 MQTT+UDP。

连接成功后自动发送 `Opus / 16000 Hz / mono / 60 ms` hello，读取服务端实际下行参数并保存成功次数。
CHECK LINK 可再次协商。协议通道保留到 STOP / 断网 / 重连清理，避免检查后发送 goodbye 引起服务端断开。
已完成 hello 的空闲会话被服务端关闭时，清理成功后进入 STANDBY，保留 Wi-Fi 与身份；不会为维持静默 WebSocket 周期性重开并重复注册/hello。下一次唤醒或点脸自动按需建立会话并完成 hello。真实请求中的传输错误、网络代次变化和连接超时仍走有界自动重试；只有清理失败进入 ERROR，才需要手动 RECONNECT。
1.9.3 的 C2 曾在 STANDBY 后静默重开连接，并在距上次开启至少 10 秒后重复准备；服务端空闲关闭时会再次注册并 hello。该路径现已移除：空闲连接断开后进入 STANDBY，下一次真实语音请求再连接，避免无用户交互时反复重连。C1 仍按需连接。
1.10.0 在轻触请求入口调用 `session_voice_prime()`，向独立音频 owner 申请开麦；网络 owner 处理注册/TLS/hello 期间，音频和 GSP 继续运行。`read()` 合并本地快照显示 LISTENING。协议就绪后发送 listen 和缓存语音；取消仍回收旧连接，再准备新代次。
显式传输错误与协商前断开仍进入重试；清理失败保留句柄并显示 ERROR。网络重新上线后自动检查一次。
活动对话断开会结束该轮并进入重试；空闲关闭进入 STANDBY。
同一网络代次内，注册结果复用最多 300,000ms；仅缓存传输类型和时间，凭据仍由现有 NVS 管理。
STANDBY/取消后按需重建传输并协商 hello；显式错误、主动 RECONNECT、网络变化和到期清除缓存。
记录注册、传输建立及轻触到 LISTENING 的耗时，区分等待来源。
下行接受 8/12/16/24/48 kHz、10/20/40/60 ms、单声道 Opus。
WebSocket 此固定源采用 v1 raw Opus；其他 envelope 明确返回不支持。

## C2 实时语音

首页轻触投递 VOICE_START，使用小智 AUTO 自动句尾；聆听/回答中轻触或
滑离首页投递 VOICE_CANCEL。owner 每 20 ms 编排一次，UI 与网络回调不操作硬件。

- START 要求网络在线并已校时；先独立收音，再使用已协商连接或恢复会话。128×60ms 上行桥保留首句，hello 仅改变下行解码格式。原子代次把本地收音绑定到对应协议轮次。当前 C2
  使用 WebSocket 的有序 TTS start/audio/stop；MQTT+UDP 先完成重排验收再开放语音。
- 音频 owner 开始采集后才发布 LISTENING。收到用户 STT 或 TTS start 时收尾采集，
  停止发送已结束话语的尾包。TTS 提前到达时由音频 owner 暂存，关麦/收尾后才开播放。
  AUTO 使用 wire mode `auto`；固定组件的 AUTO_STOP 枚举会序列化为 unknown。
- 保留 FINISH 工程接口和 30 秒上限：没有服务端句尾时，等上行尾帧发完再发送 stop-listening。
- `tts.stop` 关闭网络输入；只有音频 owner 确认本机排空，completed_turns 才加一；等待 200ms 后在同一连接自动续听。
  回调仅作有界复制，128 包 RX 满时报告失败，保留队列水位供定位。
- CANCEL 的 API 入口先投递本机停止；会话 owner 再发送 abort 并销毁旧连接。
  wire Opus 没有轮次编号，取消后使用新连接和新代次，隔离旧语音包。
  STOP 优先于排队开始；停止与取消都会清空排队动作。
- 本地准备限 6 秒，等待回答限 45 秒，播放无进展限 20 秒，单次回答限 180 秒。
  录音最长 30 秒由音频 owner 收尾。超时或断开结束本轮，不自动重放录音。
- 快照给出语音状态、代次、完成轮数、发包数、播放采样数和队列水位。
  字幕/情绪通过独立呈现快照读取；图像入口见 2V。

1.10.1 在失败回收前记录 `voice failure: stage=...`：包含原始错误、语音代次、
语音/音频状态、音频错误及收发水位。`failure_stage` 为 owner 私有静态标签，
每次初始化与新轮清空，失败路径明确设置；回调失败、准备期限、上行发送、
音频错误、等待回答及播放期限分别识别。诊断不记录话语文本或凭据。

## C3 会话呈现

`app_xiaozhi_read_dialogue(session, &text)` 复制当前呈现快照；输出缓冲由调用者
持有。该接口与小型状态快照共用会话 mutex，供任务上下文读取，不用于 ISR。
回调持锁复制服务端字符串，重新检查接收准入、取消和关闭状态；不调用 GSP。

会话实例持有 16 个固定 cue（字幕/情绪提示），每句最多 384 字节、情绪 24 字节。
UTF-8 复制保留完整字符，非法字节替换为 `?`，超长附 `...`。
队列满时丢弃新提示并增加 dropped_cues，音频继续；截断另计 truncated_texts。
取消、重连和新轮清空旧文字，语音代次检查隔离上一轮。

TTS start 记录接收包计数基线，sentence_start 和 emoji 记录相对包位置。
owner 用下行采样率、帧长和音频 owner 的 played_samples 推进提示；尚未开始
播放时保持回答字幕隐藏。计数达到下一句的首个播放样本后才换句/情绪。
此处按句同步，不做逐字口型。固定组件在 sentence_start 后重复投递助手
CHAT_TEXT，只处理前者；用户 CHAT_TEXT 用于识别字幕和原有自动句尾。

`emotion_sequence` 单独标识已播放的情绪提示。同名 emoji 也保留一次新提示，
在对应首个声音样本播放后才推进序号；字幕换句与轮询保持原序号。UI 据此
重播同名表情，取消/新轮清空旧提示。默认情绪为 DeskBot 使用的 `neutral`。

`app_caption` 日志记录代次、句子序号、包偏移、播放样本及队列丢弃数，
不记录对话内容或凭据。UI 采用独立布局层分页，并复用 DeskBot 表情目录。

## 2V 单帧问答

`self.camera.take_photo(question)` 由小智理解用户的看图请求后调用。
网络回调只复制 MCP 消息并入队；`session_tools` worker（优先级 1、内部栈
12 KiB）串行执行初始化和工具。队列最多 4 项，每条最多 8192 字节，问题
最多 768 字节，回答缓冲 8192 字节。队列满按错误回报，不阻塞网络或 GSP。

会话 owner 创建/注册 MCP，worker 借用 chat/MCP；销毁传输前先关闭准入并
等待 worker，10 秒未完成保留句柄，下一次清理继续。SDK 工具回调没有 context，
唯一 `tool_owner` 仅桥接已约束的单实例，worker 退出后才释放。

每条消息绑定连接和语音代次。语音本地租约持续至播放排空，取消入口立即清除；
旧连接/旧轮次不能拍照。点脸、离页、STOP 或重连关闭当前作业，HTTP 每轮
异步 EAGAIN 后等待 20ms 并检查取消。DNS/TLS 等底层调用的实际停止时间由
设备测量确认。总期限 30 秒，相机阶段 8 秒；超时记 FAILED/TIMEOUT，用户
取消记 CANCELLED，两者分别记录。相机清理成功后才编码/上传；JPEG 使用后释放。
相机 COMPLETED 快照可能先于 worker 完成信号出现。此时 JPEG 交接的
`ESP_ERR_NOT_FOUND` 按每 20ms 重试，仍沿用原 8 秒期限并检查取消。

`self.camera.save_to_phone` 是独立的留存工具。仅在已接入照片接收器时注册，
接受当前用户语音轮次，排除设备主动开场，同一轮成功后不再重复拍摄。工具
先确认接收器可用，倒数 3 秒（每 50ms 检查取消），再复用同一个独占单帧
采集入口。成功时将 JPEG 所有权交给由 `main` 注入的接收器，失败时由工具
释放。留存图不调用问图 HTTPS；工具回执只确认已拍摄和待接收，手机保存由
相册另行确认。UI 只显示属于当前语音轮次的倒数状态。

视觉 URL/token 来自当前 MCP initialize，在同一 worker 内保存/读取，使用
HTTPS 和证书包验证。官方旧地址 `http://api.xiaozhi.me/vision/explain`
精确转换为同主机、同路径的 HTTPS，保留当前会话凭据；已是 HTTPS 的地址
原样使用，其他 HTTP 地址返回不支持。请求含现有设备身份；地址、凭据、图像和问答文本不写
应用诊断日志。新 API 保留原同步接口兼容性，响应溢出、HTTP 非 200、取消和
超时都清空输出并收尾。大响应缓冲归实例；HTTP 头部栈缓冲使用上述 worker
12 KiB 栈预算。图片只在内存保存。

`photo_state/generation/count/error` 与 `vision_ready` 合并到只读快照。首页在
当前轮次显示 TAKING A LOOK / LOOKING CLOSER；工具结果交还小智，沿用原
语音、字幕、表情及自动续听。

## 场景开场与计时边界

1.27.1 的时间工具通过 `current.from_prompt` 拒绝设备开场触发的 set/cancel，
在进入 UI 邮箱前返回错误。用户后续语音仍可设定、查询和取消；只在用户
表示忙或想稍后再去后，工具说明才引导小智提出 15 分钟的选项。

## T4 本地人物扫描与单句回应

`self.camera.find_person` 是独立 MCP 工具，用于“我在这里／你能看到我吗”。
在当前用户语音轮次内，通过同一相机所有者扫描，包含准入等待的总期限为
4 秒；新鲜帧连续两帧有人或四帧无人时给出结果。取消、超时、采集或清理
失败返回“未完成”，不将其解释为空场。它不上传图片，不识别身份，也不
接管原预览页的明确点选目标。结果交还小智，沿用原声音、字幕和表情链。

`app_xiaozhi_prompt_t.one_shot` 默认为 false，保持既有自动续听；T4 入镜
问候设为 true，在本地声音排空后进入 COMPLETE，不开启下一次收音。
该标志与 immutable prompt 一同借用到本轮结束；调用者以 admitted
generation 跟踪自己的轮次，不取消后来由用户发起的新会话。

## T5 活动手账

`self.activity.journal` 只处理用户主动提出的开始、备注和结束。内置开场
与已结束的会话轮次在回调前拒绝，同轮的重发返回最近的有界回执。
`main` 注入手账回调，语音组件沿现有串行工具线程交付请求。设备记录
负责真实计时和事实回顾，语音负责理解与表达。

## 验证与维护

### TLS 重连与实时任务共存

本项目通过 `cmake/websocket-coexistence.cmake` 生成 WebSocket 源码副本，
由原依赖组件编译；`managed_components` 保持原样。生成脚本核对固定基源
SHA-256，依赖变化时中止配置，要求重新审查。编译数据库应只有一份
`esp_websocket_client.c`，路径为 `build/airboat-vendor/`。

实机曾在静默重连时量到 `websocket_task` 从配置优先级 5 继承到 18，
导致界面和姿态任务失去及时调度。上游在阻塞 TLS connect 全程持有
client 递归锁；补丁只在 INIT 的 connect 期间释放该锁，返回后重新取锁，
先检查停止请求，再发布连接事件。证书验证和正常消息处理保持原逻辑。

生命周期前提：worker 独占 INIT 及 transport；停止先请求退出，等待
STOPPED 后才能销毁；worker 运行中应用不改 URI/config，INIT 中发送
被拒绝。后续修改这些调用约定时必须重新审查补丁。真实上游 INIT 分支
的确定性 fixture 覆盖成功、失败、连接期间停止的两种返回；实机自然
重连另留证，语音试听及准备状态下的身体行为仍分别验收。

运行 `python host/verify-connect-unlock.py`（从本组件目录）可复验实际
依赖 INIT 分支及停止场景；结果位于工作区 `.tools/airboat-host-test/connect-unlock/`。

`host` 验证音频参数、旧代次、绑定码、NVS 映射；实际会话 worker 的 20 个可控时钟场景覆盖慢注册、计时回绕、连接超时、后台准备和本地收音准入。共享 C 原生模拟器覆盖配网/绑定/hello/STOP/重连。
`test_voice` 覆盖真实语音编排，worker 测试覆盖取消/再开始、旧会话回调、
活动断开、命令优先级和离线准入。PC 网络和服务均为明确 fixture；
真实注册、绑定、hello 和语音行为分别以实机日志与现场试听为证据。
`test_dialogue` 覆盖 UTF-8、字符串所有权、播放边界、包计数回绕、队列饱和、
代次隔离和中文分页。worker 用真实回调覆盖重复助手事件、取消清空和晚事件；
原生 C UI 检查识别文字、回答分页、情绪、页面重绘以及新轮清空。
`test_tools` 用真实工具 owner 覆盖 21 组队列/代次/相机互斥/取消/期限/资源回收，
包括延迟交接、交接超时与取消、官方旧地址转换和 HTTPS 保持；
`test_vision_http` 编译真实上传实现，9 组 socket fixture 覆盖 TLS 配置、multipart、
EAGAIN、取消、超时、响应溢出、HTTP 状态和清理。真实 JPEG、服务与声音另作实机验收。
依赖基源、逐文件哈希和补丁在 `third_party/esp_xiaozhi-*`。一次性导入脚本为
`tools/vendor_xiaozhi.py`；当前补丁的逐文件与逆向应用校验用
`python tools/verify_xiaozhi_vendor.py`，审查后用 `--refresh` 更新记录。
升级官方版本时先审查补丁，再分别通过软件、构建、实时身份与实屏验收。
