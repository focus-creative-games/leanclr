using System;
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
}
