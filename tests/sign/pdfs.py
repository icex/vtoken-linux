# SPDX-License-Identifier: GPL-3.0-or-later
"""PDF files for the tests: small, and exactly as odd as a test needs them."""

import dataclasses
import hashlib
import os
import re
import subprocess
import zlib

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes


@dataclasses.dataclass
class Page:
    """A page with a grid that shows which way is up. All lengths in points."""
    width: int = 595
    height: int = 842
    rotate: int = 0
    crop: tuple = None      # left, bottom, right, top; before the rotation
    more: str = ""          # is drawn after the grid
    fonts: str = ""         # for that: names and dictionaries
    notes: str = ""         # annotations that are not fields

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
    picture: str = ""       # what it shows, from its lower left corner


# How a document can say where its objects are: in a table, in a compressed
# stream, or in a stream with most objects packed together in another one.
INDEXES = ("table", "stream", "packed")
# Where the list of fields can be: in the form or an object of its own, and the
# form in the catalog or an object of its own.
FORMS = ("direct", "own list", "own form", "own form and list")


def document(pages=(Page(),), fields=(), password=None, owner=None, cipher="aes256", index="table", form="direct",
             form_extra="", catalog_extra="", attachments=(), shared_annotations=False):
    """The bytes of a PDF. With a password it is encrypted; `cipher` is one of
    CIPHERS, or what encryption() has returned. A page can be None: then it is
    missing. `attachments` are names of files. All pages can have the same list
    of annotations."""
    objects = [b"", b"", b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"]

    def add(body):
        objects.append(body)
        return len(objects)

    # Page objects come first, because fields and pages refer to each other.
    page_numbers = [len(objects) + 1 + index for index in range(len(pages))]
    objects += [b""] * len(pages)
    widgets = [add(_widget(field, page_numbers[field.page], field.picture and add(_appearance(field))))
               for field in fields]
    one_list = add(b"[]") if shared_annotations else None
    for number, page in enumerate(pages):
        if page is None:
            objects[page_numbers[number] - 1] = b"null"
            continue
        contents = add(_stream(_picture(page, number)))
        annotations = " ".join(f"{widget} 0 R" for widget, field in zip(widgets, fields) if field.page == number)
        listed = f"{one_list} 0 R" if shared_annotations else f"[{annotations} {page.notes}]"
        crop = f"/CropBox [{' '.join(map(str, page.crop))}]" if page.crop else ""
        objects[page_numbers[number] - 1] = (
            f"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 {page.width} {page.height}] {crop} /Rotate {page.rotate} "
            f"/Contents {contents} 0 R /Resources << /Font << /F1 3 0 R {page.fonts} >> >> /Annots {listed} >>").encode()
    if fields:
        listed = f"[{' '.join(f'{n} 0 R' for n in widgets)}]"
        if "list" in form:
            listed = f"{add(listed.encode())} 0 R"
        whole = f"<< /Fields {listed} {form_extra} >>"
        if "own form" in form:
            whole = f"{add(whole.encode())} 0 R"
        catalog_extra += f"/AcroForm {whole}"
    if attachments:
        files = [f"({name}) << /Type /Filespec /F ({name}) /EF << /F {add(_stream(b'content'))} 0 R >> >>"
                 for name in attachments]
        catalog_extra += f"/Names << /EmbeddedFiles << /Names [{' '.join(files)}] >> >>"
    objects[0] = f"<< /Type /Catalog /Pages 2 0 R {catalog_extra} >>".encode()
    kids = " ".join(f"{number} 0 R" for number in page_numbers)
    objects[1] = f"<< /Type /Pages /Kids [{kids}] /Count {len(pages)} >>".encode()

    trailer, encrypted = b"", lambda number, body: body
    if password is not None:
        cipher = encryption(password, owner, cipher) if isinstance(cipher, str) else cipher
        encrypted = cipher.apply
        trailer = b"/Encrypt %d 0 R /ID [<%s> <%s>]" % (add(cipher.dictionary), _ID.hex().encode(), _ID.hex().encode())
    if index == "table":
        return _assemble(objects, trailer, encrypted)
    return _with_index_stream(objects, trailer, encrypted, index == "packed")


def encryption(password, owner=None, cipher="aes256"):
    """For tests that also want to read the document: it can decrypt(), too."""
    return CIPHERS[cipher](password, owner)


def signed_field(name, transform=None, permission=1, lock=None):
    """A field with a signature that is not valid, but can say what may still be changed."""
    parameters = f"/TransformMethod /{transform} /TransformParams << /P {permission} >>" if transform else ""
    return Field(name, rect=(0, 0, 0, 0), extra=(
        f"/V << /Type /Sig /Filter /Adobe.PPKLite /SubFilter /adbe.pkcs7.detached /ByteRange [0 1 2 3] /Contents <00> "
        f"/Reference [<< /Type /SigRef {parameters} >>] >>"
        + (f"/Lock << /Type /SigFieldLock /Action /All /P {lock} >>" if lock else "")))


def linearized(pdf, at_start=None):
    """The document with an index at the beginning, too, for browsers that want
    to show a page before they have the rest. Programs go by it as long as the
    file has the size that it says. It can lead to another document."""
    head = pdf.index(b"1 0 obj")
    first = at_start or pdf
    bodies = [one[head:one.index(b"xref\n")] for one in dict.fromkeys((first, pdf))]
    page = int(re.search(rb"(\d+) 0 obj\n<< /Type /Page /", first)[1])
    title = re.search(rb"xref\n0 \d+", pdf)[0]

    def index(document, shift, more, start):
        rows = document[document.index(b"xref\n"):document.index(b"startxref")]
        rows = re.sub(rb"\d{10}(?= \d{5} n)", lambda row: b"%010d" % (int(row[0]) + shift), rows)
        return rows.replace(b"/Root", more + b"/Root") + b"startxref\n%010d\n%%%%EOF\n" % start

    def build(size, front, main, shifts):
        about = (b"999 0 obj\n<< /Linearized 1 /L %010d /H [0 0] /O %d /E 0 /N %d /T %010d >>\nendobj\n"
                 % (size, page, first.count(b"/Type /Page /"), main + len(title)))
        parts = [pdf[:head], about, index(first, shifts[0], b"/Prev %010d " % main, front), *bodies,
                 index(pdf, shifts[-1], b"", main if at_start else front)]
        starts = [sum(map(len, parts[:number])) for number in range(len(parts))]
        return b"".join(parts), starts[2], starts[-1], [start - head for start in starts[3:-1]]

    pdf_so_far, *places = build(0, 0, 0, [0])  # Only to see where everything will be.
    return build(len(pdf_so_far), *places)[0]


# In a field: room for the signature that signed() makes.
UNSIGNED = ("/V << /Type /Sig /Filter /Adobe.PPKLite /SubFilter /adbe.pkcs7.detached "
            f"/ByteRange [0 {0:010} {0:010} {0:010}] /Contents <{'0' * 8192}> >>")


def signed(pdf, certificate, key, broken_certificate=False):
    """The document with a valid signature that covers all of it, made by
    another program. It can contain a certificate that is none, too."""
    start = pdf.index(b"/Contents <00") + len(b"/Contents ")
    end = pdf.index(b">", start) + 1
    pdf = pdf.replace(b"[0 %010d %010d %010d]" % (0, 0, 0), b"[0 %010d %010d %010d]" % (start, end, len(pdf) - end))
    cms = subprocess.run(["openssl", "cms", "-sign", "-binary", "-outform", "DER", "-signer", certificate, "-inkey", key],
                         input=pdf[:start] + pdf[end:], capture_output=True, check=True).stdout
    if broken_certificate:
        cms = _with_broken_certificate(cms)
    return pdf[:start + 1] + cms.hex().encode().ljust(end - start - 2, b"0") + pdf[end - 1:]


def _with_broken_certificate(cms):
    (_, whole), = _read_der(cms)
    kind, (tag, wrapped) = _read_der(whole)
    (_, content), = _read_der(wrapped)
    parts = [(part, (_der(0x30, _der(2, b"\7")) if part == 0xA0 else b"") + value) for part, value in _read_der(content)]
    return _der(0x30, _der(*kind) + _der(tag, _der(0x30, b"".join(_der(*part) for part in parts))))


def _read_der(data):
    """The values that follow each other: their tags and what they contain."""
    values = []
    while data:
        tag, size, start = data[0], data[1], 2
        if size & 0x80:
            start += size & 0x7F
            size = int.from_bytes(data[2:start])
        values.append((tag, data[start:start + size]))
        data = data[start + size:]
    return values


def _der(tag, content):
    size = len(content).to_bytes((len(content).bit_length() + 7) // 8 or 1)
    return bytes([tag]) + (size if len(content) < 0x80 else bytes([0x80 | len(size)]) + size) + content


def with_broken_index(pdf):
    """The same document, but the table that says where its objects are is wrong."""
    start = pdf.rindex(b"startxref") + len(b"startxref\n")
    return pdf[:start] + b"7\n%%EOF\n"


def _assemble(objects, trailer, encrypted):
    data, offsets = b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n", []
    for number, body in enumerate(objects, 1):
        offsets.append(len(data))
        data += b"%d 0 obj\n%s\nendobj\n" % (number, encrypted(number, body))
    start = len(data)
    data += b"xref\n0 %d\n0000000000 65535 f \n" % (len(objects) + 1)
    data += b"".join(b"%010d 00000 n \n" % offset for offset in offsets)
    data += b"trailer\n<< /Size %d /Root 1 0 R %s >>\nstartxref\n%d\n%%%%EOF\n" % (len(objects) + 1, trailer, start)
    return data


def _with_index_stream(objects, trailer, encrypted, packed):
    data, entries = b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n", {0: (0, 0, 65535)}
    if packed:
        inside = {n: body for n, body in enumerate(objects, 1)
                  if b"\nstream\n" not in body and b"/Filter /Standard" not in body}
        holder = len(objects) + 1
        head, rest = b"", b""
        for place, (number, body) in enumerate(inside.items()):
            entries[number] = (2, holder, place)
            head += b"%d %d " % (number, len(rest))
            rest += body + b"\n"
        packet = zlib.compress(head + rest)
        objects = [*objects, b"<< /Type /ObjStm /N %d /First %d /Filter /FlateDecode /Length %d >>\nstream\n%s\nendstream"
                   % (len(inside), len(head), len(packet), packet)]
    for number, body in enumerate(objects, 1):
        if number not in entries:
            entries[number] = (1, len(data), 0)
            data += b"%d 0 obj\n%s\nendobj\n" % (number, encrypted(number, body))
    own = len(objects) + 1
    entries[own] = (1, len(data), 0)
    rows = [bytes([kind]) + a.to_bytes(4) + b.to_bytes(2) for _, (kind, a, b) in sorted(entries.items())]
    # Every row as its difference from the one above, as most programs do it.
    above = [bytes(7), *rows]
    table = zlib.compress(b"".join(b"\2" + bytes((x - y) % 256 for x, y in zip(row, before))
                                   for row, before in zip(rows, above)))
    data += (b"%d 0 obj\n<< /Type /XRef /Size %d /Root 1 0 R /W [1 4 2] /Filter /FlateDecode "
             b"/DecodeParms << /Predictor 12 /Columns 7 >> /Length %d %s >>\nstream\n%s\nendstream\nendobj\n"
             % (own, own + 1, len(table), trailer, table))
    return data + b"startxref\n%d\n%%%%EOF\n" % entries[own][1]


def _stream(content, about=b""):
    return b"<< %s/Length %d >>\nstream\n%s\nendstream" % (about, len(content), content)


def _picture(page, index):
    """A line every 100 points, and in the corners of the paper what they are."""
    lines = [f"{x} 0 m {x} {page.height} l" for x in range(0, page.width, 100)]
    lines += [f"0 {y} m {page.width} {y} l" for y in range(0, page.height, 100)]
    words = [(10, 10, "bottom left"), (page.width - 70, 10, "bottom right"),
             (10, page.height - 20, "top left"), (page.width - 60, page.height - 20, "top right"),
             (page.width // 2, page.height // 2, f"page {index + 1}")]
    texts = [f"BT /F1 12 Tf {x} {y} Td ({word}) Tj ET" for x, y, word in words]
    return ("0.85 G 0.5 w\n" + "\n".join(lines) + "\nS\n" + "\n".join(texts) + "\n" + page.more).encode()


def _widget(field, page_number, appearance):
    rect = " ".join(map(str, field.rect))
    shown = f"/AP << /N {appearance} 0 R >>" if appearance else ""
    return (f"<< /Type /Annot /Subtype /Widget /FT /{field.kind} /T ({field.name}) /Rect [{rect}] /F 4 "
            f"/P {page_number} 0 R {shown} {field.extra} >>").encode()


def _appearance(field):
    left, bottom, right, top = field.rect
    return _stream(field.picture.encode(), b"/Type /XObject /Subtype /Form /BBox [0 0 %d %d] " % (right - left, top - bottom))


# ------------------------------------------------------------------ Encryption

_ID = bytes(range(16))
_PERMISSIONS = -4  # everything is allowed


class _Encryption:
    _STRING = re.compile(rb"\(([^()\\]*)\)")

    def apply(self, number, body):
        """Encrypts what is in the object. In strings there are no brackets, and
        those in hexadecimal digits are signatures, which are never encrypted."""
        if body == self.dictionary:
            return body
        head, separator, rest = body.partition(b"\nstream\n")
        head = self._STRING.sub(lambda string: b"<%s>" % self.encrypt(number, string[1]).hex().encode(), head)
        if not separator:
            return head
        content = self.encrypt(number, rest.removesuffix(b"\nendstream"))
        head = re.sub(rb"/Length \d+", b"/Length %d" % len(content), head)
        return b"%s\nstream\n%s\nendstream" % (head, content)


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
        return _with_padding(self.key, content)

    def decrypt(self, _, data):
        return _without_padding(self.key, data)


class _Rc4(_Encryption):
    """Revision 3: 128-bit RC4, with passwords in an 8-bit encoding."""

    _PARAMETERS = b"/V 2 /R 3"

    _PADDING = bytes.fromhex("28bf4e5e4e758a4164004e56fffa01082e2e00b6d0683e802f0ca9fe6453697a")

    def __init__(self, user, owner):
        user, owner = (self._padded(password) for password in (user, owner or user))
        owner_key = self._stretched(owner)
        o = self._layered(owner_key, user)
        permissions = _PERMISSIONS.to_bytes(4, "little", signed=True)
        self.key = self._stretched(user + o + permissions + _ID)
        u = self._layered(self.key, hashlib.md5(self._PADDING + _ID).digest()) + bytes(16)
        self.dictionary = b"<< /Filter /Standard %s /Length 128 /P %d /U <%s> /O <%s> >>" % (
            self._PARAMETERS, _PERMISSIONS, u.hex().encode(), o.hex().encode())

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

    def _key_of(self, number, more=b""):
        return hashlib.md5(self.key + number.to_bytes(3, "little") + bytes(2) + more).digest()

    def encrypt(self, number, content):
        return _rc4(self._key_of(number), content)

    decrypt = encrypt


class _Aes128(_Rc4):
    """Revision 4: the same passwords as with RC4."""

    _PARAMETERS = (b"/V 4 /R 4 /CF << /StdCF << /CFM /AESV2 /AuthEvent /DocOpen /Length 16 >> >> "
                   b"/StmF /StdCF /StrF /StdCF")

    def encrypt(self, number, content):
        return _with_padding(self._key_of(number, b"sAlT"), content)

    def decrypt(self, number, data):
        return _without_padding(self._key_of(number, b"sAlT"), data)


CIPHERS = {"rc4": _Rc4, "aes128": _Aes128, "aes256": _Aes256}


def _with_padding(key, content):
    padding = 16 - len(content) % 16
    start = os.urandom(16)
    return start + _aes(key, modes.CBC(start), content + bytes([padding]) * padding)


def _without_padding(key, data):
    decryptor = Cipher(algorithms.AES(key), modes.CBC(data[:16])).decryptor()
    content = decryptor.update(data[16:]) + decryptor.finalize()
    if content[-content[-1]:] != content[-1:] * content[-1]:
        raise ValueError("damaged padding")
    return content[:-content[-1]]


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
