using System;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

public static class Benchmarks
{
    [MethodImpl(MethodImplOptions.NoInlining)]
    static int SumPairs(ReadOnlySpan<byte> src, int rounds)
    {
        int acc = 0;
        for (int r = 0; r < rounds; r++)
            for (int i = 0; i + 1 < src.Length; i += 2)
                acc = unchecked(acc + src[i] + (src[i + 1] << 8));
        return acc;
    }

    public static uint SpanPairs(int rounds, uint seed)
    {
        var buf = new byte[4096];
        for (int i = 0; i < buf.Length; i++) buf[i] = (byte)(i * 31 + seed);
        return (uint)SumPairs(buf, rounds);
    }

    struct Pair { public int A, B; }
    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    struct Packed { public byte A; public int B; }
    [StructLayout(LayoutKind.Explicit, Size = 16)]
    struct Explicit { [FieldOffset(0)] public int A; }

    public static uint SpanLayouts(int n, uint seed)
    {
        var pairs = new Pair[2];
        Span<Pair> values = pairs;
        values.Slice(1)[0] = new Pair { A = 2, B = 3 };
        var packed = new Packed[2];
        Span<Packed> bytes = packed;
        bytes[1].A = 9;
        var explicitItems = new Explicit[2];
        explicitItems[1].A = 17;
        ReadOnlySpan<Explicit> padded = explicitItems;
        return (uint)(pairs[1].A + pairs[1].B + packed[1].A + padded.Slice(1)[0].A);
    }

    public static uint SpanEdges(int n, uint seed)
    {
        var data = new int[] { 1, 2, 3, 4 };
        Span<int> s = data;
        var tail = s.Slice(1);
        tail.Slice(1, 1)[0] = (int)seed;
        ReadOnlySpan<int> ro = data;
        if (data[2] != seed || tail.IsEmpty || tail.Length != 3 || ro.Slice(2)[0] != seed ||
            !s.Slice(4, 0).IsEmpty || !ro.Slice(4).IsEmpty || ro.Slice(1, 2)[1] != seed) return 1;
        Span<byte> empty = default;
        ReadOnlySpan<byte> none = default;
        if (!empty.Slice(0).IsEmpty || !none.Slice(0, 0).IsEmpty) return 2;
        if (!new ReadOnlySpan<byte>(null, 0, 0).IsEmpty || !new Span<byte>(null, 0, 0).IsEmpty) return 4;
        var refs = new object[2];
        Span<object> objects = refs;
        objects.Slice(1)[0] = data;
        if (!ReferenceEquals(refs[1], data)) return 3;
        return seed;
    }

    // Keep ref structs out of the catcher's EH snapshot. Each call must exercise AOT code.
    [MethodImpl(MethodImplOptions.NoInlining)]
    static int InvalidAccess(byte[] data, int op)
    {
        Span<byte> s = data;
        ReadOnlySpan<byte> ro = data;
        switch (op)
        {
            case 0: s[-1] = 9; return 0;
            case 1: return ro[ro.Length];
            case 2: return default(ReadOnlySpan<byte>)[0];
            case 3: return s.Slice(-1).Length;
            case 4: return ro.Slice(5).Length;
            case 5: return s.Slice(0, -1).Length;
            case 6: return ro.Slice(1, int.MaxValue).Length;
            default: return s.Slice(int.MaxValue, int.MaxValue).Length;
        }
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    static bool CheckFailure(byte[] data, int op)
    {
        try { InvalidAccess(data, op); }
        catch (IndexOutOfRangeException) { return op < 3; }
        catch (ArgumentOutOfRangeException) { return op >= 3; }
        return false;
    }

    public static uint SpanBounds(int n, uint seed)
    {
        var data = new byte[4];
        uint caught = 0;
        for (int i = 0; i < 8; i++)
            if (CheckFailure(data, i)) caught |= 1u << i;
        return caught;
    }
}
