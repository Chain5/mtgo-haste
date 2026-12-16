using System;
using System.IO;

namespace Haste.Agent;

/// <summary>Appends to %LOCALAPPDATA%\Haste\agent.log. Never throws: a logging problem must not reach MTGO.</summary>
internal static class AgentLog
{
    private static readonly object WriteLock = new();

    public static void Write(string message)
    {
        try
        {
            string folder = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Haste");
            lock (WriteLock)
            {
                Directory.CreateDirectory(folder);
                File.AppendAllText(Path.Combine(folder, "agent.log"), $"{DateTime.UtcNow:O} {message}{Environment.NewLine}");
            }
        }
        catch (Exception)
        {
            // Nowhere left to report it.
        }
    }
}
