# AutoVizServer

AutoVizServer 是独立 ROS2 workspace。当前 Adapter 读取八条基础 robot_ws topic 和两条可选
感知请求 topic，转换为来源无关的 AutoViz Protocol v2.8 完整快照，并通过 TCP 只读发送给 Qt Client。`/chassis_states` 同时保留 field 14 的两组旧尾推反馈，并以 field 20 输出左/右尾推、左/右前垂推、后垂推五组通用推进器反馈；单位不缩放或改写。

## 从 ROS 回调到 TCP 的固定数据流

```text
ROS callback
  -> RobotWsProtoConverter（纯字段转换、单位归一化；监控角速度按源值透传）
  -> SnapshotStore（各数据种类最新值、频率、超时、dirty）
  -> 50 ms publish timer（最高 20 Hz 合并）
  -> VisualizationServer::publishSnapshot()
  -> TcpSession -> FrameCodec -> Boost.Asio async_write
```

ROS 回调不联网，只做一次转换和一次缓存更新。网络层不 include ROS/custom_msgs。完整快照
缺少某个 optional 字段，表示该数据当前不存在；topic 超过 `topic_timeout_ms` 后，
`SnapshotStore` 移除该字段，Client 原子替换快照时自然清空，不需要 UPSERT/CLEAR 状态机。

`/system_run_states`、`/chassis_command` 与 `/chassis_states` 均只向完整快照写入当前值；不再
生成派生的控制审计事件。三个 custom_msgs 没有发布端 Header，因此仅写入 Server ROS 回调
接收时间与 per-topic 序号，不伪造发布端时间。隐藏 Action status/feedback 只更新诊断字段，
不增加 `/system_run_states` 的序号、计数或接收时间。

中心转向仅由 `/chassis_command.mode=10/11` 判定，不能由档位推断。进入中心转向后
`SnapshotStore` 立即清除并抑制全局/局部路径；收到非中心转向命令后解除抑制，但必须等新的
路径消息才能重新填充快照。

## 对外网络接口

```cpp
VisualizationServer server;
server.start(config, identity, &error);
server.publishSnapshot(snapshot);
const auto count = server.clientCount();
server.stop();
```

异步 Asio 不提供轮询式 `RecvMsg()`：`start()` 已经注册 accept/read 回调，ClientHello、
版本检查、session、心跳和超时都由 `VisualizationServer` 自动处理。Node 只需要发布完整
快照。详细阅读顺序见 [Boost.Asio 指南](docs/BOOST_ASIO_GUIDE.md)。

## v2 连接流程

```text
Client                                      Server
  |----- TCP connect ------------------------>|
  |----- ClientHello (protocol 2.x) --------->|
  |<---- ServerHello + capability + session --|
  |<---- 最新 VisualizationSnapshot ----------|
  |<---- 后续完整 VisualizationSnapshot -------|
  |<---> Heartbeat -------------------------->|
```

- 握手前不发送快照；major 不兼容时返回 fatal `ProtocolError` 后断开。
- 新连接握手后立即得到最新完整快照。
- 心跳默认 1 秒；5 秒没有收到 Client 数据则关闭连接。
- 最大连接数默认 8。
- 慢 Client 的正在发送帧保留，排队中的旧快照由最新快照替换；握手、心跳和错误帧不丢。
- Server 每次启动生成新 `session_id`；Client 必须清空旧状态和历史轨迹。

## robot_ws Adapter

| topic | v2 数据 | 关键归一化 |
| --- | --- | --- |
| `/location` | VehicleState + UnderwaterState | odom_z/depth/离底高度保持独立；附带经纬度与 USBL 诊断 |
| `/targets/final_objects` | FinalTargetSet（snapshot field 23） | task_id/mine_number、目标 ID、0..4 分类（含小型障碍物）、参考点 XY、保守半径及仅渔网适用的开放折线（boundary_polyline=9）；旧 ObstacleSet=16 保留但不用于当前消息 |
| `/chassis_command` | ControlCommand + UnderwaterCommand | 通用运动与水下命令分层 |
| `/chassis_states` | ChassisState + UnderwaterChassisState + PlatformDiagnostics + tail telemetry | 反馈角速度按源值透传 |
| `/system_run_states` | ActionState + UnderwaterCommand | 目标角速度 deg/s 转 rad/s |
| `/task_params` | TaskState + UnderwaterTaskState + RemoteControlState | 急停、解除紧急上浮和只读遥控/配电指令 |
| `/detection/range_motion_request` | PerceptionState.RangeMotionDirective | 感知测距运动建议；限速为 m/s |
| `/detection/inspection_request_goal` | PerceptionState.InspectionGoal | 感知观察目标；点坐标 m、航向 ENU rad |
| `/local_path` | local Trajectory | pose、航向、速度、加速度、相对/绝对时间、goal ID、长度 |
| `/global_path` | global Trajectory | pose、四元数航向、长度 |

`/system_run_states` 是主界面所需的 action 聚合状态。Server 还会可选监听
`/depth_command_action`、`/move_action` 的隐藏 status/feedback topic，仅补充 Action 详情页的
原生状态和 progress；这些 topic 缺失、超时或 UUID 不匹配均不会影响主界面或垂向曲线。

默认 capability 为通用 XY、垂向运动、水下系统和平台诊断。参考线仍是可选通用协议字段，
robot_ws 当前没有对应输入，不伪造 topic。

## 配置

`config/robot_ws.yaml` 提供 bind/port、`max_clients`、`publish_rate_hz`（默认 20）、
`topic_timeout_ms`（默认 5000）、十个 topic 和车辆长宽/轴距。两条感知请求分别独立超时：
测距请求过期不会移除观察目标，反之亦然。Server 独立 launch，不修改 robot_ws launch。

## 构建和测试

先从仓库根目录安装协议 SDK，再构建 Server：

```bash
./AutoVizProto/scripts/bootstrap_proto.sh

source /opt/ros/humble/setup.bash
source /home/wqx/LZBK/robot_ws/install/setup.bash
cd AutoVizServer
colcon build
colcon test
```

Server 是 ROS2 workspace，只使用 `colcon build` 构建，不对
`src/autoviz_server` 单独执行 CMake。从 `AutoVizServer` 目录运行后，colcon 会把
`build/`、`install/` 和 `log/` 都保留在 Server 工程内，不污染 feature 根目录。

`robot_ws_converter_test` 覆盖八条基础消息、两类感知请求、控制事件和独立快照超时；`tcp_server_test` 覆盖动态端口、
握手隔离、含控制事件的完整快照、多 Client/上限、版本拒绝、心跳、超时、重启 session 与
慢 Client 合并。真实 bag 链路可用 `./build/autoviz_server/autoviz_protocol_probe HOST PORT SECONDS
--require-command-transition` 断言 TCP 事件历史包含 `11 -> 0` 和 `0 -> 6`。

运行：

```bash
source AutoVizServer/install/setup.bash
ros2 launch autoviz_server autoviz_server.launch.py
```

本协议面向可信局域网可视化，不包含控制下发、TLS、认证、压缩或服务发现。

### 渔网开放折线（Protocol 2.9）

ROS `custom_msgs/FinalTarget.boundary` 按延伸顺序连接相邻 XY 点，最少两点、最多 128 点；不闭合、
不填充、不要求非零面积。Server 去掉相邻重复点，非有限或去重后不足两点时标记
无效并回退参考点/半径保守圆；空边界表示未提供。CDR 回放遵循相同规则。
协议新增 `boundary_polyline=9`，旧 polygon field 6 保留但不再输出；旧 Client 仍能
连接，但只显示保守圆，需更新 Client 才能显示折线。
