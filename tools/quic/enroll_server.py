#!/usr/bin/env python3
"""Install enrollment for the private QUIC gameplay listener.

The official Neon Identity issuer does not offer Android install enrollment, so a server operator who
runs its own listener issues the install certificates itself. The app keeps its P-256 key in the Android
Keystore and sends only the public key here. The reply is a short-lived client certificate signed by the
install CA the server trusts through <mobile_quic_client_ca>.

  GET  /neon-quic/info    {"version": 1, "quic_port": N}  (also tells the app that QUIC is offered)
  POST /neon-quic/enroll  {"public_key": base64 DER SubjectPublicKeyInfo}  ->  201 {"certificate_pem": ...}

There is no per-phone approval, as with the default install credential of the server: possession of the
key is what the listener checks. Requests are rate limited per address and in total.

Run:  enroll_server.py --listen 0.0.0.0:443 --cert quic-server.pem --key quic-server.key \
          --ca install-ca.pem --ca-key install-ca.key --quic-port 7779
"""
import argparse
import base64
import binascii
import datetime
import hashlib
import json
import ssl
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from cryptography import x509
from cryptography.hazmat.backends import default_backend
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID

VERSION = 1
MAX_BODY = 1024
LIFETIME = datetime.timedelta(days=30)
PER_ADDRESS_PER_HOUR = 20
TOTAL_PER_HOUR = 2000


class Limiter:
    def __init__(self):
        self.lock = threading.Lock()
        self.events = []  # (time, address)

    def allow(self, address):
        now = time.time()
        with self.lock:
            self.events = [e for e in self.events if now - e[0] < 3600]
            if len(self.events) >= TOTAL_PER_HOUR:
                return False
            if sum(1 for e in self.events if e[1] == address) >= PER_ADDRESS_PER_HOUR:
                return False
            self.events.append((now, address))
            return True


def make_handler(ca_cert, ca_key, quic_port):
    limiter = Limiter()

    class Handler(BaseHTTPRequestHandler):
        server_version = "neon-quic-enroll"
        sys_version = ""
        timeout = 10

        def setup(self):
            # The TLS handshake runs in the request thread so a slow client cannot block accept().
            self.request.settimeout(self.timeout)
            self.request = self.server.tls_context.wrap_socket(self.request, server_side=True)
            super().setup()

        def log_message(self, fmt, *args):
            print("%s %s" % (self.client_address[0], fmt % args), flush=True)

        def reply(self, status, body):
            data = json.dumps(body).encode()
            self.send_response(status)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(data)

        def do_GET(self):
            if self.path == "/neon-quic/info":
                self.reply(200, {"version": VERSION, "quic_port": quic_port})
            else:
                self.reply(404, {"error": "not found"})

        def do_POST(self):
            if self.path != "/neon-quic/enroll":
                return self.reply(404, {"error": "not found"})
            if not limiter.allow(self.client_address[0]):
                return self.reply(429, {"error": "too many requests"})
            try:
                size = int(self.headers.get("Content-Length", "-1"))
                if not 0 < size <= MAX_BODY:
                    return self.reply(413, {"error": "bad length"})
                body = json.loads(self.rfile.read(size))
                der = base64.b64decode(body["public_key"], validate=True)
                key = serialization.load_der_public_key(der, default_backend())
            except (ValueError, KeyError, TypeError, binascii.Error):
                return self.reply(400, {"error": "invalid request"})
            if not isinstance(key, ec.EllipticCurvePublicKey) or key.curve.name != "secp256r1":
                return self.reply(400, {"error": "a P-256 key is required"})
            spki = key.public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
            fingerprint = hashlib.sha256(spki).hexdigest()[:32]
            now = datetime.datetime.utcnow()
            cert = (
                x509.CertificateBuilder()
                .subject_name(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "sao-install-" + fingerprint)]))
                .issuer_name(ca_cert.subject)
                .public_key(key)
                .serial_number(x509.random_serial_number())
                .not_valid_before(now - datetime.timedelta(hours=1))
                .not_valid_after(now + LIFETIME)
                .add_extension(x509.BasicConstraints(ca=False, path_length=None), critical=True)
                .add_extension(
                    x509.KeyUsage(True, False, False, False, False, False, False, False, False), critical=True)
                .add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.CLIENT_AUTH]), critical=False)
                .sign(ca_key, hashes.SHA256(), default_backend())
            )
            pem = cert.public_bytes(serialization.Encoding.PEM).decode()
            self.log_message("issued %s", "sao-install-" + fingerprint)
            self.reply(201, {"certificate_pem": pem})

    return Handler


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--listen", default="0.0.0.0:443")
    parser.add_argument("--cert", required=True)
    parser.add_argument("--key", required=True)
    parser.add_argument("--ca", required=True)
    parser.add_argument("--ca-key", required=True)
    parser.add_argument("--quic-port", type=int, required=True)
    args = parser.parse_args()

    with open(args.ca, "rb") as f:
        ca_cert = x509.load_pem_x509_certificate(f.read(), default_backend())
    with open(args.ca_key, "rb") as f:
        ca_key = serialization.load_pem_private_key(f.read(), None, default_backend())
    host, port = args.listen.rsplit(":", 1)

    server = ThreadingHTTPServer((host, int(port)), make_handler(ca_cert, ca_key, args.quic_port))
    server.daemon_threads = True
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.minimum_version = ssl.TLSVersion.TLSv1_2
    context.load_cert_chain(args.cert, args.key)
    server.tls_context = context
    print("enrollment listening on %s:%s, QUIC port %d" % (host, port, args.quic_port), flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
