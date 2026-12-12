namespace ManagedNet10.ApiContracts;
internal static class Program
{
    private static void Check(bool condition, string message) { if (!condition) throw new Exception(message); }
    public static void Main()
    {
        string[] args = Environment.GetCommandLineArgs();
        if (args.Length == 2)
        {
            var method = typeof(Program).GetMethod(args[1], System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.Static,
                Type.EmptyTypes);
            if (method == null || (!method.Name.StartsWith("Full", StringComparison.Ordinal) && method.Name != nameof(MeasureWorkers)) || method.ReturnType != typeof(void))
                throw new ArgumentException("Unknown Full contract: " + args[1]);
            method.CreateDelegate<Action>()();
            return;
        }
        TestArrayLayout();
        TestArrayInterfaces();
        TestSpanAndCollections();
        TestGenericInterlocked();
        TestWorkerThreadRejected();
        TestStructReturn();
        TestVarargsRejected();
    }
    public static void TestArrayLayout()
    {
        var values = new int[2, 3];
        Check(values[0, 0] == 0 && values[1, 2] == 0, "array bounds overlap element data");
        values[1, 2] = 42;
        Check(values[1, 2] == 42 && values.GetLength(1) == 3, "multidimensional array access");
        var copy = (int[,])values.Clone();
        GC.Collect();
        Check(copy[1, 2] == 42 && copy.GetLowerBound(0) == 0, "array clone layout");
        var nonzero = Array.CreateInstance(typeof(int), new[] { 2, 3 }, new[] { -1, 4 });
        nonzero.SetValue(77, -1, 6);
        Check((int)nonzero.GetValue(-1, 6)! == 77, "nonzero array lower bounds");
        try { _ = values[2, 0]; throw new Exception("bounds check accepted invalid index"); }
        catch (IndexOutOfRangeException) { }
    }
    public static void TestArrayInterfaces()
    {
        IList<int> values = new[] { 1, 2, 3 };
        Check(values.Count == 3 && values.Contains(2), "array generic interfaces");
        values[1] = 42;
        Check(values[1] == 42, "array interface assignment");
        try { values.Add(4); throw new Exception("fixed-size array grew"); }
        catch (NotSupportedException) { }
    }
    public static void TestGenericInterlocked()
    {
        byte[] bytes = { 31, 11, 78, 53, 92, 44, 14, 38, 71 };
        Check(Interlocked.Exchange<byte>(ref bytes[1], 19) == 11, "byte exchange result");
        Check(Interlocked.CompareExchange<byte>(ref bytes[1], 27, 19) == 19, "byte compare exchange");
        Check(Interlocked.CompareExchange<byte>(ref bytes[1], 31, 19) == 27, "failed byte compare exchange");
        Check(bytes[0] == 31 && bytes[1] == 27 && bytes[2] == 78 && bytes[8] == 71, "byte exchange bounds");
        ushort[] words = { 5, 4444, 5555, 6666, 7777 };
        Check(Interlocked.Exchange<ushort>(ref words[1], 1234) == 4444 && words[2] == 5555, "word exchange bounds");
        object first = new object();
        object second = new object();
        object current = first;
        Check(ReferenceEquals(Interlocked.CompareExchange<object>(ref current, second, first), first)
              && ReferenceEquals(current, second), "reference exchange");
    }

    public static void TestSpanAndCollections()
    {
        Span<int> values = stackalloc int[4];
        values.Fill(7); values[2] = 42;
        var list = new List<int>(values.ToArray());
        var map = new Dictionary<string, int> { ["answer"] = list[2] };
        Check(map["answer"] == 42 && string.Join(",", list) == "7,7,42,7", "span/collection/string contract");
        Check(typeof(List<int>).GetGenericArguments()[0] == typeof(int), "basic generic reflection");
    }
    private static class WorkerSlot<T>
    {
        [ThreadStatic] public static T? Value;
    }

    public static void FullWaitHandles()
    {
        using var auto = new AutoResetEvent(false);
        using var manual = new ManualResetEvent(false);
        WaitHandle[] pair = { auto, manual };
        Check(WaitHandle.WaitAny(pair, 0) == WaitHandle.WaitTimeout, "empty wait-any");
        auto.Set();
        Check(!WaitHandle.WaitAll(pair, 1) && auto.WaitOne(0), "wait-all timeout consumed a signal");
        auto.Set();
        manual.Set();
        Check(WaitHandle.WaitAll(pair, 0) && !auto.WaitOne(0) && manual.WaitOne(0), "reset modes after wait-all");
        auto.Set();
        Check(WaitHandle.WaitAny(pair, 0) == 0 && WaitHandle.WaitAny(pair, 0) == 1, "wait-any index order");
        manual.Reset();
        var worker = new Thread(() =>
        {
            GC.Collect();
            auto.Set();
            manual.Set();
        });
        worker.Start();
        Check(WaitHandle.WaitAll(pair, 5000) && worker.Join(5000), "worker could not signal a blocked wait");
        manual.Reset();
        var single = new Thread(() =>
        {
            if (auto.WaitOne(5000)) manual.Set();
        });
        single.Start();
        Check(WaitHandle.SignalAndWait(auto, manual, 5000, false) && single.Join(5000) && manual.WaitOne(0), "signal-and-wait handoff");
        manual.Reset();
        var signal = new Thread(() => manual.Set());
        signal.Start();
        Check(manual.WaitOne(5000) && signal.Join(5000), "manual wait-one handoff");
    }

    private static int initEntered, releaseInit, readerStarted, initializations;
    private sealed class SharedType<T>
    {
        public static readonly int Value;
        static SharedType()
        {
            Interlocked.Increment(ref initializations);
            Volatile.Write(ref initEntered, 1);
            while (Volatile.Read(ref releaseInit) == 0) Thread.Yield();
            if (typeof(T) == typeof(string)) throw new InvalidOperationException();
            Value = 42;
        }
    }

    private static int ReadInitialized<T>()
    {
        try { return SharedType<T>.Value; }
        catch (TypeInitializationException e) when (e.InnerException is InvalidOperationException) { return -1; }
    }

    private static void CheckInitialization<T>(int expected)
    {
        initEntered = releaseInit = readerStarted = initializations = 0;
        int a = 0, b = 0;
        var owner = new Thread(() => a = ReadInitialized<T>());
        var reader = new Thread(() =>
        {
            Volatile.Write(ref readerStarted, 1);
            b = ReadInitialized<T>();
        });
        owner.Start();
        while (Volatile.Read(ref initEntered) == 0) Thread.Yield();
        reader.Start();
        while (Volatile.Read(ref readerStarted) == 0) Thread.Yield();
        bool returnedEarly = reader.Join(30);
        Volatile.Write(ref releaseInit, 1);
        Check(owner.Join(5000) && reader.Join(5000), "type initializer waiter completion");
        Check(!returnedEarly && a == expected && b == expected && initializations == 1, "type initializer publication");
    }

    private static int leftEntered, rightEntered;
    private static class CycleLeft
    {
        public static readonly int Value;
        static CycleLeft()
        {
            Volatile.Write(ref leftEntered, 1);
            while (Volatile.Read(ref rightEntered) == 0) Thread.Yield();
            Value = CycleRight.Value + 1;
        }
    }
    private static class CycleRight
    {
        public static readonly int Value;
        static CycleRight()
        {
            Volatile.Write(ref rightEntered, 1);
            while (Volatile.Read(ref leftEntered) == 0) Thread.Yield();
            Value = CycleLeft.Value + 1;
        }
    }

    public static void FullTypeInitialization()
    {
        CheckInitialization<int>(42);
        CheckInitialization<string>(-1);
        int left = 0, right = 0;
        var first = new Thread(() => left = CycleLeft.Value);
        var second = new Thread(() => right = CycleRight.Value);
        first.Start();
        second.Start();
        Check(first.Join(5000) && second.Join(5000), "cyclic type initializer completion");
        Check(left + right == 3 && left * right == 2, "only the cyclic dependency observes partial initialization");
    }

    [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.NoInlining)]
    private static int AddArray(int[] values, int[] addends, int count)
    {
        int sum = 0;
        for (int i = 0; i < count; i++)
        {
            int j = i & 31;
            values[j] = values[j] + addends[j];
            sum += values[j];
        }
        return sum;
    }

    public static void MeasureResourceTrend()
    {
        string directory = Environment.GetEnvironmentVariable("LEANCLR_TREND_DIR")!;
        for (int round = 0; round < 12; ++round)
        {
            FullLoopback();
            FullDatagrams();
            FullPoolDispatch();
            GC.Collect();
            GC.WaitForPendingFinalizers();
            long bytes = GC.GetTotalMemory(true);
            string marker = Path.Combine(directory, "round-" + round);
            File.WriteAllText(marker + ".tmp", bytes.ToString(System.Globalization.CultureInfo.InvariantCulture));
            File.Move(marker + ".tmp", marker);
            string ack = Path.Combine(directory, "ack-" + round);
            var timeout = System.Diagnostics.Stopwatch.StartNew();
            while (!File.Exists(ack))
            {
                if (timeout.ElapsedMilliseconds > 15000) throw new TimeoutException("resource sampler acknowledgement");
                Thread.Sleep(5);
            }
        }
    }

    public static void MeasureWorkers()
    {
        int workers = int.Parse(Environment.GetEnvironmentVariable("LEANCLR_BENCH_WORKERS")!);
        const int iterations = 12800000;
        Check(workers == 1 || workers == 2 || workers == 4, "unexpected worker count");
        var values = new int[workers][];
        var addends = new int[workers][];
        var threads = new Thread[workers - 1];
        var sums = new int[workers];
        int ready = 0, start = 0;
        for (int index = 0; index < workers; ++index)
        {
            values[index] = new int[32];
            addends[index] = new int[32];
            Array.Fill(addends[index], 1);
            if (index == 0) continue;
            int slot = index;
            threads[index - 1] = new Thread(() =>
            {
                Interlocked.Increment(ref ready);
                while (Volatile.Read(ref start) == 0) Thread.Yield();
                sums[slot] = AddArray(values[slot], addends[slot], iterations / workers);
            });
            threads[index - 1].Start();
        }
        AddArray(new int[32],addends[0],32000);
        while (Volatile.Read(ref ready) != workers - 1) Thread.Yield();
        var elapsed = System.Diagnostics.Stopwatch.StartNew();
        Volatile.Write(ref start, 1);
        sums[0] = AddArray(values[0],addends[0], iterations / workers);
        foreach (var thread in threads) thread.Join();
        elapsed.Stop();
        long rounds = iterations / (workers * 32);
        int expected = unchecked((int)(32L * rounds * (rounds + 1) / 2));
        for (int slot = 0; slot < workers; ++slot)
        {
            Check(sums[slot] == expected && Array.TrueForAll(values[slot], v => v == rounds), "scaling checksum");
        }
        Console.WriteLine("workers=" + workers + " iterations=" + iterations + " ticks=" + elapsed.Elapsed.Ticks);
    }

    public static void FullParallelArrays()
    {
        const int count = 3200000;
        var first = new int[32];
        var second = new int[32];
        var ones = new int[32];
        Array.Fill(ones, 1);
        var workerOnes = (int[])ones.Clone();
        int ready = 0;
        var worker = new Thread(() =>
        {
            Volatile.Write(ref ready, 1);
            AddArray(first, workerOnes, count);
        });
        worker.Start();
        while (Volatile.Read(ref ready) == 0) Thread.Yield();
        AddArray(second, ones, count);
        GC.Collect();
        Check(worker.Join(5000), "parallel array worker finished");
        for (int i = 0; i < 32; ++i)
            Check(first[i] == count / 32 && second[i] == count / 32, "array claim aliasing");
        try { AddArray(first, new int[1], count); throw new Exception("missing array bounds exception"); }
        catch (IndexOutOfRangeException) { }
    }

    private sealed class Node
    {
        public Node? Child;
        public int Value;
    }

    [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.NoInlining)]
    private static void MarkChildren(Node[] roots, int count, int mark)
    {
        for (int i = 0; i < count; ++i)
            roots[i & 1].Child!.Value = mark;
    }

    public static void FullParallelGraphs()
    {
        var shared = new Node();
        var left = new Node();
        var right = new Node();
        var a = new[] { new Node { Child = left }, new Node { Child = shared } };
        var b = new[] { new Node { Child = shared }, new Node { Child = right } };
        int ready = 0;
        var worker = new Thread(() =>
        {
            Volatile.Write(ref ready, 1);
            MarkChildren(a, 240000, 17);
        });
        worker.Start();
        while (Volatile.Read(ref ready) == 0) Thread.Yield();
        MarkChildren(b, 240000, 29);
        GC.Collect();
        Check(worker.Join(5000), "graph writer completed");
        Check(left.Value == 17 && right.Value == 29 && (shared.Value == 17 || shared.Value == 29), "aliased graph writes");
        a[1].Child = null;
        try { MarkChildren(a, 2, 1); throw new Exception("missing null graph edge exception"); }
        catch (NullReferenceException) { }
    }

    private static async Task<int> ReadAfterDelay(AsyncLocal<int> local)
    {
        await Task.Delay(30).ConfigureAwait(false);
        return local.Value;
    }

    public static void FullTls()
    {
        static string Fixture(string key) => Environment.GetEnvironmentVariable("LEANCLR_TLS_" + key) ?? throw new Exception(key);
        string valid = Fixture("VALID"), wrong = Fixture("WRONG"), stall = Fixture("STALL");
        using var root = System.Security.Cryptography.X509Certificates.X509CertificateLoader.LoadCertificateFromFile(Fixture("CA"));
        using var handler = new System.Net.Http.SocketsHttpHandler { UseProxy = false, ConnectTimeout = TimeSpan.FromSeconds(3) };
        var policy = new System.Security.Cryptography.X509Certificates.X509ChainPolicy
        {
            TrustMode = System.Security.Cryptography.X509Certificates.X509ChainTrustMode.CustomRootTrust,
            RevocationMode = System.Security.Cryptography.X509Certificates.X509RevocationMode.NoCheck,
            DisableCertificateDownloads = true
        };
        policy.CustomTrustStore.Add(root);
        handler.SslOptions.CertificateChainPolicy = policy;
        var trustedErrors = System.Net.Security.SslPolicyErrors.None;
        handler.SslOptions.RemoteCertificateValidationCallback = (_, _, _, errors) =>
        {
            trustedErrors = errors;
            return errors == System.Net.Security.SslPolicyErrors.None;
        };
        using var trusted = new System.Net.Http.HttpClient(handler) { Timeout = TimeSpan.FromSeconds(5) };
        Check(trusted.GetStringAsync(valid).GetAwaiter().GetResult() == "ok", "private CA handshake");

        static void Rejected(System.Net.Http.HttpClient client, string uri)
        {
            try { client.GetStringAsync(uri).GetAwaiter().GetResult(); throw new Exception("certificate unexpectedly accepted"); }
            catch (System.Net.Http.HttpRequestException ex) when (ex.HttpRequestError == System.Net.Http.HttpRequestError.SecureConnectionError) { }
        }
        Rejected(trusted, wrong);
        Check(trustedErrors == System.Net.Security.SslPolicyErrors.RemoteCertificateNameMismatch, "wrong-host certificate reason");
        using var defaultHandler = new System.Net.Http.SocketsHttpHandler { UseProxy = false, ConnectTimeout = TimeSpan.FromSeconds(3) };
        var defaultErrors = System.Net.Security.SslPolicyErrors.None;
        defaultHandler.SslOptions.RemoteCertificateValidationCallback = (_, _, _, errors) =>
        {
            defaultErrors = errors;
            return errors == System.Net.Security.SslPolicyErrors.None;
        };
        using var untrusted = new System.Net.Http.HttpClient(defaultHandler) { Timeout = TimeSpan.FromSeconds(5) };
        Rejected(untrusted, valid);
        Check(defaultErrors == System.Net.Security.SslPolicyErrors.RemoteCertificateChainErrors, "untrusted issuer reason");

        string markers = Fixture("MARKERS");
        void Marker(string name)
        {
            string path = Path.Combine(markers, name);
            Check(SpinWait.SpinUntil(() => File.Exists(path), 7000), "TLS fixture did not observe " + name);
        }
        using var cancel = new CancellationTokenSource();
        var pending = trusted.GetStringAsync(stall, cancel.Token);
        Marker("hello-1");
        cancel.Cancel();
        try { pending.GetAwaiter().GetResult(); throw new Exception("TLS cancellation was lost"); }
        catch (OperationCanceledException) when (cancel.IsCancellationRequested) { }

        Marker("closed-1");
        using var timed = new System.Net.Http.HttpClient(new System.Net.Http.SocketsHttpHandler { UseProxy = false, ConnectTimeout = TimeSpan.FromSeconds(3) })
            { Timeout = TimeSpan.FromSeconds(1) };
        try { timed.GetStringAsync(stall).GetAwaiter().GetResult(); throw new Exception("TLS handshake did not time out"); }
        catch (OperationCanceledException ex) when (ex.InnerException is TimeoutException) { }
        Marker("closed-2");
        Check(trusted.GetStringAsync(valid).GetAwaiter().GetResult() == "ok", "TLS connection after failures");
    }

    public static void FullHttp()
    {
        using var listener = new System.Net.Sockets.TcpListener(System.Net.IPAddress.Loopback, 0);
        listener.Start();
        Exception? serverError = null;
        var server = new Thread(() =>
        {
            try
            {
                using var peer = listener.AcceptTcpClient();
                using var stream = peer.GetStream();
                using var reader = new StreamReader(stream, System.Text.Encoding.ASCII, false, 1024, true);
                for (int i = 0; i < 2; ++i)
                {
                    Check(reader.ReadLine() == "GET /fixture HTTP/1.1", "HTTP request line");
                    string? header;
                    do { header = reader.ReadLine(); } while (!string.IsNullOrEmpty(header));
                    var response = System.Text.Encoding.ASCII.GetBytes("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\na b\r\n2\r\n42\r\n0\r\n\r\n");
                    stream.Write(response);
                }
            }
            catch (Exception ex) { serverError = ex; }
        }) { IsBackground = true };
        server.Start();
        using var handler = new System.Net.Http.SocketsHttpHandler { UseProxy = false };
        using var client = new System.Net.Http.HttpClient(handler) { Timeout = TimeSpan.FromSeconds(5) };
        string uri = "http://127.0.0.1:" + ((System.Net.IPEndPoint)listener.LocalEndpoint).Port + "/fixture";
        for (int i = 0; i < 2; ++i)
            Check(client.GetStringAsync(uri).GetAwaiter().GetResult() == "a b42", "chunked HTTP response");
        Check(server.Join(5000) && serverError == null, "HTTP connection reuse");
    }

    public static void FullAsyncConnect()
    {
        using var listener = new System.Net.Sockets.TcpListener(System.Net.IPAddress.Loopback, 0);
        listener.Start();
        var accept = listener.AcceptTcpClientAsync();
        Check(!accept.IsCompleted, "accept completed without a connection");
        using var client = new System.Net.Sockets.TcpClient(System.Net.Sockets.AddressFamily.InterNetwork);
        client.ConnectAsync((System.Net.IPEndPoint)listener.LocalEndpoint).GetAwaiter().GetResult();
        using var peer = accept.GetAwaiter().GetResult();
        client.GetStream().WriteByte(9);
        Check(peer.GetStream().ReadByte() == 9, "async connect and accept endpoints");
    }

    public static void FullAsyncSocket()
    {
        using var listener = new System.Net.Sockets.TcpListener(System.Net.IPAddress.Loopback, 0);
        listener.Start();
        using var client = new System.Net.Sockets.TcpClient(System.Net.Sockets.AddressFamily.InterNetwork);
        client.Connect((System.Net.IPEndPoint)listener.LocalEndpoint);
        using var peer = listener.AcceptTcpClient();
        using var input = peer.GetStream();
        using var output = client.GetStream();
        byte[] buffer = new byte[1];
        var read = input.ReadAsync(buffer.AsMemory()).AsTask();
        Check(!read.IsCompleted, "empty socket read completed before a write");
        output.WriteAsync(new byte[] { 37 }.AsMemory()).AsTask().GetAwaiter().GetResult();
        Check(read.Wait(5000) && read.Result == 1 && buffer[0] == 37, "pending socket completion");
        using var cancel = new CancellationTokenSource();
        var canceled = input.ReadAsync(buffer.AsMemory(), cancel.Token).AsTask();
        cancel.Cancel();
        try { canceled.GetAwaiter().GetResult(); throw new Exception("canceled read succeeded"); }
        catch (OperationCanceledException) { }
    }

    public static void FullDns()
    {
        var addresses = System.Net.Dns.GetHostAddresses("localhost");
        Check(Array.Exists(addresses, System.Net.IPAddress.IsLoopback), "localhost lookup");
        var entry = System.Net.Dns.GetHostEntry("localhost");
        Check(entry.HostName.Length > 0 && Array.Exists(entry.AddressList, System.Net.IPAddress.IsLoopback), "canonical DNS record");
        Check(System.Net.Dns.GetHostName().Length > 0, "local host name");
    }

    public static void FullDatagrams()
    {
        using var receiver = new System.Net.Sockets.UdpClient(new System.Net.IPEndPoint(System.Net.IPAddress.Loopback, 0));
        using var sender = new System.Net.Sockets.UdpClient(new System.Net.IPEndPoint(System.Net.IPAddress.Loopback, 0));
        var endpoint = (System.Net.IPEndPoint)receiver.Client.LocalEndPoint!;
        byte[] bytes = { 97, 0, 255 };
        Check(sender.Send(bytes, bytes.Length, endpoint) == bytes.Length, "UDP send");
        System.Net.IPEndPoint? source = null;
        byte[] reply = receiver.Receive(ref source);
        Check(reply.AsSpan().SequenceEqual(bytes) && source!.Equals(sender.Client.LocalEndPoint), "UDP payload and source endpoint");
        Check(sender.Send(Array.Empty<byte>(), 0, endpoint) == 0, "empty UDP send");
        Check(receiver.Receive(ref source).Length == 0, "empty UDP receive");
    }

    public static void FullCulture()
    {
        var de = System.Globalization.CultureInfo.GetCultureInfo("de-DE");
        var en = System.Globalization.CultureInfo.GetCultureInfo("en-US");
        Check(1234.5m.ToString("N1", de) == "1.234,5", "German number formatting");
        Check(decimal.Parse("1,234.5", en) == 1234.5m, "US number parsing");
        Check(de.CompareInfo.Compare("Apfel", "apfel", System.Globalization.CompareOptions.IgnoreCase) == 0, "case-insensitive collation");
        Check("i".ToUpper(System.Globalization.CultureInfo.GetCultureInfo("tr-TR")) == "\u0130", "Turkish casing");
    }

    public static void FullLoopback()
    {
        using var listener = new System.Net.Sockets.TcpListener(System.Net.IPAddress.Loopback, 0);
        listener.Start();
        var endpoint = (System.Net.IPEndPoint)listener.LocalEndpoint;
        using var client = new System.Net.Sockets.TcpClient(System.Net.Sockets.AddressFamily.InterNetwork);
        Exception? workerError = null;
        var worker = new Thread(() =>
        {
            try
            {
                using var peer = listener.AcceptTcpClient();
                using var receiver = peer.GetStream();
                Check(receiver.ReadByte() == 0x61, "loopback request");
                receiver.WriteByte(0x7a);
            }
            catch (Exception ex) { workerError = ex; }
        }) { IsBackground = true };
        worker.Start();
        client.Connect(endpoint);
        using var sender = client.GetStream();
        sender.WriteByte(0x61);
        Check(sender.ReadByte() == 0x7a, "loopback reply");
        Check(worker.Join(5000) && workerError == null, "blocking socket worker");

        using var bound = new System.Net.Sockets.Socket(System.Net.Sockets.AddressFamily.InterNetwork,
            System.Net.Sockets.SocketType.Stream, System.Net.Sockets.ProtocolType.Tcp);
        bound.Bind(new System.Net.IPEndPoint(System.Net.IPAddress.Loopback, 0));
        using var refused = new System.Net.Sockets.TcpClient(System.Net.Sockets.AddressFamily.InterNetwork);
        try
        {
            refused.Connect((System.Net.IPEndPoint)bound.LocalEndPoint!);
            throw new Exception("connect to a non-listening socket succeeded");
        }
        catch (System.Net.Sockets.SocketException ex)
        {
            Check(ex.SocketErrorCode == System.Net.Sockets.SocketError.ConnectionRefused, "socket error mapping");
        }
    }

    public static void FullHash()
    {
        byte[] input = { 97, 98, 99 };
        byte[] digest = System.Security.Cryptography.SHA256.HashData(input);
        Check(Convert.ToHexString(digest) == "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD", "SHA-256 abc");
        byte[] key = new byte[20];
        Array.Fill(key, (byte)0x0b);
        byte[] mac = System.Security.Cryptography.HMACSHA256.HashData(key, "Hi There"u8);
        Check(Convert.ToHexString(mac) == "B0344C61D8DB38535CA8AFCEAF0BF12B881DC200C9833DA726E9376C2E32CFF7", "RFC 4231 HMAC-SHA-256");
    }

    public static void FullEntropy()
    {
        byte[] bytes = new byte[34];
        bytes[0] = 19;
        bytes[33] = 72;
        System.Security.Cryptography.RandomNumberGenerator.Fill(bytes.AsSpan(1, 32));
        var other = System.Security.Cryptography.RandomNumberGenerator.GetBytes(32);
        Check(bytes[0] == 19 && bytes[33] == 72 && !bytes.AsSpan(1, 32).SequenceEqual(other), "entropy buffer");
        var guid = Guid.NewGuid().ToByteArray();
        Check((guid[7] >> 4) == 4 && (guid[8] & 0xc0) == 0x80, "random GUID layout");
    }

    public static void CheckLocalTimeZone()
    {
        var year = DateTime.UtcNow.Year;
        var expected = Environment.GetEnvironmentVariable("LEANCLR_ZONE_OFFSETS")!.Split(',');
        for (int month = 1; month <= 12; ++month)
        {
            var utc = new DateTime(year, month, 15, 12, 0, 0, DateTimeKind.Utc);
            var local = utc.ToLocalTime();
            int minutes = (int)(local - utc).TotalMinutes;
            Check(minutes == int.Parse(expected[month - 1]), "local offset for month " + month + ": " + minutes);
        }
    }

    public static void FullFileRoundTrip()
    {
        var directory = Directory.CreateTempSubdirectory("leanclr-");
        try
        {
            string original = Path.Combine(directory.FullName, "data.txt");
            string renamed = Path.Combine(directory.FullName, "renamed.txt");
            const string payload = "LeanCLR \u03bb";
            File.WriteAllText(original, payload);
            Check(File.Exists(original) && File.ReadAllText(original) == payload, "UTF-8 file round trip");
            using (var stream = File.Open(original, FileMode.Open, FileAccess.ReadWrite, FileShare.None))
            {
                stream.Seek(0, SeekOrigin.End);
                stream.WriteByte(33);
                stream.Flush(true);
            }
            File.Move(original, renamed);
            Check(!File.Exists(original) && File.Exists(renamed), "move did not rename the file");
            var contents = File.ReadAllText(renamed);
            Check(contents == payload + "!", "flushed contents: " + contents);
            string[] files = Directory.GetFiles(directory.FullName, "*.txt");
            Check(files.Length == 1 && Path.GetFileName(files[0]) == "renamed.txt", "directory enumeration");
            File.Delete(renamed);
            Check(!File.Exists(renamed), "file deletion");
            var expected = new HashSet<string>();
            for (int i = 0; i < 96; ++i)
            {
                var name = "entry-\u03bb-" + i + ".txt";
                expected.Add(name);
                using var empty = File.Create(Path.Combine(directory.FullName, name));
            }
            foreach (var path in Directory.EnumerateFiles(directory.FullName))
            {
                Check(expected.Remove(Path.GetFileName(path)), "duplicate or unexpected directory entry");
                File.Delete(path);
            }
            Check(expected.Count == 0, "directory batch omitted entries");
        }
        finally { directory.Delete(true); }
    }

    public static void FullTimers()
    {
        var local = new AsyncLocal<int> { Value = 37 };
        var delayed = ReadAfterDelay(local);
        Check(delayed.Wait(5000) && delayed.Result == 37, "delay continuation lost its execution context");
        using var source = new CancellationTokenSource();
        var canceled = Task.Delay(Timeout.Infinite, source.Token);
        source.CancelAfter(30);
        try
        {
            canceled.Wait(5000);
            throw new Exception("timer cancellation was lost");
        }
        catch (AggregateException ex) when (ex.InnerException is TaskCanceledException) { }
    }

    public static void FullRegisteredWait()
    {
        using var signal = new AutoResetEvent(false);
        using var callback = new AutoResetEvent(false);
        using var removed = new ManualResetEvent(false);
        var local = new AsyncLocal<int> { Value = 19 };
        bool timedOut = false;
        int captured = 0;
        var registration = ThreadPool.RegisterWaitForSingleObject(signal, (_, timeout) =>
        {
            timedOut = timeout;
            captured = local.Value;
            callback.Set();
        }, null, Timeout.Infinite, false);
        local.Value = 42;
        signal.Set();
        Check(callback.WaitOne(5000) && !timedOut && captured == 19, "registered signal or captured context");
        Check(registration.Unregister(removed) && removed.WaitOne(5000), "registration disposal");
        signal.Set();
        Check(!callback.WaitOne(25), "callback after unregister");
        signal.Reset();
        var once = ThreadPool.RegisterWaitForSingleObject(signal, (_, timeout) =>
        {
            timedOut = timeout;
            callback.Set();
        }, null, 20, true);
        Check(callback.WaitOne(5000) && timedOut, "registered timeout");
        once.Unregister(null);

        var fault = Task.Run(() => throw new InvalidOperationException("worker fault"));
        try { fault.GetAwaiter().GetResult(); throw new Exception("missing task exception"); }
        catch (InvalidOperationException ex) when (ex.Message == "worker fault") { }
    }

    public static void FullPoolDispatch()
    {
        int caller = Thread.CurrentThread.ManagedThreadId;
        var local = new AsyncLocal<int>();
        local.Value = 41;
        var task = Task.Run(() =>
        {
            Check(Thread.CurrentThread.IsThreadPoolThread && Thread.CurrentThread.ManagedThreadId != caller, "pool worker identity");
            int result = local.Value + 1;
            local.Value = 99;
            return result;
        });
        Check(task.Wait(5000) && task.Result == 42 && local.Value == 41, "task completion and execution context");
        using var completed = new ManualResetEvent(false);
        int unsafeValue = -1;
        Check(ThreadPool.UnsafeQueueUserWorkItem(_ => { unsafeValue = local.Value; completed.Set(); }, null), "queue unsafe callback");
        Check(completed.WaitOne(5000) && unsafeValue == 0, "unsafe queue and worker context reset");
    }

    public static void FailWithBackgroundWorkers()
    {
        FullBackgroundShutdown();
        throw new InvalidOperationException("intentional worker shutdown failure");
    }

    public static void FullBackgroundShutdown()
    {
        int started = 0;
        var sleeping = new Thread(() =>
        {
            Interlocked.Increment(ref started);
            Thread.Sleep(Timeout.Infinite);
        }) { IsBackground = true };
        var spinning = new Thread(() =>
        {
            Interlocked.Increment(ref started);
            while (true) { }
        }) { IsBackground = true };
        var gate = new ManualResetEvent(false);
        var waiting = new Thread(() =>
        {
            Interlocked.Increment(ref started);
            gate.WaitOne();
        }) { IsBackground = true };
        sleeping.Start();
        spinning.Start();
        waiting.Start();
        while (Volatile.Read(ref started) != 3) Thread.Yield();
    }

    public static void FullMonitor()
    {
        var gate = new object();
        try { Monitor.Exit(gate); throw new Exception("unowned Exit"); }
        catch (SynchronizationLockException) { }
        try { Monitor.Wait(gate, 0); throw new Exception("unowned Wait"); }
        catch (SynchronizationLockException) { }
        try { Monitor.Pulse(gate); throw new Exception("unowned Pulse"); }
        catch (SynchronizationLockException) { }
        int timedOut = 0, arrived = 0, released = 0;
        bool recursionRestored = false;
        var contender = new Thread(() =>
        {
            if (!Monitor.IsEntered(gate) && !Monitor.TryEnter(gate, 5))
                Volatile.Write(ref timedOut, 1);
            lock (gate)
            {
                arrived++;
                Monitor.PulseAll(gate);
                while (released == 0)
                    Monitor.Wait(gate);
            }
        });
        Monitor.Enter(gate);
        Monitor.Enter(gate);
        contender.Start();
        while (Volatile.Read(ref timedOut) == 0) { }
        while (arrived == 0)
            Check(Monitor.Wait(gate, 5000), "monitor signal timed out");
        Monitor.Exit(gate);
        recursionRestored = Monitor.IsEntered(gate);
        GC.Collect();
        released = 1;
        Monitor.Pulse(gate);
        Monitor.Exit(gate);
        Check(recursionRestored && !Monitor.IsEntered(gate) && contender.Join(5000), "monitor recursion or release");
        lock (gate)
        {
            Monitor.Pulse(gate);
            Check(!Monitor.Wait(gate, 1) && Monitor.IsEntered(gate), "pulse queued without waiter");
        }
    }

    public static void FullWorkerLifecycle()
    {
        Thread.SpinWait(-1);
        Thread.SpinWait(5);
        Thread.SpinWait(4096);
        var spinner = new SpinWait();
        spinner.SpinOnce();
        Check(spinner.Count == 1, "managed spin iteration");

        var sleeper = new Thread(() =>
        {
            try { Thread.Sleep(Timeout.Infinite); }
            catch (ThreadInterruptedException) { Thread.Sleep(1); return; }
            throw new Exception("infinite sleep returned");
        });
        sleeper.Start();
        while ((sleeper.ThreadState & ThreadState.WaitSleepJoin) == 0) Thread.Yield();
        sleeper.Interrupt();
        Check(sleeper.Join(5000), "interrupted sleep and subsequent timed sleep");

        var mainThread = Thread.CurrentThread;
        int interruptions = 0;
        var joiner = new Thread(() =>
        {
            try { mainThread.Join(5000); }
            catch (ThreadInterruptedException) { ++interruptions; }
            Thread.CurrentThread.Interrupt();
            try { Thread.Sleep(0); }
            catch (ThreadInterruptedException) { ++interruptions; }
            Thread.Sleep(0);
        });
        joiner.Start();
        while ((joiner.ThreadState & ThreadState.WaitSleepJoin) == 0) Thread.Yield();
        joiner.Interrupt();
        Check(joiner.Join(5000) && interruptions == 2, "interrupt join and consume pending interrupt once");

        int mainId = mainThread.ManagedThreadId;
        int workerId = 0, ready = 0, release = 0, workerResult = 0;
        WorkerSlot<int>.Value = 17;
        var slot = typeof(WorkerSlot<int>).GetField("Value")!;
        var mainArray = new[] { 23 };
        WorkerSlot<int[]>.Value = mainArray;
        var worker = new Thread(() =>
        {
            workerId = Thread.CurrentThread.ManagedThreadId;
            bool zeroed = WorkerSlot<int>.Value == 0 && WorkerSlot<int[]>.Value == null;
            slot.SetValue(null, 41);
            WorkerSlot<int[]>.Value = new[] { 1 };
            Volatile.Write(ref ready, 1);
            while (Volatile.Read(ref release) == 0) { }
            if (zeroed)
                workerResult = WorkerSlot<int>.Value + WorkerSlot<int[]>.Value![0];
        });
        try { worker.Join(0); throw new Exception("joined an unstarted thread"); }
        catch (ThreadStateException) { }
        worker.Start();
        while (Volatile.Read(ref ready) == 0) { }
        Check((int)slot.GetValue(null)! == 17 && ReferenceEquals(WorkerSlot<int[]>.Value, mainArray), "main thread statics");
        Check(workerId != mainId && workerId == worker.ManagedThreadId, "managed thread identity");
        Check(!worker.Join(5), "join timeout");
        GC.Collect();
        Volatile.Write(ref release, 1);
        Check(worker.Join(5000) && worker.Join(0), "join after completion");
        Check(workerResult == 42, "worker generic and reference thread statics survived GC");
        int argument = 0;
        var withParameter = new Thread(value => argument = (int)value!);
        withParameter.Start(73);
        Check(withParameter.Join(5000) && argument == 73, "parameterized worker");
        try { worker.Start(); throw new Exception("worker restarted"); }
        catch (ThreadStateException) { }
    }

    public static void TestWorkerThreadRejected()
    {
        bool ran = false;
        var thread = new Thread(() => ran = true);
        try { thread.Start(); throw new Exception("worker start incorrectly succeeded"); }
        catch (NotSupportedException) { }
        Check(!ran, "worker executed synchronously");
    }
    [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.NoInlining)]
    private static (long First, long Second) Pair(long value) => (value, value + 1);
    [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.NoInlining)]
    private static int VarargsTarget(__arglist) => new ArgIterator(__arglist).GetRemainingCount();
    public static void TestVarargsRejected()
    {
        try { _ = VarargsTarget(__arglist()); throw new Exception("varargs incorrectly succeeded"); }
        catch (NotSupportedException) { }
        RuntimeArgumentHandle handle = default;
        try { _ = new ArgIterator(handle); throw new Exception("default ArgIterator incorrectly succeeded"); }
        catch (ArgumentException) { }
        unsafe { *(nint*)&handle = 1; }
        try { _ = new ArgIterator(handle); throw new Exception("invalid ArgIterator cookie accepted"); }
        catch (NotSupportedException) { }
    }
    public static void TestStructReturn()
    {
        var result = Pair(41);
        Check(result.First == 41 && result.Second == 42, "overlapping struct return buffer");
    }
}
