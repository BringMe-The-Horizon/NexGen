# Runtime settings and labels

[简体中文手册](../MOD接入说明.md) · [English guide](../ModdingGuide.md) · [Design workbooks](README.md) · [NexGen](../README.en.md)

Use this reference alongside the files in [YURI](../YURI/). It translates the Chinese comments and display labels used by **NexGen-0101-rush**. Keep the keys, action names and IDs in the original files. In a workbook, `说明` means “description”. The lobby labels `娱乐型AI` and `标准型AI` correspond to Easy and Standard. Kingslayer uses Hard.

[General settings](#general-settings) · [Combat prediction](#combat-prediction) · [Unit roles and superweapons](#unit-roles-and-superweapons) · [Workbook settings](#workbook-settings) · [Mission names](#mission-names) · [Unit and building names](#unit-and-building-names)

## General settings

Open [NexGen.ini](../YURI/NexGen.ini). A semicolon starts a comment. Use comma-separated rules IDs for lists. Match the configuration on all machines before a multiplayer game. The chat preferences below apply locally.

### Difficulty and detection

`[Difficulty]` uses `Easy_`, `Normal_` or `Hard_` before each key. [See all three presets](../ModdingGuide.md#12-difficulty-and-special-mechanics). `NexGen.dll` reads the values directly.

| Key | Effect |
| --- | --- |
| `InitMoney` | Multiplies starting funds. 2.0 doubles them. |
| `BodyStrength` | Multiplies outgoing ordinary damage and divides incoming ordinary damage for units and structures. Stacks multiplicatively with Ares Attach Effects. Invalid or nonpositive values use 1.0. Special warheads such as lifting and mind control retain their effects. |
| `Income` | Scales mining income through deterministic adjustments to each increment. 1.5 adds 50%. |
| `BuildSpeed` | 2.0 gives twice the build speed. |
| `Discount` | Fraction of the price paid. 1.0 is full price, 0.5 is half and 0 is free. |
| `GodsToy` | All matching Barracks, factories or shipyards produce from one paid order. Airfields are excluded. |
| `IgnoreTechTree` | Allows cross-side production and skips prerequisites. Available factories, map tech level, caps and superweapon options still matter. |

Under `[YiYanDZhen]` the three independent level-specific detection switches are all on in this release. `AntiSpy` recognizes enemy spies. `AntiMirage` lets native targeting and moving fire recognize disguised, stationary Mirage Tanks. `AntiCloak` locates cloaked enemies without changing their cloak state. Normal target, range and firing rules apply. A Destroyer still uses its anti-submarine aircraft against submerged subs.

### Repairs and sales

`[RepairMechanism]` checks damaged AI buildings each frame when `Enabled=yes`. Buildings in `HitRepairList` get immediate repairs. `CashRepairList1` and `CashRepairList2` require at least `CashLimit1` (500) and `CashLimit2` (1,000) credits respectively.

The switches in `[SellMechanism]` work independently for AI players.

- `SellSovietPowerAfterNuclear` sells the AI’s `NAPOWR` reactors while its completed `NANRCT` remains on the map.
- `SellRedundantRefineries` keeps the closest refinery by route when several share the same nearest field and the country can sell refineries.
- `EmergencySell` predicts whether a building in `EmergencySellBuildings` is about to fall and can still be sold in time. The estimate includes order delay and sale animation. Even a yard or the last refinery can qualify. The shipped list excludes Barracks, walls, conventional defenses, neutral tech buildings and the unsellable `YAREFN`.

The emergency estimate considers the current wave of launched missiles and carrier aircraft, including their warheads, armor interaction and splash across footprints. It assigns available AA fire once, accounting for range, position, reload, ammo, power, disable effects and time to impact. Lethal damage expected to get through can trigger a sale before the first hit, even at full health. Future launches and rearming trips are excluded. Available Iron Curtain or Force Shield protection takes precedence.

### Allied beacons

In `[AICoordination]`, `Enabled` activates the behavior. Bind the coordination hotkey in the game. `Ratio` is the approximate share of reachable maneuver forces by value, from 0 for none to 1 for all. Special missions stay separate.

Place a beacon like the multiplayer B command. AI allies follow and fight alongside a friendly unit you own if you mark it. Otherwise they rally at the point and engage en route. A third beacon replaces the oldest of two. Units favor the newest reachable beacon. With one on land and one at sea, ground forces take the land point, ships take the sea point and amphibious or air units can take the newer one. Select a beacon and press Delete to remove it. Clear all beacons to resume normal tactics.

### Building placement

See [step 07](../ModdingGuide.md#07-base-development-and-mining) for the three lists in `[BuildingPlacement]`. Use each building in only one list. Empty lists give no override and unlisted types keep default behavior. `YAREFN` belongs in `OreBuildings`. Its `BaseNormal=no` prevents further base extension from it.

The AI first ranks connected sea areas with legal sites via `SeaScoring` in [DevMode.xlsx](../YURI/DevMode.xlsx). It fills areas without a friendly shipyard first, then cycles by descending score, breaking ties by area ID. Destruction, sale or capture changes the count. Within the chosen sea area, `NavalPlacementMode` sorts legal sites by straight-line distance to the nearest friendly extension building. Use `NearestSelf` or `FarthestSelf`.

### Miner control

Under `[HarvesterMicro]`, use one type list per vehicle. Unlisted miners use native behavior.

| Keys | Stock behavior |
| --- | --- |
| `AiMinerOptimize`, `PlayerMinerOptimize` | AI optimization is on. Human slots, including WATCH takeover slots, default to off. |
| `StandardMinerTypes`, `ChronoMinerTypes`, `SlaveMinerTypes` | `HARV`, `CMIN` and `SMIN`. Identify deployed Slave Miners by the vehicle they can pack into. |
| `GemExtraDistanceCells` | Prefer gems when the extra route is at most 6 cells, including equality. |
| `MinimumOreFieldCells`, `OreCellsPerMiner` | Skip new assignments below 3 ore cells. Otherwise divide remaining cells by 4, round down and allow at least one. This gives one miner at 3–7 cells and two at 8–11. Existing miners finish the trip. |
| `StandardMinerEscape`, `StandardMinerThreatUnit` | Compare time to lose current HP under focused fire with time for one reference `HTNK` to remove full HP. Flee away from fire when the former is shorter or equal. Resume mining when safe. |
| `ChronoMinerEscape`, `ChronoMinerThreatUnit` | Use `MTNK` as the reference. Teleport to the available refinery farthest from the attacker, keep cargo and move on arrival. Pull away if teleport is unavailable. |
| `ChronoMinerShortcut` | Empty miners can jump via a friendly refinery to shorten the path to assigned ore. Loaded miners unload normally. Disabling shortcuts leaves emergency escape available. |
| `SlaveMinerGemExtraDistanceCells`, `SlaveMinerRedeployDistanceCells` | Allow up to 15 extra path cells for gems. If the nearest ore is at least 3 cells away, pack up, move closer and redeploy. |
| `MinerDecisionLog`, `DockTrace` | Log ore choices, reassignment, escape and teleportation, or trace queues, docking and unloading. |
| `EngineDockNoTurn` | Skip the final turn before unloading. May change animation. Restart the game after editing. |

A full miner or a loaded miner on a depleted field returns to unload. Closer miners unload first. Two miners never receive the same gem cell.

### Surrender, moving fire and primary factories

Under `[FinishingTouches]`, surrender requires no production capacity, including mobile MCVs, and 90 frames without firing or taking fire. `EnableNewSurrender=yes` also requires remaining combat value at or below `SurrenderValueThreshold` (2,000). Land, sea and air combatants count at full rules cost irrespective of HP. Miners and other noncombatants are excluded.

After changing `EnablePlayerRunFireTargeting`, restart the game and bind the initially unassigned `跑打点杀` command under controls. Hold the key and left-click an enemy unit or building. Units capable of firing on the move keep their route and attack that target, continuing after arrival. Another ordinary order or an invalid target ends the command. Units never change route to chase. The AI always has this ability.

`PrimaryFactoryMode` chooses Barracks, factories and shipyards within their respective types. `PrimaryAirFactoryMode` separately chooses airfields by ground approach distance. `NearestEnemy` and `FarthestEnemy` use the nearest reachable enemy, including units and buildings known to the bot across the map. Allies and neutral targets are excluded. `Default` leaves selection alone. Without a reachable enemy the current choice stays. Time and distance thresholds limit repeated switching. An active order finishes at its original factory first.

### Local chat

`[Chat]` changes apply locally next match. `Enabled` displays AI chat and `Language` selects `en` or `zh`. `StrongLanguage=no` selects milder variants. `Diagnostics` records visible lines and UI readback in `NexGen.log`. `HotkeyHints` reminds you about unbound moving-fire and coordination commands at match start. `MatchEvents` controls comments on surrender, elimination and results. See the [dialogue example](../ModdingGuide.md#ai-chat) and [AIChat.ini](../YURI/AIChat.ini).

## Combat prediction

[CombatEstimate.ini](../YURI/CombatEstimate.ini) changes the AI’s estimate before it divides forces, engages or retreats. Actual weapon damage, health, fire rate and abilities remain unchanged. Ordinary units use weapon, warhead and armor data from the rules. Start with defaults and compare one change at a time with identical forces and terrain. Single-player reloads on refresh. Align multiplayer files before starting.

Under `[Estimate]` the AI simulates three fights. Each score is the remaining combat value difference, adjusted by remaining HP, divided by the larger initial force value. Positive scores favor the AI. A score of +0.30 means a 30% value difference. It does not give a win probability.

| Key | Default | Range | Meaning |
| --- | --- | --- | --- |
| `HighGroundBonus` | 0.10 | 0–0.50 | Extra estimated firing output when terrain gives a height advantage. Zero disables it. |
| `ScreenWeight` | 1.5 | 0.05–20 | Weight for `DOG` and `ADOG` to draw fire among eligible targets. One removes the bonus. |
| `SplashFraction` | 0.35 | 0–1 | Estimated fraction of damage on extra targets for conventional area warheads with `CellSpread` of at least 0.5. Zero counts direct hits alone. |
| `MaxFrames` | 9000 | 60–18000, integer | Simulation horizon in frames. Slow fights may finish unrated. Longer horizons can cost more computation. This leaves order frequency unchanged. |
| `CloseMargin` | 0.12 | 0–0.40 | A median score between −0.12 and +0.12 is even by default. Larger margins classify more fights as close. |
| `StrongMargin` | 0.30 | 0.20–1 | Must exceed `CloseMargin`. All three runs must reach +0.30 or all three at most −0.30 for a decisive result at the defaults. |
| `MagnetronHoldFrames` | 60 | 1–600, integer | A lifted target cannot fire. Each Magnetron holds one vehicle and must release it before lifting another. |
| `MagnetronCrushChance` | 0.40 | 0–1 | With a suitable second vehicle, runs use 0.75, 1 and 1.25 times this chance, capped at 1. Default chances are 30%, 40% and 50%. Success destroys both. Failure deals no crush damage. Zero still allows lifting. |
| `MastermindControlLimit` | 6 | 0–10, integer | Simultaneous controls for `InfiniteMindControl=yes`. Zero removes this estimate cap while overload still applies. Ordinary weapons keep their own limits. |
| `MastermindTargetWeight` | 1.5 | 1–5 | Weight of `MIND` when ordinary weapons choose targets. One removes the extra priority. This leaves its choice of captives unchanged. |

For a single outlier, append just the relevant `[Unit:<ID>]` section. `Firepower` defaults to 1 and has a floor of 0.01. `ReceiveFire` replaces that unit’s default targeting weight with a floor of 0.05. Armor stays unchanged. These examples estimate Rhino damage at 80% and remove the Soviet dog’s extra screening weight.

~~~ini
[Unit:HTNK]
Firepower=0.8

[Unit:DOG]
ReceiveFire=1.0
~~~

## Unit roles and superweapons

[UnitRoles.ini](../YURI/UnitRoles.ini) uses rules IDs verbatim. [Country and side overrides](../ModdingGuide.md#04-country-and-unit-ids) take priority over automatic classification. Use a single alias per line in `[Aliases]`. Continue using the real mod ID in workbooks. Check `YURITANK` for Magnetron and Mastermind roles and the spawn relationships for Destroyers and ASW aircraft. `[Control]` → `PsychicCountries` lists countries for captive handling, separated by commas. Mission switches still apply.

[SuperWeapons.ini](../YURI/SuperWeapons.ini) uses `[Settings]` for the master switch, protection list and Iron Curtain threshold. Without a dedicated team, protect as many friendly or allied tanks as possible when the group meets `IronMinimumValue` and is about to enter enemy range. The decision that no team is being produced remains valid during a slow query. A planned team needs fresh assembly coordinates. Keep the Iron Curtain ready until the team is in position. The [targeting workbook](SuperWeapons.xlsx) explains the existing `[Groups]` routines.

## Workbook settings

The following keys translate the description columns in the shared workbooks and their Kingslayer overrides. Values with two alternatives show the shared value first, then Hard. Distances use map cells and times marked in frames use game frames.

### Defense workbook

[Shared](../YURI/Defense.xlsx) · [Kingslayer](../YURI/Defense_Hard.xlsx) · Sheet `Settings`

| Key | Stock value | Meaning |
| --- | --- | --- |
| `Enabled` | `yes` | Enable defense planning. |
| `MobileAir` | `JUMPJET,DISK,SCHP` | Mobile air unit IDs. |
| `NavalBombardment` | `BSUB,DRED,CARRIER` | Naval bombardment unit IDs. |
| `Infiltrators` | `ENGINEER,SENGINEER,YENGINEER,GHOST,TANY,SPY` | Unit IDs that trigger anti-infiltration checks. |

### Maneuver workbook

[Shared](../YURI/Maneuver.xlsx) · [Kingslayer](../YURI/Maneuver_Hard.xlsx) · Sheet `Maneuver`

| Key | Stock value | Meaning |
| --- | --- | --- |
| `Enabled` | `yes` | Enable maneuver planning. |
| `UseDirections` | `yes` | Organize forces by direction. |
| `DirectionSupport` | `12` | Maximum mutual support distance for land entrances or buildings. |
| `DirectionCannons` | `yes` | Include Grand Cannons in direction planning. |
| `StageJumpjets` | `yes` / `no` | Apply the timed Rocketeer order limits from UnitScore. In the shared configuration, produce at most 3 by 6T and 6 by 10T, counting losses. |
| `BaseRadius` | `6` | Base radius. |
| `EncounterRadius` | `12` | Enter combat within this radius. |
| `EncounterRecheckFrames` | `12` | Longest interval between combat reassessments, in frames. |
| `ReinforcementRadius` | `12` | Radius for reinforcement decisions. |
| `EncounterReleaseRadius` | `22` | Disengagement radius. Keep above `EncounterRadius`. |
| `EncounterReleaseFrames` | `150` | Wait this many frames before clearing engagement state. |
| `RetreatDistance` | `8` | Ordinary retreat distance. |
| `SortieRetreatDistance` | `16` | Retreat distance for tanks on a split sortie. |
| `HelicopterMoveDistance` | `16` | Length of one Siege Chopper move. |
| `AvoidMargin` | `3` | Additional clearance when avoiding danger. |
| `GuardRadius` | `6` | Guard radius. |
| `FollowDistance` | `3` | Following distance. |
| `ScreenDistance` | `2` | Screening distance. |
| `DogScreenDistance` | `1` | Cells ahead of the lead tank for the dog’s destination. |
| `SpiderStandoff` | `10` | Terror Drone standoff distance. |
| `SpiderPatrolRadius` | `14` | Terror Drone patrol radius. |
| `RadiationAvoidRadius` | `30` | Radius for radiation avoidance. |
| `RadiationBuildingDistance` | `68` | Building search distance for Desolators. |
| `RadiationStep` | `0.5` | Desolator movement step. |
| `FlankDistance` | `8` | Flanking distance. |
| `FieldDistance` | `68` | Field engagement distance. |
| `DetourRatio` | `2` | Allowed detour multiplier. |
| `DetourExtra` | `40` | Additional cells allowed for a detour. |
| `AirInterceptLeadFrames` | `30` | AA interception lead time in frames. |
| `AirDefenseValueRatio` | `0.25` | AA value fraction. 0.25 means 25%. |
| `OrderRefreshFrames` | `90` | Order refresh interval in frames. |
| `AssemblyRadius` | `5` | Assembly radius. |
| `FormationRadius` | `8` | Formation radius. |
| `FormationTriggerMargin` | `6` | Distance margin for starting a formation. |
| `FormationWaitFrames` | `90` | Interval between formation progress checks in frames. |
| `FormationCooldownFrames` | `180` | Frames to wait before forming up again. |
| `TankFormationMinUnits` | `5` | Minimum tank count for a formation check. |
| `TankSupportWaitFrames` | `45` | Maximum frames to wait for rear tanks after contact. |
| `LogIntervalFrames` | `300` | Frames between maneuver log entries. |

### SpecialTasks workbook

[Shared](../YURI/SpecialTasks.xlsx) · [Kingslayer](../YURI/SpecialTasks_Hard.xlsx) · Sheet `Settings`

| Key | Stock value | Meaning |
| --- | --- | --- |
| `Enabled` | `yes` | Enable special missions. |
| `ReactiveParasite` | `yes` | Handle vehicles infested by Terror Drones, including repair. |
| `ReactiveSuperweapon` | `yes` | Respond to enemy superweapons. |
| `ReactiveIron` | `yes` | Respond to enemy Iron Curtain use. |
| `ReactiveDrain` | `yes` | Respond to Floating Discs draining power. |
| `DrainRadius` | `2` | Distance from the edge of the plant footprint. |
| `DrainPlants` | `GAPOWR,NAPOWR,YAPOWR` / `GAPOWR,NAPOWR,YAPOWR,NANRCT` | Power plant IDs to monitor for draining. |
| `ParasiteGrinder` | Hard only, `yes` | Try the owner’s Grinder first for an infested tank. |
| `PsychicControl` | Hard only, `yes` | Handle Mastermind overload and captives on all sides. |
| `AssignMutants` | Hard only, `yes` | Assign Brutes produced by the Genetic Mutator on all sides. |

### Mission parameters

See [special missions](../ModdingGuide.md#11-special-missions) for worked examples. Each column represents one mission.

| Rows | How to read them |
| --- | --- |
| `Name` and `Action` | Display label and implemented operation |
| `Uses` | Blank for one attempt, `/` for repeated attempts |
| `StartTrigger`, `StartT`, `WindowT` and `BeforeT` | Timing origin, start, random wait window and cutoff. One T is 1,260 frames. |
| `Probability` | Attempt probability. 1 means 100%. |
| `Unit`, `Count`, `MinCount` and `MaxCount` | Unit ID, quantity, minimum and maximum |
| `Types` and `Radius` | Comma-separated target IDs and search radius |
| `EnemyCloserReject` and `RequireClear` | Reject a site when the enemy is closer, or require a safe area around the site. |
| `Transport`, `Passengers` and `Product` | Vehicle ID, comma-separated passengers and the building or loaded combination to order |
| `MinRoute` and `MaxValue` | Minimum route length in cells and exclusive upper bound on incoming force value |

## Mission names

Use the column header to identify the mission. The labels in the shared and Hard workbooks can differ.

| Column | English | Workbook label |
| --- | --- | --- |
| `CaptureOpening` | Opening tech capture | 开局抢中立建筑 |
| `GarrisonOpening` | Opening garrisons | 开局驻扎, 开局抢驻扎建筑 |
| `CaptureAgain` | Recapture tech buildings | 再次抢中立建筑 |
| `IronTeam` | Iron Curtain team | 铁幕小队 |
| `SovietTheft` | Soviet Flak Track raid | 苏军偷家 |
| `RadiationTruck` | Desolator Flak Track | 辐射车 |
| `AntiRush` | Counter a rush on a large map | 大图防rush |
| `PrepareBrutes` | Prepare Brutes | 准备狂兽人, 预备兽人 |
| `AssignBrutes` | Assign Brutes | 分配狂兽人, 兽人安排 |
| `ChaosRaid` | Chaos Drone raid | 神经突击车骚扰 |
| `MastermindOverload` | Mastermind overload | 脑车过载, 脑车处理心控 |
| `ControlledCaptives` | Handle captives | 心控俘虏, 其他处理心控 |
| `ChronoTeam` | Chronosphere team | 超时空小队 |
| `AlliedTheft` | Allied IFV raid | 盟军偷家 |
| `IslandCapture` | Capture a resource island | 占领资源岛, 抢占资源岛 |

## Unit and building names

Use this list to read the Chinese display names in the runtime tables. Look up the ID before changing a row. An asterisk marks a reserve defense. Some IDs refer to a transport with passengers.

| ID | English | Workbook label |
| --- | --- | --- |
| `ADOG` | Allied Attack Dog | 盟军警犬 |
| `AEGIS` | Aegis Cruiser | 神盾巡洋舰 |
| `AMCV` | Allied MCV | 盟军基地车 |
| `AMRADR` | American Air Force Command HQ | 美国空军指挥部 |
| `APOC` | Apocalypse Tank | 天启坦克 |
| `ATESLA` | Prism Tower | 光棱塔 |
| `BEAG` | Black Eagle | 黑鹰战机 |
| `BFRT` | Battle Fortress | 战斗要塞 |
| `BFRT1` | Standard Battle Fortress | 标准要塞 |
| `BORIS` | Boris | 鲍裏斯 |
| `BRUTE` | Brute | 狂兽人 |
| `BSUB` | Boomer | 雷鸣潜艇 |
| `CAOS` | Chaos Drone | 神经突击车 |
| `CARRIER` | Aircraft Carrier | 航空母舰 |
| `CLEG` | Chrono Legionnaire | 超时空军团兵 |
| `CMIN` | Chrono Miner | 超时空矿车 |
| `DESO` | Desolator | 辐射工兵 |
| `DESOHTK` | Desolator Flak Track | 辐射车 |
| `DEST` | Destroyer | 驱逐舰 |
| `DISK` | Floating Disc | 镭射幽浮 |
| `DLPH` | Dolphin | 海豚 |
| `DOG` | Soviet Attack Dog | 苏军警犬 |
| `DRED` | Dreadnought | 无畏级战舰 |
| `DRON` | Terror Drone | 恐怖机器人 |
| `E1` | GI | 美国大兵 |
| `E2` | Conscript | 动员兵 |
| `ENGINEER` | Allied Engineer | 盟军工程师 |
| `FLAKT` | Flak Trooper | 防空步兵 |
| `FV` | IFV | 多功能步兵车 |
| `GACSPH` | Chronosphere | 超时空传送仪 |
| `GADEPT` | Allied Service Depot | 盟军维修厂 |
| `GAFWLL` | Yuri Wall | 尤里围墙 |
| `GAGAP` | Gap Generator | 裂缝产生器 |
| `GAPILL*` | Pillbox | 机枪碉堡 |
| `GASPYSAT` | Spy Satellite Uplink | 间谍卫星 |
| `GAWALL` | Allied Wall | 盟军围墙 |
| `GAWEAP` | Allied War Factory | 盟军兵工厂 |
| `GAWEAT` | Weather Control Device | 天气控制器 |
| `GGI` | Guardian GI | 重装大兵 |
| `GGIFV` | Guardian GI IFV | 防空车 |
| `GHOST` | Navy SEAL | 海豹部队 |
| `GTGCAN` | French Grand Cannon | 法国巨炮 |
| `HARV` | War Miner | 苏军矿车 |
| `HTK` | Flak Track | 煤球车, 防空车 |
| `HTNK` | Rhino Tank | 犀牛坦克 |
| `HYD` | Sea Scorpion | 海蝎 |
| `INIT` | Initiate | 尤里新兵 |
| `IVAN` | Crazy Ivan | 疯狂伊文 |
| `JUMPJET` | Rocketeer | 火箭飞行兵 |
| `LCRF` | Allied Amphibious Transport | 盟军气垫艇 |
| `LTNK` | Lasher Tank | 狂风坦克 |
| `MGTK` | Mirage Tank | 幻影坦克 |
| `MIND` | Mastermind | 脑车 |
| `MTNK` | Grizzly Tank | 灰熊坦克 |
| `NABNKR` | Battle Bunker | 战斗碉堡 |
| `NACLON` | Cloning Vats | 复制中心 |
| `NAFLAK` | Flak Cannon | 防空炮 |
| `NAHAND` | Soviet Barracks | 苏军兵营 |
| `NAIRON` | Iron Curtain | 铁幕 |
| `NALASR*` | Sentry Gun | 哨戒炮 |
| `NAMISL` | Nuclear Missile Silo | 核弹发射井 |
| `NANRCT` | Nuclear Reactor | 核子反应堆 |
| `NASAM` | Patriot Missile System | 爱国者飞弹 |
| `NATBNK` | Tank Bunker | 坦克碉堡 |
| `NAWALL` | Soviet Wall | 苏军围墙 |
| `ORCA` | Harrier | 入侵者战机 |
| `PCV` | Yuri MCV | 尤里基地车 |
| `ROBO` | Robot Tank | 机器人坦克 |
| `SAPC` | Soviet Amphibious Transport | 苏军气垫船 |
| `SCHP` | Siege Chopper | 武装直升机 |
| `SENGINEER` | Soviet Engineer | 苏军工程师 |
| `SHAD` | Nighthawk Transport | 夜鹰直升机 |
| `SHK` | Tesla Trooper | 磁爆步兵 |
| `SMCV` | Soviet MCV | 苏军基地车 |
| `SMIN` | Slave Miner | 奴隶矿车 |
| `SMON` | Slave Miner (fallback) | 奴隶矿车（备用） |
| `SNIPE` | Sniper | 狙击手 |
| `SNIPEFV` | Sniper IFV | 狙击车 |
| `SPY` | Spy | 间谍 |
| `SQD` | Giant Squid | 巨型乌贼 |
| `SREF` | Prism Tank | 光棱坦克 |
| `SUB` | Typhoon Attack Sub | 台风潜艇 |
| `TANY` | Tanya | 谭雅 |
| `TELE` | Magnetron | 磁电坦克 |
| `TESLA` | Tesla Coil | 磁暴线圈 |
| `TNKD` | Tank Destroyer | 坦克杀手 |
| `V3` | V3 Rocket Launcher | V3火箭发射车 |
| `VIRUS` | Virus | 病毒狙击手 |
| `YAGGUN` | Gattling Cannon | 盖特机炮 |
| `YAGGUN*` | Gattling Cannon | 盖特机炮 |
| `YAGNTC` | Genetic Mutator | 基因突变器 |
| `YAGRND` | Grinder | 部队回收厂 |
| `YAPPET` | Psychic Dominator | 心灵控制器 |
| `YAPSYT` | Psychic Tower | 心灵控制塔 |
| `YAPSYT*` | Psychic Tower | 心灵控制塔 |
| `YAYARD` | Yuri Naval Shipyard | 尤里船厂 |
| `YENGINEER` | Yuri Engineer | 尤里工程师 |
| `YHVR` | Yuri Amphibious Transport | 尤里气垫船 |
| `YTNK` | Gattling Tank | 格林机炮坦克 |
| `YURI` | Yuri Clone | 尤里复制人 |
| `YURIPR` | Yuri Prime | 尤里X |
| `ZEP` | Kirov Airship | 黄瓜 |
