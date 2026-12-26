using System;
using System.Runtime.CompilerServices;

// Built together with Benchmarks.cs only by instruction_passes.py.
public static partial class Benchmarks
{
    enum Flag { Zero }
    struct Large<T> { public long A, B, C, D; public T Item; }
    static class Check<T> { public static bool Exists(T x) { return x != null; } }
    static int Effects;
    class LazyTarget { static LazyTarget() { Effects += 128; } }
    static class Fake { public static Type GetTypeFromHandle(RuntimeTypeHandle h) { Effects += 16; return null; } }

    [MethodImpl(MethodImplOptions.NoInlining)]
    static uint Choose<T>(T v, uint x)
    {
        if (v == null) return x ^ 31;
        return x * 1664525u + 1013904223u;
    }
    static bool Empty<T>(T v) { return v == null; }
    static bool Present<T>(T v) { return v != null; }
    static object EscapeBox<T>(T v) { return v; }
    static T Produce<T>(T v, bool fail)
    {
        Effects++;
        if (fail) throw new ArgumentException();
        return v;
    }
    static bool TestProducer<T>(T v, bool fail) { return Produce(v, fail) != null; }
    static bool TestThrow(uint x)
    {
        try { TestProducer(x, true); return false; }
        catch (ArgumentException) { Effects += 2; }
        finally { Effects += 4; }
        return true;
    }
    static Type Of<T>() { return typeof(T); }
    static Type ViaHandle(RuntimeTypeHandle handle) { return Type.GetTypeFromHandle(handle); }

    public static uint Copy32(int n, uint x)
    {
        uint a = x;
        for (int i = 0; i < n; ++i) { a = a * 33 + 7; a ^= a >> 13; }
        return a;
    }
    public static uint Copy64(int n, uint x)
    {
        ulong a = x;
        for (int i = 0; i < n; ++i) { a = a * 33 + 7; a ^= a >> 13; }
        return (uint)a;
    }
    public static uint BoxBranch(int n, uint x)
    {
        for (int i = 0; i < n; ++i) x = Choose(x, x);
        return x;
    }
    public static uint BoxCompare(int n, uint x)
    {
        for (int i = 0; i < n; ++i) x = x * 33 + (Present(x) ? 1u : 0u);
        return x;
    }
    public static uint TypeExact(int n, uint x)
    {
        for (int i = 0; i < n; ++i) { Type t = typeof(Quad); Keep(t); x = x * 33 + (t != null ? 1u : 0u); }
        return x;
    }
    public static uint TypeGeneric(int n, uint x)
    {
        for (int i = 0; i < n; ++i) { Type t = Of<Large<Quad>>(); Keep(t); x = x * 33 + (t != null ? 1u : 0u); }
        return x;
    }
    public static uint PassEdges(int n, uint x)
    {
        Effects = 0;
        Large<Large<object>> v = new Large<Large<object>>();
        v.Item.Item = new object();
        if (Empty(v) || Empty(Flag.Zero) || !Check<Large<Large<object>>>.Exists(v)) return 1;
        if (!Empty<int?>(null) || Empty<int?>(0) || !Present<int?>(0) || Present<int?>(null)) return 2;
        if (!Empty<object>(null) || Empty(v.Item.Item) || !Present(new int[0]) || Check<string>.Exists(null)) return 3;
        if (Choose<string>(null, x) != (x ^ 31) || Choose<int?>(0, x) != Step(x) || Choose<int?>(null, x) != (x ^ 31)) return 4;
        object a = EscapeBox(x), b = EscapeBox(x);
        if (object.ReferenceEquals(a,b) || (uint)a != x) return 5;
        if (!TestProducer(x, false)) return 6;
        if (!TestThrow(x)) return 7;
        if (Effects != 8) return 8;
        if (!object.ReferenceEquals(Of<LazyTarget>(), typeof(LazyTarget))) return 9;
        if (!object.ReferenceEquals(typeof(Quad[]), ViaHandle(typeof(Quad[]).TypeHandle))) return 10;
        if (object.ReferenceEquals(Of<Large<int>>(), Of<Large<string>>()) ||
            !object.ReferenceEquals(Of<Large<int>>(), typeof(Large<int>))) return 11;
        if (Fake.GetTypeFromHandle(typeof(Quad).TypeHandle) != null || Effects != 24) return 12;
        for (int i = 0; i < n; ++i)
        {
            sbyte narrow = (sbyte)(x + 128);
            switch (i & 3) {
                case 0: x ^= (uint)narrow; break;
                case 1: x += (byte)narrow; break;
                case 2: x = x * 33 + (uint)i; break;
                default: x ^= 0x80000007; break;
            }
        }
        return x ^ (uint)Effects;
    }

    // Replaced with explicit IL by the fixture builder.
    public static uint PassIL(int n, uint x) { return 0; }

    public static uint RunPass(int k, int n, uint x)
    {
        switch (k) {
            case 26: return Copy32(n,x);
            case 27: return Copy64(n,x);
            case 28: return BoxBranch(n,x);
            case 29: return BoxCompare(n,x);
            case 30: return TypeExact(n,x);
            case 31: return TypeGeneric(n,x);
            case 32: return PassEdges(n,x);
            case 33: return PassIL(n,x);
            default: return Dispatch(k,n,x);
        }
    }
}

public class PassOracle
{
    public static void Main(string[] args)
    {
        for (int i = 0; i < args.Length; ++i)
            Console.WriteLine(Benchmarks.RunPass(i, int.Parse(args[i]), 19));
    }
}
