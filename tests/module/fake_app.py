#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Stands in for the vtoken app: speaks src/common/vtoken_ipc.h and misbehaves
on request.

    fake_app.py PKI_DIR

PKI_DIR comes from tests/mock/pki.py. The first line on stdout is the path of
the socket. After that every command on stdin is answered with one line:

    certificates [NAME...]    what is on the token; none means signed out
    on REQUEST BEHAVIOUR      how status, list or sign are answered from now on:
                                normally
                                never
                                after SECONDS     what was right when it was asked
                                byte-by-byte      0.2 seconds apart
                                error CODE        an enum vtk_status
                                broken CASE       a name from "cases REQUEST",
                                                  or from CUT_SHORT below
                                when-released     sign only
    cases REQUEST             names of the broken answers there are for it
    release                   answer the signatures that wait for it
    waiting                   how many signatures wait for it
    count REQUEST             how many such requests have come in
    hang-ups                  how many clients left before they had an answer
    signed FIELD              what the last signature request said: mechanism,
                              hash, mgf-hash, salt, size, document
    violations                what clients did that vtoken_ipc.h does not allow
    stop, start               quit the app, start it again
"""

import hashlib
import os
import pathlib
import select
import socket
import struct
import sys
import tempfile
import threading
import time

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding
from cryptography.hazmat.primitives.asymmetric.utils import Prehashed

MAGIC, VERSION, RESPONSE, MAX_PAYLOAD = 0x56544B31, 1, 0x8000, 1024 * 1024
STATUS, LIST, SIGN = 1, 2, 3
REQUESTS = {"status": STATUS, "list": LIST, "sign": SIGN}
USER, CA = 1, 2
PKCS1, PSS = 1, 2
OK, ERR_NO_TOKEN, ERR_UNKNOWN_KEY, ERR_BAD_DATA = 0, 2, 3, 4
HASHES = {1: hashes.SHA1, 2: hashes.SHA256, 3: hashes.SHA384, 4: hashes.SHA512}


def u32(value):
    return struct.pack(">I", value)


def blob(data):
    return u32(len(data)) + data


def big_endian(number):
    return number.to_bytes((number.bit_length() + 7) // 8, "big")


def der_integer(number):
    body = number.to_bytes(number.bit_length() // 8 + 1, "big")
    return bytes((2, len(body))) + body


def frame(kind, status, payload, *, magic=MAGIC, version=VERSION, size=None):
    size = len(payload) if size is None else size
    return struct.pack(">IHHII", magic, version, kind, status, size) + payload


class Certificate:
    def __init__(self, directory, name):
        self.certificate = x509.load_pem_x509_certificate((directory / f"{name}.pem").read_bytes())
        self.key = serialization.load_pem_private_key((directory / f"{name}.key").read_bytes(), None)
        der = self.certificate.public_bytes(serialization.Encoding.DER)
        subject = self.certificate.subject
        is_ca = self.certificate.extensions.get_extension_for_class(x509.BasicConstraints).value.ca
        numbers = self.certificate.public_key().public_numbers()
        self.fields = {
            "id": hashlib.sha256(der).digest(),
            "kind": CA if is_ca else USER,
            "label": subject.get_attributes_for_oid(x509.NameOID.COMMON_NAME)[0].value.replace(":", " ").encode(),
            "certificate": der,
            "issuer": self.certificate.issuer.public_bytes(),
            "serial": der_integer(self.certificate.serial_number),
            "subject": subject.public_bytes(),
            "start": self.certificate.not_valid_before_utc.strftime("%Y%m%d").encode(),
            "end": self.certificate.not_valid_after_utc.strftime("%Y%m%d").encode(),
            "modulus": b"" if is_ca else big_endian(numbers.n),
            "exponent": b"" if is_ca else big_endian(numbers.e),
        }

    def sign(self, mechanism, hash_id, salt, data):
        if mechanism == PSS:
            algorithm = HASHES[hash_id]()
            return self.key.sign(data, padding.PSS(padding.MGF1(algorithm), salt), Prehashed(algorithm))
        # The data is a DigestInfo already, so the padding is all that is left to do.
        numbers = self.key.private_numbers()
        size = self.key.key_size // 8
        padded = b"\x00\x01" + b"\xff" * (size - 3 - len(data)) + b"\x00" + data
        return pow(int.from_bytes(padded, "big"), numbers.d, numbers.public_numbers.n).to_bytes(size, "big")


def encode(fields):
    return b"".join(u32(value) if key == "kind" else blob(value) for key, value in fields.items())


def encode_list(generation, entries, count=None):
    return u32(generation) + u32(len(entries) if count is None else count) + b"".join(map(encode, entries))


def change_user(**changes):
    """The list with some fields of its first user certificate replaced."""
    def broken(generation, entries):
        user = next(index for index, fields in enumerate(entries) if fields["kind"] == USER)
        return encode_list(generation, [{**fields, **(changes if index == user else {})}
                                        for index, fields in enumerate(entries)])
    return broken


def change_ca(**changes):
    def broken(generation, entries):
        return encode_list(generation, [{**fields, **(changes if fields["kind"] == CA else {})}
                                        for fields in entries])
    return broken


def many(generation, entries):
    return encode_list(generation, [{**entries[0], "id": hashlib.sha256(bytes([n])).digest()} for n in range(65)])


# Answers with a proper frame around an improper payload.
BROKEN_PAYLOADS = {
    STATUS: {
        "present-is-2": lambda payload: u32(2) + payload[4:],
        "one-field": lambda payload: payload[:4],
    },
    LIST: {
        "count-too-high": lambda generation, entries: encode_list(generation, entries, len(entries) + 1),
        "count-too-low": lambda generation, entries: encode_list(generation, entries, len(entries) - 1),
        "count-huge": lambda generation, entries: encode_list(generation, entries, 0xFFFFFFFF),
        "blob-huge": lambda generation, entries: u32(generation) + u32(1) + b"\xff" * 4 + encode(entries[0])[4:],
        "65-certificates": many,
        "same-id-twice": lambda generation, entries: encode_list(generation, entries + entries[:1]),
        "id-31-bytes": change_user(id=b"\x01" * 31),
        "id-33-bytes": change_user(id=b"\x01" * 33),
        "id-all-zeros": change_ca(id=bytes(32)),
        "kind-0": change_user(kind=0),
        "kind-3": change_user(kind=3),
        "no-certificate": change_user(certificate=b""),
        "no-issuer": change_user(issuer=b""),
        "no-serial": change_user(serial=b""),
        "no-subject": change_user(subject=b""),
        "date-7-digits": change_user(start=b"2026010"),
        "date-with-letters": change_user(end=b"2026-1-1"),
        "user-without-modulus": change_user(modulus=b""),
        "user-without-exponent": change_user(exponent=b""),
        "modulus-with-leading-zero": change_user(modulus=b"\x00" + b"\xc1" * 255),
        "exponent-with-leading-zero": change_user(exponent=b"\x00\x01\x00\x01"),
        "modulus-1016-bits": change_user(modulus=b"\xc1" * 127),
        "modulus-16392-bits": change_user(modulus=b"\xc1" * 2049),
        "exponent-longer-than-modulus": change_user(modulus=b"\xc1" * 256, exponent=b"\xc1" * 257),
        "ca-with-modulus": change_ca(modulus=b"\xc1" * 256),
        "ca-with-exponent": change_ca(exponent=b"\x03"),
    },
    SIGN: {
        "signature-too-short": lambda payload: blob(payload[4:-1]),
        "signature-too-long": lambda payload: blob(payload[4:] + b"\x00"),
        "signature-empty": lambda payload: blob(b""),
        "blob-huge": lambda payload: b"\xff" * 4 + payload[4:],
    },
}

# These make sense, or rather none, for every kind of answer.
BROKEN_FRAMES = {
    "other-magic": lambda kind, payload: frame(kind, OK, payload, magic=MAGIC + 1),
    "other-version": lambda kind, payload: frame(kind, OK, payload, version=VERSION + 1),
    "not-a-response": lambda kind, payload: frame(kind & ~RESPONSE, OK, payload),
    "other-response": lambda kind, payload: frame((kind & ~RESPONSE) % 3 + 1 | RESPONSE, OK, payload),
    "error-with-payload": lambda kind, payload: frame(kind, 8, payload),
    "unknown-error": lambda kind, payload: frame(kind, 99, b""),
    "over-the-size-limit": lambda kind, payload: frame(kind, OK, b"", size=MAX_PAYLOAD + 1),
    "empty-payload": lambda kind, payload: frame(kind, OK, b""),
    "trailing-byte": lambda kind, payload: frame(kind, OK, payload + b"\x00"),
    "last-byte-missing": lambda kind, payload: frame(kind, OK, payload[:-1]),
}

# The connection ends before the answer does.
CUT_SHORT = {
    "nothing-sent": lambda kind, payload: b"",
    "half-a-header": lambda kind, payload: frame(kind, OK, payload)[:9],
    "header-only": lambda kind, payload: frame(kind, OK, payload)[:16],
    "half-a-payload": lambda kind, payload: frame(kind, OK, payload)[:16 + len(payload) // 2],
}


class ClientLeft(Exception):
    pass


class FakeApp:
    def __init__(self, pki, socket_path):
        self.pki = pki
        self.socket_path = socket_path
        self.lock = threading.Condition()
        self.known = {}
        self.present = []
        self.behaviour = dict.fromkeys(REQUESTS.values(), ["normally"])
        self.requests = dict.fromkeys(REQUESTS.values(), 0)
        self.hang_ups = 0
        self.waiting = 0
        self.releases = 0
        self.last_signature = {}
        self.violations = []
        self.listener = None
        self.start()

    # The socket

    def start(self):
        self.listener = socket.socket(socket.AF_UNIX)
        self.listener.bind(self.socket_path)
        self.listener.listen(50)
        threading.Thread(target=self.accept, args=(self.listener,), daemon=True).start()

    def stop(self):
        self.listener.shutdown(socket.SHUT_RDWR)
        self.listener.close()
        os.unlink(self.socket_path)

    def accept(self, listener):
        while True:
            try:
                connection, _ = listener.accept()
            except OSError:
                return
            threading.Thread(target=self.serve, args=(connection,), daemon=True).start()

    def serve(self, connection):
        with connection:
            try:
                self.answer(connection)
            except (ClientLeft, ConnectionError):
                with self.lock:
                    self.hang_ups += 1

    @staticmethod
    def receive(connection, size):
        data = b""
        while len(data) < size:
            part = connection.recv(size - len(data))
            if not part:
                raise ClientLeft
            data += part
        return data

    def answer(self, connection):
        magic, version, kind, status, size = struct.unpack(">IHHII", self.receive(connection, 16))
        if (magic, version, status) != (MAGIC, VERSION, OK) or kind not in REQUESTS.values() or size > MAX_PAYLOAD:
            self.violations.append(f"header-{magic:x}-{version}-{kind}-{status}-{size}")
            return
        request = self.receive(connection, size)
        with self.lock:
            self.requests[kind] += 1
            behaviour, *arguments = self.behaviour[kind]
            status, payload = self.proper_answer(kind, request)
        kind |= RESPONSE
        data = frame(kind, status, payload)

        if behaviour == "never":
            self.wait(connection, lambda: False)
        elif behaviour == "after":
            until = time.monotonic() + float(arguments[0])
            self.wait(connection, lambda: time.monotonic() >= until)
        elif behaviour == "when-released":
            with self.lock:
                self.waiting += 1
                releases = self.releases
            try:
                self.wait(connection, lambda: self.releases > releases)
            finally:
                with self.lock:
                    self.waiting -= 1
        elif behaviour == "error":
            data = frame(kind, int(arguments[0]), b"")
        elif behaviour == "broken":
            data = self.broken_answer(kind, arguments[0], payload)
        elif behaviour == "byte-by-byte":
            for byte in data:
                connection.sendall(bytes([byte]))
                time.sleep(0.2)
            return
        connection.sendall(data)

    @staticmethod
    def wait(connection, done):
        while not done():
            readable, _, _ = select.select([connection], [], [], 0.005)
            if readable:
                raise ClientLeft

    # The answers

    @property
    def generation(self):
        ids = b"".join(sorted(entry.fields["id"] for entry in self.present))
        return struct.unpack(">I", hashlib.sha256(ids).digest()[:4])[0] | 1 if self.present else 0

    def proper_answer(self, kind, request):
        if kind == STATUS:
            return OK, u32(bool(self.present)) + u32(self.generation)
        if not self.present:
            return ERR_NO_TOKEN, b""
        if kind == LIST:
            return OK, encode_list(self.generation, [entry.fields for entry in self.present])
        return self.sign(request)

    def broken_answer(self, kind, case, payload):
        payloads = BROKEN_PAYLOADS[kind & ~RESPONSE]
        if case not in payloads:
            return (BROKEN_FRAMES | CUT_SHORT)[case](kind, payload)
        if kind == LIST | RESPONSE:
            return frame(kind, OK, payloads[case](self.generation, [entry.fields for entry in self.present]))
        return frame(kind, OK, payloads[case](payload))

    def sign(self, request):
        def take(count):
            nonlocal request
            taken, request = request[:count], request[count:]
            if len(taken) < count:
                self.violations.append("sign-request-too-short")
            return taken

        def take_u32():
            return int.from_bytes(take(4), "big")

        key_id = take(take_u32())
        mechanism, hash_id, mgf_hash, salt = take_u32(), take_u32(), take_u32(), take_u32()
        data = take(take_u32())
        document = take(take_u32())
        if request or (mechanism == PKCS1 and (hash_id, mgf_hash, salt) != (0, 0, 0)):
            self.violations.append("sign-request")
        self.last_signature = {"mechanism": mechanism, "hash": hash_id, "mgf-hash": mgf_hash, "salt": salt,
                               "size": len(data), "document": document.decode()}
        if mechanism == PSS and mgf_hash != hash_id:
            return ERR_BAD_DATA, b""
        for entry in self.present:
            if entry.fields["id"] == key_id and entry.fields["kind"] == USER:
                return OK, blob(entry.sign(mechanism, hash_id, salt, data))
        return ERR_UNKNOWN_KEY, b""

    # The commands

    def command(self, name, *arguments):
        with self.lock:
            if name == "certificates":
                for certificate in arguments:
                    if certificate not in self.known:
                        self.known[certificate] = Certificate(self.pki, certificate)
                self.present = [self.known[certificate] for certificate in arguments]
            elif name == "on":
                self.behaviour[REQUESTS[arguments[0]]] = arguments[1:]
            elif name == "cases":
                return " ".join([*BROKEN_PAYLOADS[REQUESTS[arguments[0]]], *BROKEN_FRAMES])
            elif name == "release":
                self.releases += 1
            elif name == "waiting":
                return self.waiting
            elif name == "count":
                return self.requests[REQUESTS[arguments[0]]]
            elif name == "hang-ups":
                return self.hang_ups
            elif name == "signed":
                return self.last_signature[arguments[0]]
            elif name == "violations":
                return " ".join(self.violations)
            elif name == "stop":
                self.stop()
            elif name == "start":
                self.start()
            else:
                raise ValueError(f"unknown command {name}")
        return "ok"


def main():
    with tempfile.TemporaryDirectory(prefix="vtoken-") as directory:
        socket_path = f"{directory}/agent.sock"
        app = FakeApp(pathlib.Path(sys.argv[1]), socket_path)
        print(socket_path, flush=True)
        for line in sys.stdin:
            print(app.command(*line.split()), flush=True)


if __name__ == "__main__":
    main()
