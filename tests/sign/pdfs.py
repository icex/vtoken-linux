# SPDX-License-Identifier: GPL-3.0-or-later
"""PDF files for the tests: small, and exactly as odd as a test needs them."""

import dataclasses
import hashlib
import os

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes


@dataclasses.dataclass
class Page:
    """A page with a grid that shows which way is up. All lengths in points."""
    width: int = 595
    height: int = 842
    rotate: int = 0
    crop: tuple = None      # left, bottom, right, top; before the rotation

    @property
    def displayed(self):
        """Width and height as a viewer shows them."""
        left, bottom, right, top = self.crop or (0, 0, self.width, self.height)
        size = (right - left, top - bottom)
        return size[::-1] if self.rotate in (90, 270) else size


@dataclasses.dataclass
class Field:
    """A form field. `rect` is left, bottom, right, top, before the rotation."""
    name: str
    page: int = 0
    rect: tuple = (100, 100, 300, 150)
    kind: str = "Sig"
    extra: str = ""


def document(pages=(Page(),), fields=(), password=None, owner=None, cipher="aes256"):
    """The bytes of a PDF. With a password it is encrypted; `cipher` is "aes256"
    or "rc4", which is what old programs write."""
    objects = [b"", b"", b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"]

    def add(body):
        objects.append(body)
        return len(objects)

    # Page objects come first, because fields and pages refer to each other.
    page_numbers = [len(objects) + 1 + index for index in range(len(pages))]
    objects += [b""] * len(pages)
    widgets = [add(_widget(field, page_numbers[field.page])) for field in fields]
    for index, page in enumerate(pages):
        contents = add(_stream(_picture(page, index)))
        annotations = " ".join(f"{number} 0 R" for number, field in zip(widgets, fields) if field.page == index)
        crop = f"/CropBox [{' '.join(map(str, page.crop))}]" if page.crop else ""
        objects[page_numbers[index] - 1] = (
            f"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 {page.width} {page.height}] {crop} /Rotate {page.rotate} "
            f"/Contents {contents} 0 R /Resources << /Font << /F1 3 0 R >> >> /Annots [{annotations}] >>").encode()
    form = f"/AcroForm << /Fields [{' '.join(f'{n} 0 R' for n in widgets)}] >>" if fields else ""
    objects[0] = f"<< /Type /Catalog /Pages 2 0 R {form} >>".encode()
    kids = " ".join(f"{number} 0 R" for number in page_numbers)
    objects[1] = f"<< /Type /Pages /Kids [{kids}] /Count {len(pages)} >>".encode()

    trailer = b""
    if password is not None:
        encryption = _Aes256(password, owner) if cipher == "aes256" else _Rc4(password, owner)
        objects = [encryption.apply(number, body) for number, body in enumerate(objects, 1)]
        trailer = b"/Encrypt %d 0 R /ID [<%s> <%s>]" % (add(encryption.dictionary), _ID.hex().encode(),
                                                        _ID.hex().encode())
    return _assemble(objects, trailer)


def with_broken_index(pdf):
    """The same document, but the table that says where its objects are is wrong."""
    start = pdf.rindex(b"startxref") + len(b"startxref\n")
    return pdf[:start] + b"7\n%%EOF\n"


def _assemble(objects, trailer):
    data, offsets = b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n", []
    for number, body in enumerate(objects, 1):
        offsets.append(len(data))
        data += b"%d 0 obj\n%s\nendobj\n" % (number, body)
    start = len(data)
    data += b"xref\n0 %d\n0000000000 65535 f \n" % (len(objects) + 1)
    data += b"".join(b"%010d 00000 n \n" % offset for offset in offsets)
    data += b"trailer\n<< /Size %d /Root 1 0 R %s >>\nstartxref\n%d\n%%%%EOF\n" % (len(objects) + 1, trailer, start)
    return data


def _stream(content):
    return b"<< /Length %d >>\nstream\n%s\nendstream" % (len(content), content)


def _picture(page, index):
    """A line every 100 points, and in the corners of the paper what they are."""
    lines = [f"{x} 0 m {x} {page.height} l" for x in range(0, page.width, 100)]
    lines += [f"0 {y} m {page.width} {y} l" for y in range(0, page.height, 100)]
    words = [(10, 10, "bottom left"), (page.width - 70, 10, "bottom right"),
             (10, page.height - 20, "top left"), (page.width - 60, page.height - 20, "top right"),
             (page.width // 2, page.height // 2, f"page {index + 1}")]
    texts = [f"BT /F1 12 Tf {x} {y} Td ({word}) Tj ET" for x, y, word in words]
    return ("0.85 G 0.5 w\n" + "\n".join(lines) + "\nS\n" + "\n".join(texts)).encode()


def _widget(field, page_number):
    rect = " ".join(map(str, field.rect))
    return (f"<< /Type /Annot /Subtype /Widget /FT /{field.kind} /T ({field.name}) /Rect [{rect}] /F 4 "
            f"/P {page_number} 0 R {field.extra} >>").encode()


# ------------------------------------------------------------------ Encryption

_ID = bytes(range(16))
_PERMISSIONS = -4  # everything is allowed


class _Encryption:
    def apply(self, number, body):
        """Encrypts the object if it is a stream. The tests' documents have no
        secrets in strings."""
        head, separator, rest = body.partition(b"\nstream\n")
        if not separator:
            return body
        content = self.encrypt(number, rest.removesuffix(b"\nendstream"))
        return _stream(content)


class _Aes256(_Encryption):
    """Revision 6 of the standard security handler, from PDF 2.0."""

    def __init__(self, user, owner):
        user, owner = user.encode(), (owner or user).encode()
        self.key = os.urandom(32)
        u, ue = self._entries(user, b"")
        o, oe = self._entries(owner, u)
        permissions = _PERMISSIONS.to_bytes(4, "little", signed=True) + b"\xff" * 4 + b"Tadb" + os.urandom(4)
        perms = _aes(self.key, modes.ECB(), permissions)
        self.dictionary = (
            b"<< /Filter /Standard /V 5 /R 6 /Length 256 /P %d /U <%s> /UE <%s> /O <%s> /OE <%s> /Perms <%s> "
            b"/CF << /StdCF << /CFM /AESV3 /AuthEvent /DocOpen /Length 32 >> >> /StmF /StdCF /StrF /StdCF >>"
            % (_PERMISSIONS, *(value.hex().encode() for value in (u, ue, o, oe, perms))))

    def _entries(self, password, user_entry):
        check_salt, key_salt = os.urandom(8), os.urandom(8)
        entry = self._hash(password, check_salt, user_entry) + check_salt + key_salt
        wrapped = _aes(self._hash(password, key_salt, user_entry), modes.CBC(bytes(16)), self.key)
        return entry, wrapped

    @staticmethod
    def _hash(password, salt, user_entry):
        key = hashlib.sha256(password + salt + user_entry).digest()
        number = 0
        while True:
            block = _aes(key[:16], modes.CBC(key[16:32]), (password + key + user_entry) * 64)
            algorithm = (hashlib.sha256, hashlib.sha384, hashlib.sha512)[sum(block[:16]) % 3]
            key = algorithm(block).digest()
            number += 1
            if number >= 64 and block[-1] <= number - 32:
                return key[:32]

    def encrypt(self, _, content):
        padding = 16 - len(content) % 16
        start = os.urandom(16)
        return start + _aes(self.key, modes.CBC(start), content + bytes([padding]) * padding)


class _Rc4(_Encryption):
    """Revision 3: 128-bit RC4, with passwords in an 8-bit encoding."""

    _PADDING = bytes.fromhex("28bf4e5e4e758a4164004e56fffa01082e2e00b6d0683e802f0ca9fe6453697a")

    def __init__(self, user, owner):
        user, owner = (self._padded(password) for password in (user, owner or user))
        owner_key = self._stretched(owner)
        o = self._layered(owner_key, user)
        permissions = _PERMISSIONS.to_bytes(4, "little", signed=True)
        self.key = self._stretched(user + o + permissions + _ID)
        u = self._layered(self.key, hashlib.md5(self._PADDING + _ID).digest()) + bytes(16)
        self.dictionary = b"<< /Filter /Standard /V 2 /R 3 /Length 128 /P %d /U <%s> /O <%s> >>" % (
            _PERMISSIONS, u.hex().encode(), o.hex().encode())

    def _padded(self, password):
        return (password.encode("latin-1") + self._PADDING)[:32]

    @staticmethod
    def _stretched(data):
        for _ in range(51):
            data = hashlib.md5(data).digest()
        return data

    @staticmethod
    def _layered(key, data):
        for number in range(20):
            data = _rc4(bytes(byte ^ number for byte in key), data)
        return data

    def encrypt(self, number, content):
        key = hashlib.md5(self.key + number.to_bytes(3, "little") + bytes(2)).digest()
        return _rc4(key, content)


def _aes(key, mode, data):
    encryptor = Cipher(algorithms.AES(key), mode).encryptor()
    return encryptor.update(data) + encryptor.finalize()


def _rc4(key, data):
    state, j = list(range(256)), 0
    for i in range(256):
        j = (j + state[i] + key[i % len(key)]) % 256
        state[i], state[j] = state[j], state[i]
    result, i, j = bytearray(), 0, 0
    for byte in data:
        i = (i + 1) % 256
        j = (j + state[i]) % 256
        state[i], state[j] = state[j], state[i]
        result.append(byte ^ state[(state[i] + state[j]) % 256])
    return bytes(result)
