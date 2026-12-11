"""Compare Mono and LeanCLR HTTPS against a private loopback TLS endpoint."""
import argparse
import http.server
import os
from pathlib import Path
import ssl
import subprocess
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parents[2]


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path.endswith('/stall'):
            time.sleep(2)
        try:
            self.send_response(200)
            self.send_header('Content-Length', '6')
            self.end_headers()
            self.wfile.write(b'secure')
        except (ConnectionError, ssl.SSLError):
            pass

    def log_message(self, *args):
        pass


class TlsServer(http.server.ThreadingHTTPServer):
    def __init__(self, context):
        self.context = context
        super().__init__(('127.0.0.1', 0), Handler)

    def get_request(self):
        client, address = super().get_request()
        client.settimeout(5)
        try:
            return self.context.wrap_socket(client, server_side=True), address
        except OSError:
            client.close()
            raise


def logged(command, log, env):
    with log.open('wb') as output:
        result = subprocess.run(command, cwd=ROOT, env=env, stdout=output, stderr=subprocess.STDOUT, timeout=90)
    if result.returncode:
        raise RuntimeError(f'{log}\n{log.read_text(encoding="utf-8", errors="replace")[-7000:]}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--library', type=Path, required=True)
    args = parser.parse_args()
    library = args.library.resolve(strict=True)
    out = ROOT / 'out/aot-hotspots'
    with tempfile.TemporaryDirectory(prefix='tls-', dir=out) as temporary:
        fixture = Path(temporary)
        key = fixture / 'server.key'
        pem = fixture / 'server.pem'
        request = fixture / 'server.csr'
        ca_key = fixture / 'ca.key'
        ca_pem = fixture / 'ca.pem'
        der = fixture / 'ca.der'
        extensions = fixture / 'server.ext'
        extensions.write_text('basicConstraints=critical,CA:FALSE\n'
                              'keyUsage=critical,digitalSignature,keyEncipherment\n'
                              'extendedKeyUsage=serverAuth\nsubjectAltName=DNS:localhost\n', encoding='ascii')
        commands = [
            ['req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '2', '-subj', '/CN=LeanCLR Test CA',
             '-addext', 'basicConstraints=critical,CA:TRUE', '-addext', 'keyUsage=critical,keyCertSign,cRLSign',
             '-keyout', ca_key, '-out', ca_pem],
            ['req', '-new', '-newkey', 'rsa:2048', '-nodes', '-subj', '/CN=localhost', '-keyout', key, '-out', request],
            ['x509', '-req', '-in', request, '-CA', ca_pem, '-CAkey', ca_key, '-set_serial', '1', '-days', '2',
             '-extfile', extensions, '-out', pem],
            ['x509', '-in', ca_pem, '-outform', 'DER', '-out', der],
        ]
        for command in commands:
            result = subprocess.run(['openssl', *command], capture_output=True, text=True)
            if result.returncode:
                raise RuntimeError(result.stderr)
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.minimum_version = ssl.TLSVersion.TLSv1_2
        context.load_cert_chain(pem, key)
        with TlsServer(context) as server:
            worker = threading.Thread(target=server.serve_forever, daemon=True)
            worker.start()
            try:
                port = str(server.server_port)
                env = {**os.environ, 'MONO_TLS_PROVIDER': 'btls',
                       'LEANCLR_MONO_BTLS_LIBRARY': str(library),
                       'LEANCLR_MONO_MACHINE_CONFIG': str(ROOT / 'src/tests/aot-hotspots/machine.config')}
                managed = out / 'managed'
                reference = os.getenv('LEANCLR_MONO_REFERENCE')
                if reference:
                    logged([reference, managed / 'HotspotFixtures.dll', 'tls', port, der], out / 'tls-reference.log', env)
                env.update(LEANCLR_TEST_TLS_PORT=port, LEANCLR_TEST_TLS_CERT=str(der))
                build = out / 'build' / ('Release' if os.name == 'nt' else '.')
                for name in ('hotspot-aot', 'hotspot-interp'):
                    exe = build / (name + ('.exe' if os.name == 'nt' else ''))
                    logged([exe, managed], out / f'tls-{name}.log', env)
                print('TLS passed on both LeanCLR backends' + (' and reference Mono' if reference else ''))
            finally:
                server.shutdown()
                worker.join()


if __name__ == '__main__':
    main()
