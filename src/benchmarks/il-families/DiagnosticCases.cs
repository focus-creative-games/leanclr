using System;
using System.Runtime.CompilerServices;

public static partial class Benchmarks
{
    [MethodImpl(MethodImplOptions.NoInlining)]
    static uint DiagLeaf(uint x) { return x * 33 + 1; }

    // Explicitly excluded from the AOT manifest.
    static uint DiagBridge(uint x) { return DiagLeaf(x); }

    public static uint DiagMixed(int n, uint x)
    {
        for (int i = 0; i < n; i++) x = DiagBridge(x);
        return x;
    }

    static uint DiagThrow(uint x)
    {
        if (x != 0) throw new ArgumentException();
        return x;
    }

    static uint DiagCatch(uint x)
    {
        try { return DiagThrow(x); }
        catch (ArgumentException) { return DiagLeaf(x); }
    }

    static uint DiagInterpretCatch(uint x) { return DiagCatch(x); }

    static T DiagEcho<T>(T x) { return x; }

    static uint DiagRecursive(int n, uint x)
    {
        return n == 0 ? x : DiagRecursive(n - 1, x + 1);
    }

    public static uint DiagEdges(int n, uint x)
    {
        object o = new object();
        if (!object.ReferenceEquals(DiagEcho<object>(o), o) || DiagEcho<string>("ok") == null) return 0;
        return DiagRecursive(n, DiagInterpretCatch(x));
    }
}

public static class DiagOracle
{
    public static void Main(string[] args)
    {
        for (int i = 0; i < args.Length; ++i)
        {
            int n = int.Parse(args[i]);
            Console.WriteLine(i == 26 ? Benchmarks.DiagMixed(n, 19) :
                i == 27 ? Benchmarks.DiagEdges(n, 19) : Benchmarks.Dispatch(i, n, 19));
        }
    }
}
