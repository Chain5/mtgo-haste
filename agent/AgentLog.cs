using System;
using System.IO;

namespace Haste.Agent;

/// <summary>Appends to %LOCALAPPDATA%\Haste\agent.log. Never throws, so a logging failure cannot crash MTGO.</summary>
internal static class AgentLog
{
    public static readonly string Folder =
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Haste");

    private static readonly object WriteLock = new();

    /// <summary>Runs a callback invoked by MTGO. Exceptions are logged and never propagate back into MTGO.</summary>
    public static void Guard(Action action)
    {
        try
        {
            action();
        }
        catch (Exception exception)
        {
            Write(exception.ToString());
        }
    }

    public static void Write(string message)
    {
        try
        {
            lock (WriteLock)
            {
                Directory.CreateDirectory(Folder);
                File.AppendAllText(Path.Combine(Folder, "agent.log"), $"{DateTime.UtcNow:O} {message}{Environment.NewLine}");
            }
        }
        catch (Exception)
        {
            // There is nowhere left to report the failure.
        }
    }
}
