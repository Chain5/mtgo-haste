using System.Diagnostics;
using System.IO;
using System.Linq;

namespace Haste.Agent;

/// <summary>
/// Starts the client when a game of the player begins and none is connected. The Godot executable
/// is in the first line of %LOCALAPPDATA%\Haste\godot.txt: without that file
/// the client starts the client, as before.
/// </summary>
internal static class ClientLauncher
{
    private static readonly string GodotPathFile = Path.Combine(AgentLog.Folder, "godot.txt");
    private static Process? _client;

    public static void StartIfMissing()
    {
        // Started a moment ago, it may not be connected yet.
        if (PipeServer.HasClient || _client is { HasExited: false } || !File.Exists(GodotPathFile))
            return;

        string godotPath = File.ReadLines(GodotPathFile).FirstOrDefault()?.Trim().Trim('"') ?? "";
        string projectPath = Path.Combine(Path.GetDirectoryName(typeof(ClientLauncher).Assembly.Location)!, "client");
        _client = Process.Start(new ProcessStartInfo(godotPath, $"--path \"{projectPath}\"") { UseShellExecute = false });
        AgentLog.Write($"Client started: {godotPath} --path {projectPath}");
    }
}
