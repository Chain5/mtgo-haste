using System;
using System.IO;

namespace Haste.Agent;

/// <summary>Appends to %LOCALAPPDATA%\Haste\agent.log. Never throws: a logging problem must not reach MTGO.</summary>
internal static class AgentLog
{
    public static readonly string Folder =
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Haste");

    private static readonly object WriteLock = new();

    /// <summary>Runs code called by MTGO: an exception is logged and never reaches it.</summary>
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
            // Nowhere left to report it.
        }
    }
}
