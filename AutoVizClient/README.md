# AutoVizClient

AutoVizClient 是纯 Qt 桌面程序：可通过 TCP 连接 AutoVizServer，也可直接回放 robot_ws 的
ROS2 Humble SQLite3 bag。运行 Client 不需要 ROS2。

## 实验目录与回放

1. 从发布包运行 Linux 的 `bin/AutoViz` 或 Windows 的 `bin/AutoViz.exe`。打开“回放数据 → 选择实验文件夹”，选择包含实验的任意目录，也可直接选择一个包。可按日期、阶段、任务号、包名、话题、备注和报告搜索。单击列表项查看右侧阶段及详情，浏览不会断开远程连接。
2. 选中实验后，点右侧“从头播放”或“导出 CSV”。双击列表项也能从头播放。实验目录默认展开任务。点任务号从这次任务的起点播放，点运动阶段或原始片段从对应起点播放。箭头只切换展开和收起。回放前执行完整预检，大包可能需要等待，可取消。开始加载时切换为本地输入。
3. 右上角的阶段导航收起时显示当前任务号和运动阶段。右侧箭头控制整个面板。只有一个任务且所有运动阶段都属于该任务时，展开后直接显示阶段，点顶部任务号可回到任务起点。多个任务时，点任务左侧箭头展开各自的阶段，点任务名或阶段名跳转。同一任务号多次下发时按起点分别列出。未记录任务号或首次任务之前的阶段可直接选择。再次选择“回放数据”可切包、拖进度、暂停或停止。观察到指令并不能证明实验已完成。
4. 主视图右上角的回放面板分三行。顶部调节倍速，中间四个图标依次为重新播放、后退 15 秒、暂停或继续、前进 15 秒，悬停显示提示。底部显示进度条、当前时间和总时长。
5. 单击进度条可直接定位，拖动时预览时间，松开后一次跳转。播放中跳转后继续，暂停中跳转后仍暂停。播放结束后可拖回任意位置查看对应帧。重播从包头开始，保留倍速。

### 检索、索引和导出

- 第一次使用时选择目录。以后打开“回放数据”会自动增量扫描上次选择的位置。窗口已打开时，点“更多 → 重新扫描文件夹”即可发现新增、改动、移动或删除的包。未选择目录时不会自动搜索主目录或磁盘。
- 根目录本身和各级子目录都会检查。可使用中文和空格，无需日期层级或 `rosbag2_*` 目录名。包内需保留 `metadata.yaml` 及其列出的分卷文件，文件名要与清单一致。扫描跳过符号链接和 Windows 目录联接。重名包按相对路径区分，可在“更多”中取消“折叠内容相同的副本”查看相同内容的所有路径。
- 首次扫描会读取指令和任务消息，压缩包要逐卷解压。扫描在后台执行，按批显示结果。目录不可用时保留历史索引，重新连接后刷新。无需 ROS 2、Python、外部 zstd 命令、预生成索引或相邻的分析目录。
- 索引由 Qt 保存到当前用户的 `AppLocalDataLocation/catalog.sqlite`，Linux 通常位于 `~/.local/share/AutoViz/AutoViz/`，Windows 通常位于 `%LOCALAPPDATA%\AutoViz\AutoViz\`。扫描只读访问源包。可用“更多 → 导出目录网页”另存独立 HTML，默认建议放在所选根目录；只读介质可另选路径。网页是导出时的快照，更新需再次导出。若根目录已有 `实验Bag目录.html`，仅为相对路径和起始时间相符的记录补充备注、报告标题和摘要。
- 回放支持 ROS 2 Humble metadata v5、SQLite3、CDR 和普通或 FILE/zstd 分卷。缺清单、异常或不支持的包会显示提示。MCAP、ROS 1 .bag、ZIP 和按消息压缩不在回放范围。阶段根据 robot_ws 指令识别，通用 ROS 2 录制没有相关话题时不能推断实验目的。
- 解压使用 Qt 的 `CacheLocation/playback`，可选用 `AUTOVIZ_PLAYBACK_CACHE` 指定。扫描临时解压文件逐卷移除，回放合并数据仅在本次运行中复用，正常退出自动清理。请为解压和合并留出可用空间。非正常退出可能留下临时文件。

### 只分享 CSV

1. 在“回放数据”中选择实验文件夹，单击实验，点右侧“导出 CSV”。无需播放，也不改变当前播放位置。
2. 分享给别人分析时，使用默认的“分析总表”，选择时间范围和采样频率。点“选择保存位置并导出”，选择原包以外的文件夹。完成后可点“打开文件夹”查看一个带包名和导出时间的 CSV。
3. 如需检查消息原值，切换到“原始明细”，再勾选话题。每次会新建一个带时间的文件夹，只保存所选时段有消息的文件。两种模式都使用带 BOM 的 UTF-8，取消或出错会清理临时文件。

#### 分析总表

- 沿用 record/record_data.py 的 58 列和单位。同一行可对照目标与实际航向、深度、速度、履带反馈、推力器、电池和累计里程。默认经纬度留空，可勾选“包含经纬度”。目标经纬度为预留列。分享前请检查时间等其他信息。
- 默认整个数据包、10 Hz，每 0.1 秒一行。也可选 1 Hz 查看趋势，或选 100 Hz 对照现场记录。有行为树状态时可以选择“仅任务运行时段”，仅保留状态为 2 的采样点，每次进入任务时里程归零。选择单个实验阶段时，范围为该阶段首末指令的录制时间，里程从阶段内第一条有效定位开始累计。
- 总表时间为 UTC，目录显示北京时间。每个采样点取该时刻或之前最近的消息，普通信号超过 1 秒、指令和行为树状态超过 3 秒视为过期。缺失或过期字段留空，没有有效信号的时段不生成行。提高频率可能重复同一个读数，无法还原现场定时器的每一次回调。只有录到惯导、定位、底盘指令或底盘状态之一时才提供总表。
- 如需复核现场任务表，可选“仅任务运行时段”和 100 Hz，并按需包含经纬度。多分卷时间倒退时总表会报错，可切换到明细核查。

#### 原始明细

默认不选含坐标的定位和原始惯导。可选整包或主要阶段，按消息原有时间和字段单位输出。表头沿用 record/csv_record_node.py。

| 文件 | 话题 |
| --- | --- |
| chassis_states.csv | /chassis_states |
| chassis_command.csv | /chassis_command |
| location.csv | /location |
| raw_ins.csv | /raw_ins |
| task_params.csv | /task_params |
| system_run_states.csv | /system_run_states |
| behavior_instruction_state.csv | /behavior_tree_state、/instruction_type，可分别勾选，按“消息类型”区分 |

明细的“时间”是北京时间，精确到毫秒。“时间戳”是 bag 录制时刻的 Unix 秒，保留九位小数，现场 record 节点的回调时间无法从 bag 还原。用表格软件导入时可把“时间戳”设为文本以保留全部数字。旧底盘布局缺失的列留空。文本开头可能触发表格公式的字符会加英文单引号。CSV 导出不生成 CAN 抓包，不包含原始 bag 或解压文件。

## 可视化数据来源

控制状态详情分别显示 Action 期望模式、控制节点下发模式和底盘执行反馈，并附 ROS 接收/rosbag
记录时间、topic 序号、刷新年龄和过期状态。当前 robot_ws 三个相关消息没有发布端 Header，
因此发布端时间与源到 Server 接收延迟会显示为“不可用”。

运动总览中的数据来源是固定契约：

- “控制指令”中的 cmd 速度、航向、角速度、模式、档位和使能只来自
  `/chassis_command`；速度、航向和角速度的 rev 只来自 `/location`，档位反馈只来自
  `/chassis_states`。Action 期望值只在 Action 详情中显示，不作为 cmd 或 rev 回退值。
- “当前运动”同时显示“爬行速度/爬行角速度”（`/chassis_states` 履带控制器反馈）和
  “航行速度/角速度 omega_z”（`/location` 定位反馈）；当前航向也来自 `/location`。
- 左侧控制曲线的目标值只取 `/chassis_command`，反馈值只取 `/location`。航行模式绘制航向角
  `°`，爬行模式绘制角速度 `°/s`；模式切换时不会把两类物理量拼接到同一曲线段。命令和
  定位反馈在各自 topic 序号或消息时间变化时追加，50 ms UI 刷新只重绘，不生成采样点。
- “详细信息 -> 底盘 -> 航向驱动器”固定按左尾推、右尾推、左前垂推、右前垂推、后垂推分五行
  显示母线电流 A、控制器温度 °C、目标 rpm 和实际 rpm。Client 优先使用 Protocol 2.8 的
  `ChassisState.thruster_motor=20`；旧 Server 或旧 bag 缺失它时回退 field 14 的两组尾推，三组
  垂推严格显示 `--`，不会因数据源改变字段、单位或顺序。
- Protocol 2.7 的“感知信息 -> 最终融合目标”显示 task ID、水雷统计数、目标 ID/分类（包括
  `CLASS_MINI_OBSTACLE=4` 的“小型障碍物”）、参考点
  XY、保守半径和渔网边界状态；参考点不是几何中心。实时 TCP 与本地 bag 统一使用
  `FinalTargetSet`。Protocol 2.9 使用 `boundary_polyline=9` 绘制渔网开放折线：至少两点，
  仅连相邻点、不闭合、不填充；共线点合法，相邻重复点去重。主视图使用 3 px 连接线与
  每个输入点上的 12 px 空心圆节点，节点屏幕大小不随缩放变化；节点圆不代表物理尺寸。
  两点显示直线，多点按实际坐标显示折角，悬停节点可查看点序和 XY。空边界回退保守圆，
  非有限或去重后不足两点的边界标记无效并回退圆。旧 Server 只提供旧 polygon field 6
  时也显示保守圆，需要更新 Server 才能恢复折线。旧或截断的 FinalTarget CDR 布局仅跳过
  该 Topic，不影响同一 bag 的其他已支持通道；
  被跳过帧不会替换上一有效目标集，也不会刷新该 Topic 的消息计数或新鲜度。
- 少数旧 bag 的 `/local_path` CDR 帧存在长度不一致或缺少轨迹数组尾部的情况。预检会跳过这些
  无法解码的路径帧并显示警告，其他通道继续回放；坏帧不会替换上一条有效路径，也不会刷新路径
  通道的新鲜度。有效 `/local_path` 帧仍按消息顺序解码和显示。
- “详细信息 -> TaskParams”采用非对称两栏：左侧固定为基础任务，右侧从上到下紧凑排列爬行
  遥控、航行遥控、推进器调试和配电通路。短小的“爬行遥控”不再被拉伸至基础任务高度，避免
  大块无效留白；所有字段的 optional 缺失显示规则不变。

本地回放按 bag 消息顺序处理控制状态和路径。进入 mode 10/11 时立即清除全局/局部路径，
退出后只显示新到达的路径；暂停、调速和 seek 不会让进度位置领先已应用的控制状态。
“详细信息 -> 控制时序”显示三条控制来源的当前值、接收/记录时间、序号、年龄、过期状态和
Goal UUID；不保存或显示派生的状态切换事件历史。其中“控制状态时间关联”表按数据来源、当前值
和 Goal UUID 的长文本优先分配宽度，序号、刷新年龄
等短字段使用紧凑固定宽度；窄窗口由表格自身横向滚动，不覆盖单元格内容。
Server 的 20 Hz 完整快照或高倍率回放可能在一次 Client 刷新之间经过多个控制状态；控制时序、
运动总览和控制指令均只显示当前完整快照，不为短暂 mode=0 增加 UI 补偿队列、停留计时或
“无效（切换）”展示状态。

远程 Server 与本地 bag 由 `DataManager` 的活动数据源所有权强制互斥。开始加载 bag 时先把
所有权切到 `Ros2Bag`，再异步断开 Server；切回 Server 时先停止 bag session，再把所有权切到
`Remote`。不属于当前活动来源的延迟 snapshot 和 reset 会被拒绝，因此开启 `auto_connect`
也不会让迟到的远程 mode 覆盖本地回放状态。每个本地快照携带单调序号，控制总览、控制指令和
控制时序在一次 50 ms UI 刷新中共同使用同一份命令状态与 topic 序号。

本文只说明 Client 的编译、运行和 Linux 打包。所有命令均从**仓库根目录**
`AutoViz/` 执行；不要在仓库根目录创建 `build/`。

## 目录与产物

```text
AutoVizClient/
  build/       # CMake 编译目录：可删除后重新配置，不提交
  package/
    AutoViz-Linux/  # Linux 发布包：打包脚本生成，不提交
  scripts/
    AutoViz.sh          # 启动 package/AutoViz-Linux/ 内的发布程序
    package_linux.sh    # 生成 package/AutoViz-Linux/
    package_windows.ps1 # 增量构建并生成 Windows 发布包
```

`AutoVizClient/build/AutoViz` 是开发构建产物；`AutoVizClient/package/AutoViz-Linux/` 才是可复制的 Linux
发布目录。不要直接运行发布包中的 `AutoViz.bin`，应使用 `scripts/AutoViz.sh` 或
`package/AutoViz-Linux/bin/AutoViz`。

## Linux：首次编译

### 1. 准备协议 SDK

```bash
./AutoVizProto/scripts/bootstrap_proto.sh
```

该命令在 `AutoVizProto/build/` 构建协议库，并安装 Linux SDK 到
`AutoVizClient/third_party/AutoVizProto/`。只需在协议源码、编译器或 protobuf 变更后重做。

### 2. 配置并编译 Client

```bash
cmake -S AutoVizClient -B AutoVizClient/build -DCMAKE_BUILD_TYPE=Release
cmake --build AutoVizClient/build --parallel
```

Linux 固定使用 Qt5。配置阶段直接查找 Core、Widgets、Network 和 Sql；需要
可用的 C 和 C++17 编译器、CMake、Qt5 开发包和 protobuf 开发包。

### 3. 运行开发版本

```bash
./AutoVizClient/build/AutoViz
```

开发版本会连接默认地址 `127.0.0.1:39090`；可在程序中改为实际 Server 地址，或通过菜单
“回放数据”打开 bag。

## Linux：打包与运行发布版

完成上述编译后执行：

```bash
./AutoVizClient/scripts/package_linux.sh
```

脚本会先增量编译，然后**删除并重建** `AutoVizClient/package/AutoViz-Linux/`，避免旧 Qt 库或插件残留。
生成结构如下：

```text
AutoVizClient/package/AutoViz-Linux/
  快速上手.txt              # 实验回放和 CSV 分享操作
  bin/
    AutoViz                 # 安装后的启动器
    AutoViz.bin             # Qt 主程序，不直接启动
    configs/                # 车辆参数与主题
    plugins/platforms/      # qxcb、qoffscreen
    plugins/sqldrivers/     # qsqlite，bag 回放需要
    qt.conf
  licenses/                 # 随包的解析、解压组件许可
  lib/                      # Qt5、Qt5XcbQpa、protobuf、ICU、SQLite 等
```

在开发机验证或交付后运行：

```bash
./AutoVizClient/scripts/AutoViz.sh
# 或：cd AutoVizClient/package/AutoViz-Linux/bin && ./AutoViz
```

整体复制 `package/AutoViz-Linux/` 即可交付，目录名可以改；如果只复制发布包，目标机从
`<发布包>/bin/AutoViz` 启动。`scripts/AutoViz.sh` 仅适用于仓库内固定的
`package/AutoViz-Linux/` 位置。

该包面向相同 CPU 架构和兼容 ABI 的 Linux 发行版（当前验证基线：Ubuntu 22.04、Qt 5.15、
protobuf 3.12）。它包含 Qt/protobuf 与所需插件，但不包含 glibc、显示服务器、显卡驱动、
X11/Wayland 基础库；目标机必须提供这些系统组件。

## Linux：可选验证

从 AutoVizClient 目录可执行自带的目录测试，不需要真实录制文件。构建测试需要 Qt Test。YAML 解析器和 zstd 解码器使用随源码提供的 C 文件，需启用与 C++ 同套工具链的 C 编译器。

```bash
cmake -S . -B build -DAUTOVIZ_CATALOG_TESTS=ON
cmake --build build --target AutoVizCatalogScan -j4
./build/AutoVizCatalogScan --self-test
```

从仓库根目录用真实 bag 验证 SQLite 插件与原生回放链路。

```bash
./AutoVizClient/build/AutoVizClientPlaybackTests /path/to/rosbag2_*
./AutoVizClient/build/AutoVizPlaybackSourceSmoke /path/to/rosbag2_xxx
```

发布包已在清空开发环境变量的本机进程中完成启动及 qsqlite bag 验证；仍需在一台未安装
Qt/protobuf 开发环境的 Linux 目标机进行真实桌面显示和真实 Server 重连验收。

## Windows：编译与打包

Windows 固定使用 Qt6。Qt 路径和编译器完全由 Qt Creator Kit、CLion Toolchain 或命令行
CMake 参数提供；Client 的 `CMakeLists.txt` 不选择编译器，也不写死或探测 Qt/MSYS2/IDE
安装路径。切换 Kit 后必须清除该 Kit 原有的 CMake 构建目录/缓存，并为新 Kit 提供 ABI
匹配的 protobuf 与 AutoVizProto SDK。不要将 Linux 的 `build/`、`package/` 或 `.so/.a`
文件带到 Windows。

### 从源码打包并自检

在配好同一套 Qt 6 MinGW 工具链、Ninja、CMake、Qt Test 和 protobuf SDK 的 Windows 构建机上，从包含 AutoVizProto 和 AutoVizClient 的目录执行以下命令。若使用命令行，确保 PATH 能找到该 Kit 的 gcc、g++、Ninja 和 CMake，CMAKE_PREFIX_PATH 包含 Qt 和 protobuf 安装前缀。

```powershell
.\AutoVizProto\scripts\bootstrap_proto.ps1
cmake -S AutoVizClient -B AutoVizClient\build -G Ninja -DCMAKE_BUILD_TYPE=Release
.\AutoVizClient\scripts\package_windows.ps1 -VerifyCatalog
```

自检通过后，整目录复制 `AutoVizClient\package\AutoViz-MinGW` 到使用者电脑，启动 `bin\AutoViz.exe`。使用者无需安装上述开发工具。下文的盘符、路径仅为开发环境示例。

### 方案 1（当前基线）：Qt Creator Qt 6.10 / MinGW 13.1

当前 Windows 开发环境以 Qt Online Installer 安装的 Qt Creator Kit 为基准：

```text
Qt               D:\Qt6.10\6.10.0\mingw_64
C/C++ 编译器     D:\Qt6.10\Tools\mingw1310_64\bin\gcc.exe / g++.exe
Ninja            D:\Qt6.10\Tools\Ninja\ninja.exe
protobuf         D:\protobuf-35.1-mingw1310
```

protobuf 35.1 使用上述 MinGW 13.1 编译为静态库，并直接安装在无空格路径
`D:\protobuf-35.1-mingw1310`。该路径可避免 MinGW `windres` 编译 `assets/autoviz.rc` 时
错误拆分带空格的传递 include 路径。

示例构建环境配置如下：

```text
Protobuf_ROOT=D:\protobuf-35.1-mingw1310
CMAKE_PREFIX_PATH=D:\Qt6.10\6.10.0\mingw_64;D:\protobuf-35.1-mingw1310
Qt6_ROOT=D:\Qt6.10\6.10.0\mingw_64
Path 前端依次为独立 CMake、Qt Ninja、Qt MinGW 13.1、protobuf bin
```

独立安装的 CMake 可以作为 Windows 默认 CMake；编译器则固定使用 Qt Kit 自带的
MinGW 13.1。不要以另一套独立 MinGW 替换它，除非 Qt、protobuf 和 AutoVizProto 也全部
用那一套编译器重新构建。

修改用户环境变量后必须完全退出并重启 Qt Creator、CLion 和终端。协议或工具链变更后，
在仓库根目录重新生成一次协议 SDK；正常修改 Client 不需要重复该步骤：

```powershell
.\AutoVizProto\scripts\bootstrap_proto.ps1
```

在新打开的 PowerShell 中，以下是 Windows 的基础编译方式；它直接使用
`AutoVizClient\build` 根目录，已验证可用：

```powershell
cmake -S AutoVizClient -B AutoVizClient\build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build AutoVizClient\build --parallel 8
```

完成上述构建后，标准的发布命令为：

```powershell
cmake --install AutoVizClient\build --prefix AutoVizClient\package\AutoViz-MinGW
```

脚本 `AutoVizClient\scripts\package_windows.ps1` 基于现有 CMake 缓存构建并安装。默认输出到 `AutoVizClient\package\AutoViz-MinGW`。传入 `-VerifyCatalog` 时还会启用并运行自检。

首次从 MSYS2、Ninja、Visual Studio 或其他编译器切换到该流程时，必须先清除
`AutoVizClient\build` 根目录的 CMake 缓存和生成文件；不同生成器、不同 MinGW 不能共享
同一个构建目录。新终端中可用下列命令确认工具链：

```powershell
Get-Command cmake.exe, g++.exe, mingw32-make.exe
```

它们应分别来自 `D:\Program Files\CMake\bin`、
`D:\Qt6.10\Tools\mingw1310_64\bin` 和同一 Qt MinGW 目录，而不是 `C:\msys64`。

Qt Creator 的 Kit 选择上述 Qt 6.10、GCC/G++ 13.1、Ninja 和 CMake。首次切换时删除该 Kit
旧构建目录，或执行“清除 CMake 配置”后重新配置。Qt Creator 会从 Kit 提供 Qt 路径，并从
用户环境找到 protobuf；不需要给项目增加 Qt 路径变量。

CLion 没有 Qt Creator 的 Qt Kit 概念，因此只需一次性完成以下设置：

- Toolchain 的 C/C++ 编译器选择上述 `gcc.exe`/`g++.exe`，生成器选择 Ninja；
- CMake Profile 增加 `-DCMAKE_PREFIX_PATH=D:/Qt6.10/6.10.0/mingw_64`；
- 使用位于 `AutoVizClient/build/` 下的独立构建目录，不与 Qt Creator 共用缓存。

IDE 会保存这些设置。当前用户环境已提供 Qt/protobuf 前缀；若在没有这些环境变量的其他
终端中进行独立验证，可显式提供 Qt 前缀：

```powershell
$QtRoot = 'D:\Qt6.10\6.10.0\mingw_64'
$ProtoRoot = [Environment]::GetEnvironmentVariable('CMAKE_PREFIX_PATH', 'User')
$env:CMAKE_PREFIX_PATH = "$QtRoot;$ProtoRoot"

cmake -S AutoVizClient -B AutoVizClient\build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build AutoVizClient\build --parallel

$PackageRoot = 'E:\Coding\AutoViz\AutoVizClient\package\AutoViz-Qt6-MinGW'
cmake --install AutoVizClient\build --prefix $PackageRoot
```

当前 protobuf 为静态库，因此 `AutoViz.exe` 不依赖 `libprotobuf.dll` 或 Abseil DLL；发布目录
仍需包含 Qt6、MinGW runtime、`qwindows.dll`、`qsqlite.dll`、配置和 `qt.conf`，这些内容由
`cmake --install` 收集。

### 备选方案：原 MSYS2 UCRT64 手动流程（保留）

下面保留原有 MSYS2 流程，适用于整套依赖均由 UCRT64 构建的独立 ABI 环境。它不能与上面
Qt MinGW 13.1 编译的 protobuf、AutoVizProto 或 Client 构建目录混用。

#### 1. 安装依赖并准备协议 SDK

在 PowerShell 中执行：

```powershell
C:\msys64\usr\bin\bash.exe -lc 'pacman -S --needed mingw-w64-ucrt-x86_64-qt6-base mingw-w64-ucrt-x86_64-protobuf'

$UcrtRoot = 'C:\msys64\ucrt64'
$env:PATH = "$UcrtRoot\bin;$env:PATH"
.\AutoVizProto\scripts\bootstrap_proto.ps1 `
  -CxxCompiler "$UcrtRoot\bin\g++.exe" `
  -CMakePrefixPath $UcrtRoot
```

#### 2. 用 MinGW Makefiles 配置并多线程编译 Release Client

```powershell
$ProjectRoot = 'E:\Coding\AutoViz\AutoVizClient'
# 若此前使用过 Ninja、Visual Studio 或其他生成器，先清理该专用构建目录。
Remove-Item -Recurse -Force "$ProjectRoot\build" -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$ProjectRoot\build" | Out-Null
Set-Location "$ProjectRoot\build"
cmake -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release ..
mingw32-make.exe -j $env:NUMBER_OF_PROCESSORS
```

`-j 8` 表示最多同时编译 8 个任务；请按 CPU 的逻辑核心数调整，例如 4 核/8 线程可用
`-j 8`，也可使用 `-j $env:NUMBER_OF_PROCESSORS` 自动取 Windows 报告的逻辑核心数：

```powershell
mingw32-make.exe -j $env:NUMBER_OF_PROCESSORS
```

也可以在仓库根目录执行与上述 `mingw32-make` 等价的 CMake 通用命令：

```powershell
cmake --build AutoVizClient\build --parallel $env:NUMBER_OF_PROCESSORS
```

#### 3. 生成发布目录并启动

`$PackageRoot` 必须是新建的空目录；发布时整体复制该目录，而不是只复制 `AutoViz.exe`。

```powershell
$ProjectRoot = 'E:\Coding\AutoViz\AutoVizClient'
$PackageRoot = "$ProjectRoot\package\AutoViz-MinGW"
cmake --install "$ProjectRoot\build" --prefix $PackageRoot
& "$PackageRoot\bin\AutoViz.exe"
```

正常构建只定义 Client targets；安装、Qt/protobuf 运行库和插件收集规则位于
`AutoVizClient/cmake/InstallRules.cmake`，仅在执行 `cmake --install` 时生效。

#### 4. 使用脚本增量构建并打包

调试时可继续用 CLion 或 Qt Creator 配置、构建和运行 `AutoVizClient/build/`。默认不重新
配置 CMake，不删除 IDE 的构建缓存；它只对该目录执行 Release 增量构建，然后删除并重建
`package/AutoViz-MinGW/`。

```powershell
# 从仓库根目录执行；-Run 会在打包完成后启动程序。
.\AutoVizClient\scripts\package_windows.ps1
.\AutoVizClient\scripts\package_windows.ps1 -Run
```

可选用 `-VerifyCatalog` 重新配置并开启 Qt Test 测试目标。脚本把临时测试程序放入发布包，限制 PATH 并清除插件搜索路径覆盖，验证随包的 SQLite 驱动、普通包、zstd 解压、中文路径和增量更新。测试结束移除测试程序。自检通过后仍应在 Windows 桌面上从发布包选择实际目录，双击一个普通包和一个压缩包并检查阶段跳转。

```powershell
.\AutoVizClient\scripts\package_windows.ps1 -VerifyCatalog
```

脚本默认以 Windows 报告的逻辑核心数并行构建；可按需限制并行数，例如
`.\AutoVizClient\scripts\package_windows.ps1 -Parallel 8`。首次运行前，`AutoVizClient/build/`
必须已由当前统一的 Qt MinGW 13.1、Qt6 和 protobuf 配置完成；脚本会检查其中的
`CMakeCache.txt`，避免误把发布操作指向未配置的目录。

发布目录包含 `bin/AutoViz.exe`、Qt/protobuf/MinGW DLL、`configs/`、`plugins/platforms/qwindows.dll`、
`plugins/sqldrivers/qsqlite.dll` 和 `qt.conf`。`qsqlite.dll` 是本地 bag 回放所必需的。

若使用 Qt Online Installer 而不是 MSYS2，必须改用该 Qt Kit 的同一 MinGW 与同一 ABI 的
protobuf SDK；不可混用 MSYS2 UCRT64 的 `libprotobuf.dll`。

## qt.conf 的作用

`qt.conf` 是 Qt 程序启动时读取的路径配置。包内的内容为：

```ini
[Paths]
Prefix = .
Plugins = plugins
```

它告诉 Qt：以可执行文件所在的 `bin/` 为根，插件目录是 `bin/plugins/`。因此 Qt 能找到
`platforms` 里的桌面平台插件以及 `sqldrivers/qsqlite`，不需要在目标机设置
`QT_PLUGIN_PATH` 或依赖开发机 Qt 安装路径。

现在仅保留 `AutoVizClient/scripts/qt.conf`：CMake 在 Linux 和 Windows 安装时都从该唯一来源
复制到发布包的 `bin/qt.conf`。旧的 `AutoVizClient/deploy/qt.conf` 是未被引用的重复文件，已删除。

## 运行边界

- Client 不依赖 ROS2；bag 回放只支持当前 robot_ws 的固定消息布局。
- Client 与 Server 的默认 TCP 端口为 `39090`，Server 默认最多接受 8 个 Client。
- 本地回放和远程连接由 `DataManager` 活动来源强制互斥；异步断开/重连产生的迟到写入会被拒绝。
- 远程 Server 快照和本地 bag 解码必须提供相同的 Client 可见字段、语义、单位及字段缺失行为，
  并统一经 `ProtocolModelConverter -> DataManager -> UI`；任何字段不得只在其中一种数据源显示。
- 主题、车辆尺寸等运行时文件位于可执行文件同级 `configs/`，交付时必须整体保留。
