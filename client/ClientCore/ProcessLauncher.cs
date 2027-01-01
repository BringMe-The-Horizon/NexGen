using System.Diagnostics;

using System;
using System.IO;
using Rampastring.Tools;

namespace ClientCore
{
    public static class ProcessLauncher
    {
        public static void StartShellProcess(string commandLine, string arguments = null)
        {
            if (string.IsNullOrWhiteSpace(commandLine))
                return;

            // INI-defined links can outlive their menu entries. Keep those from
            // opening a browser to public services in the local client.
            if (Uri.TryCreate(commandLine, UriKind.Absolute, out Uri uri) &&
                (!uri.IsFile || uri.IsUnc) && !OnlineServices.Enabled)
            {
                Logger.Log("Local-only mode: external link disabled.");
                return;
            }

            // Resolve bundled documentation from the game directory even when
            // the client was launched through a shortcut with a different cwd.
            if (!Path.IsPathRooted(commandLine) && !commandLine.Contains("://"))
            {
                string localPath = Path.Combine(ProgramConstants.GamePath, commandLine);
                if (File.Exists(localPath) || Directory.Exists(localPath))
                    commandLine = localPath;
            }

            using var _ = Process.Start(new ProcessStartInfo
            {
                FileName = commandLine,
                Arguments = arguments,
                UseShellExecute = true
            });
        }
    }
}
