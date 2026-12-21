using System;
using System.Collections.Concurrent;
using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using Haste.Agent.Sessions;
using Haste.Protocol;

namespace Haste.Agent.Pipe;

/// <summary>Serves one client at a time on the named pipe and waits for the next one when it disconnects.</summary>
internal static class PipeServer
{
    private const string PipeName = "__haste";
    private const int MaxWaitingFrames = 1024;
    private static readonly TimeSpan RetryDelay = TimeSpan.FromSeconds(1);
    private static volatile BlockingCollection<byte[]>? _outgoingFrames;

    public static bool HasClient => _outgoingFrames is not null;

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
                // An unhandled exception on this thread would crash MTGO.
                AgentLog.Write(exception.ToString());
                Thread.Sleep(RetryDelay);
            }
        }
    }

    /// <summary>
    /// Never blocks, so MTGO's UI thread never does. The frame is dropped when no client is connected or its queue is full;
    /// the client detects the gap from the sequence number.
    /// </summary>
    public static void Send(byte[] frame)
    {
        try
        {
            _outgoingFrames?.TryAdd(frame);
        }
        catch (InvalidOperationException)
        {
            // The client disconnected just now.
        }
    }

    private static void Serve(NamedPipeServerStream pipe)
    {
        BlockingCollection<byte[]> outgoingFrames = new(MaxWaitingFrames);
        outgoingFrames.Add(ProtocolWriter.ToFrame(new HelloT
        {
            ProtocolVersion = (ushort)ProtocolVersion.Current,
            MtgoVersion = Process.GetCurrentProcess().MainModule.FileVersionInfo.FileVersion ?? "",
        }));
        _outgoingFrames = outgoingFrames;
        Application.Current.Dispatcher.BeginInvoke(new System.Action(() => AgentLog.Guard(() =>
        {
            GameSession.SendSnapshot();
            SideboardSession.SendCurrent();
        })));

        Task.Run(() =>
        {
            try
            {
                while (CommandReader.Read(pipe) is CommandT command)
                {
                    Application.Current.Dispatcher.BeginInvoke(new System.Action(() => AgentLog.Guard(() => GameSession.RunCommand(command))));
                }
            }
            catch (IOException)
            {
                // A broken pipe means the client has disconnected.
            }
            catch (Exception exception)
            {
                AgentLog.Write(exception.ToString());
            }
            outgoingFrames.CompleteAdding();
            pipe.Dispose(); // Close the pipe so the client notices the broken stream and reconnects.
        });

        try
        {
            foreach (byte[] frame in outgoingFrames.GetConsumingEnumerable())
            {
                pipe.Write(frame, 0, frame.Length);
            }
        }
        catch (Exception exception) when (exception is IOException or ObjectDisposedException)
        {
            // The client disconnected while a frame was being written.
        }
        finally
        {
            _outgoingFrames = null;
        }
    }
}
