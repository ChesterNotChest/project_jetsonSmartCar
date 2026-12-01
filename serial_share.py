import argparse
import datetime
import hashlib
import hmac
import ipaddress
import json
import logging
import os
from pathlib import Path
import secrets
import socket
import ssl
import threading
import time


LOGGER = logging.getLogger("serial-share")


def default_directory():
    if os.name == "nt":
        return Path(os.environ["LOCALAPPDATA"]) / "AT32SerialShare"
    return Path.home() / ".local/state/AT32SerialShare"


def initialize(arguments):
    from cryptography import x509
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import rsa
    from cryptography.x509.oid import NameOID

    directory = arguments.directory.resolve()
    if any((directory / filename).exists() for filename in ("server.json", "connection.json", "server.key", "server.crt")):
        raise FileExistsError("Configuration already exists: " + str(directory))
    address = ipaddress.IPv4Address(arguments.host)
    network = ipaddress.ip_network(arguments.allowed_network, strict=False)
    if network.version != 4 or address not in network:
        raise ValueError("The server IPv4 address must belong to the allowed network")
    key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    now = datetime.datetime.now(datetime.timezone.utc)
    name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "Serial Share")])
    certificate = (x509.CertificateBuilder().subject_name(name).issuer_name(name)
        .public_key(key.public_key()).serial_number(x509.random_serial_number())
        .not_valid_before(now - datetime.timedelta(minutes=5))
        .not_valid_after(now + datetime.timedelta(days=365))
        .add_extension(x509.SubjectAlternativeName([x509.IPAddress(address)]), critical=False)
        .sign(key, hashes.SHA256()))
    directory.mkdir(parents=True, exist_ok=True, mode=0o700)
    private_key = directory / "server.key"
    with private_key.open("xb") as output:
        if os.name != "nt":
            os.chmod(private_key, 0o600)
        output.write(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                      serialization.NoEncryption()))
    certificate_path = directory / "server.crt"
    certificate_path.write_bytes(certificate.public_bytes(serialization.Encoding.PEM))
    credentials = {
        "host": str(address), "port": arguments.port, "token": secrets.token_urlsafe(32),
        "certificate_sha256": certificate.fingerprint(hashes.SHA256()).hex(),
    }
    configuration = {
        "host": str(address), "port": arguments.port, "token": credentials["token"],
        "allowed_networks": [str(network)], "serial_port": arguments.serial_port,
        "baudrate": arguments.baudrate, "certificate": str(certificate_path), "private_key": str(private_key),
    }
    for filename, value in (("server.json", configuration), ("connection.json", credentials)):
        path = directory / filename
        with path.open("x", encoding="utf-8") as output:
            if os.name != "nt":
                os.chmod(path, 0o600)
            output.write(json.dumps(value, indent=2) + "\n")
    print("Server configuration: " + str(directory / "server.json"))
    print("Client credentials: " + str(directory / "connection.json"))


def receive_line(connection, limit=1024):
    result = bytearray()
    while len(result) < limit:
        character = connection.recv(1)
        if not character:
            raise ConnectionError("Connection closed during authentication")
        if character == b"\n":
            return bytes(result)
        result.extend(character)
    raise ValueError("Authentication header too long")


class LockedConnection:
    def __init__(self, connection):
        self.connection = connection
        self.lock = threading.Lock()

    def write(self, data):
        with self.lock:
            self.connection.sendall(data)


def open_serial(name, baudrate):
    import serial

    port = serial.serial_for_url(name, do_not_open=True)
    port.baudrate = baudrate
    port.timeout = 0.1
    port.write_timeout = 2
    port.dtr = False
    port.rts = False
    port.open()
    return port


def serve_session(connection, port, protocol):
    from serial.rfc2217 import PortManager

    outgoing = LockedConnection(connection)
    manager = PortManager(port, outgoing) if protocol == "rfc2217" else None
    stopped = threading.Event()
    counts = {"serial_rx": 0, "serial_tx": 0}

    def read_serial():
        next_notification = time.monotonic()
        try:
            while not stopped.is_set():
                data = port.read(min(port.in_waiting or 1, 4096))
                if data:
                    outgoing.write(b"".join(manager.escape(data)) if manager else data)
                    counts["serial_rx"] += len(data)
                if manager and time.monotonic() >= next_notification:
                    manager.check_modem_lines()
                    next_notification = time.monotonic() + 1
        except Exception as error:
            LOGGER.info("Serial reader ended: %s", error)
        finally:
            stopped.set()
            try:
                connection.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass

    reader = threading.Thread(target=read_serial, daemon=True)
    reader.start()
    try:
        while not stopped.is_set():
            data = connection.recv(4096)
            if not data:
                break
            filtered = b"".join(manager.filter(data)) if manager else data
            if filtered:
                written = port.write(filtered)
                if written != len(filtered):
                    raise OSError("Incomplete serial write")
                counts["serial_tx"] += written
    finally:
        stopped.set()
        reader.join(timeout=5)
        if reader.is_alive():
            raise RuntimeError("Serial reader did not stop")
        LOGGER.info("Session finished: %s", json.dumps(counts))


def serve(arguments):
    configuration = json.loads(arguments.config.read_text(encoding="utf-8"))
    networks = [ipaddress.ip_network(value) for value in configuration["allowed_networks"]]
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.minimum_version = ssl.TLSVersion.TLSv1_2
    context.load_cert_chain(configuration["certificate"], configuration["private_key"])
    serial_name = configuration["serial_port"]
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as listener:
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1) if hasattr(
            socket, "SO_EXCLUSIVEADDRUSE") else None
        listener.bind((configuration["host"], configuration["port"]))
        listener.listen(8)
        LOGGER.info("Listening TLS %s:%s -> %s (single exclusive client)",
                    configuration["host"], configuration["port"], serial_name)
        while True:
            client, address = listener.accept()
            if not any(ipaddress.ip_address(address[0]) in network for network in networks):
                LOGGER.warning("Rejected address outside configured network: %s", address[0])
                client.close()
                continue
            try:
                client.settimeout(8)
                with context.wrap_socket(client, server_side=True) as connection:
                    header = receive_line(connection).decode("ascii").split(" ")
                    valid = len(header) == 3 and header[0] == "AT32-SHARE/1" and header[1] in ("rfc2217", "raw")
                    if not valid or not hmac.compare_digest(header[2], configuration["token"]):
                        connection.sendall(b"ERR authentication\n")
                        LOGGER.warning("Authentication rejected: %s", address[0])
                        continue
                    try:
                        port = open_serial(serial_name, configuration["baudrate"])
                    except Exception:
                        connection.sendall(b"ERR serial-unavailable\n")
                        raise
                    with port:
                        connection.sendall(b"OK\n")
                        connection.settimeout(None)
                        LOGGER.info("Authenticated %s session from %s", header[1], address[0])
                        serve_session(connection, port, header[1])
            except Exception as error:
                LOGGER.info("Connection ended: %s", error)
            finally:
                client.close()


def connect_remote(configuration, protocol):
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    context.minimum_version = ssl.TLSVersion.TLSv1_2
    context.check_hostname = False
    context.verify_mode = ssl.CERT_NONE
    raw = socket.create_connection((configuration["host"], configuration["port"]), timeout=8)
    try:
        connection = context.wrap_socket(raw, server_hostname=configuration["host"])
    except Exception:
        raw.close()
        raise
    try:
        actual = hashlib.sha256(connection.getpeercert(binary_form=True)).hexdigest()
        if not hmac.compare_digest(actual, configuration["certificate_sha256"]):
            raise ssl.SSLError("Server certificate fingerprint mismatch; no credentials were sent")
        header = "AT32-SHARE/1 " + protocol + " " + configuration["token"] + "\n"
        connection.sendall(header.encode("ascii"))
        if receive_line(connection) != b"OK":
            raise ConnectionError("Server refused authentication or serial port is unavailable")
        connection.settimeout(None)
        return connection
    except Exception:
        connection.close()
        raise


def relay(local, remote):
    def copy(source, destination):
        try:
            while True:
                data = source.recv(16384)
                if not data:
                    break
                destination.sendall(data)
        except OSError:
            pass
        finally:
            for connection in (source, destination):
                try:
                    connection.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass

    worker = threading.Thread(target=copy, args=(remote, local), daemon=True)
    worker.start()
    copy(local, remote)
    worker.join(timeout=5)


def client(arguments):
    configuration = json.loads(arguments.credentials.read_text(encoding="utf-8"))
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as listener:
        listener.bind(("127.0.0.1", arguments.local_port))
        listener.listen(1)
        LOGGER.info("Local %s endpoint: 127.0.0.1:%d", arguments.protocol, arguments.local_port)
        while True:
            local, _ = listener.accept()
            try:
                with local, connect_remote(configuration, arguments.protocol) as remote:
                    relay(local, remote)
            except Exception as error:
                LOGGER.error("Tunnel failed: %s", error)


def main():
    parser = argparse.ArgumentParser(description="Pinned TLS + token serial sharing, RFC2217 or raw TCP")
    subparsers = parser.add_subparsers(dest="command", required=True)
    setup = subparsers.add_parser("init")
    setup.add_argument("--directory", type=Path, default=default_directory())
    setup.add_argument("--host", default="192.168.137.1")
    setup.add_argument("--port", type=int, default=7443)
    setup.add_argument("--allowed-network", default="192.168.137.0/24")
    setup.add_argument("--serial-port", required=True)
    setup.add_argument("--baudrate", type=int, default=115200)
    server = subparsers.add_parser("serve")
    server.add_argument("--config", type=Path, required=True)
    tunnel = subparsers.add_parser("client")
    tunnel.add_argument("--credentials", type=Path, required=True)
    tunnel.add_argument("--local-port", type=int, default=2217)
    tunnel.add_argument("--protocol", choices=("rfc2217", "raw"), default="rfc2217")
    arguments = parser.parse_args()
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")
    if arguments.command == "init":
        initialize(arguments)
    elif arguments.command == "serve":
        serve(arguments)
    else:
        client(arguments)


if __name__ == "__main__":
    main()
