using System;
using System.Runtime.CompilerServices;

public static class HotspotFixtures
{
    static object gate = new object();
    [System.ThreadStatic] static Leaf local;
    public static int HeapKernel(Leaf node, int[] data, int count)
    {
        for (int i = 0; i < count; ++i)
        {
            int n = node.Value;
            node.Value = (n ^ (n >> 5)) + (i & 31);
            data[i & 31] = node.Value;
        }
        return data[(count - 1) & 31];
    }
    public static int LocalHeapWork(int count)
    {
        var node = new Leaf();
        for (int i = 0; i < count; i++) node.Value = i;
        return node.Value;
    }
    public static int HeapWork(int count)
    {
        return HeapKernel(new Leaf { Value = 1 }, new int[32], count);
    }
    public class Link
    {
        public Link Next;
        public int[] Values;
        public double Sum;
        public double Accumulate(double[] a)
        {
            for (int i = 0; i < a.Length; ++i) Sum = Sum + a[i];
            return Sum;
        }
    }
    public static int Walk(Link root, int slot, int count)
    {
        for (int i = 0; i < count; ++i)
        {
            var child = root.Next;
            child.Values[slot] = i;
        }
        return root.Next.Values[slot];
    }
    public static int WalkInterpreted(Link root, int slot, int count)
    {
        for (int i = 0; i < count; ++i) root.Next.Values[slot] = i;
        return root.Next.Values[slot];
    }
    static Link common;
    static void OtherWalker()
    {
        if (WalkInterpreted(new Link { Next = common }, 1, 20000) != 19999) throw new Exception();
        GC.Collect();
    }
    public static int Snapshot(int x, int n)
    {
        int result = 0;
        for (int i = 0; i < n; ++i)
            result += x + (x = i);
        return result;
    }
    delegate int AsyncExample(ref int input, out string output);
    static readonly System.Threading.AsyncLocal<string> asyncMarker = new System.Threading.AsyncLocal<string>();

    static int AsyncTarget(ref int input, out string output)
    {
        output = asyncMarker.Value;
        if (input < 0)
            throw new InvalidOperationException("async target");
        input += 2;
        return input * 3;
    }

    public static void AsyncDelegateProbe()
    {
        AsyncExample call = AsyncTarget;
        asyncMarker.Value = "caller";
        try
        {
            using (var called = new System.Threading.ManualResetEvent(false))
            {
                object state = new object();
                bool correctCallback = false;
                int input = 5;
                string output;
                var work = call.BeginInvoke(ref input, out output, ar =>
                {
                    correctCallback = Object.ReferenceEquals(ar.AsyncState, state) && ar.IsCompleted;
                    called.Set();
                }, state);
                if (!work.AsyncWaitHandle.WaitOne(5000) || !called.WaitOne(5000) || !correctCallback || work.CompletedSynchronously || input != 5)
                    throw new Exception("Asynchronous delegate completion");
                int result = call.EndInvoke(ref input, out output, work);
                if (result != 21 || input != 7 || output != null)
                    throw new Exception(String.Format("Asynchronous delegate result {0}, input {1}, context '{2}'", result, input, output));
                try
                {
                    call.EndInvoke(ref input, out output, work);
                    throw new Exception("Asynchronous delegate accepted a repeated EndInvoke");
                }
                catch (InvalidOperationException) { }
                work.AsyncWaitHandle.Close();
                input = -1;
                work = call.BeginInvoke(ref input, out output, null, null);
                try
                {
                    call.EndInvoke(ref input, out output, work);
                    throw new Exception("Asynchronous delegate lost the exception");
                }
                catch (InvalidOperationException ex)
                {
                    if (ex.Message != "async target") throw;
                }
                work.AsyncWaitHandle.Close();
            }
        }
        finally
        {
            asyncMarker.Value = null;
        }
    }

    static bool EvaluateExceptionFilter(int value, ref int count)
    {
        ++count;
        if (value < 0)
            throw new Exception("filter failure");
        return value > 0;
    }

    public static void ExceptionFilterProbe() { ExceptionFilterProbeImpl(true); }

    static void ExceptionFilterProbeImpl(bool includeThrowingFilter)
    {
        var expected = new InvalidOperationException("original exception");
        int count = 0;
        try
        {
            throw expected;
        }
        catch (InvalidOperationException) when (includeThrowingFilter && EvaluateExceptionFilter(-1, ref count))
        {
            throw new Exception("A throwing filter was selected");
        }
        catch (InvalidOperationException) when (EvaluateExceptionFilter(0, ref count))
        {
            throw new Exception("A false filter was selected");
        }
        catch (InvalidOperationException actual) when (EvaluateExceptionFilter(1, ref count))
        {
            if (!Object.ReferenceEquals(actual, expected) || count != (includeThrowingFilter ? 3 : 2))
                throw new Exception("Filter evaluation order or original exception");
        }
    }

    static int LeaveNestedCatch()
    {
        try
        {
            try { throw new ArgumentException("inner"); }
            catch (ArgumentException) { return 7; }
        }
        finally
        {
            GC.KeepAlive("cleanup");
        }
    }

    public static void NestedCatchLeaveProbe()
    {
        var original = new InvalidOperationException("outer");
        bool caught = false;
        try
        {
            try { throw original; }
            finally
            {
                if (LeaveNestedCatch() != 7)
                    throw new Exception("Nested catch result");
            }
        }
        catch (InvalidOperationException actual)
        {
            caught = Object.ReferenceEquals(actual, original);
        }
        if (!caught)
            throw new Exception("Nested catch corrupted the ambient exception");
    }

    public static void CultureProbe()
    {
        string text = "a\u4e2d\ud83c\udf0d";
        var expectedCulture = Environment.GetEnvironmentVariable("LEANCLR_TEST_CULTURE");
        if (!String.IsNullOrEmpty(expectedCulture) && System.Globalization.CultureInfo.CurrentCulture.Name != expectedCulture)
            throw new Exception("Host culture selection");
        if (System.Text.Encoding.UTF8.GetString(System.Text.Encoding.UTF8.GetBytes(text)) != text ||
            1.5.ToString("F1", new System.Globalization.CultureInfo("fr-FR")) != "1,5" ||
            new System.Globalization.RegionInfo("FR").ISOCurrencySymbol != "EUR" ||
            new DateTime(2024,3,7).ToString("MMMM",new System.Globalization.CultureInfo("fr-FR"))!="mars" ||
            DateTime.UtcNow.Year < 2020) throw new Exception();
    }
    public static void CompressionProbe()
    {
        using (var stream = new System.IO.MemoryStream())
        {
            using (var zip = new System.IO.Compression.GZipStream(stream, System.IO.Compression.CompressionMode.Compress,true))
                zip.WriteByte(42);
            stream.Position=0;
            using (var zip = new System.IO.Compression.GZipStream(stream,System.IO.Compression.CompressionMode.Decompress))
                if(zip.ReadByte()!=42 || zip.ReadByte()!=-1) throw new Exception();
        }
    }
    public static void NetworkProbe()
    {
        if (String.IsNullOrEmpty(System.Net.Dns.GetHostName())) throw new Exception("hostname");
        var addresses = System.Net.Dns.GetHostAddresses("localhost");
        if (!Array.Exists(addresses, System.Net.IPAddress.IsLoopback)) throw new Exception("localhost");
    }
    public static void SocketProbe()
    {
        SocketProbeImpl(System.Net.IPAddress.Loopback);
        if (System.Net.Sockets.Socket.OSSupportsIPv6)
            SocketProbeImpl(System.Net.IPAddress.IPv6Loopback);
    }

    static void SocketProbeImpl(System.Net.IPAddress address)
    {
        var ep = new System.Net.IPEndPoint(address, 0);
        using (var listener = new System.Net.Sockets.Socket(address.AddressFamily,
            System.Net.Sockets.SocketType.Stream,System.Net.Sockets.ProtocolType.Tcp))
        using (var client = new System.Net.Sockets.Socket(address.AddressFamily,
            System.Net.Sockets.SocketType.Stream,System.Net.Sockets.ProtocolType.Tcp))
        {
            client.NoDelay = true;
            client.ReceiveTimeout = 2000;
            client.SetSocketOption(System.Net.Sockets.SocketOptionLevel.Socket, System.Net.Sockets.SocketOptionName.KeepAlive, true);
            if (!client.NoDelay || client.ReceiveTimeout < 2000 ||
                (int)client.GetSocketOption(System.Net.Sockets.SocketOptionLevel.Socket, System.Net.Sockets.SocketOptionName.KeepAlive) == 0)
                throw new Exception("TCP socket option round trip");
            listener.Bind(ep);
            listener.Listen(1);
            var connecting=listener.BeginAccept(null,null);
            GC.Collect();
            client.Connect(listener.LocalEndPoint);
            if(!connecting.AsyncWaitHandle.WaitOne(5000)) throw new Exception("accept timeout");
            using (var server = listener.EndAccept(connecting))
            {
                if(server.Poll(1000,System.Net.Sockets.SelectMode.SelectRead))
                    throw new Exception("unexpected readable socket");
                var bytes = new byte[1];
                var receiving=server.BeginReceive(bytes,0,1,System.Net.Sockets.SocketFlags.None,null,null);
                GC.Collect();
                if (client.Send(new byte[]{42}) != 1) throw new Exception("send");
                if(!receiving.AsyncWaitHandle.WaitOne(5000) || server.EndReceive(receiving)!=1 || bytes[0]!=42)
                    throw new Exception("receive");
                client.Shutdown(System.Net.Sockets.SocketShutdown.Send);
                if (server.Receive(bytes) != 0) throw new Exception("EOF");
            }
        }
    }
    public static void DatagramProbe()
    {
        using (var sender=new System.Net.Sockets.Socket(System.Net.Sockets.AddressFamily.InterNetwork,
            System.Net.Sockets.SocketType.Dgram,System.Net.Sockets.ProtocolType.Udp))
        using (var receiver=new System.Net.Sockets.Socket(System.Net.Sockets.AddressFamily.InterNetwork,
            System.Net.Sockets.SocketType.Dgram,System.Net.Sockets.ProtocolType.Udp))
        {
            sender.Bind(new System.Net.IPEndPoint(System.Net.IPAddress.Loopback,0));
            receiver.Bind(new System.Net.IPEndPoint(System.Net.IPAddress.Loopback,0));
            receiver.ReceiveTimeout=5000;
            if(sender.SendTo(new byte[]{19,42},receiver.LocalEndPoint)!=2) throw new Exception("UDP send");
            System.Net.EndPoint origin=new System.Net.IPEndPoint(System.Net.IPAddress.Any,0);
            byte[] bytes=new byte[2];
            if(receiver.ReceiveFrom(bytes,ref origin)!=2 || bytes[0]!=19 || bytes[1]!=42 || !sender.LocalEndPoint.Equals(origin))
                throw new Exception("UDP payload or source");
        }
    }
    public static void HttpProbe() { HttpProbeImpl(false); }
    public static void HttpClientProbe() { HttpProbeImpl(true); }

    static void HttpProbeImpl(bool useHttpClient)
    {
        using (var listener=new System.Net.Sockets.Socket(System.Net.Sockets.AddressFamily.InterNetwork,
            System.Net.Sockets.SocketType.Stream,System.Net.Sockets.ProtocolType.Tcp))
        {
            listener.Bind(new System.Net.IPEndPoint(System.Net.IPAddress.Loopback,0));
            listener.Listen(1);
            int port=((System.Net.IPEndPoint)listener.LocalEndPoint).Port;
            var serving=System.Threading.Tasks.Task.Run(()=>{
                if(!listener.Poll(5000000,System.Net.Sockets.SelectMode.SelectRead)) throw new Exception("HTTP connect timeout");
                using(var client=listener.Accept()){
                    client.ReceiveTimeout=5000;
                    using(var stream=new System.Net.Sockets.NetworkStream(client)){
                        byte[] end={13,10,13,10};
                        int i=0, matched=0;
                        while(i++<16384 && matched<4){
                            int c=stream.ReadByte();
                            if(c<0)throw new Exception("HTTP request EOF");
                            matched=c==end[matched]?matched+1:c==13?1:0;
                        }
                        if(matched!=4)throw new Exception("HTTP headers too large");
                        var response=System.Text.Encoding.ASCII.GetBytes(
                            "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 2\r\n\r\nOK");
                        stream.Write(response,0,response.Length);
                    }
                }
            });
            string address = "http://127.0.0.1:" + port + "/mono";
            if (useHttpClient)
            {
                using (var handler = new System.Net.Http.HttpClientHandler { UseProxy = false })
                using (var client = new System.Net.Http.HttpClient(handler))
                {
                    client.Timeout = TimeSpan.FromSeconds(5);
                    if (client.GetStringAsync(address).GetAwaiter().GetResult() != "OK")
                        throw new Exception("HttpClient response");
                }
            }
            else
            {
                System.Net.WebRequest.DefaultWebProxy = null;
                var request = (System.Net.HttpWebRequest)System.Net.WebRequest.Create(address);
                request.Proxy = null;
                request.Timeout = 5000;
                request.ReadWriteTimeout = 5000;
                using (var response = (System.Net.HttpWebResponse)request.GetResponse())
                using (var reader = new System.IO.StreamReader(response.GetResponseStream()))
                    if (response.StatusCode != System.Net.HttpStatusCode.OK || reader.ReadToEnd() != "OK")
                        throw new Exception("HTTP response");
            }
            if(!serving.Wait(5000))throw new Exception("HTTP server timeout");
        }
    }
    public static void TlsProbe()
    {
        TlsProbeImpl(Environment.GetEnvironmentVariable("LEANCLR_TEST_TLS_PORT"),
            Environment.GetEnvironmentVariable("LEANCLR_TEST_TLS_CERT"));
    }

    static void TlsProbeImpl(string portText, string certPath)
    {
        int port = int.Parse(portText, System.Globalization.CultureInfo.InvariantCulture);
        Console.WriteLine("TLS untrusted certificate");
        CheckTlsAuthentication(port, "localhost", false);
        var old = Mono.Security.Interface.MonoTlsSettings.DefaultSettings;
        var settings = old.Clone();
        var trust = new System.Security.Cryptography.X509Certificates.X509CertificateCollection();
        var certificate = new System.Security.Cryptography.X509Certificates.X509Certificate2(
            System.IO.File.ReadAllBytes(certPath));
        trust.Add(certificate);
        settings.TrustAnchors = trust;
        Mono.Security.Interface.MonoTlsSettings.DefaultSettings = settings;
        try
        {
            using (var handler = new System.Net.Http.HttpClientHandler { UseProxy = false })
            using (var client = new System.Net.Http.HttpClient(handler))
            {
                client.Timeout = TimeSpan.FromSeconds(5);
                var url = "https://localhost:" + port + "/";
                Console.WriteLine("TLS HTTP response");
                if (client.GetStringAsync(url).GetAwaiter().GetResult() != "secure")
                    throw new Exception("HTTPS response");
                using (var cancel = new System.Threading.CancellationTokenSource())
                {
                    Console.WriteLine("TLS HTTP cancellation");
                    cancel.CancelAfter(100);
                    try
                    {
                        using (client.GetAsync(url + "stall", cancel.Token).GetAwaiter().GetResult()) { }
                        throw new Exception("HTTPS request ignored cancellation");
                    }
                    catch (OperationCanceledException) { }
                }
            }

            using (var handler = new System.Net.Http.HttpClientHandler { UseProxy = false })
            using (var client = new System.Net.Http.HttpClient(handler))
            {
                Console.WriteLine("TLS HTTP timeout");
                client.Timeout = TimeSpan.FromMilliseconds(500);
                try
                {
                    using (client.GetAsync("https://localhost:" + port + "/stall").GetAwaiter().GetResult()) { }
                    throw new Exception("HTTPS request ignored timeout");
                }
                catch (OperationCanceledException) { }
                catch (System.Net.Http.HttpRequestException ex)
                {
                    // MonoWebRequestHandler wraps the legacy WebRequest timeout.
                    var timeout = ex.InnerException as System.Net.WebException;
                    if (timeout == null || timeout.Status != System.Net.WebExceptionStatus.Timeout) throw;
                }
            }
            Console.WriteLine("TLS trusted certificate and hostname mismatch");
            CheckTlsAuthentication(port, "localhost", true);
            CheckTlsAuthentication(port, "invalid.test", false);
        }
        finally
        {
            Mono.Security.Interface.MonoTlsSettings.DefaultSettings = old;
            certificate.Dispose();
        }
    }

    static void CheckTlsAuthentication(int port, string hostname, bool trusted)
    {
        using (var tcp = new System.Net.Sockets.TcpClient(System.Net.Sockets.AddressFamily.InterNetwork))
        {
            tcp.Connect(System.Net.IPAddress.Loopback, port);
            tcp.ReceiveTimeout = 5000;
            tcp.SendTimeout = 5000;
            using (var ssl = new System.Net.Security.SslStream(tcp.GetStream()))
            {
                try
                {
                    ssl.AuthenticateAsClient(hostname);
                }
                catch (System.Security.Authentication.AuthenticationException)
                {
                    if (trusted) throw;
                    return;
                }
                if (!trusted || !ssl.IsAuthenticated)
                    throw new Exception("Unexpected certificate validation result for " + hostname);
            }
        }
    }

    public static void CryptoProbe()
    {
        if (Enum.GetName(typeof(Code),Code.High)!="High" || Enum.GetName(typeof(WideCode),WideCode.High)!="High")
            throw new Exception("enum metadata constants");
        byte[] message = System.Text.Encoding.ASCII.GetBytes("abc");
        using (var digest = System.Security.Cryptography.SHA256.Create())
            if (BitConverter.ToString(digest.ComputeHash(message)).Replace("-", "") !=
                "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD") throw new Exception("SHA256");
        using (var auth = new System.Security.Cryptography.HMACSHA256(System.Text.Encoding.ASCII.GetBytes("key")))
            if (BitConverter.ToString(auth.ComputeHash(System.Text.Encoding.ASCII.GetBytes("The quick brown fox jumps over the lazy dog"))).Replace("-", "") !=
                "F7BC83F430538424B13298E6AA6FB143EF4D59A14946175997479DBC2D1A3CD8")
                throw new Exception("HMAC");
        using (var aes = System.Security.Cryptography.Aes.Create())
        {
            aes.Mode = System.Security.Cryptography.CipherMode.ECB;
            aes.Padding = System.Security.Cryptography.PaddingMode.None;
            using (var encryptor = aes.CreateEncryptor(new byte[16], new byte[16]))
                if (BitConverter.ToString(encryptor.TransformFinalBlock(new byte[16],0,16)).Replace("-", "") !=
                    "66E94BD4EF8A2C3B884CFA59CA342B2E")
                    throw new Exception("AES128");
        }
        var bytes = new byte[32];
        using (var rng = System.Security.Cryptography.RandomNumberGenerator.Create())
        {
            rng.GetNonZeroBytes(bytes);
            if (Array.IndexOf(bytes, (byte)0) >= 0) throw new Exception("random");
        }
    }
    static int EmitConstant()
    {
        var method=new System.Reflection.Emit.DynamicMethod("ReturnConstant",typeof(int),Type.EmptyTypes);
        var generator=method.GetILGenerator();
        generator.Emit(System.Reflection.Emit.OpCodes.Ldc_I4,42);
        generator.Emit(System.Reflection.Emit.OpCodes.Ret);
        return ((Func<int>)method.CreateDelegate(typeof(Func<int>)))();
    }
    public static void EmitDifference()
    {
        try { EmitConstant(); }
        catch (NotSupportedException) { return; }
        catch (TypeInitializationException error)
        {
            if (error.InnerException is NotSupportedException) return;
            throw;
        }
        throw new Exception("Reflection.Emit difference changed");
    }
    public static void PlatformProbe()
    {
        using (var self=System.Diagnostics.Process.GetCurrentProcess())
            if(self.Id<=0 || self.WorkingSet64<0 || self.PeakWorkingSet64<0) throw new Exception();
        const string name = "LEANCLR_M3_ENV_CHECK";
        string old = Environment.GetEnvironmentVariable(name);
        try
        {
            Environment.SetEnvironmentVariable(name, "v\u4e2d");
            if (Environment.GetEnvironmentVariable(name) != "v\u4e2d") throw new Exception();
            Environment.SetEnvironmentVariable(name, null);
            if (Environment.GetEnvironmentVariable(name) != null || Environment.ProcessorCount <= 0 ||
                Environment.OSVersion.Version.Major <= 0 || String.IsNullOrEmpty(Environment.MachineName)) throw new Exception();
        }
        finally { Environment.SetEnvironmentVariable(name, old); }
    }
    sealed class ReflectionBox<T>
    {
        public ReflectionBox(T value) { Value = value; }
        public T Value;
        public U Echo<U>(U value) { return value; }
    }

    public static void GenericBclProbe()
    {
        var open = typeof(ReflectionBox<>);
        var closed = typeof(ReflectionBox<int>);
        var constructor = System.Reflection.Emit.TypeBuilder.GetConstructor(closed, open.GetConstructors()[0]);
        var value = (ReflectionBox<int>)constructor.Invoke(new object[] { 42 });
        if (constructor.DeclaringType != closed || value.Value != 42)
            throw new Exception("generic constructor mapping");

        var echo = open.GetMethod("Echo").MakeGenericMethod(typeof(string));
        var mapped = (System.Reflection.MethodInfo)System.Reflection.MethodBase.GetMethodFromHandle(echo.MethodHandle, closed.TypeHandle);
        if (mapped.DeclaringType != closed || mapped.GetGenericArguments()[0] != typeof(string) ||
            (string)mapped.Invoke(value, new object[] { "mapped" }) != "mapped")
            throw new Exception("generic method mapping");

        var array = new System.Collections.Generic.KeyValuePair<int, string>[1];
        System.Collections.Generic.IList<System.Collections.Generic.KeyValuePair<int, string>> list = array;
        list[0] = new System.Collections.Generic.KeyValuePair<int, string>(42, "array");
        if (list[0].Key != 42 || list[0].Value != "array")
            throw new Exception("generic array list value");
    }

    public static void FileProbe()
    {
        if (!System.IO.Path.IsPathRooted("/test")) throw new Exception("root separator " + System.IO.Path.DirectorySeparatorChar);
        var full = System.IO.Path.GetFullPath("leanclr-name/data.txt");
        if(!System.IO.Path.IsPathRooted(full) || System.IO.Path.GetFullPath(full)!=full) throw new Exception("double root "+full);
        string dir = "leanclr-" + Guid.NewGuid().ToString("N");
        System.IO.Directory.CreateDirectory(dir);
        string path = System.IO.Path.Combine(dir, "data.txt");
        if (!System.IO.Directory.Exists(dir)) throw new Exception("missing after create: " + dir);
        {
            System.IO.File.WriteAllText(path, "test");
            if (!System.IO.File.Exists(path) || System.IO.File.ReadAllText(path) != "test" ||
                System.IO.Directory.GetFiles(dir).Length != 1) throw new Exception();
        }
        using (var stream = new System.IO.FileStream(path, System.IO.FileMode.Open, System.IO.FileAccess.ReadWrite, System.IO.FileShare.Read))
        {
            stream.Position = 1;
            stream.SetLength(2);
            if (stream.Length != 2 || stream.Position != 1)
                throw new Exception("FileStream truncate or position");
            stream.SetLength(6);
            stream.Position = 2;
            if (stream.ReadByte() != 0)
                throw new Exception("FileStream extend and zero-fill");
            stream.Position = 0;
            stream.WriteByte(42);
            stream.Flush(true);
            using (var observer = new System.IO.FileStream(path, System.IO.FileMode.Open, System.IO.FileAccess.Read, System.IO.FileShare.ReadWrite))
                if (observer.Length != 6 || observer.ReadByte() != 42)
                    throw new Exception("FileStream flush visibility");
        }
        var replacement = System.IO.Path.Combine(dir, "replacement.txt");
        var backup = System.IO.Path.Combine(dir, "backup.txt");
        System.IO.File.WriteAllText(path, "previous");
        System.IO.File.WriteAllText(replacement, "next");
        System.IO.File.Replace(replacement, path, backup);
        if (System.IO.File.Exists(replacement) || System.IO.File.ReadAllText(path) != "next" ||
            System.IO.File.ReadAllText(backup) != "previous")
            throw new Exception("File.Replace contents or backup");

        var modified = new DateTime(2024, 6, 1, 12, 30, 0, DateTimeKind.Utc);
        System.IO.File.SetLastWriteTimeUtc(path, modified);
        if (System.IO.File.GetLastWriteTimeUtc(path) != modified)
            throw new Exception("File last write time");
        System.IO.File.Delete(backup);
        System.IO.File.Delete(path);
        System.IO.File.Delete(path);
        System.IO.Directory.Delete(dir);
        if(System.IO.Directory.Exists(dir)) throw new Exception("directory not removed");
    }
    static async System.Threading.Tasks.Task<int> Resume(int x)
    {
        await System.Threading.Tasks.Task.Delay(10).ConfigureAwait(false);
        return x + 1;
    }
    public static void Services()
    {
        System.Threading.Tasks.Task<int>[] batch=new System.Threading.Tasks.Task<int>[8];
        for(int i=0;i<batch.Length;++i) batch[i]=Resume(i);
        GC.Collect();
        var all=System.Threading.Tasks.Task.WhenAll(batch);
        if(!all.Wait(5000)) throw new Exception("async timeout");
        for(int i=0;i<batch.Length;++i) if(all.Result[i]!=i+1) throw new Exception("async result");
        using(var m = new System.Threading.Mutex(true))
        using(var s = new System.Threading.Semaphore(0, 2))
        {
            if(!m.WaitOne(0) || s.WaitOne(1)) throw new Exception();
            m.ReleaseMutex();
            m.ReleaseMutex();
            if(s.Release(2)!=0 || !System.Threading.WaitHandle.WaitAll(new System.Threading.WaitHandle[]{m,s},0)) throw new Exception();
            m.ReleaseMutex();
            if(!s.WaitOne(0) || s.WaitOne(0)) throw new Exception();
        }
        var fault=System.Threading.Tasks.Task.Run((Action)(()=>{throw new InvalidOperationException();}));
        try { fault.Wait(5000); throw new Exception("missing exception"); }
        catch(AggregateException e) { if(!(e.InnerException is InvalidOperationException)) throw; }

        using (var signal = new System.Threading.ManualResetEvent(false))
        using (var timer = new System.Threading.Timer(_ => signal.Set(), null, -1, -1))
        {
            if (signal.WaitOne(2) || !timer.Change(5, -1) || !signal.WaitOne(5000)) throw new Exception();
        }
        using (var done = new System.Threading.ManualResetEvent(false))
        {
            var counter = new int[1];
            using (var periodic = new System.Threading.Timer(_ => System.Threading.Interlocked.Increment(ref counter[0]), null, 1, 5))
            {
                int start = Environment.TickCount;
                while (System.Threading.Interlocked.CompareExchange(ref counter[0], 0, 0) < 2)
                {
                    if (unchecked(Environment.TickCount - start) > 5000) throw new Exception("periodic timeout");
                    System.Threading.Thread.Sleep(1);
                }
                if (!periodic.Dispose(done) || !done.WaitOne(5000)) throw new Exception("dispose notification");
            }
        }
        using (var cancel = new System.Threading.CancellationTokenSource())
        {
            var delayed = System.Threading.Tasks.Task.Delay(60000, cancel.Token);
            cancel.Cancel();
            if (!delayed.IsCanceled) throw new Exception();
        }
        if (!System.Threading.Tasks.Task.Delay(5).Wait(5000)) throw new Exception();
        var work = System.Threading.Tasks.Task.Run(() => System.Threading.Thread.CurrentThread.IsThreadPoolThread ? 42 : -1);
        if (!work.Wait(5000) || work.Result != 42) throw new Exception();
    }
    sealed class GcNode { public object Value; public object Reflected; public GcNode Child; }
    static GcNode gcNode;
    static Leaf[] gcArray;
    static Pair[] gcPairs;
    static int revision;
    static void ChangeSlot(ref object dest, int n) { dest=new Leaf {Value=n}; }
    public static void PrepareSlices()
    {
        gcNode=new GcNode();
        gcArray=new Leaf[2048];
        gcPairs=new Pair[129];
        revision=0;
        PrepareWeak();
    }
    public static Leaf[] NativeGcTarget() { return gcArray; }
    public static Leaf NativeGcValue() { return new Leaf {Value=revision}; }
    public static void MutateSlice()
    {
        ++revision;
        typeof(GcNode).GetField("Reflected").SetValue(gcNode,new Leaf {Value=revision});
        gcArray[0]=new Leaf { Value=revision };
        ChangeSlot(ref gcPairs[0].Ref,revision);
        Array.Copy(gcPairs,0,gcPairs,128,1);
        gcPairs[0]=default(Pair);
        System.Threading.Interlocked.Exchange(ref gcNode.Value,new Leaf { Value=revision });
        if(revision==3) gcNode.Child=new GcNode { Value=new Leaf { Value=71 } };
    }
    static int committed;
    public static void SnapshotCommit()
    {
        committed=revision;
        gcPairs[1].Ref=gcArray[0];
        gcPairs[2].Ref=gcArray[123];
        gcPairs[3].Ref=gcNode.Reflected;
        gcPairs[4].Ref=gcNode.Value;
        gcPairs[5].Ref=gcPairs[128].Ref;
    }
    public static void VerifySlices()
    {
        for(int i=1;i<=5;i++)
            if(((Leaf)gcPairs[i].Ref).Value!=committed) throw new Exception("lost a committed edge");
        if(revision<3 || gcArray[0].Value!=revision || gcArray[123].Value!=revision || ((Leaf)gcNode.Reflected).Value!=revision ||
           ((Leaf)gcNode.Value).Value!=revision || ((Leaf)gcPairs[128].Ref).Value!=revision ||
           ((Leaf)gcNode.Child.Value).Value!=71) throw new Exception();
        CheckWeak();
    }
    public static void PrepareGcBench()
    {
        gcArray=new Leaf[131072];
        for(int i=0;i<gcArray.Length;i++)gcArray[i]=new Leaf {Value=i};
        revision=0;
    }
    public static void GcBenchBatch()
    {
        for(int i=0;i<32;i++){
            int index=(revision++ * 17) & (gcArray.Length-1);
            gcArray[index]=new Leaf{Value=gcArray[index].Value+1};
        }
    }
    public static void VerifyGcBench()
    {
        long sum=0;
        for(int i=0;i<gcArray.Length;i++)sum+=gcArray[i].Value-i;
        if(sum!=revision)throw new Exception();
    }
    public static void Graph()
    {
        if (Snapshot(17, 10) != 98) throw new Exception();
        common = new Link { Values = new int[2] };
        if (common.Accumulate(new double[] { 1.25, 3.5 }) != 4.75) throw new Exception();
        var worker = new System.Threading.Thread(OtherWalker);
        worker.Start();
        if (Walk(new Link { Next = common }, 0, 20000) != 19999 ||
            !worker.Join(5000) || common.Values[1] != 19999) throw new Exception();
        try { HeapKernel(new Leaf(), new int[0], 1); throw new Exception(); }
        catch (IndexOutOfRangeException) {}
        try { Walk(new Link(), 0, 1); throw new Exception(); }
        catch (NullReferenceException) {}
    }
    public static int Compute(int count)
    {
        int x = 1;
        for (int i = 0; i < count; i++) x = (x ^ (x >> 5)) + (i & 31);
        return x;
    }
    static ConditionalWeakTable<object, object> table;
    static object key;
    static WeakReference dead;
    public static void PrepareWeak()
    {
        table = new ConditionalWeakTable<object, object>();
        key = new object();
        var next = new object();
        table.Add(key, next);
        table.Add(next, new Leaf { Value = 68 });
        var cycle = new object();
        table.Add(cycle, new object[] { cycle });
        dead = new WeakReference(cycle);
    }
    public static void CheckWeak()
    {
        object next, value;
        if (dead.IsAlive || !table.TryGetValue(key, out next) ||
            !table.TryGetValue(next, out value) || ((Leaf)value).Value != 68) throw new Exception();
    }
    static int initialized, total;
    static volatile int go;
    static class Slow
    {
        public static int Value;
        static Slow() { initialized++; System.Threading.Thread.Sleep(2); Value = 123; }
    }
    static void Contend(object arg)
    {
        while (go == 0) {}
        if (Slow.Value != 123) throw new Exception();
        local = new Leaf { Value = (int)arg };
        for (int i = 0; i < 16; i++)
        {
            System.Threading.Interlocked.Increment(ref total);
            try { throw new InvalidOperationException(); }
            catch (InvalidOperationException)
            {
                if ((i & 3) == 0) GC.Collect();
                if (local.Value != (int)arg) throw new Exception();
            }
        }
    }
    public static void Stress()
    {
        var threads = new System.Threading.Thread[4];
        for (int i = 0; i < threads.Length; i++)
        {
            threads[i] = new System.Threading.Thread(Contend);
            threads[i].Start(i);
        }
        System.Threading.Thread.Sleep(1);
        if (threads[0].Join(0)) throw new Exception();
        go = 1;
        foreach (var t in threads) if (!t.Join(5000)) throw new Exception();
        if (initialized != 1 || total != 64) throw new Exception();
        int before = GC.CollectionCount(0);
        for (int i = 0; i < 600; ++i) key = new byte[2048];
        if (GC.CollectionCount(0) <= before) throw new Exception();
    }
    static System.Threading.AutoResetEvent signal;
    static void SetEvent() { GC.Collect(); signal.Set(); }
    public static void Events()
    {
        signal = new System.Threading.AutoResetEvent(false);
        var manual = new System.Threading.ManualResetEvent(true);
        var t = new System.Threading.Thread(SetEvent);
        t.Start();
        if (!System.Threading.WaitHandle.WaitAll(new System.Threading.WaitHandle[] { manual, signal }, 5000) ||
            signal.WaitOne(0) || !manual.WaitOne(0) || !t.Join(5000)) throw new Exception();
        manual.Close();
        signal.Close();
    }
    static volatile int phase;
    static void CollectWhileSpinning()
    {
        while (phase == 0) {}
        GC.Collect();
        phase = 2;
    }
    public static void SpinProbe()
    {
        var t = new System.Threading.Thread(CollectWhileSpinning);
        t.Start();
        var live = new Leaf { Value = 98 };
        phase = 1;
        while (phase != 2) {}
        if (live.Value != 98 || !t.Join(5000)) throw new Exception();
    }
    public static void PrepareLiveSet()
    {
        var roots = new Leaf[10000];
        for (int i = 0; i < roots.Length; ++i) roots[i] = new Leaf { Value = i };
        key = roots;
    }
    public static void LockErrors()
    {
        int n = int.MaxValue;
        long m = long.MinValue;
        if (System.Threading.Interlocked.Increment(ref n) != int.MinValue ||
            System.Threading.Interlocked.Decrement(ref m) != long.MaxValue) throw new Exception();
        System.Threading.Thread.MemoryBarrier();
        try { System.Threading.Monitor.Exit(gate); throw new Exception(); }
        catch (System.Threading.SynchronizationLockException) {}
        var t = new System.Threading.Thread(Worker);
        try { t.Join(0); throw new Exception(); }
        catch (System.Threading.ThreadStateException) {}
        lock (gate) lock (gate)
        {
            if (System.Threading.Monitor.Wait(gate, 0)) throw new Exception();
        }
    }
    [MethodImpl(MethodImplOptions.InternalCall)]
    static extern void NativeCallback();
    public static void CallbackProbe()
    {
        var live = new Leaf { Value = 73 };
        NativeCallback();
        if (live.Value != 73) throw new Exception();
    }
    static int ready;
    public static void ThreadProbe()
    {
        local = new Leaf { Value = 37 };
        var onlyOnStack = new Leaf { Value = 51 };
        Threads();
        if (local.Value != 37 || onlyOnStack.Value != 51) throw new Exception();
    }
    static void Worker()
    {
        if (local != null) throw new System.Exception();
        local = new Leaf { Value = 19 };
        lock (gate) { ready = 1; System.Threading.Monitor.Pulse(gate); }
        System.GC.Collect();
    }
    public static void Threads()
    {
        local = new Leaf { Value = 37 };
        var survivor = new Leaf { Value = 42 };
        var t = new System.Threading.Thread(Worker);
        lock (gate)
        {
            ready = 0;
            t.Start();
            while (ready == 0)
                if (!System.Threading.Monitor.Wait(gate, 5000)) throw new System.Exception();
        }
        if (!t.Join(5000) || local.Value != 37 || survivor.Value != 42) throw new System.Exception();
    }
    public class Base { public int Value; public virtual int Add(int x) { return Value + x; } }
    public class Middle : Base { }
    public sealed class Leaf : Middle { public override int Add(int x) { return Value + x + 1; } }
    public sealed class Unrelated { }
    public sealed class Finalized { public static int Count; ~Finalized() { ++Count; } }
    public struct Pair { public long A, B; public object Ref; }
    public interface ICounter { int Add(int x); }
    public struct Counter : ICounter { public int Value; public int Add(int x) { return Value += x; } }
    public enum Code { High = unchecked((int)0xFEDCBA98) }
    public enum WideCode : long { High = unchecked((long)0xFEDCBA9876543210UL) }
    public interface IOut<out T> { T Read(); }
    public sealed class Reader : IOut<string> { public string Read() { return "ok"; } }
    public sealed class Holder<T> { public T Value; public T Read() { return Value; } }
    public static class Delayed
    {
        static readonly int Value;
        static Delayed() { Value = 41; Log += 100; }
        public static int Read() { return Value; }
    }
    public static class Failed
    {
        static Failed() { throw new ArgumentException(); }
        public static int Read() { return 0; }
    }
    public delegate int RefCall(ref int x, out int y);
    static int Log;
    static object Root;
    static void Check(bool ok, [CallerLineNumber] int line = 0) { if (!ok) throw new Exception("hotspot boundary assertion line " + line); }
    [MethodImpl(MethodImplOptions.NoInlining)] static Base CastBase(object x) { return (Base)x; }
    [MethodImpl(MethodImplOptions.NoInlining)] static Leaf CastLeaf(object x) { return (Leaf)x; }
    [MethodImpl(MethodImplOptions.NoInlining)] static bool IsLeaf(object x) { return x is Leaf; }
    [MethodImpl(MethodImplOptions.NoInlining)] static T CastGeneric<T>(object x) { return (T)x; }
    [MethodImpl(MethodImplOptions.NoInlining)] public static int StaticStep(int x) { return x + 7; }
    [MethodImpl(MethodImplOptions.NoInlining)] public static T Identity<T>(T x) { return x; }
    [MethodImpl(MethodImplOptions.NoInlining)] public static long Wide(long x) { return unchecked(x ^ long.MinValue); }
    [MethodImpl(MethodImplOptions.NoInlining)] public static double Double(double x) { return x + 0.25; }
    [MethodImpl(MethodImplOptions.NoInlining)] public static Pair Large(Pair x) { x.A += x.B; return x; }
    [MethodImpl(MethodImplOptions.NoInlining)] public static Code EnumReturn() { return Code.High; }
    [MethodImpl(MethodImplOptions.NoInlining)] public static int IntReturn() { return unchecked((int)0xFEDCBA98); }
    [MethodImpl(MethodImplOptions.NoInlining)] public static WideCode WideEnumReturn() { return WideCode.High; }
    [MethodImpl(MethodImplOptions.NoInlining)] public static long WideIntReturn() { return unchecked((long)0xFEDCBA9876543210UL); }
    [MethodImpl(MethodImplOptions.NoInlining)] public static string ReferenceReturn() { return "ok"; }
    [MethodImpl(MethodImplOptions.NoInlining)] public static void VoidCall() { Log += 1; }
    [MethodImpl(MethodImplOptions.NoInlining)] public static int RefStep(ref int x, out int y) { y = ++x; return y + 1; }
    [MethodImpl(MethodImplOptions.NoInlining)] public static int StaticInterpreted(int x) { return x * 3; }
    public static int Bound(object target, int x) { return x + (target == null ? 2 : ((Base)target).Value); }
    static int First(int x) { Log = Log * 10 + 1; return x + 1; }
    static int Last(int x) { Log = Log * 10 + 2; return x + 2; }
    static int Fail(int x) { throw new ArgumentException(); }
    static int Reenter(int x) { Func<int, int> f = StaticStep; return f(x) + 1; }
    public static int Throws(int x) { if (x < 0) throw new ArgumentException(); return x; }
    [MethodImpl(MethodImplOptions.NoInlining)] static T[] New<T>(int length) { return new T[length]; }

    static bool NullTest<T>(T value) { return value == null; }
    static Type TypeOf<T>() { return typeof(T); }
    static bool SurvivesCollection(Leaf value, Type type)
    {
        GC.Collect();
        return value.Value == 41 && object.ReferenceEquals(type, TypeOf<Holder<Leaf>[]>());
    }

    public static int Casts()
    {
        Check(SurvivesCollection(new Leaf { Value = 41 }, typeof(Holder<Leaf>[])));
        Check(!NullTest(new Pair { Ref = new object() }) && !NullTest(Code.High));
        Check(NullTest<int?>(null) && !NullTest<int?>(0) && NullTest<string>(null) && !NullTest("ok"));
        object leaf = new Leaf { Value = 13 }, middle = new Middle();
        Check(CastBase(leaf).Value == 13 && CastLeaf(leaf).Value == 13 && IsLeaf(leaf));
        Check(CastBase(middle) != null && !IsLeaf(middle));
        Check(CastBase(null) == null && CastLeaf(null) == null && !IsLeaf(null));
        IOut<object> variant = (IOut<object>)(object)new Reader(); Check((string)variant.Read() == "ok");
        object array = new string[] { "ok" }; Check(((object[])array)[0].Equals("ok"));
        Check(CastGeneric<string>("ok") == "ok" && CastGeneric<Base>(leaf).Value == 13);
        Check(CastGeneric<int>(17) == 17 && CastGeneric<int?>(null) == null && CastGeneric<int?>(17) == 17);
        Check(CastGeneric<Holder<string>>(new Holder<string> { Value = "value" }).Value == "value");
        return 0;
    }

    public static int Delegates()
    {
        Log = 0; Func<int> delayed = Delayed.Read; Check(Log == 0); Check(delayed() == 41 && Log == 100);
        Func<int, int> f = StaticStep; Check(f(3) == 10);
        Base instance = new Leaf { Value = 13 }; f = instance.Add; Check(f(3) == 17);
        f = StaticInterpreted; Check(f(3) == 9);
        Func<int, int> generic = Identity<int>; Check(generic(int.MinValue) == int.MinValue);
        Func<string, string> refGeneric = Identity<string>; Check(refGeneric("value") == "value");
        Func<string> closedGeneric = new Holder<string> { Value = "ok" }.Read; Check(closedGeneric() == "ok");
        Func<long, long> wide = Wide; Check(wide(0x123456789ABCDEF) == unchecked(0x123456789ABCDEF ^ long.MinValue));
        Func<double, double> fp = Double; Check(fp(0.5) == 0.75);
        Func<Pair, Pair> large = Large; Pair p = large(new Pair { A = 17, B = 19, Ref = instance }); Check(p.A == 36 && object.ReferenceEquals(p.Ref, instance));
        Func<Code> code = EnumReturn; Check(code() == Code.High);
        Func<object> reference = ReferenceReturn; Check((string)reference() == "ok");
        Action action = VoidCall; Log = 0; action(); Check(Log == 1);
        RefCall byref = RefStep; int x = 7, y; Check(byref(ref x, out y) == 9 && x == 8 && y == 8);
        ICounter boxedCounter = new Counter { Value = 4 }; Check(boxedCounter.Add(3) == 7);
        Counter counter = new Counter { Value = 7 }; f = counter.Add; Check(f(2) == 9 && f(2) == 11);
        Func<int, int> chain = First; chain += Last; Log = 0; Check(chain(7) == 9 && Log == 12);
        f = Reenter; Check(f(3) == 11);
        f = Throws; Check(f(17) == 17);
        var boundMethod = typeof(HotspotFixtures).GetMethod("Bound");
        f = (Func<int, int>)Delegate.CreateDelegate(typeof(Func<int, int>), instance, boundMethod); Check(f(3) == 16);
        f = (Func<int, int>)Delegate.CreateDelegate(typeof(Func<int, int>), null, boundMethod); Check(f(3) == 5);
        var openMethod = typeof(Base).GetMethod("Add");
        var open = (Func<Base, int, int>)Delegate.CreateDelegate(typeof(Func<Base, int, int>), openMethod);
        Check(open(instance, 3) == 17);
        return 0;
    }

    public static int Arrays()
    {
        foreach (int n in new int[] { 0, 1, 15, 16, 17, 1024 })
        {
            int[] a = New<int>(n); object[] refs = New<object>(n); Pair[] pairs = New<Pair>(n);
            Check(a.Length == n && refs.Length == n && pairs.Length == n);
            for (int i = 0; i < n; ++i) Check(a[i] == 0 && refs[i] == null && pairs[i].A == 0 && pairs[i].B == 0 && pairs[i].Ref == null);
            if (n > 0) { refs[n - 1] = Root = new Base { Value = n }; pairs[n - 1].Ref = refs[n - 1]; Check(object.ReferenceEquals(pairs[n - 1].Ref, Root)); }
        }
        Check(!object.ReferenceEquals(New<int>(0), New<int>(0)));
        Check(New<int>(3).Length == 3);
        // Distinct closed instantiations must never reuse another T's layout.
        string[] s = New<string>(7); object[] o = New<object>(11); long[] l = New<long>(13); byte[] b = New<byte>(19);
        Check(s.Length == 7 && o.Length == 11 && l.Length == 13 && b.Length == 19);
        Check(s.GetType() == typeof(string[]) && o.GetType() == typeof(object[]) && l.GetType() == typeof(long[]) && b.GetType() == typeof(byte[]));
        s[6] = "last"; l[12] = long.MinValue; b[18] = 255; Check(s[6] == "last" && l[12] == long.MinValue && b[18] == 255);
        return 0;
    }

    public static Func<Code> GetEnumDelegate() { return EnumReturn; }
    public static Func<int> GetIntDelegate() { return IntReturn; }
    public static int CallEnum(Func<Code> f) { return unchecked((int)f()); }
    public static int CallInt(Func<int> f) { return f(); }
    public static Func<WideCode> GetWideEnumDelegate() { return WideEnumReturn; }
    public static Func<long> GetWideIntDelegate() { return WideIntReturn; }
    public static long CallWideEnum(Func<WideCode> f) { return unchecked((long)f()); }
    public static long CallWideInt(Func<long> f) { return f(); }

    public static int PrepareGC()
    {
        Pair[] pairs = New<Pair>(17);
        pairs[16] = new Pair { A = 123, B = 456, Ref = new Leaf { Value = 77 } };
        Root = pairs;
        return 0;
    }
    public static int VerifyGC()
    {
        Pair[] pairs = (Pair[])Root;
        Check(pairs.Length == 17 && pairs[16].A == 123 && pairs[16].B == 456 && ((Leaf)pairs[16].Ref).Value == 77);
        return 0;
    }
    public static int ReleaseGC() { Root = null; return 0; }
    public static int PrepareFinalizerArray()
    {
        Finalized.Count = 0;
        Finalized[] values = New<Finalized>(3);
        values[1] = new Finalized();
        Root = values;
        return 0;
    }
    public static int VerifyFinalizerAlive() { Check(Finalized.Count == 0 && ((Finalized[])Root)[1] != null); return 0; }
    public static int VerifyFinalizerReleased() { Check(Finalized.Count == 1); return 0; }

    [MethodImpl(MethodImplOptions.NoInlining)] static int Invoke(Func<int, int> f, int x) { return f(x); }
    public static int Errors()
    {
        try
        {
            Check(object.ReferenceEquals(typeof(Holder<int>), TypeOf<Holder<int>>()));
            if (!NullTest(Throws(-1))) return 10;
        }
        catch (ArgumentException) { }
        Func<int> failed = Failed.Read;
        try { failed(); return 8; } catch (TypeInitializationException) { }
        try { failed(); return 9; } catch (TypeInitializationException) { }
        try { CastBase(new Unrelated()); return 1; } catch (InvalidCastException) { }
        try { CastLeaf(new Middle()); return 2; } catch (InvalidCastException) { }
        try { CastGeneric<string>(17); return 3; } catch (InvalidCastException) { }
        Func<int, int> chain = First; chain += Fail; chain += Last; Log = 0;
        try { Invoke(chain, 1); return 4; } catch (ArgumentException) { Check(Log == 1); }
        try { Invoke(Throws, -1); return 5; } catch (ArgumentException) { }
        try { Invoke(null, 1); return 6; } catch (NullReferenceException) { }
        try { New<int>(-1); return 7; } catch (OverflowException) { }
        Check(New<int>(3).Length == 3 && Invoke(StaticStep, 1) == 8);
        return 0;
    }

    public static int Main(string[] args) {
        if (args.Length == 1 && args[0] == "filters")
        {
            ExceptionFilterProbe();
            return 0;
        }
        if (args.Length == 3 && args[0] == "tls")
        {
            TlsProbeImpl(args[1], args[2]);
            Console.WriteLine("Mono TLS contracts passed");
            return 0;
        }
        if(args.Length==1 && args[0]=="services"){
            Services(); AsyncDelegateProbe(); ExceptionFilterProbeImpl(false); NestedCatchLeaveProbe(); CultureProbe(); PlatformProbe(); GenericBclProbe(); FileProbe(); CompressionProbe(); NetworkProbe(); SocketProbe(); DatagramProbe(); CryptoProbe(); HttpProbe(); HttpClientProbe();
            if(EmitConstant()!=42)throw new Exception("Mono Reflection.Emit");
            Console.WriteLine("Mono service contracts passed (including Reflection.Emit reference)");
            return 0;
        }
        int r = Casts() | Delegates() | Arrays() | Errors(); Console.WriteLine(r); return r; }
}
