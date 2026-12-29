using System;

public static class Consumer
{
    // Keep operands dynamic so both engines must execute div/rem, including the overflow guard.
    static long SignedOperation(int op, int x, int y, long a, long b)
    {
        switch (op)
        {
            case 0: return x / y;
            case 1: return x % y;
            case 2: return a / b;
            default: return a % b;
        }
    }

    public static void TestSignedDivision()
    {
        for (int op = 0; op < 4; ++op)
        {
            bool overflow = false;
            try { SignedOperation(op, int.MinValue, -1, long.MinValue, -1); }
            catch (OverflowException e) { overflow = e.GetType() == typeof(OverflowException); }
            if (!overflow) throw new Exception("Expected signed overflow");

            bool zero = false;
            try { SignedOperation(op, int.MinValue, 0, long.MinValue, 0); }
            catch (DivideByZeroException) { zero = true; }
            if (!zero) throw new Exception("Expected division by zero");

            long min = op < 2 ? int.MinValue : long.MinValue;
            bool rem = (op & 1) != 0;
            if (SignedOperation(op, int.MinValue + 1, -1, long.MinValue + 1, -1) != (rem ? 0 : -(min + 1)) ||
                SignedOperation(op, int.MinValue, 1, long.MinValue, 1) != (rem ? 0 : min) ||
                SignedOperation(op, -7, 3, -7, 3) != (rem ? -1 : -2))
                throw new Exception("Incorrect signed quotient or remainder");
        }
    }

    public static void TestInitializer()
    {
        if (!Registry.Ready() || !Registry.Ready())
            throw new Exception("Module registration was lost or repeated");
    }
}
