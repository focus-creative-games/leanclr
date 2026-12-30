using System;

public static class CrossCalls
{
    private static int Read<T>(ref T value) where T : struct, IRemote => value.Read();

    public static void Test()
    {
        var x = new RemoteValue { Number = 40 };
        for (int i = 0; i < 3; ++i)
        {
            if (x.GetHashCode() != 42 + i || Read(ref x) != 43 + i)
                throw new Exception("Incorrect constrained target");
            ++x.Number;
        }
        if (Guid.Empty.GetHashCode() != 0)
            throw new Exception("Incorrect CoreLib override");
    }
}
