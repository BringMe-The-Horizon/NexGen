# 让 NexGen 电脑玩你的 MOD

**简体中文** · [English](ModdingGuide.md) · [项目首页](README.md)

适用于 **NexGen-0101-rush · Rust 版**。写给第一次接入的 MOD 作者。改配置用文本编辑器和能保存 `.xlsx` 的表格软件。发布命令可以直接复制。

[打开可搜索的离线版，按国家和难度查表](MOD接入说明.html)

先拿一辆车试。**玩家能不能造**，看游戏规则。**电脑愿不愿意造**，看生产表。**车出了重工会不会跟队打仗**，看立回表。三件事分开验，卡在哪一步就查哪一步。

第一次接，先挑一个国家，在有矿、陆路相通的地图上，让一台标准型电脑展开基地、采矿交钱、出一队车、出门交火。跑通后再加其他国家、难度和特殊玩法。

## 先看你改了什么

| 你的 MOD 改了什么 | 从哪里动手 | 最容易漏掉什么 |
| --- | --- | --- |
| 只改了犀牛的价格、血量、武器 | [装入游戏](#02-先让玩家玩到你的改动)和[更新规则](#03-把同一份规则交给电脑) | 老规则包还在，电脑仍按旧价格算 |
| 新增一种普通坦克 | 先确认真人能造，再按[犀牛的例子](#08-让电脑造你想要的兵)改生产和[立回](#09-让造出来的部队会打仗) | 有生产分，没分配打法 |
| 把旧单位换了注册名 | [对照身份](#04-确认国家和基础单位的身份)，再搜所有引用旧名的地方 | 公式、装车配方、防快攻名单、困难档还在用旧名 |
| 加国家、换阵营、换整套科技树 | 按 01 至 14 顺次做，照[新国家示例](#13-照着接一个新国家)逐项核对 | 大厅顺序、矿车所属国家、整页覆盖 |
| 已经能单机玩，准备发给别人 | [导出规则](#15-制作玩家用的规则包) → [更新清单](#16-更新联机清单并发给玩家) → 两端试局 | 导出脚本只更新两项规则记录 |
| 已经出问题了 | [看本局日志](#14-开一局看电脑到底做了什么)或[按现象排查](#17-按现象排查) | 启动了原版，或者改错了难度文件 |

**能接到什么程度。** 本版配套的是尤里的复仇、NexGen 大厅、指定的游戏程序和扩展。它会读取你的单位数据，并按你填的表执行已有的打法。新资源系统、全新的武器操作、另一个游戏程序或不兼容的扩展需要单独适配。已有新增阵营的模拟样例和原装实机记录，完整第三方大型 MOD 还得逐个实测。

**第一次只想让电脑用上新坦克**，先走 [01 留副本](#01-留一份能退回去的原版) → [02 装游戏内容](#02-先让玩家玩到你的改动) → [03 更新规则](#03-把同一份规则交给电脑) → [05 选表](#05-先找对文件再找对页) → [08 造车](#08-让电脑造你想要的兵) → [09 出击](#09-让造出来的部队会打仗) → [14 看实战](#14-开一局看电脑到底做了什么)。这条走法适合国家、经济和科技树都沿用原版的情况。

## 01 留一份能退回去的原版

1. 退出对局和大厅。把整个 `NexGen` 文件夹复制到一个能写入的地方，例如 `D:\MyMod\接入测试`。原件和 MOD 源工程分别留好，后面只动测试副本。
2. 打开副本，确认同一层就能看见下图这些文件。下文的路径都从这层算起。电脑上原来的桌面快捷方式可能还指向老目录。
3. **改之前**双击副本里的 `检查联机版本.bat`。本版原装明文版应通过 116 项，核对码为 `6079237079B8EA54`。若这时已有差异，先查复制漏了什么。改过 MOD 后会有自己的核对码。
4. 双击同目录的 `启动游戏.bat`，先开一局原装遭遇战。放一台标准型伊拉克电脑，确认能进图、展开和出车。这样后面一旦出问题，你有一份能用的对照。

~~~text
接入测试\
├─ 启动游戏.bat             以后都从这儿进大厅
├─ 检查联机版本.bat         对照清单检查文件
├─ 导出AI规则.ps1           作者发布前用
├─ mp-files.json            这版应该有哪些文件、内容是否一致
├─ data\
│  └─ rulesmd.ini           开发时给电脑看的整套基础规则
├─ bot\
│  ├─ nexgen-rust.exe       负责做决策
│  └─ ai\combat\            保留里面的计算用 DLL
└─ YURI\
   ├─ RA2AI.exe             大厅入口
   ├─ RA2AI.Game.exe        大厅开局时调用
   ├─ NexGen.dll            游戏里执行相关操作
   ├─ *.ini 和 *.xlsx       下面要改的配置
   └─ Client\RA2AI\         这一份游戏的日志和录像
~~~

这是定位图，复制时请保留整个目录。现成版本面向 64 位 Windows 10 和 11，客户端需要可用的 .NET Framework 4.8。玩家不用装 Rust、Python 或 Excel。副本会带走原来的昵称、设置、存档和录像，发布前另做干净副本。

## 02 先让玩家玩到你的改动

这一步只验游戏。最省事的办法是保留 NexGen 的启动方式，把 MOD 原来交给游戏读取的内容放进测试副本。

1. **先找 MOD 自己能玩的那一版。** 拿你平时实际发布的游戏文件，记下它用的游戏程序、Ares、Phobos、其他扩展和启动器临时生成的内容。先在原工程里确认目标单位能正常造、能攻击。
2. **把 `接入测试\YURI` 当成游戏目录。** 平时放在游戏根目录的 MOD 文件，仍放这一层。散装发布就放自己的 `rulesmd.ini`、`artmd.ini` 和相应资源。打包发布就按原有文件名和相对位置放 MIX、文本、美术、声音和地图。已有同名包时先对比内容，再合并冲突项，尤其是 `expandmd01.mix`。别再套一层 MOD 文件夹。
3. **保留配套启动文件。** 保留 `RA2AI.exe`、`RA2AI.Game.exe`、`Syringe_orig.exe`、`gamemd-spawn.exe` 和它的 manifest、`Blowfish.dll`、`NexGen.dll`、`libra2yrcpp.dll`、`ra2yrcpp.json`、`Ares.dll`、`CnCNet-Spawner.dll`、`Phobos.dll`。不要把另一个客户端的 `Resources` 和 `INI` 整目录盖上来。
4. **有自定义客户端时先核对接口。** 本版由 [ClientDefinitions.ini](YURI/Resources/ClientDefinitions.ini) 的 `GameExecutableNames=RA2AI.Game.exe` 进入。大厅生成 `spawn.ini` 和本局地图，启动器再加载配套扩展。只把 `NexGen.dll` 或七张表放进另一个大厅，缺少这些步骤。若你的 MOD 必须用另一套程序、额外 DLL 或只在私有启动器里生成资源，先解决两套环境能否共用的问题。
5. **单独验证一个看得见的改动。** 在副本里自己选目标国家。如果你把犀牛改成了 1200 元，就在正常价格下看它是不是真的卖 1200，再造一辆，看图像、武器和伤害有没有变化。先用普通地图，关掉会改这项规则的房间选项。散装规则已经换成整套新国家时，把第 03 步的基础规则也一并放好再开局。

### 新加或重排了国家时再做这三件事

- 到 [GameOptions.ini](YURI/Resources/GameOptions.ini) 看 `[General]` 的 `Sides`，按游戏中可选国家的顺序排大厅名称，再改 `[RandomSelectors]` 里的随机组。位置从 0 数起，随机按钮本身不占号。英文显示名、中文翻译、图标与 AI 页签各管各的。
- 到 [GameLobbyBase.ini](YURI/Resources/GameLobbyBase.ini) 搜 `DisallowedSideIndices`。原装禁尤里是 9，禁法国是 2，禁止弱国是 `3,5,7,8`。换了顺序就重算。再看 `YURI\INI\Game Options` 中的 `No_France.ini`、`No_Yuri.ini`、`No_Spy.ini` 和 `SuperWeapons` 等。部分选项还会改单位权限或展开目标。同步检查地图模式、翻译和按钮提示。中文名在 [简体中文翻译](YURI/Resources/Translations/zh-Hans/Translation.ini) 里搜 `INI:Sides:Iraq`，照这个格式加新名字。大厅会按 `名称icon.png` 找图标。
- 在大厅手选一次，再随机一次，进图核对出生单位。原装大厅的 Iraq 排在第 7 个，序号 6，规则是 `6=Arabs`。可以对照本局 `spawn.ini` 的 `[HouseCountries]` 和日志里的 `country=Arabs`。新增国家后也按这个方法查。

**过关标志**　从副本进入，玩家选对了国家，能用目标 MOD 的科技树造出目标单位。若连玩家都做不到，先把游戏资源、地图覆盖和科技前置查清楚。

### 要用 MOD 自己的地图或大厅

**只加几张图**，把兼容的 `.map` 文件放进 `YURI\Maps\Custom`，检查地图 `[Basic]` 的 `GameMode`，重开大厅后选对应模式。想加入内置列表，照 [MPMaps.ini](YURI/INI/MPMaps.ini) 中的 `hillbtwn` 例子，既要在 `[MultiMaps]` 登记路径，也要有同一路径的地图段，写对模式、人数、出生点和尺寸。

**坚持沿用自己的大厅**，请让维护客户端的人先和 NexGen 大厅生成的同一局文件对照。下面是需要接上的部分。用配套大厅可以跳过。

| 对照对象 | 要做到什么 |
| --- | --- |
| 游戏目录和入口 | 保留 `YURI` 与同级 `bot`、`data` 的位置关系。由大厅在生成开局文件后启动 `YURI\RA2AI.Game.exe`，让配套启动器负责加载扩展和管理 AI 进程 |
| 本局地图和人数 | `spawn.ini` 的 `[Settings]` 写对 `Scenario`、`PlayerCount`、`AIPlayers`。前者通常是 `spawnmap.ini`，两个计数分别为真人位和电脑位 |
| 国家和难度 | `[HouseCountries]`、`[HouseColors]`、`[HouseHandicaps]` 的同一 `Multi数字` 要指向同一台电脑。例子是一人一电脑，`Multi2` 在国家段填 6、难度段填 1，就对应原装标准型伊拉克。难度 0、1、2 依次是 Hard、Normal、Easy |
| 联机房主 | 真人多于一个时还要写 `Host` 和 `NexGenHostHouse`。后者按最终游戏颜色排序后的真人位置从 0 计数。房主未必是 0，电脑位接在真人位后面 |
| 同步和验证 | 保留配套的本机通信、房主发令和各端游戏事件同步。先查第 17 步启动预检，再核对房主与客端日志，最后按第 16 步打完联机局 |

如果自带大厅跳过这些环节，先在配套大厅验证 MOD 的 AI 配置。这样可以把客户端适配与表格问题分开查。

## 03 把同一份规则交给电脑

游戏能从 MIX 看到新坦克，电脑还需要知道它值多少钱、从哪座工厂出来、武器能打谁。给电脑一份**合并好的完整 `rulesmd.ini`**。只有一小段平衡补丁，或者只有玩家用的加密 MIX，都不足以说明整个 MOD。

### 怎样得到完整规则

1. 从本次发布所依赖的基础 rules 开始，按 MOD 实际生效的顺序合入各个拆分文件。已有整份规则的作者，直接用那份就行。
2. 展开 `#include`、`$Include` 和 `$Inherits`。例如新车只写了继承犀牛和改价格，最终的新车段中也要能直接找到它继承的武器、护甲、生产前置等。自家启动器会额外写入的通用改动也合进来。导出器不负责替你展开继承或解包。
3. 保留 `[General]`、`[AI]`、`[Countries]`、`[Sides]`，以及 `[BuildingTypes]`、`[VehicleTypes]`、`[InfantryTypes]`、`[AircraftTypes]` 等注册表和它们指向的实际段落。保留注册顺序、护甲、武器、弹体、弹头和科技组。发生重复编号时按游戏最后实际生效的结果整理。单张地图的改动留在地图里。
4. 把它另存为测试副本的 `data\rulesmd.ini`。如果已有 `data\NexGen.rules`，先移到副本外留存。别把作者的合并稿意外放进 `YURI` 覆盖本来的游戏资源。

### 为什么我改了规则却没生效

| 电脑读取顺序 | 位置 | 你要检查的地方 |
| --- | --- | --- |
| 先取一份基础规则 | `data\NexGen.rules` 优先，否则 `data\rulesmd.ini` | 有旧包时，改 data 里的明文没用。坏包也要处理 |
| 再读游戏目录的散装规则 | `YURI\rulesmd.ini`，有才读 | 同名字段会盖过基础值。MOD 依赖它就保留，并和作者稿一起更新 |
| 最后读这局地图 | `YURI\spawnmap.ini` | 地图、模式和大厅选项都可能改值。下一局会重新生成，永久修改要回到原地图或选项文件 |

普通字段后读的值优先。国家和阵营名单要特别小心。散装文件提供了 `[Countries]` 或 `[Sides]`，电脑选页时会优先用对应的整份名单。只写一个新国家可能让旧国家找不到页。

例如，合并稿里犀牛值 1200，散装文件里还写着 900，这局地图里又改成了 700。这一局电脑按 700 算。换一张没有覆盖的地图会回到 900。要让它回到 1200，就得把散装文件的旧值也处理好。

**过关标志**　在合并稿里沿着 `[VehicleTypes]` → `HTNK` → `[HTNK]` → `Primary` → 武器段 → 弹头段能一路找到。对照本局地图，确认价格 `Cost`、所属国家 `Owner`、生产前置 `Prerequisite` 也和玩家看到的一致。原装犀牛是 `Cost=900`、`Prerequisite=NAWEAP`、`Primary=120mm`，改过的以你的 MOD 为准。

## 04 确认国家和基础单位的身份

注册名就是 rules 方括号里的那串字。伊拉克的注册名是 `Arabs`，所属阵营是 `Nod`，犀牛坦克是 `HTNK`。在表里写“伊拉克”“Iraq”或“Rhino Tank”，电脑找不到相应的页或单位。

先用纸或文本记下本国的这张对照表。国家从 `[Countries]` 找，阵营再核对 `[Sides]` 和国家段的 `Side=`。下面右栏是原装伊拉克，换成你自己的 ID 就能用来逐项检查。

| 电脑要认出的东西 | [UnitRoles.ini](YURI/UnitRoles.ini) 里的键 | 原装例子 |
| --- | --- | --- |
| 可移动的基地车 → 展开后的建造厂 | `MCV` → `Yard` | `SMCV` → `NACNST` |
| 电厂、兵营 | `Power`、`Barracks` | `NAPOWR`、`NAHAND` |
| 矿厂、矿车 | `Refinery`、`Miner` | `NAREFN`、`HARV` |
| 陆军重工、船厂 | `WarFactory`、`NavalYard` | `NAWEAP`、`NAYARD` |
| 雷达、高科、维修厂 | `Radar`、`Tech`、`RepairBay` | `NARADR`、`NATECH`、`NADEPT` |

**能自动认对就不用抄一遍。** 程序会看 `Build...`、`Prerequisite...`、`BaseUnit`、`HarvesterUnit`、`RepairBay`、`AI.PowerPlants`、生产类型及展开关系，再结合 `Owner`、`RequiredHouses`、`ForbiddenHouses`、`AIBasePlanningSide` 等选本国目标。

同阵营有两种重工、某国有专用雷达，或者程序认错了，才在 `YURI\UnitRoles.ini` 里指定。下面是演示写法，`MySide`、`Example`、`FACTX` 等都是假名，要换成你已经在游戏里注册的名字。

~~~ini
[Roles.MySide]
WarFactory=FACTX,FACTY
Refinery=REFX
Miner=MINX

[Roles.Example]
Radar=RADX
~~~

同一项先找国家，再找阵营，最后才自动选。逗号前的第一项是首选，后面的也归这一类。全局 `[Roles]` 只补分类。已有同名段时把键合进去，行首有 `;` 的是注释。指定首选不会替游戏补上科技前置，也不会让电脑主动给它下单。

**过关标志**　基地车的 `DeploysInto` 指向正确建造厂，能收起的建筑再查 `UndeploysInto`。矿厂能接收自己的车，重工能出自己的车。接下来才决定它们什么时候造。

## 05 先找对文件再找对页

工作簿就是一个 Excel 文件，页就是下方的工作表标签。改副本 **`YURI` 目录里**的文件。[说明书们](说明书们/README.md) 目录下的设计表、旧版同名 INI、录像里的快照、`Client\RA2AI\Maneuver*.native` 缓存都不用改。

### 七本表各管哪件事

| 想让电脑做什么 | 打开哪个文件 | 先找哪里 |
| --- | --- | --- |
| 展开基地、走固定开局、没钱时自救 | [ModeSelect.xlsx](YURI/ModeSelect.xlsx) | `Settlement`、`Opening`、`Development` |
| 重工后继续造矿厂、雷达、高科、船厂 | [DevMode.xlsx](YURI/DevMode.xlsx) | 本国建筑行，海域参数在 `SeaScoring` |
| 平时多造哪种兵、哪种车，车里装谁 | [UnitScore.xlsx](YURI/UnitScore.xlsx) | 单位行，装车配方在 `Passengers` |
| 敌人出了飞机该补几辆防空，平时要几辆矿车 | [CounterProduction.xlsx](YURI/CounterProduction.xlsx) | 国家或阵营页、`Miners`、`Rules` |
| 出厂后去哪、跟谁、攒几辆出门 | [Maneuver.xlsx](YURI/Maneuver.xlsx) | 单位的 `Role`，总设置在 `Maneuver` |
| 造哪座塔、摆在哪、何时放预造的塔 | [Defense.xlsx](YURI/Defense.xlsx) | 建筑行和 `Settings` |
| 抢油井、防快攻、偷家、铁幕小队等 | [SpecialTasks.xlsx](YURI/SpecialTasks.xlsx) | 每个任务占一列，总设置在 `Settings` |

### 先按这家电脑的难度挑文件

标准型先找 `_Normal.xlsx`，娱乐型找 `_Easy.xlsx`，Kingslayer 找 `_Hard.xlsx`。**七本分别找，哪本没有对应专表，哪本才改读无后缀文件。** 本版只有 Hard 配齐七本专表。标准型和娱乐型原装都读通用表。

例如只复制一份 `UnitScore.xlsx`，改名 `UnitScore_Normal.xlsx`。下局标准型只换生产表，另外六本照旧。专表只剩表头，也不会回通用文件捞几行。想恢复就把这份专表移到副本外。七本通用文件都要保留，启动器开局会检查。

### 再按注册名挑页

| 表 | 怎样挑页 | 新增国家页时怎么做 |
| --- | --- | --- |
| `ModeSelect`、`DevMode`、`UnitScore`、`CounterProduction` 的对策页 | 先找国家，找不到才找阵营，再找 `Default`。通常只用选中的一页 | 想给一国改一行，先复制整张阵营页再改。只有表头的国家页也会挡住阵营页 |
| `Maneuver` | 有国家页就用国家页，否则用阵营页。缺的单位再查 `Default`，仍缺则用 `DUMMY` | 新国家页只写新坦克，原来同阵营的步兵打法可能全丢。建议也整页复制 |
| `Defense` | 从 `Default` 到阵营再到国家，后面的同 ID 整行覆盖前面 | 可只加本国专有建筑。法国页就只加了巨炮 `GTGCAN` |
| `SpecialTasks` | 同样逐层合并。同名任务按列头识别，整列替换 | 改一项也要把那一列所需参数带齐 |
| 公共页 | `Miners` 里按 `Countries` 选国家。`Rules`、`Passengers`、`SeaScoring`、`Settings` 等各有用途 | 保留原来的页名和表头。`Dictionary` 是词义说明 |

开了 `IgnoreTechTree` 后，发展、生产、对策和防御还可能从其他已注册的页扩充候选。第一次调普通科技树请用标准型。

**原装对照。** 伊拉克用 `Arabs`，苏俄用 `Russians`。两国都属 `Nod`，原装通用表有 `Arabs` 页，没有 `Russians` 页。所以只改 `Nod` 的犀牛，伊拉克那行仍不会变。

| 大厅国家 | 国家注册名，和左栏顺序相同 | 阵营注册名 |
| --- | --- | --- |
| 美国、韩国、法国、德国、英国 | `Americans`、`Alliance`、`French`、`Germans`、`British` | `GDI` |
| 利比亚、伊拉克、古巴、苏俄 | `Africans`、`Arabs`、`Confederation`、`Russians` | `Nod` |
| 尤里 | `YuriCountry` | `ThirdSide` |

### 填表时记住这四条

1. 复制现成行或整页，保留表头、列顺序和公共页。不要在最上方插标题或合并单元格。`ModeSelect` 和 `DevMode` 尤其要保持列位置。
2. 把 ID 和条件按原样写成文本。`OwnCount("HTNK")` 是电脑要读的一串字，别在前面加等号做成 Excel 公式。英文标点照抄。一个格里换行，Windows 版 Excel 可按 Alt + Enter。
3. 普通单位行的 `Name` 用来给人看，`ID` 才用来找单位。模式名、任务列头和设置键保留原写法。同一页别重复填同一个单位。空白、`0` 和 `/` 要按各表的含义分别使用。
4. 保存为 `.xlsx`，关闭表格，再开新局。单机部分设置会刷新，写坏时还可能沿用上一次读成功的内容。重新开局加看日志，最容易确认这次改动。联机时双方进房前统一文件。

## 06 从基地车展开到第一座重工

打开 [ModeSelect.xlsx](YURI/ModeSelect.xlsx) 的 `Arabs` 页。先认三行，能让新国家完成开局后，再检查卖楼救矿、补基地车和扩张。

| 行名 | 优先级 | Enter 什么时候用 | Action 要做什么 |
| --- | --- | --- | --- |
| `Settlement` | 20 | `NotSettled` 还没安家 | `InitialSettlement` 选择展开位置 |
| `Opening` | 19 | `NotOpeningDone` 固定开局没走完 | `FixedOrder` 按顺序造 |
| `Development` | 11 | `Else` 前面的条件都没中 | `ScoreBuild` 按下一节的发展表选建筑 |

优先级高的先试。`Enter` 里用英文分号隔开的条件要同时满足。`Else` 留一条兜底。原表还有高优先级的自救模式，所以电脑突然先补矿车也可能是条件触发了。

### 改固定开局

原装 `Arabs` 页的 **D3 是一个格子**。双击进入编辑，下面五行都放在这个格子里。

~~~text
FixedOrder
RichThreshold = 4000
OrderRich = power, barracks, refinery, war_factory
OrderPoor = power, refinery, barracks, war_factory
ExitWhen = war_factory
~~~

- 初始资金达到 4000，先电厂、兵营、矿厂、重工。低于 4000，先电厂、矿厂、兵营、重工。看的是这家电脑实际开局拿到的钱，难度倍率会影响它。
- `power`、`barracks`、`refinery`、`war_factory` 对应第 04 步认出的本国建筑。也能直接写真实建筑 ID。直接点名 `NAWEAP` 时，换阵营不会自动换成别家的重工。
- 程序会找顺序里第一种还没有的建筑。连续写两次 `refinery` 不会保证造两座。首选重工出现，或者固定顺序里已没有能识别的缺项，开局就能结束。保留原表 `ExitWhen` 写法，别只改这一行来延长开局。要连续补建筑，用发展表。
- 想先排除找富矿的干扰，参考 `ModeSelect_Hard.xlsx` 的 `Default` 页，把安家的 `Action` 单元格改成两行，第一行 `InitialSettlement`，第二行 `SearchRich = no`。会优先原地展开，原地不行才找附近位置。只改这个格子即可。
- 保留自救行时，检查 `SellOrder` 的卖楼名单、`:keep1` 留一座的目标、维修厂和基地车前置。替换掉本国没有的建筑。`OnlyBuildMiners` 是专心补矿车，`SellThenBuildMiner` 会先卖楼筹款。新机制要看程序有没有相应的动作。

**怎么验**　同一国家分两局测门槛上下。看基地车能否展开、实际建筑先后、钱能否撑到第一车矿。发现要先有矿厂才能建兵营，就把矿厂放在兵营前，并检查两条顺序。

## 07 让基地继续发展

### 普通建筑怎么选

打开 [DevMode.xlsx](YURI/DevMode.xlsx) 的本国页。每行一个建筑。以 `Arabs` 页的矿厂为例。

| 列 | 原装填法 | 人话 |
| --- | --- | --- |
| `Name`、`ID` | `Soviet Ore Refinery`、`NAREFN` | 显示名和真实建筑名 |
| `BaseScore` | `10` | 起步 10 分。这里填 `/` 或留空，跳过这行的常规打分 |
| `Cap` | `8` | 已有 8 座就不再靠这行选。`/` 表示此处不限，游戏限制仍然有效 |
| `Bonus` | `CashAfterT < 1000 : +50` 等，每条占格内一行 | 满足条件就加分。多条可以一起生效 |
| `Feedback` | `-10` | 每已有一座矿厂减 10 分 |

假如已有 1 座矿厂，预计资金 `CashAfterT` 为 800，原表小于 1000 加 50、小于 3000 加 30 两条都中。暂时不算第三条矿区奖励，就是 `10 + 50 + 30 - 10 = 80` 分。正常发展从正分前两名里按分数抽一项。缺电、科技前置、没位置等都可能改变实际先落地的建筑。

看重工行还有 `NoEnemyLandConnection : =5`，表示和敌人没有陆路时把该项分数定为 5。`=5` 与 `+5` 效果不同。`SeaScoring` 管各海域的分数。船厂用 `HighestConnectedSeaScore` 时，记得拿有可用海岸的地图验。`Rules`、`Dictionary` 可对照原表查写法。

**当前版本的一个限制**　发展打分会跳过含小写字母或没有大写字母的建筑 ID。新增建筑尽量从注册时就用大写 ID。现有 MOD 使用混合大小写时，先核对程序支持情况，单改表内大小写会和游戏注册名对不上。

### 选好了往哪里放

在 [NexGen.ini](YURI/NexGen.ini) 的 `[BuildingPlacement]` 里编辑原有名单，用英文逗号追加，别把原来有用的建筑删了。

| 键 | 放什么 |
| --- | --- |
| `ExtendBuildings` | 电厂、兵营、重工等，负责往外延伸 |
| `OreBuildings` | 要贴矿的矿厂。奴隶矿厂填展开形态 `YAREFN` |
| `CenterBuildings` | 高科、超武等希望放在基地里面的建筑 |
| `NavalPlacementMode` | `NearestSelf` 尽量靠近己方可延伸建筑，`FarthestSelf` 尽量远离 |

一个建筑只进一组。清除 MOD 里已经不存在的旧 ID，检查建筑段有 `Name=`。程序还按这个名字归类，同名建筑别分到不同组，否则三份摆位名单可能一起沿用旧值。电厂刚落地时会等电表更新。看见短暂等待，先看电量有没变化。

### 矿车要几辆，造出来谁管

1. `UnitRoles.ini` 的 `Miner`、`Refinery` 决定认谁。游戏规则决定矿厂落地送什么车、车能进哪座矿厂。
2. [CounterProduction.xlsx](YURI/CounterProduction.xlsx) 的 `Miners` 页管平时补多少。**`Countries` 填国家注册名**，如 `Russians,Arabs`。只写阵营或只复制了国家页，新国家可能一直没有补车规则。`ID` 填车辆。
3. 复制相似的一行。原装苏军 `BaseCount=3`，`Target` 是 `BaseCount - SurvivalPressure`。`Rules` 页根据开局距离、敌我陆军价值差算压力。`FieldLimit` 为 `floor(EatenFieldsValue / 8000)`，按已覆盖矿田价值限制数量。目标会受 `MinCount`、`MaxCount` 约束，矿田上限最后再卡一次。不要把 3 理解为保底送 3 辆。
4. [NexGen.ini](YURI/NexGen.ini) 的 `[HarvesterMicro]` 管怎么采。电脑开关 `AiMinerOptimize`，玩家开关 `PlayerMinerOptimize`。普通武装矿车照 `StandardMinerTypes=HARV`，超时空照 `ChronoMinerTypes=CMIN`，奴矿照 `SlaveMinerTypes=SMIN`。每种车只放一组，没列入的走游戏原有采矿逻辑。改掉犀牛或灰熊后也看看两项 `ThreatUnit` 的参照车。
5. 在 `Maneuver.xlsx` 给矿车用 `NONE`，别让它跟坦克冲。新奴矿要核对车辆和展开建筑的双向关系。原版尤里的 `SMIN` 与 `YAREFN` 有专门计数处理，换名后另验。

**怎么验**　看一辆车从出厂到找矿、装满、回厂卸空，再出发。然后在矿量足、目标数允许时打掉一辆，看有没有补。开着“显示各方金钱”观察收入，注意同时生产也在扣款。

## 08 让电脑造你想要的兵

### 例子一　给伊拉克加一辆新坦克

假设你已经在游戏里注册了新车 `XTNK`，真人伊拉克能造，想让电脑也造。先用标准型，在陆路通的地图上试。以下第二行是教学示例，第一行是原装犀牛。

1. 打开 [UnitScore.xlsx](YURI/UnitScore.xlsx) 的 `Arabs` 页，找到第 12 行 `HTNK`。**新增**就复制一行，**替换**就改原行。保留老车时别出现两个相同 ID。
2. 按下表填。最后一格留空就是真的空着。

| Name | ID | BaseScore | Bonus | CountPenalty | CountLimit |
| --- | --- | --- | --- | --- | --- |
| Rhino Tank | HTNK | 100 | `NoEnemyLandConnection : -100` | 0 | |
| 新坦克 | XTNK | 80 | `NoEnemyLandConnection : -80` | 5 | 6 |

3. 新车从 80 分起。没有对策配额时，已有两辆就减 10 分，达到 6 辆后这行不再补。没有陆路时再扣 80，分数不为正就不参加普通生产。要写多个 `Bonus`，在同一个格里换行，例如再加一行 `CashAfterT < 1000 : -20`。
4. 去下一节给 `XTNK` 加打法。想让其他苏军也用，再改 `Nod`。想让 Kingslayer 用，还要改它实际读取的两本专表。
5. 如果 `XTNK` 彻底替代了 `HTNK`，在各工作簿用“查找范围为工作簿”搜索旧 ID，连条件里的 `OwnCount("HTNK")`、`EnemyCount("HTNK")`、任务的 `Types`、矿车逃跑参照单位也查一遍。按含义逐处改。只是多一辆车时，仍需保留旧车的规则。

分数表示生产倾向。普通车辆还会考虑已有数量，步兵按自己的队列评分。对策缺口、矿车、救急和任务可能先占队列。给两辆车 100 和 80 分，不能据此保证固定比例。只想核对新车能否下单，可在测试副本临时把同队列的其他常规车基础分和奖励都清零，验完恢复。

### 例子二　敌方出了飞行兵怎么办

[CounterProduction.xlsx](YURI/CounterProduction.xlsx) 的 `Arabs` 页有这两行。每行规定的是这一段敌人数量要增加多少对策兵力。

| EnemyName | EnemyID | MinCount | MaxCount | CounterID | PerEnemy |
| --- | --- | --- | --- | --- | --- |
| Rocketeer | JUMPJET | 1 | 8 | HTK | 0.5 |
| Rocketeer | JUMPJET | 9 | | HTK | 0.2 |

敌方有 10 个飞行兵，前 8 个算 4 辆，后 2 个算 0.4 辆，合计向上取整为 5 辆防空车。已有 2 辆，缺口为 3 辆。同一敌人和同一对策的数量区间不能重叠。还要能生产、没碰到上限，并有钱、有空队列。

### 例子三　让电脑造一辆载人的战斗要塞

在 `UnitScore.xlsx` 的 `Passengers` 页找 `BFRT1`。`Vehicle` 写真实车辆 `BFRT`，`Infantry` 写 `E1*2+GGI*3`，意思是两名大兵加三名重装大兵。`BFRT1` 是这套组合的名字，别和已注册的真实单位重名。再在对应的生产或对策页引用组合名，在立回表给组合分配打法。确认车和乘客都能造、装得下、能上车，最后看满载的车是否出门。

## 09 让造出来的部队会打仗

这里说的**立回**，指电脑拿到单位后怎么集结、走位、找目标、开火和撤退。打开 [Maneuver.xlsx](YURI/Maneuver.xlsx) 的 `Arabs` 页，第 13 行是原装犀牛。给上节的新车再加第二行。

| Name | ID | Role | MinCount | NestRole |
| --- | --- | --- | --- | --- |
| 犀牛坦克 | HTNK | T1TANK | 3 | NESTMOV |
| 新坦克 | XTNK | T1TANK | 3 | NESTMOV |

- `Role` 是平时怎么打。`MinCount` 是出击所需的最低数量，留空无此门槛。填 3 不会帮你造 3 辆，生产上限只有 2 就可能一直等。第一局也可以先留空，观察能否出门。
- `NestRole` 是附近有结盟电脑、共同规划时的打法。留空沿用 `Role`，两者共用 `MinCount`。优先级更高的任务可以先接管单位。
- `Maneuver` 页有总开关 `Enabled` 和各项距离、时机参数。沿用表里已支持的角色名。自己写一个新英文单词，程序没有相应的动作可执行。

| 想要的效果 | 先照哪种单位抄 |
| --- | --- |
| 普通主战车推进，警犬跟队 | `HTNK → T1TANK`，`DOG → DOGTANK` |
| 普通作战步兵，或能展开的大兵 | `E2 → JJ`，`E1 → GI` |
| 防空车，恐怖机器人 | `HTK → COUNTER_AA`，`DRON → SPIDER` |
| 磁电或脑车，战斗要塞 | `TELE / MIND → YURITANK`，`BFRT → YAOSAI` |
| 武直，战机，潜艇 | `SCHP → WUZHI`，`BEAG → FTRMOV`，`SUB → T1NAVI` |
| 基地车，矿车，暂时只用基础守卫 | `SMCV → MCVMOV`，`HARV → NONE`，`V3 → DUMMY` |

**怎么验**　先在一对一地图里看 `XTNK` 真的从重工驶出，能集结、离开基地、找到敌人并开火。再加相邻的电脑盟友测 `NestRole`。如果只看到了生产图标，还没有验到出厂和战斗。

## 10 让电脑造防御塔和用超武

先查游戏里这个建筑走哪条建造队列。普通建筑看 `DevMode.xlsx`，防御栏的项目看 [Defense.xlsx](YURI/Defense.xlsx)。原装铁幕和核弹发射井也在防御表里。超武建好之后怎么选目标，另看 [SuperWeapons.ini](YURI/SuperWeapons.ini)。

### 照着防空炮做一座新塔

1. 在 `Defense.xlsx` 的 `Settings` 页检查 `Enabled=yes`。`MobileAir`、`NavalBombardment`、`Infiltrators` 分别列出机动空军、海上远程火力和渗透单位。新威胁也要补进去。
2. 复制 `Arabs` 页的 `NAFLAK` 行，把 `ID` 换成自己的塔。先用简单试验值，`Base` 填 20，`Cap` 填 1，`Feedback` 填 0，`Placement` 填 `AntiAir`，其他条件先清空。正常情况下能造、有钱、有位置就有机会选它。确认能落地后再改回你想要的条件。
3. 原装防空炮 `Base=0`，`Feedback=-20`，`Bonus` 写 `NavalBombardmentLosing:40; EnemyMobileAirValue>=5000:20`。这里多条奖励用英文分号隔开。普通防御只考虑合格的正分项，最高分并列就等概率抽取。补电或等格子时可以保留这次选择。
4. `Placement` 决定位置。`Front` 靠前，`AntiAir` 尽量罩住高价值建筑，`Ini` 参考 INI 分组。防空选址不把同 ID 的塔当成保护价值，已被同类塔覆盖的其他建筑按一半价值算。同分优先拉开两塔距离。
5. `Pull` 如 `NATECH,0.5`，在目标得正分又暂时造不了时，给指定前置建筑增加相应的建造意愿。`PullGroup` 相同且指向同一前置时取组内最高贡献。想让它能补高科，发展表里也得有这座高科。

**带星号的 ID 有特殊用途。** `NALASR*` 是先造好、等遇险再放的哨戒炮。`Release` 定放置时机，例如 `HomeLosing,UnhandledIntruder`。`SellWhenIdle` 涉及闲时变卖。要做普通落地塔就复制普通塔，别把星号带过去。

### 超武建好了却不用

先开房间超武选项，等建筑有电、冷却完成。到 `SuperWeapons.ini` 查 `[Settings] Enabled=yes`。`[Groups]` 等号左边填**超武注册名**，右边套现有施放逻辑。下面是文件中的真实写法。

~~~ini
[Groups]
NukeSpecial=MajorSP
IronCurtainSpecial=IroCurtainSP
ChronoSphereSpecial=ChronoSphereSP
~~~

铁幕右边确实拼成 `IroCurtainSP`，照原文保留。`IronMinimumValue=1800` 是没有专用小队时临战保护的价值门槛，`ProtectionBuildings` 是保护建筑名单。换了超武类型、作用范围或目标限制，分别测试能否选中目标和实际施放。凭空增加一个新组名不会实现新技能。

## 11 教电脑做特殊任务

打开 [SpecialTasks.xlsx](YURI/SpecialTasks.xlsx)。`Settings` 页改开关，国家或阵营页从左往右**一列一个任务**。复制一列最接近的任务，按左边 `Key` 逐格填。想新增就给列头起唯一名字，想覆盖阵营已有任务就用原列头。

| 要填的地方 | 怎么填 |
| --- | --- |
| `Name`、`Action` | 前者写给人看，后者必须是已经实现的动作。比如抢建筑用 `Capture`，驻军用 `Garrison` |
| `Uses` | 留空尝试一次，正整数控制尝试次数，`/` 可以反复尝试。尝试不保证成功 |
| `StartTrigger`、`StartT`、`WindowT` | `OpeningMode` 从进入固定开局算起。`StartT` 定开始时间，`WindowT` 定随机等多久。1 T 是 1260 游戏帧，实际秒数随游戏速度变化 |
| `Probability` | 填 `1` 必试，`0.5` 或 Excel 数值 50% 表示一半。调试时先用 1，窗口先填 0 |
| `Unit`、`Count`、`Types`、`Radius` | 派谁、多少个、搜哪些目标、搜多远。各动作实际用到的参数不同 |
| `Transport`、`Product` | 载具或本动作需要的产品。要按同类任务填写。辐射车可引用组合名，防快攻则填防御建筑 |

**先试抢油井。** 在 `Arabs` 页找到 `CaptureOpening` 列，保留 `Action=Capture`，`Unit` 换成你能造的工程师，`Types` 先只写 `CAOILD` 或自己的油井 ID。原表 `Radius=38`，`EnemyCloserReject=yes`。选一张油井近、敌人远的图。看工程师能否生产、走到油井、占领并使油井易主。没有合适目标时换图再验。

**再试苏军大图防快攻。** 原装通用表 `Arabs`、`Nod` 页都有 `AntiRush` 列。改了坦克，先补 `Types` 的敌我坦克名单。以下条件要一起看。

- 己方还没有名单内的坦克，敌我建筑外围之间有陆路，最短路至少 `MinRoute=60` 格。隔海无路不触发。
- 敌方坦克正在射程内攻击本家的矿车或建筑。参战地面部队连同随行成员合计价值低于 `MaxValue=5000`，正好 5000 不算。
- `Radius=15` 用来跟踪靠近矿车或建筑的坦克，仍在攻击的也保留。`Unit=DRON` 走车辆队列，`Product=NALASR` 用来放哨戒炮。换 MOD 时要保证这两件东西能生产和放置。
- 重工已决定生产或正在生产的一辆矿车先完成。来袭坦克离开、被寄生或阵亡，任务停止追加订单，已开工的正常交付。Kingslayer 原装专表没有这一列。

其他动作可对着现有页找。`Arabs` 有铁幕小队、偷家和辐射车。`GDI` 有超时空小队、盟军偷家和资源岛。`YuriCountry` 有狂兽人、神经突击车、脑车过载和俘虏。改了电厂，还要查 `Settings` 的 `DrainPlants` 防吸电名单。任务里某些兵种、兵营检查和技能操作仍写在程序里，换了全新阵营要逐个验证。

## 12 按玩法补齐难度和特殊机制

### 三档难度分开调

下表是本版 [NexGen.ini](YURI/NexGen.ini) 的 `[Difficulty]` 实际值。用档位前缀加键名，例如 `Easy_InitMoney=0.8`。改完开新局。改工作簿不会跟着改这些倍率。

| 大厅难度 | 文件后缀 | 开局钱 InitMoney | 价格 Discount | 跨科技 IgnoreTechTree | 复制 GodsToy | 普通攻防 BodyStrength |
| --- | --- | --- | --- | --- | --- | --- |
| 娱乐型 | `_Easy` | 0.8 | 1.0 | no | no | 0.75 |
| 标准型 | `_Normal` | 1.0 | 1.0 | no | no | 1.0 |
| Kingslayer | `_Hard` | 1.0 | 0 | yes | yes | 1.0 |

- `Income` 是采矿收入倍率，`BuildSpeed` 是建造速度倍率。本版三档这两项都为 1.0。`Discount=0` 免订单费用，仍要花建造时间。维修等其他花费照旧。
- `GodsToy=yes` 让同类兵营、重工或船厂按一份订单分别出兵，空指部不复制。`IgnoreTechTree=yes` 可以跨阵营并跳过科技前置，生产设施、地图科技等级、数量限制和房间超武开关仍需检查。
- `BodyStrength` 只调普通攻防。攻击方乘，防守方除，与各自的火力和防御附加效果（AE）相乘。娱乐型打无加成玩家约为 75%，反过来约为 133%。双方同倍率会相抵，实际伤害还有取整。缺项、无效或非正数按 1.0。它不改变最大血量、移速、装填和心控、起吊等特殊效果。

**别拿原装 Kingslayer 验普通经济。** [固定开局](YURI/ModeSelect_Hard.xlsx) 初始资金至少 4000 时依次造 `NANRCT`、`NAHAND`、`GAWEAP`。低于 4000 时是本国电厂、兵营、重工。两条都没有矿厂。[发展表](YURI/DevMode_Hard.xlsx) 也没有矿厂。[对策表](YURI/CounterProduction_Hard.xlsx) 的 `Default` 和 `Miners` 只有表头，`Rules` 仍会计算生存压力。`ReserveRichOrder=yes` 在需要付费时为高资金开局留钱，当前免费。

如果要困难档也正常采矿，先备份七本 Hard 表。最简单的起点是把它们移出 `YURI`，让该档回到已经调好的通用表，同时把 `Hard_Discount` 改回 1.0，`Hard_IgnoreTechTree`、`Hard_GodsToy` 设为 `no`。要保留专表，就同时改开局、发展、补车和跨阵营订单。只关闭跨科技可能让它卡在第一座外军建筑。

反过来，做不采矿的玩法时，两条固定顺序和可用发展页的实际建筑项都要去掉矿厂。开启跨科技时还要检查其他可选页。条件文字里提到矿厂不影响判断。这样电脑可以跳过等首矿落地这一步，照旧朝矿区延伸，仍受合法摆位限制。

### 其他开关按需查

| 想改什么 | 到哪里找 |
| --- | --- |
| 哪些建筑挨打就修，哪些要留够钱再修 | `NexGen.ini → [RepairMechanism]` 的 `HitRepairList`、`CashRepairList1/2` 和 `CashLimit1/2` |
| 快被摧毁时卖楼、重复矿厂、苏军核电后卖小电厂 | `[SellMechanism]` 的 `EmergencySell`、`EmergencySellBuildings`、`SellRedundantRefineries`、`SellSovietPowerAfterNuclear`。这几类行为分别开关，建筑本身也得能出售 |
| 识破间谍、幻影、隐形 | `[YiYanDZhen]` 下分档的 `AntiSpy`、`AntiMirage`、`AntiCloak` |
| 队友响应信标、投降、主工厂选择 | `[AICoordination]` 的 `Enabled` 和 `Ratio`，以及 `[FinishingTouches]` 的 `SurrenderValueThreshold`、`PrimaryFactoryMode`、`PrimaryAirFactoryMode` |
| 电脑觉得打不打得过 | [CombatEstimate.ini](YURI/CombatEstimate.ini) 的 `[Estimate]`，如 `MaxFrames`、`CloseMargin`、`StrongMargin`。先把武器和护甲对准，再调判断门槛 |

### 电脑队友合编

互相结盟且开局点双向陆路在 30 格内的电脑可以连成一组，也可经其他盟友连通。本版称为“队邻”。它们一起规划立回，仍由各家生产和发令。失去最后一个电脑队邻后恢复普通打法。

`NESTMOV` 发现 68 格内有可达的敌方建造厂时优先前压，否则按分兵规则作战。`NESTDOGMOV` 跟队挡炮并避开擅长杀兵的敌人。通用表里法国主战车也能合编，遥控坦克保留 `YAOKONG`，尤里步兵 `YURI` 用 `JJ`。困难档看 [自己的立回表](YURI/Maneuver_Hard.xlsx)。

`Maneuver` 页可增加 `SpreadInfantry`、`ReinforceField`、`PressAdvantage` 三个键，分别控制步兵分散与脱困、外队增援、占优时的接战处理。默认开启，填 `no` 关闭相应选项。

### 新单位想沿用旧的特殊操作

在 `UnitRoles.ini` 的已有段内合并下面的示例。左边换成自己的 ID。生产、立回和任务表仍用左边的真实 ID。

~~~ini
[Aliases]
NEWT=TELE
NEWM=MIND
NEWDEST=DEST
NEWASW=ASW
NEWBOMB=ASWBomb

[Control]
PsychicCountries=YuriCountry,Example
~~~

- 磁电和脑车先参考 `YURITANK`。磁电起吊还要有 `IsLocomotor=yes` 的实际弹头，`NESTMOV` 也会检查。脑车会尽量在射程边缘作战，磁电车会停车起吊、选落点松手。更换重力、速度或运动方式后重新实测。驱逐舰和反潜机要检查 `Spawns`、子机和炸弹。别名只能复用支持的操作。
- 需要俘虏处理时再加 `PsychicCountries`，同时核对任务列。Hard 的 `Settings` 还有 `PsychicControl`、`ParasiteGrinder`、`AssignMutants`，分别涉及跨阵营心控、被寄生车辆回收和兽人分配。
- 新护甲按 `[ArmorTypes]` 声明顺序接在原有 11 项后。保留默认倍率或继承，避免循环。核对 `Versus.护甲名` 与 `ForceFire`、`Retaliate`、`PassiveAcquire`。填写基础 `Verses` 时保留完整 11 项。
- 自定义导弹看子机的 `Missile.Custom`，分别检查普通与精英的伤害、武器和弹头。不要假设精英武器会自动沿用普通武器。预测只计算能识别的成员，资料不全会偏高或偏低。伊文的拆弹、提前引爆和连锁也不能只看预测。拿同一目标实射验证。

### 修改电脑聊天

开大厅的“AI聊天”，在 `NexGen.ini` 的 `[Chat]` 设 `Enabled=yes`，用 `Language=zh` 或 `Language=en` 切语言。用 UTF-8 打开 [AIChat.ini](YURI/AIChat.ini)，保留段名、编号和 `{a}`、`{b}` 占位符，只改等号右边。例子放在原有的 `[test_mode]` 段。

~~~ini
1.zh=[打我还开内挂啊|你这内挂能分我一半不]
~~~

`[hello]` 是开场，`[clash]`、`[unit_hit]` 是交火和受击，`[help]` 是求援，`[miners_talk]` 是矿车话题。`[poker]`、`[groups]` 管闲聊和编队，`[lead]`、`[tail]` 管句首句尾。新编号不会新增触发条件。测试模式话题只有敌方真人开了测试模式才可能出现，每局至多一句。`.mildZh`、`.mildEn` 对应关闭粗口时的版本。空行会沿用内置内容。台词在本机显示，想让大家一样就一起分发。查 `NexGen.log` 的 `NCHAT AIChat.ini entries=`，要看具体发言可开 `Diagnostics=yes`。

## 13 照着接一个新国家

假设你给苏军 `Nod` 加了国家 `Example`，还用原来的电厂、兵营和基地车，换了重工 `FACTX`、普通矿车 `MINX`，新增主战车 `XTNK`。这些名字只演示填在哪。游戏里要先有对应的单位和国家。

| 顺序 | 具体要改的地方 | 怎么看做对了 |
| --- | --- | --- |
| 1 | 游戏和完整规则里登记 `Example`，`Side=Nod`。补好建筑、矿车和坦克的权限、科技前置、工厂、矿车卸矿关系。大厅按正确序号加入该国 | 手选新国家能进图，真人能造三件新东西 |
| 2 | `UnitRoles.ini` 只给 `[Roles.Example]` 写 `WarFactory=FACTX` 和 `Miner=MINX`。不改整个 `Nod` | 其他苏军仍用 `NAWEAP` 和 `HARV` |
| 3 | `ModeSelect` 若开局只用四个通用词就可沿用 `Nod`。自救行点名了旧重工，复制整页为 `Example`，把 `SellOrder` 中的 `NAWEAP:keep1` 改为 `FACTX:keep1` | 两种起始资金都能走到新重工 |
| 4 | `DevMode` 复制 `Nod` 为 `Example`，替换重工行。`NexGen.ini` 补建筑延伸、维修、变卖名单，把 `MINX` 加到 `StandardMinerTypes` | 重工会摆、能修，矿车找到矿并交钱 |
| 5 | `CounterProduction` 的 `Miners` 复制苏军那一行，`Countries` 只填 `Example`，`ID` 改 `MINX`。对策和苏军相同就沿用 `Nod` | 打掉矿车后，有钱有矿能再造 |
| 6 | `UnitScore`、`Maneuver` 各复制整张 `Nod` 为 `Example`，旧矿车换 `MINX`，再按第 08、09 步加车和打法 | 新车出厂参战，矿车不跟队冲锋 |
| 7 | `Defense`、`SpecialTasks` 先继承 `Nod`。需要识别新坦克时，复制完整 `AntiRush` 列到国家页并把 `XTNK` 加入 `Types`。会遇到新车的其他国家也检查一次 | 新国家能触发目标任务，原苏军的其他任务仍在 |
| 8 | 逐本处理使用中的难度专表，再测一次原来的苏俄和伊拉克 | 新旧国家都能玩，换档也不读错表 |

做**全新阵营**时，先在游戏和合并稿里登记阵营及所属国家。把最相近的阵营页复制成自己的阵营注册名，七本表都走一遍。先留能用的建筑、兵种和动作，按第 04 步核对基础身份，再把每个国家加入适合它的 `Miners` 行。原版明明能用，换了 ID 却失效时，特别留意三处。

- **抢建筑和驻军。** 当前有一处等待步兵生产的判断直接检查 `NAHAND`、`GAPILE`、`YABRCK`。全新兵营即使能正常出兵，也要专门试这两类任务。
- **战机。** 原装战机的特殊生产计算点名 `BEAG`、`ORCA`，停机位看 `GAAIRC` 和 `AMRADR` 的 `NumberOfDocks`。给新飞机填 `FTRMOV` 只能指定打法，不能替它完成这部分适配。
- **奴矿。** 普通身份识别可以看展开关系，发展表还专门合计尤里 `SMIN` 和 `YAREFN`。换了两种形态的 ID，分别在展开和收起时核对是否重复补造。

这些地方如果复现了问题，需由维护程序的人核对对应判断。继续抬高生产分解决不了注册名不匹配。

## 14 开一局看电脑到底做了什么

1. 从测试副本的 `启动游戏.bat` 进遭遇战。普通陆地图，固定出生点和国家。先一台标准型电脑，正常科技、有矿、陆路互通。先用够走完开局的资金，再用低资金测备用顺序。
2. 勾选“全图可见”“显示各方金钱”“保存录像”。关掉“测试模式”，它会改变玩家与电脑的伤害，还会挡住心控、起吊、寄生和超时空抹除等操作。
3. 先别进攻，观察展开、第一轮建筑、交矿和出兵。再派兵到对方基地附近，观察防守。测防空就实际出飞机，测抢油井就选有油井的图。每次只改一件事，保留原表方便退回。
4. 退到大厅，按修改时间查这一局的文件。保存录像得到的是对局数据。要画面和声音得另录。

### 按顺序看三个地方

| 位置 | 搜什么 | 能确认什么 |
| --- | --- | --- |
| `YURI\Client\RA2AI\Logs\launcher.log` | `SESSION START`、`bot=true`、`Rust AI PID` | 本局是否启动决策程序。联机客端看到 `bot=false` 可以正常 |
| 同目录最新的 `*-bot.log` | `connected`、`ready f=`、`books h=`、下一行文件名、`actors` | 连接上了吗，哪家电脑、哪个国家、哪个难度，具体读取了哪七本 |
| `YURI\NexGen.log` | `NexGen.dll`、`AI难度套用`、`NTECH config`、`NMIN assign`、`NMIN unloaded` | 游戏侧组件、倍率、跨科技、派车和卸矿。矿车细查可临时打开 `MinerDecisionLog` 和 `DockTrace` |

本版一局标准型伊拉克的日志摘录如下。文件列表后还有各模块的读表状态。

~~~text
books h=1 country=Arabs level=Normal
Normal ModeSelect.xlsx,DevMode.xlsx,UnitScore.xlsx,CounterProduction.xlsx,Maneuver.xlsx,SpecialTasks.xlsx,Defense.xlsx
~~~

这家是 `h=1`，读的是无后缀七本。`books` 能确认文件，具体哪个页生效还要按第 05 步判断。继续搜 `#1 cash=` 看这家的钱和现存单位，搜 `立回 h1` 看角色和编队。`error=None` 表示这个模块没有报读表错误。`error=Some`、`retained` 或 `ERROR` 要看后面的具体文件和原因。生产表和对策表一起读取，一本有错，两本的修改都可能没生效。`sent`、`ok` 只是指令记录，是否落地、出厂、交矿和打出伤害要看后续状态。

开了录像后，`YURI\Client\RA2AI\Records\本局编号\` 通常有 `map.ini`、`spawn.ini`、当局工作簿、日志、`manifest.json` 和 `record.pb.gz`。排错时另外留好对应的基础规则版本、`UnitRoles.ini` 和改动清单。录像目录不包含完整 MOD。

### 发布前逐项打勾

- [ ] 同一个国家，正常钱和低钱都能展开、通电、出重工，经济没有卡死。
- [ ] 矿车至少完成一轮交矿，丢车后能按设定补。无矿玩法另验能否继续发展。
- [ ] 目标单位真的出厂，能集结、出门、开火。没有把矿车当战斗车。
- [ ] 遇到空军时会补防空，塔能落地。主打的特殊任务和超武见过实际效果。
- [ ] 每个可选国家至少试一次，保留的难度逐档确认文件和倍率。海军、岛图、合编按 MOD 支持范围另测。
- [ ] 导出后的玩家副本重新开过局，玩法与开发副本一致。联机另按第 16 步测。

## 15 制作玩家用的规则包

只有自己开发时，可以继续用 `data\rulesmd.ini`。发给玩家有两种做法。允许公开完整基础规则就保留这份明文，跳到第 16 步更新清单。想少带一份完整明文，就按下面步骤导出。本节操作要用到**已经验证过的开发副本**。

1. 退出游戏和大厅。完整复制一份接入测试目录，例如 `D:\MyMod\玩家版`。后续只有玩家版要移走基础明文，开发副本留着。
2. 回到 `D:\MyMod\接入测试`，确认同级能看见 [导出AI规则.ps1](导出AI规则.ps1)、`bot`、`data`、`mp-files.json`。在资源管理器地址栏输入 `powershell` 回车。出现的窗口就在这个文件夹里。
3. 如果采用第 03 步的目录结构，可以直接复制下面一行。输出目录必须是**还不存在**的新名字。上次失败也可能留下空目录，重试就换 `导出 v2`。

~~~powershell
.\导出AI规则.ps1 -Rules '.\data\rulesmd.ini' -OutputDirectory '..\导出 v1'
~~~

4. 打开测试目录旁边新出现的 `导出 v1`。只会得到两份文件。按照下表放进**玩家版**。先备份玩家版旧清单，别把 `导出 v1` 文件夹本身套进去。

| 导出的文件 | 放到哪里 |
| --- | --- |
| `导出 v1\data\NexGen.rules` | `玩家版\data\NexGen.rules` |
| `导出 v1\mp-files.json` | `玩家版\mp-files.json` |

5. 把 `玩家版\data\rulesmd.ini` 移到玩家版外。保留 MOD 游戏本身需要的 MIX、散装规则、资源和地图。如果发布靠 MIX，检查 `玩家版\YURI\rulesmd.ini` 有没有遗留的测试覆盖。如果游戏必须靠散装文件运行，就保留它。
6. 从玩家版启动，重做第 14 步的关键试局，退出再核对清单。建筑种类或占地改过时，游戏会写出 `YURI\nx_footprints.txt`，用实际运行后确认过的版本核对。

**导出能做什么。** 脚本读取你给它的完整规则，生成 AI 需要的压缩数据，把清单里的 `data/rulesmd.ini` 改为 `-`，写入 `data/NexGen.rules` 的摘要，并给版本名加 `-pack`。它不替你打包游戏，也不会更新工作簿、INI、DLL 或新 MIX 的记录。规则包仍能解析出单位名和部分数值。若在意保密，发布前检查整个玩家目录里有哪些明文。

## 16 更新联机清单并发给玩家

### 先分清两个检查

- **目录里的 `检查联机版本.bat`** 用 [mp-files.json](mp-files.json) 对照当前文件。每条记录左边是相对路径，右边是一串根据文件内容计算出来的数字和字母，叫 SHA-256 摘要。`-` 表示这个位置应该没有文件。清单里没有列出的新文件不会自动检查。
- **大厅的文件检查** 还看 [FHCConfig.ini](YURI/Resources/FHCConfig.ini) 等设置。增加需要各端一致的 `YURI` 内 MOD 资源，可在 `[FilenameList]` 末尾按下一个不重复的编号添加，如原表末尾是 51，就用 `52=MyMod.mix`。这里的路径从 `YURI` 算起。新增文件也要纳入作者清单。改大厅版本显示用 [ClientDefinitions.ini](YURI/Resources/ClientDefinitions.ini) 的 `LocalVersion`。只改 JSON 的版本名不会改大厅显示。

### 按你亲自改过的文件更新

1. 先在**玩家版**运行 `检查联机版本.bat`。把每个“文件差异”与自己的改动逐一对照。陌生 DLL、漏复制的表、意外出现的散装规则，先查明来源。没有差异也要检查自己新增的资源有没有列进清单。
2. 只换了基础规则包、其他文件全没改而且检查通过，可以跳到下面的两端试局。否则备份清单到玩家版外，在**玩家版根目录**打开 PowerShell。
3. 复制下面整段，先在文本编辑器里改最前面的三项，再粘贴运行。它只输出一份 `mp-files.review.json` 供复核，原清单仍在。

| 要改的变量 | 举例 |
| --- | --- |
| `$version` | 换成这次发布的名称，如 `MyMod-1.0` |
| `$changed` | 只填确认新增、修改的路径。示例是两本表。如果还改了身份和大厅，就继续加 `'YURI/UnitRoles.ini'`、`'YURI/Resources/FHCConfig.ini'` 等。各项用英文逗号隔开，路径用正斜杠 |
| `$removed` | 明确撤下的可选文件。例如 `@('YURI/UnitScore_Normal.xlsx')`。没有就保留 `@()` |

**如果改了 `YURI/NexGen.ini`**，请先让玩家版的 `[Chat]` 段沿用本版原装六行设置及写法。检查器会把个人聊天偏好还原为默认值再计算，这样下面的普通文件摘要才会和它一致。六行分别为 `Enabled=yes`、`Language=zh`、`StrongLanguage=yes`、`Diagnostics=no`、`HotkeyHints=yes`、`MatchEvents=yes`。只改个人聊天偏好时，无须更新这项。`AIChat.ini` 原装也不参与核心核对。

~~~powershell
& {
    $ErrorActionPreference = 'Stop'
    $version = 'MyMod-1.0'
    $changed = @('YURI/UnitScore.xlsx', 'YURI/Maneuver.xlsx')
    $removed = @()

    $root = (Get-Location).Path
    $out = Join-Path $root 'mp-files.review.json'
    if (Test-Path -LiteralPath $out) { throw '先处理上次的 review 文件' }
    $m = Get-Content -LiteralPath '.\mp-files.json' -Raw -Encoding UTF8 |
        ConvertFrom-Json
    $m.version = $version
    foreach ($name in ($changed + $removed)) {
        if ($name -notmatch '^(YURI|bot|data)/' -or $name -match '\\|:|\.\.') {
            throw "请检查相对路径 $name"
        }
        $p = Join-Path $root $name
        if ($name -in $removed) {
            if (Test-Path -LiteralPath $p) { throw "文件还在 $name" }
            $value = '-'
        } else {
            $value = (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToLowerInvariant()
        }
        $m.files | Add-Member -MemberType NoteProperty -Name $name -Value $value -Force
        Write-Output "$name  $value"
    }
    $json = $m | ConvertTo-Json -Depth 5
    [IO.File]::WriteAllText($out, $json, [Text.UTF8Encoding]::new($false))
    Write-Output "请复核 $out"
}
~~~

4. 用文本编辑器核对新清单的版本名和刚列出的路径。确认后把旧 `mp-files.json` 移到玩家版外，将 `mp-files.review.json` 改名为 `mp-files.json`。文件扩展名要显示出来，防止尾巴多一个 `.json` 或 `.txt`。
5. 再运行 `检查联机版本.bat`。应显示“联机核心文件核对通过”。还有差异就针对报出的路径查。已添加新资源时总项数可以超过 116。版本名相同也要对照核对码，原装码只用于检查最初的副本。

### 用同一份玩家版试联机

1. 发布包保留第 01 步的目录结构。清掉准备分发的副本中的个人记录、测试录像、存档、账号相关设置、旧清单备份和不打算公开的工程资料。不要把自己平时玩的整个目录原样发出去。打包后另找空目录解压，再跑一遍版本检查和启动。
2. 房主和客端用同一份成品，分别核对通过、核对码一致。再对照实际地图和清单外资源。各端用不同昵称，关掉表格和编辑器后进房。不要局中单方面保存配置。
3. 局域网先开一房，放一台目标国家电脑。房主负责电脑决策，客端跟随同步指令。双方核对开局、首辆新车、战斗和结算。房主战败后留到结束，当前没有房主迁移。纯真人联机不会启动 AI 决策进程。
4. 计划提供公网联机时，再用实际的 CnCNet 房间试一次。记录双方版本、核对码、地图、国家、难度和录像。局域网通过只能说明这次局域网试局的结果。

### 下次更新和回退

| 这次改了什么 | 下次要重做什么 |
| --- | --- |
| 基础规则、国家、科技树、武器或护甲 | 更新游戏和合并稿。用包发布就重新导出，再更新清单、复测 |
| 只改七本表或 AI 的 INI | 不用重导基础规则。把改过的文件放进玩家版，更新相关清单项并开新局 |
| 只换一张地图 | 通常不重导。统一地图，检查本局地图是否覆盖关键字段，列入清单的地图也要更新摘要 |
| 新增或撤下专表 | 更新清单中对应路径的摘要或 `-`，查 `books h=` 和文件列表，确认真的换了文件 |
| 新版出问题 | 保留出错局的日志和录像。整体切回上一次验证过的游戏、规则、配置和清单，再用相同开局复查。只退一张表容易留下别的版本差异 |

## 17 按现象排查

| 你看到的情况 | 先查这里 | 下一步 |
| --- | --- | --- |
| 大厅能开，点开始就退 | 有没有覆盖启动器和扩展，通用七本表是否齐全 | 看下面的启动预检，再查 `YURI\Client\client.log` 和 `launcher.log` |
| 提示端口被占用 | 上一局是否还没退出 | 正常关闭旧对局。房主本地端口用 14521，不用改路由器 |
| 电脑完全不动 | 有无电脑位、房主的 `bot=true`、`Rust AI PID`、`ready`、`actors` | 没启动先查入口和依赖。已连接就看国家、模式页和安家行 |
| 出生国家不对，只有随机时不对 | `Sides` 顺序、`RandomSelectors`、禁用序号 | 对照 `spawn.ini` 和 `country=`，再看地图有没有强制国家 |
| 基地车出来一直不展开 | `MCV`、`Yard`、`DeploysInto`、`InitialSettlement` | 换一张平地试原地展开，核对占地和开局点 |
| 造到某一步停了 | 两条 `Order`、当时的钱和电量、首选建筑 | 用相同国家手造一次，查权限、前置、可摆位和房间限制 |
| 重工后停止发展 | `Else → ScoreBuild`，发展页是否有合格且分数为正的建筑 | 查空白页、建筑 ID 大小写、数量上限和前置是否可补 |
| 只送第一辆矿车，以后不造 | `Miners.Countries`、`FieldLimit`、`SurvivalPressure`、难度 | 检查首选车型和工厂权限。Hard 原装不下常规补车订单 |
| 矿车出厂但不交钱 | 车型分组、卸矿入口和矿厂匹配 | 看 `NMIN assign`、`NMIN unloaded`，区分没派车、堵门和不能卸货 |
| 造兵表有新车，战场上没有 | 实际命中的文件和页、`BaseScore`、`Bonus`、上限 | 查是否陆路断开、任务或对策占了重工，确认真的能出厂 |
| 有车却不出门 | `Role`、`MinCount`、`NestRole`、是否被任务占用 | 看 `立回 h` 的角色与编队。查有没有能到达、能攻击的目标 |
| 只改一个国家，其他兵突然不按原来打 | 新国家页是否只有一行 | 对照第 05 步，复制完整阵营页再改。防御和任务按覆盖方式处理 |
| 改了表没反应，或者旧策略还在 | `books h=`、`error=Some`、`retained` | 查难度、表头、重复 ID、Excel 公式和文件格式。保存关闭后重开 |
| 读表报 `overlapping` 或 `missing survival pressure` | 对策区间重叠，或 `Rules` 页缺压力规则 | 还原公共页，保留完整表头，逐段改数量边界 |
| 特殊任务没发生 | `Settings`、动作名、目标、概率和触发条件 | 暂把概率改成 1，窗口改成 0，安排合适目标再试 |
| 导出提示 `Expected a complete MOD rules file` 或 `Flatten` | 输入文件缺必要段，或者还在引用别的文件 | 回第 03 步展开包含和继承，再换一个新输出目录 |
| 检查通过，进房仍提示版本不同 | 大厅版本、`FHCConfig.ini`、房间选项、地图、清单外资源 | 把双方文件放到同一发布版本，重开大厅再进房 |

### 可选的启动预检

如果已经从这个副本的大厅点过开局，目录里留着相应的 `YURI\spawn.ini` 和地图，退出对局后可以在副本根目录的 PowerShell 中运行下面三行。只做启动条件检查，报告写在系统临时目录，不会发起新对局。

~~~powershell
$report = Join-Path $env:TEMP ("NexGen-" + [guid]::NewGuid() + ".txt")
Start-Process -FilePath '.\YURI\RA2AI.Game.exe' -WindowStyle Hidden -Wait -ArgumentList '--check-only','--report',('"' + $report + '"')
Get-Content -LiteralPath $report -Encoding UTF8
~~~

看到 `PASS` 说明这次预检检查的文件、房间参数、地图路径和端口满足要求。它无法判断工作表里的策略对不对。遇到 `FAIL` 就先处理报告点名的问题。找不到 `spawn.ini` 先回大厅生成这一局的配置。

### 要请别人一起查时

把下面几行填好，附同一局的日志、录像和修改过的相关行。只提供能分享的文件，先检查玩家名、本机路径等个人信息。

~~~text
游戏版本和核对码 =
地图、模式、开局钱、关键房间选项 =
电脑国家注册名、难度、位置 =
改过的文件、页名、ID 或任务列 =
原本应该发生什么 =
实际发生了什么，最早在哪一帧或哪一步 =
换回上一次正常配置后是否复现 =
~~~


