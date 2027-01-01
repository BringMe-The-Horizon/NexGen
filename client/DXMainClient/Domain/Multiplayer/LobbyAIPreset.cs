using System.Collections.Generic;
using System.Linq;
using ClientCore;
using Microsoft.Xna.Framework;

namespace DTAClient.Domain.Multiplayer
{
    /// <summary>
    /// Plans a lobby-only roster change before applying it. Human player objects,
    /// countries and colors are retained; no game launch or network work belongs here.
    /// </summary>
    public sealed class LobbyAIPreset
    {
        private sealed class Assignment
        {
            public PlayerInfo Player;
            public int Team;
            public int Start;
        }

        private readonly List<Assignment> assignments = new List<Assignment>();
        private readonly List<PlayerInfo> computers;

        private LobbyAIPreset(List<PlayerInfo> computers) => this.computers = computers;

        public void Apply(List<PlayerInfo> aiPlayers)
        {
            foreach (var assignment in assignments)
            {
                assignment.Player.TeamId = assignment.Team;
                assignment.Player.StartingLocation = assignment.Start;
            }

            aiPlayers.Clear();
            aiPlayers.AddRange(computers);
        }

        public static void Clear(IReadOnlyList<PlayerInfo> humans, List<PlayerInfo> aiPlayers)
        {
            aiPlayers.Clear();
            foreach (var player in humans)
            {
                player.StartingLocation = 0;
                player.TeamId = 0;
            }
        }

        public static LobbyAIPreset Siege(IReadOnlyList<PlayerInfo> humans,
            IReadOnlyList<PlayerInfo> existingAI, int capacity, int spectatorSide, int defaultAIDifficulty = 1)
        {
            var activeHumans = humans.Where(p => p.SideId != spectatorSide).ToList();
            var result = new LobbyAIPreset(FillAI(existingAI, capacity - activeHumans.Count, defaultAIDifficulty));
            foreach (var player in humans)
                result.Add(player, 0, player.StartingLocation);
            foreach (var player in result.computers)
                result.Add(player, 4, player.StartingLocation);
            return result;
        }

        /// <summary>
        /// Uses a complete balanced map preset, otherwise geometric grouping.
        /// The first active human leads team A, whose size is floor(capacity / 2).
        /// Other humans retain their locations where possible and join that side.
        /// </summary>
        public static LobbyAIPreset TeamBattle(IReadOnlyList<PlayerInfo> humans,
            IReadOnlyList<PlayerInfo> existingAI, IReadOnlyList<int> starts,
            IEnumerable<TeamStartMappingPreset> presets, IReadOnlyList<Point> coordinates,
            int spectatorSide, int defaultAIDifficulty = 1)
        {
            var activeHumans = humans.Where(p => p.SideId != spectatorSide).ToList();
            int capacity = starts.Count;
            if (capacity < 2 || activeHumans.Count > capacity)
                return null;

            int teamASize = capacity / 2;
            int preferredStart = activeHumans.FirstOrDefault()?.StartingLocation ?? 0;
            var groupA = FindMapGroup(starts, presets, teamASize, preferredStart) ??
                LobbyStartingLocationGroups.GetFirstGroup(starts, coordinates, teamASize, preferredStart);
            if (groupA == null)
                return null;

            var result = new LobbyAIPreset(FillAI(existingAI, capacity - activeHumans.Count, defaultAIDifficulty));
            var available = starts.OrderBy(s => s).ToList();
            foreach (var player in activeHumans)
            {
                bool isLeader = player == activeHumans[0];
                int start = player.StartingLocation;
                if (!available.Contains(start) || (isLeader && !groupA.Contains(start)))
                {
                    var candidates = available.Where(s => !isLeader || groupA.Contains(s)).ToList();
                    // Avoid displacing a human whose explicit position is still available.
                    start = candidates.FirstOrDefault(s => !activeHumans.Any(p => p.StartingLocation == s));
                    if (start == 0)
                        start = candidates[0];
                }
                available.Remove(start);
                result.Add(player, groupA.Contains(start) ? 1 : 2, start);
            }

            foreach (var player in result.computers)
            {
                int start = available.Contains(player.StartingLocation) ? player.StartingLocation : available[0];
                available.Remove(start);
                result.Add(player, groupA.Contains(start) ? 1 : 2, start);
            }
            return result;
        }

        private void Add(PlayerInfo player, int team, int start)
            => assignments.Add(new Assignment { Player = player, Team = team, Start = start });

        private static List<PlayerInfo> FillAI(IReadOnlyList<PlayerInfo> existingAI, int count, int difficulty)
        {
            if (difficulty < 0 || difficulty > 2)
                difficulty = 1;

            var players = existingAI.Take(count).ToList();
            while (players.Count < count)
                players.Add(new PlayerInfo
                {
                    Name = ProgramConstants.AI_PLAYER_NAMES[difficulty],
                    AILevel = difficulty,
                    IsAI = true
                });
            return players;
        }

        private static List<int> FindMapGroup(IReadOnlyList<int> starts,
            IEnumerable<TeamStartMappingPreset> presets, int size, int preferredStart)
        {
            var candidates = new List<List<int>>();
            foreach (var preset in presets ?? Enumerable.Empty<TeamStartMappingPreset>())
            {
                var mappings = preset.TeamStartMappings?.Where(m => starts.Contains(m.Start)).ToList();
                if (mappings == null || mappings.Count != starts.Count ||
                    mappings.Select(m => m.Start).Distinct().Count() != starts.Count ||
                    mappings.Any(m => m.TeamId <= 0))
                    continue;

                var groups = mappings.GroupBy(m => m.TeamId).ToList();
                if (groups.Count != 2)
                    continue;

                candidates.AddRange(groups.Where(g => g.Count() == size)
                    .Select(g => g.Select(m => m.Start).OrderBy(s => s).ToList()));
            }
            return candidates.FirstOrDefault(g => g.Contains(preferredStart)) ?? candidates.FirstOrDefault();
        }
    }
}
