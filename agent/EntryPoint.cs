using System;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Threading;
using Haste.Agent.Pipe;
using Haste.Agent.Sessions;

namespace Haste.Agent;

/// <summary>
/// Called by the native bootstrap inside MTGO. Never reference a WotC type here: the assembly resolver must be
/// registered before the runtime loads any method that needs one.
/// </summary>
public static class EntryPoint
{
    private static int _hasStarted;

    /// <summary>The signature is dictated by ExecuteInDefaultAppDomain. Returns 0 when the agent is running.</summary>
    public static int Start(string argument)
    {
        if (Interlocked.Exchange(ref _hasStarted, 1) == 1)
            return 0;

        try
        {
            AppDomain.CurrentDomain.AssemblyResolve += ResolveLoadedAssembly;
            new Thread(PipeServer.Run) { IsBackground = true, Name = "Haste pipe" }.Start();
            AgentLog.Guard(StartWatcher);
            return 0;
        }
        catch (Exception exception)
        {
            AgentLog.Write(exception.ToString());
            return 1;
        }
    }

    // A separate, non-inlined method, so the WotC types load only when it runs, after the resolver is registered.
    [MethodImpl(MethodImplOptions.NoInlining)]
    private static void StartWatcher() => GameWatcher.Start();

    // MTGO may have loaded a different version of the same assembly; reuse the one already loaded.
    private static Assembly? ResolveLoadedAssembly(object sender, ResolveEventArgs resolveEventArgs)
    {
        string assemblyName = new AssemblyName(resolveEventArgs.Name).Name;
        return AppDomain.CurrentDomain.GetAssemblies().FirstOrDefault(assembly => assembly.GetName().Name == assemblyName);
    }
}
