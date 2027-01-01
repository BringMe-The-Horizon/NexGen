using System.Collections.Generic;
using System.Linq;
using Microsoft.Xna.Framework;

namespace DTAClient.Domain.Multiplayer
{
    /// <summary>
    /// Groups nearby starting locations when a map has no complete two-team preset.
    /// Coordinates use the map preview's orientation, and starting locations are one-based.
    /// </summary>
    public static class LobbyStartingLocationGroups
    {
        public static List<int> GetFirstGroup(IReadOnlyList<int> allowedStarts,
            IReadOnlyList<Point> coordinates, int firstGroupSize, int preferredStart = 0)
        {
            if (allowedStarts == null || coordinates == null || allowedStarts.Count > 8 ||
                firstGroupSize < 1 || firstGroupSize >= allowedStarts.Count ||
                allowedStarts.Distinct().Count() != allowedStarts.Count ||
                allowedStarts.Any(start => start < 1 || start > coordinates.Count))
                return null;

            // Sorting gives symmetric maps a stable, spatially meaningful tie-break.
            var starts = allowedStarts.OrderBy(start => coordinates[start - 1].X)
                .ThenBy(start => coordinates[start - 1].Y).ThenBy(start => start).ToList();
            if (starts.Select(start => coordinates[start - 1]).Distinct().Count() != starts.Count)
                return null;

            int preferredIndex = starts.IndexOf(preferredStart);
            double totalX = starts.Sum(start => (double)coordinates[start - 1].X);
            double totalY = starts.Sum(start => (double)coordinates[start - 1].Y);
            double bestSeparation = -1;
            int bestMask = 0;

            // With at most eight slots there are only 70 balanced partitions.
            // For fixed team sizes, maximizing centroid separation is equivalent
            // to minimizing the two teams' total squared distance to their centers.
            for (int mask = 1; mask < (1 << starts.Count); mask++)
            {
                if (preferredIndex >= 0 && (mask & (1 << preferredIndex)) == 0)
                    continue;

                int count = 0;
                double groupX = 0;
                double groupY = 0;
                for (int index = 0; index < starts.Count; index++)
                {
                    if ((mask & (1 << index)) == 0)
                        continue;

                    count++;
                    groupX += coordinates[starts[index] - 1].X;
                    groupY += coordinates[starts[index] - 1].Y;
                }

                if (count != firstGroupSize)
                    continue;

                int otherCount = starts.Count - count;
                double dx = groupX / count - (totalX - groupX) / otherCount;
                double dy = groupY / count - (totalY - groupY) / otherCount;
                double separation = dx * dx + dy * dy;
                if (separation <= bestSeparation)
                    continue;

                bestSeparation = separation;
                bestMask = mask;
            }

            return starts.Where((start, index) => (bestMask & (1 << index)) != 0).ToList();
        }
    }
}
