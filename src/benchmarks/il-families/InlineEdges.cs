using System;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

public static class Benchmarks
{
    interface IView { int Read(); }
    struct View<T> : IView
    {
        public int Number;
        public int Read() => Number;
    }
    struct Custom<T> : IView
    {
        public int Read() => 11;
        int IView.Read() => 17;
    }
    class Node
    {
        public int Number;
        public int Read() => Number;
        [MethodImpl(MethodImplOptions.NoInlining)]
        public int Opaque() => Number;
        public virtual int Virtual() => Number;
    }
    sealed class Child : Node { public override int Virtual() => 19; }
    struct Pair { public Node Child; public int Key; }
    static class Initialized
    {
        static Initialized() { marker++; }
        public static int Sum(int a, int b) => a + b;
    }
    static int marker;
    static int Add(int a, int b) => a + b;
    static int Access<T>(T value) where T : struct, IView => value.Read();
    static int Dynamic(Node value) => value.Virtual();

    public static uint Dispatch(int n, uint seed)
    {
        var value = new View<int> { Number = 13 };
        var child = new Child { Number = 23 };
        if (Access(value) != 13 || Access(new Custom<int>()) != 17 || Dynamic(child) != 19) return 0;
        if (child.Read() + child.Opaque() != 46 || Initialized.Sum(1, 2) != 3 || marker != 1) return 0;
        return Add(int.MaxValue, 1) == int.MinValue ? 1u : 0u;
    }

    static int CheckIndex(List<int> data, int i)
    {
        try { return data[i]; }
        catch (ArgumentOutOfRangeException) { return -1; }
        catch (NullReferenceException) { return -2; }
    }

    static int CountOrThrow(List<int> data)
    {
        try { return data.Count; }
        finally { ++marker; }
    }

    public static uint Exceptions(int n, uint seed)
    {
        var list = new List<int>(128) { 29 };
        if (CheckIndex(list, -1) != -1 || CheckIndex(list, 1) != -1 ||
            CheckIndex(list, int.MaxValue) != -1 || CheckIndex(list, int.MinValue) != -1 ||
            CheckIndex(list, 0) != 29 || CheckIndex(null, 0) != -2) return 0;
        marker = 0;
        try { CountOrThrow(null); return 0; }
        catch (NullReferenceException) { if (marker != 1) return 0; }
        return CountOrThrow(list) == 1 && marker == 2 ? 1u : 0u;
    }

    public static uint Intrinsics(int n, uint seed)
    {
        var data = new int[] { 11, 22, 33 };
        Span<int> span = new Span<int>(data);
        ReadOnlySpan<int> readOnly = span;
        ref int start = ref MemoryMarshal.GetReference(span);
        ref int last = ref Unsafe.Add(ref start, 2);
        if (last != 33 || Unsafe.Add(ref last, -1) != 22 || Unsafe.Subtract(ref last, 2) != 11) return 0;
        if (!Unsafe.AreSame(ref start, ref MemoryMarshal.GetReference(readOnly))) return 0;
        if (Unsafe.As<int, uint>(ref start) != 11u || Unsafe.SizeOf<long>() != 8 || Unsafe.SizeOf<object>() != IntPtr.Size) return 0;
        if (Unsafe.AddByteOffset(ref start, new IntPtr(4)) != 22 || Unsafe.Add(ref start, new IntPtr(1)) != 22) return 0;
        if (Unsafe.ByteOffset(ref last, ref start).ToInt64() != -8) return 0;
        var bytes = new byte[12];
        Unsafe.WriteUnaligned<long>(ref bytes[1], -1234567890123456L);
        if (Unsafe.ReadUnaligned<long>(ref bytes[1]) != -1234567890123456L || bytes[0] != 0 || bytes[9] != 0) return 0;
        Unsafe.WriteUnaligned<short>(ref bytes[3], -257);
        if (Unsafe.ReadUnaligned<short>(ref bytes[3]) != -257) return 0;
        if (RuntimeHelpers.IsReferenceOrContainsReferences<int>() || !RuntimeHelpers.IsReferenceOrContainsReferences<Node>()) return 0;
        if (!Unsafe.AreSame(ref Unsafe.Add(ref start, 3), ref MemoryMarshal.GetReference(span.Slice(3)))) return 0;
        return 1;
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    static int Collect(int x) { GC.Collect(); return x; }
    static int ReadAfter(Node node, int x) => node.Number + x;
    static int ReadInterior(ref int p, int x) => p + x;
    static int ReadStruct(Pair pair, int x) => pair.Child.Number + pair.Key + x;
    static int[] MakeArray(int i) => new int[] { i, i + 1 };
    static List<Node> MakeList(int i) => new List<Node> { new Node { Number = i } };

    public static uint Roots(int n, uint seed)
    {
        var list = new List<int> { 7, 9 };
        for (int i = 0; i < n; i++)
        {
            // Only the evaluation stack holds the first argument across collection.
            if (ReadAfter(new Node { Number = i }, Collect(list.Count)) != i + 2) return 0;
            if (ReadInterior(ref MakeArray(i)[1], Collect(list[1])) != i + 10) return 0;
            if (ReadStruct(new Pair { Child = new Node { Number = i }, Key = 5 }, Collect(list[0])) != i + 12) return 0;
            if (ReadAfter(MakeList(i)[0], Collect(list.Count)) != i + 2) return 0;
            if (CheckIndex(list, list.Count) != -1) return 0;
        }
        return 1;
    }
}
