using System;
using System.Runtime.CompilerServices;
using System.Runtime.Intrinsics;
using System.Reflection;
using System.Threading.Tasks;
using System.Collections;
using System.Linq;

public static class Consumer
{
    public static void TestInitializer()
    {
        if (!Registry.Ready() || !Registry.Ready())
            throw new Exception("Module registration was lost or repeated");
    }

    static int Count(IEnumerable values)
    {
        int count = 0;
        foreach (object value in values) ++count;
        return count;
    }

    public static void TestArrays()
    {
        object[] mixed = { "a", 1, "b" };
        if (Count(mixed) != 3 || mixed.OfType<string>().Count() != 2 ||
            Count(Enum.GetValues(typeof(DayOfWeek))) != 7 || Count(new int[0]) != 0)
            throw new Exception("Non-generic enumeration");
        int[,] grid = new int[2, 3];
        int cells = 0;
        foreach (int value in grid) ++cells;
        if (cells != 6 || grid.GetUpperBound(1) != 2 || new int[0].GetUpperBound(0) != -1)
            throw new Exception("Upper bound");
        Array shifted = Array.CreateInstance(typeof(int), new[] { 2 }, new[] { -3 });
        if (shifted.GetUpperBound(0) != -2) throw new Exception("Nonzero lower bound");
        try { grid.GetUpperBound(-1); }
        catch (IndexOutOfRangeException) { return; }
        throw new Exception("Invalid dimension accepted");
    }

    public static void TestConversions()
    {
        var random = new Random(42);
        if (random.Next(100) != 66 || random.Next(100) != 14)
            throw new Exception("Seeded Random");
        if (double.ConvertToIntegerNative<int>(42.5) != 42 ||
            float.ConvertToIntegerNative<byte>(200f) != 200 ||
            double.ConvertToIntegerNative<byte>(256.75) != 0 ||
            double.ConvertToIntegerNative<byte>(-1) != 255 ||
            float.ConvertToIntegerNative<sbyte>(-7.75f) != -7 ||
            double.ConvertToIntegerNative<ushort>(65537) != 1 ||
            double.ConvertToIntegerNative<short>(-32768) != -32768 ||
            double.ConvertToIntegerNative<uint>(double.NaN) != 0 ||
            double.ConvertToIntegerNative<ulong>(double.PositiveInfinity) != ulong.MaxValue ||
            double.ConvertToIntegerNative<long>(-4294967297.5) != -4294967297L ||
            double.ConvertToIntegerNative<nint>(-9.5) != -9 ||
            float.ConvertToIntegerNative<nuint>(3.5f) != 3)
            throw new Exception("Native conversion");
    }

    [System.Runtime.InteropServices.StructLayout(System.Runtime.InteropServices.LayoutKind.Sequential)]
    public struct LayoutSample { public int Field; }

    sealed class GenericMarkAttribute<T> : Attribute { }

    [GenericMark<int>]
    public static void GenericMarked() { }

    sealed class MarkAttribute : Attribute { }

    [Mark]
    public static void Marked() { }

    static async Task CheckAsyncTrace()
    {
        await Task.CompletedTask;
        try { throw new InvalidOperationException("original error"); }
        catch (InvalidOperationException error)
        {
            if (!error.ToString().Contains("original error"))
                throw new Exception("Missing original exception");
        }
    }

    public static void TestAttributes()
    {
        MethodInfo method = typeof(Consumer).GetMethod(nameof(Marked));
        if (method.GetCustomAttributes(typeof(MarkAttribute), false).GetType() != typeof(MarkAttribute[]) ||
            method.GetCustomAttributes<MarkAttribute>().Count() != 1 ||
            typeof(Consumer).GetMethod(nameof(TestAttributes)).GetCustomAttributes(typeof(MarkAttribute), false).GetType() != typeof(MarkAttribute[]))
            throw new Exception("Incorrect attribute array");
        var layout = typeof(LayoutSample).GetCustomAttributes(typeof(System.Runtime.InteropServices.StructLayoutAttribute), false);
        if (layout is not System.Runtime.InteropServices.StructLayoutAttribute[] || layout.Length != 1)
            throw new Exception("Incorrect pseudo attribute array");
        if (typeof(Consumer).GetMethod(nameof(GenericMarked)).GetCustomAttributes<GenericMarkAttribute<int>>().Count() != 1)
            throw new Exception("Incorrect generic attribute array");
        CheckAsyncTrace().GetAwaiter().GetResult();
    }

    static int Increment(int x) => x + 1;
    static bool IsFloat<T>() => typeof(T) == typeof(float);

    public static void TestTrace()
    {
        Func<int, int> step = Increment;
        int value = 0;
        for (int i = 0; i < 8; ++i)
        {
            if (IsFloat<int>() || !IsFloat<float>()) throw new Exception("Type comparison");
            value = step(value);
        }
        if (value != 8) throw new Exception("Delegate dispatch");
    }

    enum Code : short { One, Two }

    public static void TestReverse()
    {
        object[] mixed = { "a", 1, "b" };
        Array.Reverse((Array)mixed);
        if ((string)mixed[0] != "b" || (int)mixed[1] != 1 || (string)mixed[2] != "a")
            throw new Exception("Reference reverse");
        int[] numbers = { 1, 2, 3, 4 };
        Array.Reverse((Array)numbers, 1, 2);
        if (numbers[0] != 1 || numbers[1] != 3 || numbers[2] != 2 || numbers[3] != 4)
            throw new Exception("Partial reverse");
        Code[] codes = { Code.One, Code.Two };
        Array.Reverse((Array)codes);
        if (codes[0] != Code.Two || codes[1] != Code.One) throw new Exception("Enum reverse");
        LayoutSample[] records = { new LayoutSample { Field = 7 }, new LayoutSample { Field = 9 } };
        Array.Reverse((Array)records);
        if (records[0].Field != 9 || records[1].Field != 7) throw new Exception("Struct reverse");
        byte[] bytes = { 1, 2, 3 };
        long[] wide = { long.MinValue, 0, long.MaxValue };
        Array.Reverse((Array)bytes);
        Array.Reverse((Array)wide);
        if (bytes[0] != 3 || bytes[2] != 1 || wide[0] != long.MaxValue || wide[2] != long.MinValue)
            throw new Exception("Scalar reverse");
        Array.Reverse((Array)new int[0]);
        CheckInvalidRange(numbers);
    }

    static void CheckInvalidRange(int[] numbers)
    {
        try { Array.Reverse((Array)numbers, 2, 3); }
        catch (ArgumentException) { return; }
        throw new Exception("Invalid reverse range");
    }

    public static void TestMath()
    {
        if (Math.Round(2.5) != 2 || Math.Round(-3.5) != -4 || MathF.Round(-2.5f) != -2 ||
            !double.IsNegative(Math.Round(-0.5)) || !float.IsNegative(MathF.Round(-0.25f)) ||
            !double.IsNaN(Math.Round(double.NaN)) || MathF.Round(float.PositiveInfinity) != float.PositiveInfinity ||
            Math.ScaleB(1.25, 3) != 10 || MathF.ScaleB(1, -149) != float.Epsilon ||
            Math.Log2(8) != 3 || MathF.FusedMultiplyAdd(2, 3, -1) != 5 ||
            Math.SinCos(0).Cos != 1 || MathF.SinCos(0).Sin != 0)
            throw new Exception("Scalar math");
    }

    public static void TestVectors()
    {
        var f = Vector128.Create(1f, -2f, 3f, 4f);
        var d = Vector128.Create(1.25, -2.25);
        var i = Vector128.Create(1, -2, 3, 4);
        if (Vector128.IsHardwareAccelerated || Vector128<float>.Count != 4 || Vector128<double>.Count != 2 ||
            f.GetElement(1) != -2f || f.GetElement(3) != 4f || d.GetElement(1) != -2.25 || i.GetElement(2) != 3)
            throw new Exception("Vector128 lanes");
    }

    [Mark]
    public class Parent { }
    public class Child : Parent { }

    public static void TestReflection()
    {
        if (RuntimeFeature.IsDynamicCodeCompiled || RuntimeFeature.IsDynamicCodeSupported || typeof(Parent).Assembly.IsDynamic)
            throw new Exception("Dynamic code flags");
        if (!typeof(Parent).GetCustomAttributes(false).OfType<MarkAttribute>().Any() ||
             typeof(Child).GetCustomAttributes(false).OfType<MarkAttribute>().Any() ||
            !typeof(Child).GetCustomAttributes(true).OfType<MarkAttribute>().Any())
            throw new Exception("Default constructor or inherited attributes");
        if (typeof(int).MakeByRefType().GetCustomAttributes(typeof(MarkAttribute), false).GetType() != typeof(MarkAttribute[]))
            throw new Exception("Byref attribute type");
    }

    public static unsafe void TestUnsafe()
    {
        long[] values = { 3, 5, 7 };
        ref long last = ref values[2];
        if (Unsafe.Subtract(ref last, 1) != 5 || Unsafe.Subtract(ref last, (nuint)2) != 3 ||
            Unsafe.Subtract(ref values[0], (nint)(-1)) != 5) throw new Exception("Subtract");
        int from = 1234, to = 0, temp = 0;
        Unsafe.Copy(&temp, ref from);
        Unsafe.Copy(ref to, &temp);
        if (to != from) throw new Exception("Copy");
        Unsafe.InitBlock(&to, 0x33, 4);
        Unsafe.InitBlockUnaligned(ref Unsafe.As<int, byte>(ref to), 0x77, 1);
        if (to != 0x33333377) throw new Exception("InitBlock");
        object box = 41;
        Unsafe.Unbox<int>(box)++;
        if ((int)box != 42) throw new Exception("Unbox");
        var list = new System.Collections.Generic.List<long>(values);
        list.Reverse();
        Array.Reverse(values);
        values.AsSpan().Reverse();
        if (list[0] != 7 || values[0] != 3) throw new Exception("Reverse");
    }

    private static void Identity<T>() {}
    private sealed class Receiver { public void Run() {} }
    public static void TestDelegateIdentity()
    {
        var target = new Receiver();
        Action a = target.Run, b = target.Run, c = new Receiver().Run;
        Action x = Identity<int>, y = Identity<int>, z = Identity<long>;
        if (!a.Equals(b) || a.Equals(c) || !x.Equals(y) || x.Equals(z)) throw new Exception("delegate equality");
    }

    [System.Runtime.InteropServices.DllImport("KeRnEl32.DLL", EntryPoint="QueryPerformanceFrequency")]
    static extern unsafe int ReadFrequency(long* value);
    [System.Runtime.InteropServices.DllImport("api-ms-win-core-profile-l1-1-0", EntryPoint="QueryPerformanceCounter")]
    static extern unsafe int ReadCounter(long* value);
    public static unsafe void TestClock()
    {
        long freq, a, b;
        if (ReadFrequency(&freq)==0 || freq<=0 || ReadCounter(&a)==0 || ReadCounter(&b)==0 || b<a)
            throw new Exception("performance counter");
        if (DateTime.Now.Year < 2020) throw new Exception("local clock");
    }

    public static void TestRandom()
    {
        var a = System.Security.Cryptography.RandomNumberGenerator.GetBytes(32);
        var b = System.Security.Cryptography.RandomNumberGenerator.GetBytes(32);
        if (Guid.NewGuid()==Guid.Empty || a.AsSpan().SequenceEqual(b)) throw new Exception("entropy");
    }
}
