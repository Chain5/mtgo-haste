using System.Diagnostics;
using System.IO;
using System.Linq;
using Haste.Agent.Pipe;

namespace Haste.Agent;

/// <summary>
/// Starts the client when one of the player's games begins and no client is connected. The first line of
/// %LOCALAPPDATA%\Haste\godot.txt holds the path of the Godot executable. Without that file nothing is started
/// and the player launches the client manually.
/// </summary>
internal static class ClientLauncher
{
    private static readonly string GodotPathFile = Path.Combine(AgentLog.Folder, "godot.txt");
    private static Process? _client;

    public static void StartIfMissing()
    {
        // A client started a moment ago may not have connected yet.
        if (PipeServer.HasClient || _client is { HasExited: false } || !File.Exists(GodotPathFile))
            return;

        string godotPath = File.ReadLines(GodotPathFile).FirstOrDefault()?.Trim().Trim('"') ?? "";
        string projectPath = Path.Combine(Path.GetDirectoryName(typeof(ClientLauncher).Assembly.Location)!, "client");
        _client = Process.Start(new ProcessStartInfo(godotPath, $"--path \"{projectPath}\"") { UseShellExecute = false });
        AgentLog.Write($"Client started: {godotPath} --path {projectPath}");
    }
}
