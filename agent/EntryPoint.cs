using System;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Threading;

namespace Haste.Agent;

/// <summary>
/// Called by the native bootstrap inside MTGO. Never reference a WotC type here: the resolver must be in place
/// before the runtime loads a method that needs one.
/// </summary>
public static class EntryPoint
{
    private static int _hasStarted;

    /// <summary>The signature is fixed by ExecuteInDefaultAppDomain. Returns 0 when the agent is running.</summary>
    public static int Start(string argument)
    {
        if (Interlocked.Exchange(ref _hasStarted, 1) == 1)
            return 0;

        try
        {
            AppDomain.CurrentDomain.AssemblyResolve += ResolveLoadedAssembly;
            new Thread(PipeServer.Run) { IsBackground = true, Name = "Haste pipe" }.Start();
            AgentLog.Guard(StartRecorder);
            return 0;
        }
        catch (Exception exception)
        {
            AgentLog.Write(exception.ToString());
            return 1;
        }
    }

    // Its own method, never inlined: the WotC types are loaded only when it runs, after the resolver is in place.
    [MethodImpl(MethodImplOptions.NoInlining)]
    private static void StartRecorder() => GameRecorder.Start();

    // MTGO may have loaded another version of the same assembly: use the one it already has.
    private static Assembly? ResolveLoadedAssembly(object sender, ResolveEventArgs resolveEventArgs)
    {
        string assemblyName = new AssemblyName(resolveEventArgs.Name).Name;
        return AppDomain.CurrentDomain.GetAssemblies().FirstOrDefault(assembly => assembly.GetName().Name == assemblyName);
    }
}
