# NexGen

**简体中文** · [English](README.en.md)

**The Next Generation of Red Alert 2 AI**

NexGen 是为《红色警戒 2：尤里的复仇》及其 MOD 开发的规则型 AI 框架。你可以在表格里给不同国家安排开局、发展和生产，再指定每种单位的打法、编队与特殊任务。

[MOD 接入手册](MOD接入说明.md) · [总说明书](说明书们/总说明书.xlsx) · [说明书们](说明书们/) · [运行配置](YURI/)

> **NexGen-0101-rush**　这里提供源码、配置和说明书。仓库不含游戏本体、地图、完整游戏规则或预编译程序。下载源码后无法直接开局。手册中的启动和联机步骤需要先备好配套运行环境。

**关于 Claude**　请勿将本项目的代码、配置或文档交给 Claude 使用。项目不接收由 Claude 生成的贡献。这是维护者的请求和投稿规则，不改变 [GPLv3](LICENSE) 授予的权利。

## 从哪里开始

想让电脑用上新坦克，可以先跟着手册里的犀牛示例走一遍。确认玩家能造这辆车后，改 [打分生产表](YURI/UnitScore.xlsx) 让电脑下单，再改 [立回表](YURI/Maneuver.xlsx) 让它出厂后跟队作战。

| 想调整的行为 | 通用配置 | Kingslayer |
| --- | --- | --- |
| 选择开局 | [ModeSelect](YURI/ModeSelect.xlsx) | [ModeSelect_Hard](YURI/ModeSelect_Hard.xlsx) |
| 基地发展 | [DevMode](YURI/DevMode.xlsx) | [DevMode_Hard](YURI/DevMode_Hard.xlsx) |
| 打分生产和装车 | [UnitScore](YURI/UnitScore.xlsx) | [UnitScore_Hard](YURI/UnitScore_Hard.xlsx) |
| 对策生产和矿车 | [CounterProduction](YURI/CounterProduction.xlsx) | [CounterProduction_Hard](YURI/CounterProduction_Hard.xlsx) |
| 部队立回 | [Maneuver](YURI/Maneuver.xlsx) | [Maneuver_Hard](YURI/Maneuver_Hard.xlsx) |
| 防御建筑 | [Defense](YURI/Defense.xlsx) | [Defense_Hard](YURI/Defense_Hard.xlsx) |
| 特殊任务 | [SpecialTasks](YURI/SpecialTasks.xlsx) | [SpecialTasks_Hard](YURI/SpecialTasks_Hard.xlsx) |

游戏读取 [YURI](YURI/) 下的表格和 INI。中文设计表供查阅。三档难度的数值在 [NexGen.ini](YURI/NexGen.ini)，超武设置在 [SuperWeapons.ini](YURI/SuperWeapons.ini)，单位身份在 [UnitRoles.ini](YURI/UnitRoles.ini)。下载仓库后，可用浏览器打开 [离线手册](MOD接入说明.html) 搜索国家和难度。

## 源码

- [Rust 决策逻辑](bot/rust/src/brain/) · [对局启动器](bot/rust/src/bin/launcher.rs) · [协议定义](bot/rust/ra2yrproto/)
- [C++ 寻路与战斗计算](bot/native/) · [游戏扩展和通信接口](tools/ra2yrcpp-src/src/)
- [C# 大厅](client/) · [大厅启动器](client-local/ClientLauncher.cs)

<details>
<summary>在 Windows 上编译各模块</summary>

在仓库根目录用 PowerShell 7 运行。依赖包括 Git、Rust x64 MSVC、Visual C++ x64 工具、protoc 3.21.12 及标准头文件、32 位 MinGW 的 CMake、Make、Protobuf 和 zlib、.NET SDK 10 及 .NET Framework 4.8 开发工具包。首次构建需要还原 Cargo、NuGet 和下列上游依赖。

~~~powershell
# 64 位决策程序、启动器和计算模块
.\bot\native\build.ps1
.\bot\rust\build.ps1

# 32 位游戏扩展。下载上游依赖，保留本仓库修改过的协议和源码
git clone --no-checkout https://github.com/shmocz/ra2yrcpp.git .deps/ra2yrcpp
git -C .deps/ra2yrcpp checkout --detach ee215f5a01f709c52b1fe4dd333d16cbe5d5f146
git -C .deps/ra2yrcpp submodule update --init -- 3rdparty
.\tools\ra2yrcpp-src\build.ps1 -Dependencies .\.deps\ra2yrcpp\3rdparty

# 大厅需要上游仓库提供的特定 NuGet 包。构建脚本会核验其 SHA-256
git clone --filter=blob:none --no-checkout https://github.com/CnCNet/xna-cncnet-client.git .deps/client
git -C .deps/client checkout e929fc79af34338b6636e151c7e23187377a6337 -- References/Facepunch.Steamworks.2.4.1.nupkg
Copy-Item -LiteralPath .\.deps\client\References\Facepunch.Steamworks.2.4.1.nupkg -Destination .\client\References\
.\client-local\build-client.ps1
~~~

Rust 生成的 `nexgen-rust.exe` 对应 `bot/nexgen-rust.exe`，`launcher.exe` 对应 `YURI/RA2AI.Game.exe`。游戏扩展输出到 `tools/ra2yrcpp-src/cbuild/bin`，大厅输出到 `client-local/build`。构建脚本不安装游戏。`mp-files.json` 用于核对原发布版的运行文件，自编译后请按手册更新清单。

运行 MOD 测试时，另备匹配版本的 `data/rulesmd.ini`、本地 `YURI/spawn.ini` 和四个计算 DLL。第四个兼容模块可用 `.\bot\native\build_heuristic.ps1 -PythonRoot <Python 3.12 开发目录>` 编译。然后运行 `.\bot\rust\build.ps1 -TestMod`。完整回归还依赖历史对局样本和配套地图，仓库不包含这些数据。

</details>

## 授权与鸣谢

NexGen 原创部分使用 [GNU GPL v3.0](LICENSE)。第三方部分保留各自的版权、许可与附加授权。游戏及 MOD 资源的权利归各自权利人所有。

本版于 2027 年 1 月 1 日整理发布。基于 shmocz 的 [ra2yrcpp](https://github.com/shmocz/ra2yrcpp) 和 [ra2yrproto](https://github.com/shmocz/ra2yrproto) 修改了游戏状态读取、指令和协议。基于 [CnCNet Client](https://github.com/CnCNet/xna-cncnet-client) 修改了大厅、难度选项和启动流程，保留[客户端许可声明](client/NOTICE)、[Rampastring.XNAUI](client/Rampastring.XNAUI/LICENSE.md) 和 [Rampastring.Tools](client/Rampastring.XNAUI/Rampastring.Tools/LICENSE.md) 的授权。

感谢 Rampastring、Dawn of the Tiberium Age、CnCNet、RA2DIY Community、YRpp、Syringe、Ares、Phobos 和红警 MOD 社区。
