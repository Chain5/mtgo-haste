using System;
using System.Diagnostics;
using System.IO.Pipes;
using System.Threading;

namespace Haste.Agent;

/// <summary>Serves one client at a time on the pipe, and waits for the next one when it leaves.</summary>
internal static class PipeServer
{
    private const string PipeName = "__haste";
    private static readonly TimeSpan RetryDelay = TimeSpan.FromSeconds(1);

    public static void Run()
    {
        while (true)
        {
            try
            {
                using NamedPipeServerStream pipe = new(
                    PipeName, PipeDirection.InOut, maxNumberOfServerInstances: 1, PipeTransmissionMode.Byte, PipeOptions.Asynchronous);
                pipe.WaitForConnection();
                Serve(pipe);
            }
            catch (Exception exception)
            {
                // An unhandled exception on this thread would close MTGO.
                AgentLog.Write(exception.ToString());
                Thread.Sleep(RetryDelay);
            }
        }
    }

    private static void Serve(NamedPipeServerStream pipe)
    {
        ProtocolWriter.WriteHello(pipe, Process.GetCurrentProcess().MainModule.FileVersionInfo.FileVersion ?? "");

        // Phase 0 has no incoming messages yet: read only to notice the client leaving.
        byte[] discarded = new byte[256];
        while (pipe.Read(discarded, 0, discarded.Length) > 0)
        {
        }
    }
}
