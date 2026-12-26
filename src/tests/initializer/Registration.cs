using System;
using System.Runtime.CompilerServices;

#if MONO
namespace System.Runtime.CompilerServices
{
    [AttributeUsage(AttributeTargets.Method)]
    internal sealed class ModuleInitializerAttribute : Attribute { }
}
#endif

public static class Registry
{
    static readonly object Gate = new object();
    static int count;
    static bool sawNull;

    internal static void Register()
    {
        if (Gate == null) sawNull = true;
        else lock (Gate) ++count;
    }

    public static bool Ready() => !sawNull && count == 1;
}

internal static class Startup
{
    [ModuleInitializer]
    internal static void Run() => Registry.Register();
}
