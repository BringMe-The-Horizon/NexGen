using System;
using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Text;
using System.Windows.Forms;

[assembly: AssemblyTitle("RA2AI")]
[assembly: AssemblyDescription("RA2AI local XNA client launcher")]
[assembly: AssemblyProduct("RA2AI")]
[assembly: AssemblyVersion("0.1.0.0")]

internal static class ClientLauncher
{
    [STAThread]
    private static int Main(string[] args)
    {
        string gameDirectory = AppDomain.CurrentDomain.BaseDirectory;
        string executable = Path.Combine(gameDirectory, "Resources", "clientdx.exe");
        try
        {
            if (!File.Exists(executable))
                throw new FileNotFoundException("RA2AI client is missing: " + executable);

            var arguments = new StringBuilder();
            foreach (string argument in args)
            {
                if (arguments.Length > 0) arguments.Append(' ');
                arguments.Append(Quote(argument));
            }

            using (var client = Process.Start(new ProcessStartInfo
            {
                FileName = executable,
                Arguments = arguments.ToString(),
                WorkingDirectory = gameDirectory,
                UseShellExecute = false
            }))
            {
                if (client == null) throw new InvalidOperationException("Unable to start the RA2AI client.");
                client.WaitForExit();
                return client.ExitCode;
            }
        }
        catch (Exception error)
        {
            MessageBox.Show(error.Message, "RA2AI", MessageBoxButtons.OK, MessageBoxIcon.Error);
            return 1;
        }
    }

    private static string Quote(string value)
    {
        var result = new StringBuilder("\"");
        int slashes = 0;
        foreach (char character in value)
        {
            if (character == '\\') { slashes++; continue; }
            if (character == '"')
            {
                result.Append('\\', slashes * 2 + 1).Append(character);
                slashes = 0;
                continue;
            }
            result.Append('\\', slashes).Append(character);
            slashes = 0;
        }
        return result.Append('\\', slashes * 2).Append('"').ToString();
    }
}
