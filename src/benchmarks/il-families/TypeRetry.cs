using System;

// Only built for the injected first-lookup failure test.
public static class Benchmarks
{
    sealed class Marker { }
    static int failures;
    static Type Read() { return typeof(Marker); }

    public static uint Retry(int n, uint seed)
    {
        try { Read(); }
        catch (OutOfMemoryException) { ++failures; }
        Type t = Read();
        return failures == 1 && t != null && object.ReferenceEquals(t, Read()) ? seed : 0;
    }
}
