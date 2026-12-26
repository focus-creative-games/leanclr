using System;

public static class Consumer
{
    public static void TestInitializer()
    {
        if (!Registry.Ready() || !Registry.Ready())
            throw new Exception("Module registration was lost or repeated");
    }
}
