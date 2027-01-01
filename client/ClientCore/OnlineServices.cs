using System;

namespace ClientCore
{
    /// <summary>
    /// Policy for optional public services. LAN uses its own transport and is
    /// deliberately independent of this policy.
    /// </summary>
    public static class OnlineServices
    {
        public static bool Enabled => !ClientConfiguration.Instance.LocalOnly;

        /// <summary>Reject an unexpected public request before any network I/O.</summary>
        public static void RequireEnabled()
        {
            if (!Enabled)
                throw new InvalidOperationException("Online services are disabled in local-only mode.");
        }
    }
}
