using System.Collections.Generic;
using Rampastring.Tools;

namespace DTAClient.Domain.Multiplayer
{
    // The original client stored a checkbox and an independent amount 0..3.
    // Give both new controls distinct IDs so old preferences cannot mute chat.
    internal static class NexGenCrates
    {
        public const string Control = "cmbNexGenCrates";
        private const string Toggle = "chkCrates";
        private const string Amount = "cmbCratesModifier";

        private static int Convert(bool enabled, int legacy) =>
            !enabled ? 0 : legacy >= 0 && legacy < 4 ? legacy + 1 : 2;

        public static int Saved(IniFile settings, int fallback)
        {
            int index = settings.GetIntValue("GameOptions", Control, -1);
            if (index >= 0 && index <= 4) return index;
            if (string.IsNullOrEmpty(settings.GetStringValue("GameOptions", Toggle, ""))) return fallback;
            return Convert(settings.GetBooleanValue("GameOptions", Toggle, false),
                settings.GetIntValue("GameOptions", Amount, 1));
        }

        public static void Preset(Dictionary<string, bool> flags, Dictionary<string, int> values)
        {
            if (!values.ContainsKey(Control) && flags.TryGetValue(Toggle, out bool enabled))
                values[Control] = Convert(enabled, values.TryGetValue(Amount, out int count) ? count : 1);
        }

        public static void Forced(List<KeyValuePair<string, bool>> flags, List<KeyValuePair<string, int>> values)
        {
            if (values.Exists(v => v.Key == Control)) return;
            int checkbox = flags.FindIndex(v => v.Key == Toggle);
            int amount = values.FindIndex(v => v.Key == Amount);
            // A locked density by itself never forced crates on.
            if (checkbox < 0) return;
            values.Add(new KeyValuePair<string, int>(Control,
                Convert(flags[checkbox].Value, amount < 0 ? 1 : values[amount].Value)));
        }
    }
}
