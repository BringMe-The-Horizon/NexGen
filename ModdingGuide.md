# Teach NexGen to play your mod

[简体中文](MOD接入说明.md) · **English** · [Project home](README.en.md)

For **NexGen-0101-rush · Rust edition**. This guide takes a mod author from the first skirmish to a multiplayer release. Use a text editor and a spreadsheet editor that saves `.xlsx`. The in-game steps require a complete, matching NexGen installation. The [source repository](README.en.md) supplies the configuration, scripts and source code.

[Open the searchable offline guide after downloading the repository](ModdingGuide.html)

Start with a single tank. **Can a human build it?** Check the game rules. **Does the AI order it?** Check the production workbook. **Does it leave the War Factory and fight with the army?** Check its combat role. Test each step separately so you know where to look if it fails.

Pick one country, one Standard AI and a land map with ore and a route to the enemy. Watch the MCV deploy, the first miner unload, a group of vehicles roll out and the first exchange of fire. Add other countries, difficulties and special mechanics after that works.

## Choose a starting point

| What changed? | Start here | Common oversight |
| --- | --- | --- |
| Rhino cost, health or weapon | [Game assets](#02-game-files-and-lobby) and [AI rules](#03-rules-for-the-ai) | An old rules package still supplies the old price. |
| A new tank | Confirm a human can build it, then follow [production](#08-unit-production) and [tactics](#09-combat-roles). | A production score alone leaves the tank without its intended role. |
| An existing unit ID | [Identify the unit](#04-country-and-unit-ids) and search all references to its old ID. | Conditions, passenger lists, anti-rush lists and Hard overrides still use the old ID. |
| A new country, side or tech tree | Follow steps 01–14 with the [country example](#13-a-new-country). | Check lobby order, miner country lists and whole-sheet overrides. |
| A working single-player mod ready to share | [Export](#15-rules-package), [update the manifest](#16-multiplayer-release) and test on both machines. | Export updates just two rules entries. |
| A broken match | Check the [match logs](#14-match-verification) or [troubleshooting table](#17-troubleshooting). | Check which copy and difficulty file you launched. |

**Compatibility.** This version targets Yuri’s Revenge with the NexGen lobby, matching executable and extensions. It reads unit data and applies the behaviors supported by the engine. A new economy, weapon mechanic, game executable or incompatible extension needs separate integration work. Simulated new-side cases and tests with the stock game exist. Test each large third-party mod individually.

For a first tank on the stock economy, countries and tech tree, follow [01](#01-test-copy), [02](#02-game-files-and-lobby), [03](#03-rules-for-the-ai), [05](#05-workbook-selection), [08](#08-unit-production), [09](#09-combat-roles) and [14](#14-match-verification).

## 01 Test copy

1. Exit the game and lobby. Copy the **entire working installation** to a writable directory such as `D:\MyMod\Test`. Preserve both the original installation and your mod source. Work in the copy.
2. Look for the files below at the same level. All paths in this guide start here. Check the target of any old desktop shortcut.
3. Before changing the copy, run `CheckVersion.bat`. The original release with plain-text rules checks 116 entries and reports `6079237079B8EA54`. Resolve any missing or different files first. Your mod will have its own code.
4. Run `Launch.bat` from this copy. Start a stock skirmish against one Standard Iraq AI. Confirm that the map loads, its MCV deploys and it produces vehicles. Keep this working baseline.

~~~text
Test\
├─ Launch.bat               Open the lobby
├─ CheckVersion.bat         Check files against the manifest
├─ ExportRules.ps1          Build a rules package for players
├─ mp-files.json            Expected files and digests
├─ data\
│  └─ rulesmd.ini           Complete base rules for AI development
├─ bot\
│  ├─ nexgen-rust.exe       Decision process
│  └─ ai\combat\            Native calculation DLLs
└─ YURI\
   ├─ RA2AI.exe             Lobby
   ├─ RA2AI.Game.exe        Called by the lobby at match start
   ├─ NexGen.dll            In-game operations
   ├─ *.ini and *.xlsx      Editable configuration
   └─ Client\RA2AI\         Logs and recordings
~~~

The diagram shows key files. Keep the rest of the installation too. You can copy [Launch.bat](Launch.bat), [CheckVersion.bat](CheckVersion.bat) and [ExportRules.ps1](ExportRules.ps1) from this repository into an older matching installation. Keep the original scripts in place. The manifest includes the original Chinese-named version checker.

The prepared build targets 64-bit Windows 10 and 11 with .NET Framework 4.8. Players can run it without installing Rust, Python or Excel. A full copy inherits your nickname, settings, saves and recordings. Prepare a clean copy for distribution.

## 02 Game files and lobby

First test the game itself. Keep the NexGen launch flow and install the content your mod normally supplies to the game.

1. **Start from a playable mod build.** Record the game executable, Ares, Phobos, other extensions and any files created by its launcher. Confirm the unit builds and attacks in the original mod.
2. **Use `Test\YURI` as the game root.** Put loose `rulesmd.ini`, `artmd.ini` and resources there, or preserve your release’s MIX files, text, art, sounds and maps in their usual relative locations. Compare and merge collisions, especially `expandmd01.mix`. Avoid an extra enclosing mod directory.
3. **Keep the matched launch files.** Retain `RA2AI.exe`, `RA2AI.Game.exe`, `Syringe_orig.exe`, `gamemd-spawn.exe` and its manifest, `Blowfish.dll`, `NexGen.dll`, `libra2yrcpp.dll`, `ra2yrcpp.json`, `Ares.dll`, `CnCNet-Spawner.dll` and `Phobos.dll`. Preserve the client’s `Resources` and `INI` directories when merging.
4. **Check any custom client.** [ClientDefinitions.ini](YURI/Resources/ClientDefinitions.ini) sets `GameExecutableNames=RA2AI.Game.exe`. The lobby generates `spawn.ini` and the map, then the launcher loads the extensions. Copying a DLL or the seven workbooks alone skips those steps. Resolve compatibility first if your mod requires another executable, extra DLLs or resources generated by a private launcher.
5. **Test a visible change.** Select the country yourself. If you raised a Rhino to 1,200 credits, check its normal price, build one and verify its appearance, weapon and damage. Use a plain map and disable room options that alter the rule. If loose rules already replace the country list, install the base rules from step 03 before launching.

### Adding or reordering countries

- In [GameOptions.ini](YURI/Resources/GameOptions.ini), order `[General]` → `Sides` like the selectable countries in the game. Update `[RandomSelectors]`. Indices start at zero and random buttons take no index. Lobby labels, translations, icons and AI sheets are separate.
- Search [GameLobbyBase.ini](YURI/Resources/GameLobbyBase.ini) for `DisallowedSideIndices`. The stock indices are 9 for Yuri, 2 for France and `3,5,7,8` for the weak-country restriction. Recalculate after reordering. Check `No_France.ini`, `No_Yuri.ini`, `No_Spy.ini` and `SuperWeapons` under `YURI\INI\Game Options`. Some change permissions or deployment targets. Review modes, translations and tooltips. Use `INI:Sides:Iraq` in the [Chinese translation](YURI/Resources/Translations/zh-Hans/Translation.ini) as the pattern. The lobby looks for `<name>icon.png`.
- Try manual and random selection. Verify the starting units. Iraq is seventh, index 6, corresponding to `6=Arabs`. Compare `[HouseCountries]` in `spawn.ini` with `country=Arabs` in the log.

**Check.** From the test copy, select the correct country and build the target unit under the mod’s tech tree. Resolve asset, map override and prerequisite issues before editing the AI.

### Custom maps and clients

For a few extra maps, place compatible `.map` files in `YURI\Maps\Custom`. Check `[Basic]` → `GameMode`, reopen the lobby and select that mode. For the built-in list, follow `hillbtwn` in [MPMaps.ini](YURI/INI/MPMaps.ini). Register the path under `[MultiMaps]` and add a matching path section with mode, player count, start points and dimensions.

For a custom lobby, compare its files against those generated by the bundled lobby for the same match. Skip this table when using the bundled client.

| Component | What your client must provide |
| --- | --- |
| Layout and entry point | Keep `YURI`, `bot` and `data` as siblings. Generate match files before launching `YURI\RA2AI.Game.exe`. The launcher loads extensions and manages the AI process. |
| Map and counts | In `spawn.ini` under `[Settings]`, set `Scenario` (usually `spawnmap.ini`), `PlayerCount` for humans and `AIPlayers` for computers. |
| Country and level | Match each `MultiN` across `[HouseCountries]`, `[HouseColors]` and `[HouseHandicaps]`. With one human and one AI, country 6 and handicap 1 for `Multi2` give stock Standard Iraq. Handicaps 0, 1 and 2 mean Hard, Normal and Easy. |
| Host | With multiple humans, set `Host` and `NexGenHostHouse`. The latter is the zero-based human slot after sorting by final in-game color. It can be nonzero. AI slots follow human slots. |
| Synchronization | Preserve local communication, host-issued orders and synchronized game events. Run the [startup check](#17-troubleshooting), compare host and client logs, then complete the [multiplayer test](#16-multiplayer-release). |

If your lobby skips these steps, verify the AI configuration in the bundled client to isolate integration issues.

## 03 Rules for the AI

The game can load a tank from a MIX file. The AI also needs its cost, factory and valid weapon targets. Supply a **complete, merged `rulesmd.ini`**. A balance patch or encrypted player MIX alone leaves gaps.

### Prepare the complete rules

1. Begin with the base rules used by this release. Merge split files in the order the mod applies them. Use an existing complete file if available.
2. Expand `#include`, `$Include` and `$Inherits`. A new tank inheriting from the Rhino with a price override must also contain the resolved weapons, armor and prerequisites. Include global changes made by your launcher. The exporter expects inheritance and archives to be resolved beforehand.
3. Retain `[General]`, `[AI]`, `[Countries]`, `[Sides]` and the `[BuildingTypes]`, `[VehicleTypes]`, `[InfantryTypes]` and `[AircraftTypes]` lists and referenced sections. Preserve registration order, armor, weapons, projectiles, warheads and prerequisite groups. Resolve duplicate indices to match the game. Leave map-specific changes in the map.
4. Save the result as `data\rulesmd.ini`. Move an existing `data\NexGen.rules` outside the test copy for safekeeping. Keep the merged authoring file out of `YURI` to avoid overriding game content by accident.

### Which value takes effect?

| Load order | File | What to check |
| --- | --- | --- |
| Base | `data\NexGen.rules` first, otherwise `data\rulesmd.ini` | A stale package takes precedence over text edits. Resolve damaged packages too. |
| Loose game rules | `YURI\rulesmd.ini` if present | Matching fields override base values. Keep loose rules in sync if the mod uses them. |
| Current map | `YURI\spawnmap.ini` | The map, mode and room options can override fields. Edit the source map or option for a permanent change. This file is regenerated each match. |

Later ordinary fields win. A loose `[Countries]` or `[Sides]` list takes precedence as a **whole list** for sheet selection. Supplying only the new country may hide earlier entries.

For example, a Rhino set to 1,200 in the merged file, 900 in loose rules and 700 in the map costs 700 for the AI this match. A map without that override gives 900. Remove or update the loose override to reach 1,200.

**Check.** Follow `[VehicleTypes]` → `HTNK` → `[HTNK]` → `Primary` → weapon → warhead in the merged file. Compare `Cost`, `Owner` and `Prerequisite` against the actual map and player experience. Stock Rhino values are `Cost=900`, `Prerequisite=NAWEAP` and `Primary=120mm`.

## 04 Country and unit IDs

An ID is the name inside brackets in the rules. Iraq is `Arabs`, its side is `Nod` and the Rhino is `HTNK`. Use those IDs for lookups. Display names such as “Iraq” and “Rhino Tank” belong in labels.

Find the country in `[Countries]`. Check `[Sides]` and `Side=` in its section. Make a mapping like this one for stock Iraq.

| Role | Key in [UnitRoles.ini](YURI/UnitRoles.ini) | Stock IDs |
| --- | --- | --- |
| Mobile base → Construction Yard | `MCV` → `Yard` | `SMCV` → `NACNST` |
| Power and infantry | `Power`, `Barracks` | `NAPOWR`, `NAHAND` |
| Refinery and miner | `Refinery`, `Miner` | `NAREFN`, `HARV` |
| Land and naval factories | `WarFactory`, `NavalYard` | `NAWEAP`, `NAYARD` |
| Radar, lab and depot | `Radar`, `Tech`, `RepairBay` | `NARADR`, `NATECH`, `NADEPT` |

**Use automatic detection when it works.** The engine checks `Build...`, `Prerequisite...`, `BaseUnit`, `HarvesterUnit`, `RepairBay`, `AI.PowerPlants`, production types and deployment links. It filters candidates using `Owner`, `RequiredHouses`, `ForbiddenHouses` and `AIBasePlanningSide`, among other fields.

For two factories on one side, a country-specific radar or a wrong match, set overrides in `YURI\UnitRoles.ini`. Replace all sample names, including `MySide`, `Example` and `FACTX`, with IDs registered in your game.

~~~ini
[Roles.MySide]
WarFactory=FACTX,FACTY
Refinery=REFX
Miner=MINX

[Roles.Example]
Radar=RADX
~~~

Each key uses country, then side, then automatic selection. The first comma-separated ID is preferred and the others also belong to the role. Global `[Roles]` only supplements classification. Merge keys into existing sections. A leading `;` marks a comment. A preferred ID still needs game prerequisites and a production rule.

**Check.** Follow `DeploysInto` to the correct yard and `UndeploysInto` for structures that can pack up. Verify refinery docking and factory output before tuning build timing.

## 05 Workbook selection

A workbook is an Excel file. A sheet is a tab within it. **Edit files in the test copy’s `YURI` folder.** Leave the [design references](Design/README.md), older INIs, replay snapshots and `Client\RA2AI\Maneuver*.native` caches alone.

Consult the [English configuration reference](Design/Configuration.md) for the Chinese descriptions in the runtime files, including unit labels, mission names and INI settings.

### The seven workbooks

| Behavior | File | Start with |
| --- | --- | --- |
| Settle, open and recover from shortages | [ModeSelect.xlsx](YURI/ModeSelect.xlsx) | `Settlement`, `Opening`, `Development` |
| Expand after the first factory | [DevMode.xlsx](YURI/DevMode.xlsx) | Country building rows and `SeaScoring` |
| Select units and load transports | [UnitScore.xlsx](YURI/UnitScore.xlsx) | Unit rows and `Passengers` |
| Respond to threats and replace miners | [CounterProduction.xlsx](YURI/CounterProduction.xlsx) | Country or side, `Miners` and `Rules` |
| Move, form up and fight | [Maneuver.xlsx](YURI/Maneuver.xlsx) | Unit `Role` and the `Maneuver` settings sheet |
| Build, place and hold defenses | [Defense.xlsx](YURI/Defense.xlsx) | Building rows and `Settings` |
| Capture, raid, counter rushes and form Iron Curtain teams | [SpecialTasks.xlsx](YURI/SpecialTasks.xlsx) | One mission per column and `Settings` |

### Choose a file for each AI

Standard looks for `_Normal.xlsx`, Easy for `_Easy.xlsx` and Kingslayer for `_Hard.xlsx`. **The AI resolves each of the seven independently.** If an override file is missing, it reads the unsuffixed file. This release supplies all seven overrides for Hard. Easy and Standard use the shared files.

For example, copy `UnitScore.xlsx` to `UnitScore_Normal.xlsx`. Next match only Standard production switches files. The other six remain as before. Even a header-only override takes precedence. To revert, move it outside the test copy. Keep all seven shared files because the launcher checks them at startup.

### Choose a sheet by rules ID

| Workbook | Selection | When adding a country |
| --- | --- | --- |
| `ModeSelect`, `DevMode`, `UnitScore` and counter sheets in `CounterProduction` | First available sheet among country, side and `Default`. Usually only that sheet applies. | Copy the whole side sheet before changing one row. Even an empty country sheet with headers masks its side. |
| `Maneuver` | Country if present, otherwise side. Missing units fall back to `Default` and finally `DUMMY`. | Copy the whole sheet to retain existing infantry and vehicle roles. |
| `Defense` | Merge `Default`, side, then country. Later rows replace entire rows with matching IDs. | Add just the new country’s buildings, as France does for `GTGCAN`. |
| `SpecialTasks` | Merge in the same order. Matching column headers replace entire mission columns. | Include all required parameters when overriding one value. |
| Shared sheets | `Miners` uses `Countries`. `Rules`, `Passengers`, `SeaScoring` and `Settings` each serve a specific purpose. | Preserve sheet names and headers. `Dictionary` explains terms. |

With `IgnoreTechTree` enabled, development, production, counters and defenses may also draw candidates from other registered sheets. Use Standard to test an ordinary tech tree first.

Iraq (`Arabs`) and Russia (`Russians`) belong to `Nod`. Stock shared files have an `Arabs` tab and no `Russians` tab. Changing the Rhino on `Nod` alone leaves Iraq’s row intact.

| Lobby countries in order | Country IDs in the same order | Side ID |
| --- | --- | --- |
| USA, Korea, France, Germany, Britain | `Americans`, `Alliance`, `French`, `Germans`, `British` | `GDI` |
| Libya, Iraq, Cuba, Russia | `Africans`, `Arabs`, `Confederation`, `Russians` | `Nod` |
| Yuri | `YuriCountry` | `ThirdSide` |

### Four editing rules

1. Copy existing rows or sheets. Preserve headers, column order and shared tabs. Keep titles and merged cells out of the runtime tables. Column positions matter especially in `ModeSelect` and `DevMode`.
2. Enter IDs and expressions as text. Enter `OwnCount("HTNK")` literally, without a leading equals sign. Preserve ASCII punctuation. In Excel for Windows, Alt+Enter starts a new line in a cell.
3. On ordinary unit rows `Name` is a display label and `ID` identifies the unit. Preserve mode names, task headers and setting keys. Use one row per unit on a sheet. Blank, `0` and `/` have different meanings.
4. Save as `.xlsx`, close the workbook and start a new match. Some single-player settings reload during play and a failed read can leave previous values active. Check the new logs. Match files on both machines before entering a multiplayer room.

## 06 Opening build

Open `Arabs` in [ModeSelect.xlsx](YURI/ModeSelect.xlsx). Begin with these three rows. Once the opening works, check emergency sales, MCV replacement and expansion.

| Name | Priority | Enter | Action |
| --- | --- | --- | --- |
| `Settlement` | 20 | `NotSettled` while looking for a base site | `InitialSettlement` picks a deployment site. |
| `Opening` | 19 | `NotOpeningDone` while the fixed opening is incomplete | `FixedOrder` follows the build order. |
| `Development` | 11 | `Else` if earlier conditions fail | `ScoreBuild` uses the development workbook. |

Higher priorities run first. Semicolon-separated conditions in `Enter` must all hold. Keep one `Else` fallback. Higher-priority recovery modes may interrupt to replace a miner.

### Change the fixed order

On the original `Arabs` sheet, **D3 is one cell**. Enter all five lines in it.

~~~text
FixedOrder
RichThreshold = 4000
OrderRich = power, barracks, refinery, war_factory
OrderPoor = power, refinery, barracks, war_factory
ExitWhen = war_factory
~~~

- With at least 4,000 starting credits, the order is power, Barracks, Refinery, War Factory. Below 4,000 the Refinery comes before the Barracks. The AI uses its actual starting cash after difficulty modifiers.
- `power`, `barracks`, `refinery` and `war_factory` refer to the country roles from step 04. A literal building ID such as `NAWEAP` stays fixed even if the side changes.
- The engine finds the first missing building in the list. Repeating `refinery` does not guarantee two. The opening can finish once the preferred factory exists or no recognized gaps remain. Keep the original `ExitWhen` syntax and use the development sheet for repeated builds.
- To isolate deployment from gem hunting, follow `Default` in `ModeSelect_Hard.xlsx`. Set the settlement `Action` cell to two lines, `InitialSettlement` followed by `SearchRich = no`. The MCV tries its current position first, then a nearby site.
- For recovery rows, check `SellOrder`, the `:keep1` targets, depot and MCV prerequisites. Replace unavailable structures. `OnlyBuildMiners` focuses on miners. `SellThenBuildMiner` sells buildings first. New mechanics require a supported action.

**Check.** Test the same country above and below the threshold. Watch deployment, actual order and funds through the first ore delivery. If a Refinery is required for Barracks, move it ahead of the Barracks in both orders.

## 07 Base development and mining

### How the AI chooses buildings

Each country sheet in [DevMode.xlsx](YURI/DevMode.xlsx) uses one row per building. Take the Refinery on `Arabs`.

| Column | Stock value | Meaning |
| --- | --- | --- |
| `Name`, `ID` | `Soviet Ore Refinery`, `NAREFN` | Label and rules ID |
| `BaseScore` | `10` | Start at 10. A slash or blank skips regular scoring. |
| `Cap` | `8` | Stop selecting this row at eight. A slash removes this sheet’s cap. Game limits still apply. |
| `Bonus` | `CashAfterT < 1000 : +50` and more, one per line | All matching bonuses can apply together. |
| `Feedback` | `-10` | Subtract 10 per existing refinery. |

With one Refinery and `CashAfterT` of 800, both the below-1,000 bonus of 50 and below-3,000 bonus of 30 apply. Before the ore-field bonus the score is `10 + 50 + 30 - 10 = 80`. Development draws between the top two positive scores with weights proportional to their scores. Power, prerequisites and space may change what gets placed first.

The War Factory condition `NoEnemyLandConnection : =5` sets the score to 5 when enemies are unreachable by land. `+5` would add five. `SeaScoring` rates sea areas. Test `HighestConnectedSeaScore` on a map with a usable coast. See `Rules` and `Dictionary` for syntax.

**ID limitation.** This version skips development building IDs containing lowercase letters or lacking any uppercase letter. Register new buildings with uppercase IDs where possible. For an existing mixed-case mod, check engine support before editing. Changing case in a workbook alone can break the match to the game ID.

### Placement

Append comma-separated IDs to the existing `[BuildingPlacement]` lists in [NexGen.ini](YURI/NexGen.ini). Keep existing entries you still use.

| Key | Purpose |
| --- | --- |
| `ExtendBuildings` | Power plants, Barracks, factories and other structures used to extend the base |
| `OreBuildings` | Refineries placed near ore. Use the deployed `YAREFN` for Slave Miners. |
| `CenterBuildings` | Labs, superweapons and other structures kept inside the base |
| `NavalPlacementMode` | `NearestSelf` prefers sites near friendly extension buildings. `FarthestSelf` prefers distant sites. |

Use one group per building. Remove obsolete IDs and check each building section for `Name=`. The engine also classifies by that name. Conflicting groups for a shared name can leave all three lists at their previous values. After a power plant goes down, allow the power meter to update.

### Miners

1. `Miner` and `Refinery` in `UnitRoles.ini` identify the pair. Game rules govern the free vehicle on placement and docking.
2. The `Miners` tab in [CounterProduction.xlsx](YURI/CounterProduction.xlsx) controls replacement. **List country IDs** such as `Russians,Arabs` in `Countries` and the vehicle ID in `ID`. A side name or a copied country tab alone can leave a new country without a miner rule.
3. Copy a similar row. Stock Soviets have `BaseCount=3` and `Target` of `BaseCount - SurvivalPressure`. `Rules` derives pressure from start distance and ground force values. `FieldLimit` is `floor(EatenFieldsValue / 8000)`. Apply `MinCount` and `MaxCount`, then the field cap. A base count of three gives no guaranteed free vehicles.
4. `[HarvesterMicro]` in [NexGen.ini](YURI/NexGen.ini) controls mining. Use `AiMinerOptimize` for computers and `PlayerMinerOptimize` for humans. The stock lists are `StandardMinerTypes=HARV`, `ChronoMinerTypes=CMIN` and `SlaveMinerTypes=SMIN`. Use one list per vehicle. Unlisted vehicles retain the game’s mining logic. Check both `ThreatUnit` references after replacing Rhinos or Grizzlies.
5. Assign `NONE` to miners in `Maneuver.xlsx` so they stay out of combat formations. Verify deployment in both directions for new Slave Miners. Retest combined counting after renaming `SMIN` or `YAREFN`.

**Check.** Follow one miner through production, collection, unloading and another trip. Destroy one while ore and target limits allow replacement. Watch income using the lobby’s money display and account for concurrent spending.

## 08 Unit production

### Add a tank for Iraq

Assume a human playing Iraq can already build `XTNK`. Test Standard on a map with a land route. The first row below is the stock Rhino and the second is an example.

1. In [UnitScore.xlsx](YURI/UnitScore.xlsx), open `Arabs` and find `HTNK` on row 12. Copy the row to add a tank or edit it to replace the original. Keep IDs unique.
2. Enter the values below. Leave the empty cell blank.

| Name | ID | BaseScore | Bonus | CountPenalty | CountLimit |
| --- | --- | --- | --- | --- | --- |
| Rhino Tank | HTNK | 100 | `NoEnemyLandConnection : -100` | 0 | |
| New Tank | XTNK | 80 | `NoEnemyLandConnection : -80` | 5 | 6 |

3. The new tank starts at 80. Without a counter quota, two existing tanks cost 10 points. At six this row stops ordering. No land route costs another 80. Regular production requires a positive score. Add further conditions such as `CashAfterT < 1000 : -20` on separate lines in the same `Bonus` cell.
4. Give `XTNK` a role in step 09. Edit `Nod` for other Soviet countries and the two applicable Hard workbooks for Kingslayer.
5. If replacing `HTNK` entirely, search whole workbooks for its ID. Check `OwnCount("HTNK")`, `EnemyCount("HTNK")`, task `Types` and miner threat references. Replace each according to its purpose. Keep the old rules when adding a second tank.

Scores express preferences. Ordinary vehicle production also considers current counts. Infantry use a separate queue. Counters, miners, emergencies and missions may preempt regular orders. Scores of 100 and 80 do not guarantee a fixed ratio. To isolate one order, temporarily zero other regular vehicles’ scores and bonuses in that queue in your test copy. Restore them afterward.

### Counter enemy Rocketeers

These two rows on `Arabs` in [CounterProduction.xlsx](YURI/CounterProduction.xlsx) add counters for successive enemy count bands.

| EnemyName | EnemyID | MinCount | MaxCount | CounterID | PerEnemy |
| --- | --- | --- | --- | --- | --- |
| Rocketeer | JUMPJET | 1 | 8 | HTK | 0.5 |
| Rocketeer | JUMPJET | 9 | | HTK | 0.2 |

Ten Rocketeers require `8 × 0.5 + 2 × 0.2 = 4.4` Flak Tracks, rounded up to five. Owning two leaves a shortfall of three. Avoid overlapping bands for the same enemy and counter pair. Check build permissions, limits, funds and a free queue.

### Load a Battle Fortress

In `UnitScore.xlsx` → `Passengers`, find `BFRT1`. `Vehicle` is the real `BFRT`. `Infantry` is `E1*2+GGI*3`, two GIs and three Guardian GIs. Give each combination an ID distinct from any registered unit. Reference the combination in production or counter rows and give it a combat role. Verify vehicle and passenger production, capacity, boarding and departure with a full load.

## 09 Combat roles

A unit’s role tells the AI how to assemble, maneuver, select targets, fire and retreat. On `Arabs` in [Maneuver.xlsx](YURI/Maneuver.xlsx), row 13 contains the stock Rhino. Add the second row for the new tank.

| Name | ID | Role | MinCount | NestRole |
| --- | --- | --- | --- | --- |
| Rhino Tank | HTNK | T1TANK | 3 | NESTMOV |
| New Tank | XTNK | T1TANK | 3 | NESTMOV |

- `Role` governs ordinary tactics. `MinCount` sets the minimum for a sortie. Leave it blank to remove that threshold. Setting a minimum of three does not trigger production. A production cap of two could leave the group waiting indefinitely. Try a blank minimum for the first test.
- `NestRole` applies when nearby allied AIs plan together. A blank inherits `Role`. Both use the same `MinCount`. Higher-priority missions can claim units first.
- The `Maneuver` sheet contains `Enabled`, distance and timing settings. Reuse implemented role names. A new label needs a corresponding action in code.

| Behavior | Example |
| --- | --- |
| Main tank push and dog screen | `HTNK → T1TANK`, `DOG → DOGTANK` |
| Ordinary infantry and deployable GIs | `E2 → JJ`, `E1 → GI` |
| Mobile AA and Terror Drones | `HTK → COUNTER_AA`, `DRON → SPIDER` |
| Magnetrons, Masterminds and Battle Fortresses | `TELE / MIND → YURITANK`, `BFRT → YAOSAI` |
| Siege Choppers, fighters and subs | `SCHP → WUZHI`, `BEAG → FTRMOV`, `SUB → T1NAVI` |
| MCV, miner and basic guard | `SMCV → MCVMOV`, `HARV → NONE`, `V3 → DUMMY` |

**Check.** In a one-on-one match, watch `XTNK` leave the factory, assemble, leave base, find an enemy and fire. Then add a nearby computer ally to test `NestRole`. A production icon alone confirms neither delivery nor combat.

## 10 Defenses and superweapons

Identify the building’s queue. Main buildings use `DevMode.xlsx`. The defense tab uses [Defense.xlsx](YURI/Defense.xlsx), including the stock Iron Curtain and Nuclear Missile Silo. [SuperWeapons.ini](YURI/SuperWeapons.ini) controls targeting after construction.

### Model a tower on the Flak Cannon

1. Verify `Enabled=yes` on `Settings` in `Defense.xlsx`. Add new threats to `MobileAir`, `NavalBombardment` or `Infiltrators` as appropriate.
2. Copy the `NAFLAK` row on `Arabs`. Replace `ID` with your tower. For a simple placement test set `Base` to 20, `Cap` to 1, `Feedback` to 0 and `Placement` to `AntiAir`. Clear other conditions temporarily. Check buildability, funds and space. Restore your intended conditions after placement succeeds.
3. Stock Flak Cannons use `Base=0`, `Feedback=-20` and `Bonus` of `NavalBombardmentLosing:40; EnemyMobileAirValue>=5000:20`. Separate bonuses here with ASCII semicolons. Only eligible positive scores compete. Highest scores win, with equal chances among ties. The selected tower may wait for power or a site.
4. `Front` favors the front line. `AntiAir` covers valuable buildings. `Ini` follows the placement groups. AA scoring excludes towers with the same ID from protected value and halves the value of other buildings already covered by that type. Ties favor spacing the towers apart.
5. A `Pull` such as `NATECH,0.5` gives a prerequisite a bonus when the defense has a positive score but cannot yet be built. For the same `PullGroup` and prerequisite use the highest contribution. Include the Battle Lab in development if it should be built this way.

**Asterisks mark reserve defenses.** The AI builds `NALASR*` ahead of time and holds it until needed. `Release` controls placement, for example `HomeLosing,UnhandledIntruder`. `SellWhenIdle` controls later sales. Copy an ordinary tower without the asterisk for immediate placement.

### When a superweapon stays ready

Enable superweapons in the room and wait for power and cooldown. Check `Enabled=yes` under `[Settings]` in `SuperWeapons.ini`. Under `[Groups]`, put the **superweapon ID** on the left and an implemented firing routine on the right.

~~~ini
[Groups]
NukeSpecial=MajorSP
IronCurtainSpecial=IroCurtainSP
ChronoSphereSpecial=ChronoSphereSP
~~~

Keep the exact spelling `IroCurtainSP`. `IronMinimumValue=1800` sets the value threshold for protecting vehicles about to engage when no dedicated team is planned. `ProtectionBuildings` lists protected structures. After changing type, radius or targeting restrictions, test target selection and actual firing separately. A new group name requires code to implement its behavior.

## 11 Special missions

Open [SpecialTasks.xlsx](YURI/SpecialTasks.xlsx). Edit switches on `Settings`. Each country or side tab has **one mission per column**. Copy the closest column and fill its parameters against the `Key` rows. Give new missions unique headers. Reuse an existing header to replace the corresponding inherited mission.

| Field | Meaning |
| --- | --- |
| `Name`, `Action` | A readable name and an implemented action, such as `Capture` for tech buildings or `Garrison` for civilian structures |
| `Uses` | Blank allows one attempt, a positive integer limits attempts and `/` allows repeated attempts. An attempt can fail. |
| `StartTrigger`, `StartT`, `WindowT` | `OpeningMode` starts timing from the fixed opening. `StartT` sets the start and `WindowT` the random delay window. One T is 1,260 game frames. Real time varies with game speed. |
| `Probability` | `1` always tries. `0.5` or a numeric Excel 50% means half the time. For debugging, use 1 and a zero window. |
| `Unit`, `Count`, `Types`, `Radius` | Unit, quantity, target IDs and search radius. The action determines which parameters apply. |
| `Transport`, `Product` | Transport or product required by this action. A Desolator raid can name a passenger combination. Anti-rush uses a defense building. |

**First capture an Oil Derrick.** Under `Arabs` → `CaptureOpening` keep `Action=Capture`. Put a buildable Engineer in `Unit` and just `CAOILD` or your derrick ID in `Types`. Stock values are `Radius=38` and `EnemyCloserReject=yes`. Pick a map with a nearby derrick and distant opponents. Watch the Engineer train, walk to the site and transfer ownership. Try another map if no target qualifies.

**Then test Soviet anti-rush on a large map.** Both `Arabs` and `Nod` in the shared workbook have `AntiRush`. Update the tank list in `Types` for both sides. Check these conditions together.

- The AI has no listed tank. A land route connects the opposing building edges and the shortest route is at least `MinRoute=60` cells. A sea barrier with no land route prevents activation.
- An enemy tank is firing within range at this AI’s miner or building. Ground forces in the fight, including escorts, must be worth **less than** `MaxValue=5000`. Exactly 5,000 fails.
- `Radius=15` tracks tanks near miners or buildings and retains active attackers. `Unit=DRON` uses the vehicle queue. `Product=NALASR` supplies a Sentry Gun. Verify production and placement in your mod.
- A miner already selected or under construction finishes first. When attackers leave, are infested or die, the mission stops adding orders. Work in progress still completes. The stock Kingslayer override omits this column.

For other examples, see `Arabs` for Iron Curtain teams, raids and Desolator transports, `GDI` for Chronosphere teams, raids and resource islands, and `YuriCountry` for Brutes, Chaos Drones, Mastermind overload and captives. After replacing power plants check `DrainPlants` in `Settings`. Some unit, barracks and ability checks remain in code. Test them for each new side.

## 12 Difficulty and special mechanics

### Difficulty settings

These are the shipped `[Difficulty]` values in [NexGen.ini](YURI/NexGen.ini). Prefix each key with the level, for example `Easy_InitMoney=0.8`. Start a new match after editing. Workbook changes leave these multipliers unchanged.

| Level | File suffix | InitMoney | Discount | IgnoreTechTree | GodsToy | BodyStrength |
| --- | --- | --- | --- | --- | --- | --- |
| Easy | `_Easy` | 0.8 | 1.0 | no | no | 0.75 |
| Standard | `_Normal` | 1.0 | 1.0 | no | no | 1.0 |
| Kingslayer | `_Hard` | 1.0 | 0 | yes | yes | 1.0 |

- `Income` scales mining income. `BuildSpeed` scales construction speed. Both are 1.0 for all three levels. `Discount=0` removes order cost. Construction still takes time and other expenses such as repairs remain.
- With `GodsToy=yes`, matching Barracks, War Factories or shipyards each produce a unit from one order. Airfields are excluded. `IgnoreTechTree=yes` allows cross-side production and skips prerequisites. Check production facilities, map tech level, caps and the room’s superweapon setting.
- `BodyStrength` scales ordinary damage. Multiply by the attacker’s value and divide by the defender’s, alongside their firepower and armor Attach Effects (AE). Easy deals about 75% damage to an unmodified player and takes about 133% in return. Equal factors cancel, subject to rounding. Missing, invalid or nonpositive values default to 1.0. Maximum health, movement, reload, mind control and lifting are unaffected.

**Test a normal economy on Standard.** Stock Kingslayer’s [opening](YURI/ModeSelect_Hard.xlsx) builds `NANRCT`, `NAHAND` and `GAWEAP` with at least 4,000 credits. Below that it uses the country’s power plant, Barracks and War Factory. Both orders and the [development file](YURI/DevMode_Hard.xlsx) omit refineries. The [counter workbook](YURI/CounterProduction_Hard.xlsx) has header-only `Default` and `Miners` sheets. `Rules` still computes survival pressure. `ReserveRichOrder=yes` sets money aside for a paid high-cash opening. The current orders are free.

To give Hard a mining economy, back up the seven overrides. Move them out of `YURI` to reuse the tuned shared files, restore `Hard_Discount=1.0` and set `Hard_IgnoreTechTree` and `Hard_GodsToy` to `no`. To keep the overrides, update opening orders, development, miner replacements and cross-side orders together. Disabling cross-tech alone may stall the first foreign building.

For a mining-free mode, remove refinery build entries from both fixed orders and all applicable development sheets. Check additional eligible sheets when cross-tech is on. Mentions inside conditions do not count. This lets the AI skip waiting for the first refinery while keeping its usual expansion direction toward ore and placement restrictions.

### Other settings

| Behavior | Where to look |
| --- | --- |
| Immediate repairs and cash thresholds | `[RepairMechanism]` in `NexGen.ini`, especially `HitRepairList`, `CashRepairList1/2` and `CashLimit1/2` |
| Emergency sales, redundant refineries and small Soviet reactors after nuclear power | `[SellMechanism]` → `EmergencySell`, `EmergencySellBuildings`, `SellRedundantRefineries` and `SellSovietPowerAfterNuclear`. Each switch is independent. The building must be sellable. |
| Detect spies, Mirage Tanks and cloaked units | Per-level `AntiSpy`, `AntiMirage` and `AntiCloak` under `[YiYanDZhen]` |
| Beacon response, surrender and primary factories | `Enabled` and `Ratio` in `[AICoordination]`. Also `SurrenderValueThreshold`, `PrimaryFactoryMode` and `PrimaryAirFactoryMode` in `[FinishingTouches]`. |
| Combat prediction | `[Estimate]` in [CombatEstimate.ini](YURI/CombatEstimate.ini), including `MaxFrames`, `CloseMargin` and `StrongMargin`. Check weapons and armor before tuning thresholds. |

### Joint planning with nearby AI allies

Mutually allied computers with a land route of at most 30 cells in both directions between their starts form a neighbor group. Connections can run through other allies. These AIs plan tactics together while each retains its own production and command stream. Losing the last neighboring AI ally restores ordinary behavior.

`NESTMOV` advances when an enemy Construction Yard is reachable within 68 cells, otherwise it splits forces. `NESTDOGMOV` screens the formation while avoiding anti-infantry specialists. In the shared workbook French main tanks can join, Robot Tanks retain `YAOKONG` and Yuri infantry `YURI` use `JJ`. Check the [Hard workbook](YURI/Maneuver_Hard.xlsx) separately.

The `Maneuver` sheet accepts `SpreadInfantry` for spacing and escaping blocked sites, `ReinforceField` for reinforcements outside base and `PressAdvantage` for engagements with an advantage. Each defaults to on. Set a key to `no` to disable that behavior.

### Reuse an existing special action

Merge these examples into the corresponding sections in `UnitRoles.ini`. Replace the sample IDs on the left of the aliases. Continue to use the real left-hand IDs in production, maneuvers and missions.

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

- Start with `YURITANK` for Magnetrons and Masterminds. Lifting requires an actual `IsLocomotor=yes` warhead. `NESTMOV` checks it too. Masterminds favor maximum range. Magnetrons stop to lift, then release over a selected site. Retest after changing gravity, speed or locomotion. For Destroyers and ASW aircraft, check `Spawns`, the spawned aircraft and their bombs. Aliases reuse only supported actions.
- Add `PsychicCountries` when captive handling is needed and check the mission columns. Hard `Settings` also includes `PsychicControl` for cross-side control, `ParasiteGrinder` for recycling infested vehicles and `AssignMutants` for Brutes.
- Custom armor follows the original 11 types in `[ArmorTypes]` declaration order. Preserve defaults or inheritance and avoid cycles. Check `Versus.<armor>`, `ForceFire`, `Retaliate` and `PassiveAcquire`. Include all 11 entries in the base `Verses` list.
- For custom missiles check `Missile.Custom` on the spawned unit. Verify normal and elite damage, weapons and warheads separately. Do not assume automatic inheritance. Prediction includes recognized members only. Missing data can bias it either way. Verify Ivan bomb removal, early detonation and chain reactions with actual attacks against the same target.

### AI chat

Enable AI chat in the lobby and `Enabled=yes` in `[Chat]` of `NexGen.ini`. Use `Language=en` or `Language=zh`. Open [AIChat.ini](YURI/AIChat.ini) as UTF-8. Preserve section names, line numbers and placeholders `{a}` and `{b}`. Edit the text after the equals sign. For example, in the existing `[test_mode]` section use this English variant.

~~~ini
1.en=[You turned on cheats just to beat me?|Can I borrow those cheats for a minute?]
~~~

`[hello]` handles greetings, `[clash]` and `[unit_hit]` combat, `[help]` requests and `[miners_talk]` miners. `[poker]` and `[groups]` cover small talk and formations. `[lead]` and `[tail]` supply openings and endings. Adding an index creates no new trigger. Test-mode comments require a human opponent using that mode and can appear at most once per match. `.mildZh` and `.mildEn` supply variants with profanity off. Blank entries fall back to built-in lines. Each machine displays local text, so distribute the same file for consistent dialogue. Search `NexGen.log` for `NCHAT AIChat.ini entries=`. Use `Diagnostics=yes` to inspect individual messages.

## 13 A new country

Suppose `Example` joins `Nod`. It keeps Soviet power, Barracks and MCV, replaces the factory with `FACTX` and the miner with `MINX`, and gains `XTNK`. These names illustrate where IDs go. Register them in the game first.

| Step | Edit | Verify |
| --- | --- | --- |
| 1 | Register `Example` and `Side=Nod` in game and merged rules. Set permissions, prerequisites, factories and unloading relationships. Insert the country at the right lobby index. | Select the country manually and build all three new types. |
| 2 | Set `WarFactory=FACTX` and `Miner=MINX` only under `[Roles.Example]` in `UnitRoles.ini`. | Other Soviets still use `NAWEAP` and `HARV`. |
| 3 | Generic opening roles can inherit `Nod` in `ModeSelect`. If recovery names the old factory, copy the entire tab to `Example` and change `NAWEAP:keep1` in `SellOrder` to `FACTX:keep1`. | Both starting budgets reach the new factory. |
| 4 | Copy `Nod` to `Example` in `DevMode` and replace the factory row. Update extension, repair and sale lists in `NexGen.ini`. Add `MINX` to `StandardMinerTypes`. | The factory is placed and repaired. The miner finds ore and delivers income. |
| 5 | On `Miners` in `CounterProduction`, copy the Soviet row with `Countries` set to just `Example` and `ID` to `MINX`. Keep `Nod` for unchanged counters. | With funds and ore available, a lost miner gets replaced. |
| 6 | In both `UnitScore` and `Maneuver` copy the whole `Nod` tab to `Example`, replace the old miner with `MINX` and add the tank from steps 08–09. | The new tank fights while the miner keeps mining. |
| 7 | Inherit `Nod` in `Defense` and `SpecialTasks`. To recognize the tank, copy the entire `AntiRush` column onto the country sheet and add `XTNK` to `Types`. Check other countries that will face it too. | The new mission triggers and other Soviet missions remain available. |
| 8 | Update each applicable difficulty override. Retest stock Russia and Iraq. | Old and new countries work and each level loads the intended files. |

For a **new side**, register the side and its countries in the game and merged file. In each of the seven workbooks copy the closest side sheet under the new side ID. Keep supported buildings, units and actions. Verify basic roles from step 04 and include each country in a suitable `Miners` row. Watch for three hard-coded cases.

- **Captures and garrisons.** One infantry-production wait check looks specifically for `NAHAND`, `GAPILE` and `YABRCK`. Test both missions with a new Barracks even if it already trains infantry.
- **Aircraft.** Special production calculations refer to `BEAG` and `ORCA` and read `NumberOfDocks` on `GAAIRC` and `AMRADR`. `FTRMOV` only sets a combat role. Verify production separately.
- **Slave Miners.** Generic detection can use deployment links, but development also counts `SMIN` and `YAREFN` together explicitly. Check for duplicate replacements in both states after renaming.

If a check fails because an ID is hard-coded, review the matching source condition. Increasing the production score leaves the ID mismatch in place.

## 14 Match verification

1. Launch `Launch.bat` in the test copy. Pick skirmish, a plain land map with ore and a connected route, fixed starts and countries, ordinary tech and one Standard AI. Start with enough cash for the opening, then try the low-budget order.
2. Enable full map visibility, the money display for all players and replay saving. Disable test mode. It changes damage between humans and AI and can block mind control, lifting, parasites and chrono erasure.
3. Hold fire initially. Watch deployment, construction, deliveries and production. Approach the base to test defenses. Build real aircraft to test AA. Pick a map with derricks for captures. Change one thing at a time and keep the original file.
4. Return to the lobby and find the match files by modification time. Replays store match data. Capture video and audio separately if needed.

### Read these logs in order

| Location | Search for | What it tells you |
| --- | --- | --- |
| `YURI\Client\RA2AI\Logs\launcher.log` | `SESSION START`, `bot=true`, `Rust AI PID` | Whether the decision process started. On a multiplayer guest, `bot=false` can be normal. |
| Newest `*-bot.log` in the same directory | `connected`, `ready f=`, `books h=`, the next line of file names and `actors` | Connection, house, country, difficulty and the seven loaded files |
| `YURI\NexGen.log` | `NexGen.dll`, `AI难度套用` (difficulty applied), `NTECH config`, `NMIN assign`, `NMIN unloaded` | Game extension, multipliers, cross-tech, miner orders and unloading. Temporarily enable `MinerDecisionLog` and `DockTrace` for more detail. |

A Standard Iraq match from this release logged the following lines, followed by per-module load status.

~~~text
books h=1 country=Arabs level=Normal
Normal ModeSelect.xlsx,DevMode.xlsx,UnitScore.xlsx,CounterProduction.xlsx,Maneuver.xlsx,SpecialTasks.xlsx,Defense.xlsx
~~~

House `h=1` loaded the seven shared files. `books` identifies files. Use step 05 to determine the sheets. Search `#1 cash=` for cash and units and `立回 h1` for roles and formations. `error=None` means that module reported no load error. For `error=Some`, `retained` or `ERROR`, check the named file and reason. Production and counter workbooks load together. An error in either can prevent both changes from taking effect. After `sent` or `ok`, check later state for actual placement, production, unloading and damage.

With replays enabled, `YURI\Client\RA2AI\Records\<match-id>\` typically includes `map.ini`, `spawn.ini`, the match workbooks, logs, `manifest.json` and `record.pb.gz`. Also keep the matching base rules, `UnitRoles.ini` and a change list. The replay directory contains only part of the mod.

### Release checklist

- [ ] The same country deploys, powers up and reaches a War Factory with both ordinary and low starting cash.
- [ ] A miner unloads at least once and is replaced as configured after a loss. Mining-free modes continue developing.
- [ ] The target unit leaves the factory, assembles, moves out and fires. Miners stay out of combat formations.
- [ ] Enemy aircraft trigger AA and towers are placed. Key missions and superweapons produce visible results.
- [ ] Every selectable country has been tried, with files and multipliers checked by difficulty. Test naval, island and joint tactics where supported.
- [ ] A fresh match in the exported player copy behaves like the development copy. Test multiplayer separately in step 16.

## 15 Rules package

Keep `data\rulesmd.ini` for development. If you can publish the complete text, include it and go to step 16. To distribute a compact AI rules file, start from the **verified development copy**.

1. Close the game and lobby. Duplicate the test directory as `D:\MyMod\Player`. Keep the development copy’s plain-text rules.
2. In `D:\MyMod\Test` confirm [ExportRules.ps1](ExportRules.ps1), `bot`, `data` and `mp-files.json` are siblings. Enter `powershell` in File Explorer’s address bar to open a prompt there.
3. For the layout in step 03, run the command below. The output directory must be new. A failed attempt can leave an empty directory, so use a fresh name such as `Export v2` for a retry.

~~~powershell
.\ExportRules.ps1 -Rules '.\data\rulesmd.ini' -OutputDirectory '..\Export v1'
~~~

4. Open `Export v1` beside the test directory. Back up the player manifest outside the player copy and copy the two files into these locations, preserving the layout.

| Exported file | Destination |
| --- | --- |
| `Export v1\data\NexGen.rules` | `Player\data\NexGen.rules` |
| `Export v1\mp-files.json` | `Player\mp-files.json` |

5. Move `Player\data\rulesmd.ini` outside the player copy. Keep all game MIX files, required loose rules, assets and maps. For a MIX-based release check `Player\YURI\rulesmd.ini` for stray test overrides. Keep it if the game requires it.
6. Start the player copy and rerun the key checks in step 14. Exit and verify the manifest. If building types or footprints changed, check the `YURI\nx_footprints.txt` written by the game after an actual run.

**Export scope.** The script compresses the supplied complete rules for the AI, marks `data/rulesmd.ini` as `-`, records the digest of `data/NexGen.rules` and appends `-pack` to the version. Package the game separately and update other workbook, INI, DLL and MIX entries yourself. Unit names and some values remain recoverable from the package. Review the player copy for readable files before release.

## 16 Multiplayer release

### Two file checks

- **`CheckVersion.bat`** compares local files with [mp-files.json](mp-files.json). Each relative path maps to its SHA-256 digest. `-` means the file should be absent. New files outside the list go unchecked.
- **The lobby** also uses [FHCConfig.ini](YURI/Resources/FHCConfig.ini). Append shared mod assets under `[FilenameList]` using an unused number, for example `52=MyMod.mix` after 51. These paths start at `YURI`. Include new files in the author manifest too. Change `LocalVersion` in [ClientDefinitions.ini](YURI/Resources/ClientDefinitions.ini) to update the lobby’s displayed version. The JSON version affects a separate check.

### Update only reviewed files

1. Run `CheckVersion.bat` in the **player copy**. Reconcile each difference with an intentional edit. Investigate unfamiliar DLLs, missing workbooks and unexpected loose rules. Even a clean check can miss newly added resources outside the manifest.
2. If the exported base package is the only change and verification passes, continue to the two-machine test. Otherwise back up the manifest outside the player copy and open PowerShell in the **player copy root**.
3. Edit the three variables at the top of this block before running it. It writes a separate `mp-files.review.json` for inspection and leaves the current manifest in place.

| Variable | What to set |
| --- | --- |
| `$version` | Release name such as `MyMod-1.0` |
| `$changed` | Confirmed added or edited files. The example includes two workbooks. Add paths such as `'YURI/UnitRoles.ini'` and `'YURI/Resources/FHCConfig.ini'` if changed. Separate entries with commas and use forward slashes. |
| `$removed` | Intentionally removed optional files, for example `@('YURI/UnitScore_Normal.xlsx')`. Leave `@()` for none. |

**For edits to `YURI/NexGen.ini`**, restore the six original `[Chat]` lines exactly in the player copy before calculating a plain file digest. The checker normalizes personal preferences to `Enabled=yes`, `Language=zh`, `StrongLanguage=yes`, `Diagnostics=no`, `HotkeyHints=yes` and `MatchEvents=yes`. Personal chat preferences alone need no manifest update. Stock core verification also excludes `AIChat.ini`.

~~~powershell
& {
    $ErrorActionPreference = 'Stop'
    $version = 'MyMod-1.0'
    $changed = @('YURI/UnitScore.xlsx', 'YURI/Maneuver.xlsx')
    $removed = @()

    $root = (Get-Location).Path
    $out = Join-Path $root 'mp-files.review.json'
    if (Test-Path -LiteralPath $out) { throw 'Review the previous output file first.' }
    $m = Get-Content -LiteralPath '.\mp-files.json' -Raw -Encoding UTF8 |
        ConvertFrom-Json
    $m.version = $version
    foreach ($name in ($changed + $removed)) {
        if ($name -notmatch '^(YURI|bot|data)/' -or $name -match '\\|:|\.\.') {
            throw "Check the relative path $name"
        }
        $p = Join-Path $root $name
        if ($name -in $removed) {
            if (Test-Path -LiteralPath $p) { throw "File still present at $name" }
            $value = '-'
        } else {
            $value = (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToLowerInvariant()
        }
        $m.files | Add-Member -MemberType NoteProperty -Name $name -Value $value -Force
        Write-Output "$name  $value"
    }
    $json = $m | ConvertTo-Json -Depth 5
    [IO.File]::WriteAllText($out, $json, [Text.UTF8Encoding]::new($false))
    Write-Output "Review $out"
}
~~~

4. Check the new version and affected paths in a text editor. After review, move the old `mp-files.json` outside the player copy and rename `mp-files.review.json` to `mp-files.json`. Show file extensions to catch an extra `.json` or `.txt`.
5. Run `CheckVersion.bat` again. Look for `联机核心文件核对通过` (core multiplayer files verified). Investigate any remaining paths. Adding assets can raise the count above 116. Compare verification codes even when version labels match. Use the stock code only for the original installation.

### Test the same player build on both machines

1. Retain the layout from step 01. Remove personal records, test replays, saves, account settings, old manifest backups and private source material from the distribution copy. Extract the finished archive to an empty folder and retest launch and verification.
2. Use the same finished build on host and guest. Check that both pass and codes match. Also compare maps and unlisted assets. Choose distinct nicknames, close editors and join the room. Avoid one-sided configuration changes during play.
3. Start on LAN with one AI of the target country. The host runs the AI and guests follow synchronized commands. Compare the opening, first new vehicle, combat and final result. The host must stay until the end, even after defeat, because this version has no host migration. Human-only games skip the AI process.
4. For public play, also test in a real CnCNet room. Record both versions, codes, map, countries, difficulty and replays. A LAN result covers only that LAN test.

### Updates and rollback

| Change | Repeat these steps |
| --- | --- |
| Base rules, countries, tech tree, weapons or armor | Update the game and merged file. Re-export packaged rules, refresh the manifest and retest. |
| AI workbooks or INIs only | Copy the changed files into the player build, update manifest entries and start a new match. The base export can stay. |
| One map | Usually keep the base export. Match the map on both ends and check overrides. Update its digest if listed. |
| Add or remove a difficulty workbook | Update its digest or `-`. Check `books h=` and the following file list. |
| A regression | Retain logs and replay. Restore the complete last verified game, rules, configuration and manifest together. Retry the same opening. |

## 17 Troubleshooting

| Symptom | Check first | Next step |
| --- | --- | --- |
| Lobby opens but the game exits on launch | Replaced launcher or extensions, missing shared workbooks | Run the startup check below, then read `YURI\Client\client.log` and `launcher.log`. |
| Port in use | Previous match still running | Close the old match normally. The host uses local port 14521. Leave router settings alone. |
| AI completely idle | AI slot, host `bot=true`, `Rust AI PID`, `ready`, `actors` | Check entry point and dependencies if it failed to start. Once connected, inspect country, mode sheet and settlement. |
| Wrong country, possibly only with random selection | `Sides` order, `RandomSelectors`, disabled indices | Compare `spawn.ini` and `country=`. Check for forced countries in the map. |
| MCV never deploys | `MCV`, `Yard`, `DeploysInto`, `InitialSettlement` | Try deploying in place on flat terrain. Verify footprint and starting point. |
| Opening stalls | Both `Order` lists, current funds, power and preferred building | Build it manually as that country. Check permissions, prerequisites, sites and room restrictions. |
| Development stops after the factory | `Else → ScoreBuild` and eligible positive building scores | Check empty sheets, ID case, caps and available prerequisites. |
| Only the initial free miner appears | `Miners.Countries`, `FieldLimit`, `SurvivalPressure` and difficulty | Check the preferred vehicle and factory permissions. Stock Hard issues no regular miner orders. |
| Miner produces no income | Vehicle class, docking entrance and matching refinery | Use `NMIN assign` and `NMIN unloaded` to distinguish missing orders, blocked entrances and docking failures. |
| New tank in the workbook but absent on the field | Loaded file and sheet, `BaseScore`, `Bonus` and caps | Check land access, mission and counter orders, and actual factory delivery. |
| Vehicles stay home | `Role`, `MinCount`, `NestRole` and mission ownership | Search `立回 h` for roles and formations. Check reachable, attackable targets. |
| Other units lose tactics after one country edit | A one-row country sheet | Copy the full side sheet as in step 05. Apply the separate merge rules for defenses and missions. |
| Old strategy persists | `books h=`, `error=Some` and `retained` | Check level, headers, duplicate IDs, Excel formulas and file format. Save, close and restart. |
| `overlapping` or `missing survival pressure` | Overlapping counter ranges or missing `Rules` pressure entries | Restore shared sheets, retain full headers and adjust one band at a time. |
| Mission never happens | `Settings`, action, target, chance and triggers | Test with probability 1, zero window and a valid target. |
| Export reports `Expected a complete MOD rules file` or `Flatten` | Missing sections or unresolved includes | Flatten includes and inheritance in step 03. Use a new output folder. |
| Local check passes but lobby reports a mismatch | Lobby version, `FHCConfig.ini`, options, map and unlisted assets | Align both installations to the same release. Reopen the lobby and rejoin. |

### Optional startup check

After launching at least once through this copy’s lobby, confirm that `YURI\spawn.ini` and the map remain. Exit the match. Run these lines in PowerShell from the copy’s root. The check writes a report to your temporary directory without starting a match.

~~~powershell
$report = Join-Path $env:TEMP ("NexGen-" + [guid]::NewGuid() + ".txt")
Start-Process -FilePath '.\YURI\RA2AI.Game.exe' -WindowStyle Hidden -Wait -ArgumentList '--check-only','--report',('"' + $report + '"')
Get-Content -LiteralPath $report -Encoding UTF8
~~~

`PASS` covers the checked files, room parameters, map path and port. Validate workbook strategy separately in a match. For `FAIL`, address the named issue first. Regenerate missing `spawn.ini` through the lobby.

### Asking for help

Supply logs, the replay and the relevant modified rows from one match. Review player names, local paths and other private information before sharing. Include the following details.

~~~text
Game version and verification code =
Map, mode, starting cash and key room options =
AI country ID, difficulty and start position =
Changed files, sheets, IDs or mission columns =
Expected behavior =
Observed behavior and earliest frame or step =
Reproduces after restoring the last working configuration =
~~~
