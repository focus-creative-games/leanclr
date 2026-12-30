public interface IRemote
{
    int Read();
}

public struct RemoteValue : IRemote
{
    public int Number;

    public override int GetHashCode() => Number + 2;
    int IRemote.Read() => Number + 3;
}
