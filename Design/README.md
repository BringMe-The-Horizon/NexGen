# AI design workbooks

[简体中文](../说明书们/) · **English** · [NexGen](../README.en.md) · [Modding guide](../ModdingGuide.md) · [Settings and labels](Configuration.md)

Start with [the decision map and glossary](Overview.xlsx) to trace a behavior from the design notes to a runtime file and a source function. For example, the Iraq tab in the design notes corresponds to `Arabs` in the runtime files. Its side is `Nod`.

The first two workbook columns explain design intent. **Edit the files linked in the last column to change the AI.** Keep the design workbooks out of `YURI`. The runtime uses fixed IDs, headers and sheet names. When a design note differs from the current build, check the corresponding runtime row and the [sheet selection rules](../ModdingGuide.md#05-workbook-selection).

| Behavior | Shared design | Kingslayer design | Runtime files |
| --- | --- | --- | --- |
| Openings, recovery and expansion | [Openings](Openings.xlsx) | [Openings_Hard](Openings_Hard.xlsx) | [ModeSelect](../YURI/ModeSelect.xlsx) · [Hard](../YURI/ModeSelect_Hard.xlsx) |
| Base development and sea areas | [BaseDevelopment](BaseDevelopment.xlsx) | [BaseDevelopment_Hard](BaseDevelopment_Hard.xlsx) | [DevMode](../YURI/DevMode.xlsx) · [Hard](../YURI/DevMode_Hard.xlsx) |
| Production ratios and passengers | [ProductionScores](ProductionScores.xlsx) | [ProductionScores_Hard](ProductionScores_Hard.xlsx) | [UnitScore](../YURI/UnitScore.xlsx) · [Hard](../YURI/UnitScore_Hard.xlsx) |
| Counters and miners | [CountersAndMiners](CountersAndMiners.xlsx) | [CountersAndMiners_Hard](CountersAndMiners_Hard.xlsx) | [CounterProduction](../YURI/CounterProduction.xlsx) · [Hard](../YURI/CounterProduction_Hard.xlsx) |
| Combat roles and group tactics | [CombatRoles](CombatRoles.xlsx) | [CombatRoles_Hard](CombatRoles_Hard.xlsx) | [Maneuver](../YURI/Maneuver.xlsx) · [Hard](../YURI/Maneuver_Hard.xlsx) |
| Base defenses | [BaseDefenses](BaseDefenses.xlsx) | [BaseDefenses_Hard](BaseDefenses_Hard.xlsx) | [Defense](../YURI/Defense.xlsx) · [Hard](../YURI/Defense_Hard.xlsx) |
| Special missions | [Missions](Missions.xlsx) | [Missions_Hard](Missions_Hard.xlsx) | [SpecialTasks](../YURI/SpecialTasks.xlsx) · [Hard](../YURI/SpecialTasks_Hard.xlsx) |
| Superweapon targeting | [SuperWeapons](SuperWeapons.xlsx) | Shared | [SuperWeapons.ini](../YURI/SuperWeapons.ini) |

In a downloaded copy, open [the offline guide](../ModdingGuide.html#05-workbook-selection) to look up the exact sheets for each country and difficulty.
