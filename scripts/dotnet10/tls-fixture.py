"""Run one managed TLS contract against ephemeral loopback servers and a private test CA."""
from contextlib import ExitStack
import os
from pathlib import Path
import shutil
import socketserver
import ssl
import subprocess
import sys
import tempfile
import threading


def certificates(path):
    openssl = shutil.which("openssl") or str(Path(os.environ.get("ProgramFiles", "")) / "Git/usr/bin/openssl.exe")

    (path / "req.cnf").write_text("[req]\ndistinguished_name=dn\n[dn]\n")

    def run(*args):
        result = subprocess.run([openssl, *args], cwd=path, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
        if result.returncode:
            raise RuntimeError(result.stderr)

    run("req", "-config", "req.cnf", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1", "-sha256",
        "-subj", "/CN=LeanCLR contract CA", "-addext", "basicConstraints=critical,CA:TRUE",
        "-addext", "keyUsage=critical,keyCertSign,cRLSign", "-keyout", "ca.key", "-out", "ca.pem")
    run("x509", "-in", "ca.pem", "-outform", "DER", "-out", "ca.der")
    for serial, (name, san) in enumerate([("valid", "IP:127.0.0.1"), ("wrong", "DNS:wrong.invalid")], 1):
        (path / "server.ext").write_text("subjectAltName=" + san + "\nextendedKeyUsage=serverAuth\nbasicConstraints=CA:FALSE\n")
        run("req", "-config", "req.cnf", "-new", "-newkey", "rsa:2048", "-nodes", "-subj", "/CN=" + name, "-keyout", name + ".key", "-out", name + ".csr")
        run("x509", "-req", "-in", name + ".csr", "-CA", "ca.pem", "-CAkey", "ca.key", "-set_serial", str(serial),
            "-days", "1", "-sha256", "-extfile", "server.ext", "-out", name + ".pem")


class Endpoint(socketserver.ThreadingTCPServer):
    daemon_threads = True


def serve(stack, context, markers=None):
    lock = threading.Lock()
    started = 0
    class Handler(socketserver.BaseRequestHandler):
        def handle(self):
            self.request.settimeout(8)
            try:
                if context is None:
                    nonlocal started
                    if not self.request.recv(4096):
                        return
                    with lock:
                        started += 1
                        request_id = started
                    (markers / f"hello-{request_id}").touch()
                    try:
                        while self.request.recv(4096):
                            pass
                    except (ConnectionResetError, ConnectionAbortedError):
                        pass
                    (markers / f"closed-{request_id}").touch()
                    return
                with context.wrap_socket(self.request, server_side=True) as stream:
                    request = b""
                    while b"\r\n\r\n" not in request and len(request) < 16384:
                        chunk = stream.recv(4096)
                        if not chunk:
                            return
                        request += chunk
                    stream.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok")
            except OSError:
                # The negative cases deliberately abort the handshake.
                pass

    server = stack.enter_context(Endpoint(("127.0.0.1", 0), Handler))
    thread = threading.Thread(target=server.serve_forever, args=(0.05,), daemon=True)
    thread.start()
    stack.callback(thread.join)
    stack.callback(server.shutdown)
    return "https://127.0.0.1:" + str(server.server_address[1]) + "/"


def main():
    with tempfile.TemporaryDirectory(prefix="leanclr-tls-") as temp, ExitStack() as stack:
        path = Path(temp)
        certificates(path)
        env = dict(os.environ, LEANCLR_TLS_CA=str(path / "ca.der"))
        if sys.platform.startswith("linux"):
            # Exercise the directory store even on a fresh runner. Keep the test CA
            # outside the default trust store so the untrusted-issuer case stays independent.
            home = path / "home"
            stores = home / ".dotnet/corefx/cryptography/x509stores"
            for name in ("ca", "my", "root"):
                (stores / name).mkdir(parents=True)
            env["HOME"] = str(home)
        for name in ("valid", "wrong"):
            ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            ctx.load_cert_chain(path / (name + ".pem"), path / (name + ".key"))
            env["LEANCLR_TLS_" + name.upper()] = serve(stack, ctx)
        env["LEANCLR_TLS_STALL"] = serve(stack, None, path)
        env["LEANCLR_TLS_MARKERS"] = str(path)
        return subprocess.run(sys.argv[1:], env=env, timeout=30).returncode


if __name__ == "__main__":
    sys.exit(main())
