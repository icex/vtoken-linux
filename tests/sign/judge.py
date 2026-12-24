# SPDX-License-Identifier: GPL-3.0-or-later
"""What signed PDFs contain, found out without the libraries that made them: the
bytes that are signed come from the file itself, the rest from openssl."""

import dataclasses
import pathlib
import re
import subprocess
import tempfile
import zlib

_SIGNATURE = re.compile(rb"/ByteRange\s*\[\s*(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s*\]")


@dataclasses.dataclass
class Signature:
    kind: str       # the SubFilter
    end: int        # how much of the file it covers, from the start
    content: bytes  # what is signed: all of that but the signature itself
    cms: bytes


def signatures(pdf):
    """Every signature in the file, in the order in which they were made."""
    found = []
    for match in _SIGNATURE.finditer(pdf):
        start, length, start2, length2 = map(int, match.groups())
        between = pdf[start + length:start2]
        if start != 0 or not re.fullmatch(rb"<[0-9A-Fa-f]+>", between):
            raise ValueError(f"something else than the signature is left out: {between[:20]}…{between[-20:]}")
        dictionary = pdf[pdf.rindex(b" obj", 0, match.start()):pdf.index(b"endobj", start2)]
        kind, = re.findall(rb"/SubFilter\s*/([\w.]+)", dictionary)
        end = start2 + length2
        found.append(Signature(kind.decode(), end, pdf[:length] + pdf[start2:end], bytes.fromhex(between[1:-1].decode())))
    return found


class Form:
    """The form of a document, looked up from the catalog as most programs do it.
    Can read what Poppler and pdfs.py write. `encryption` comes from pdfs.py, too."""

    # Signatures are not encrypted, so they are left out here.
    _STRING = re.compile(rb"/Contents ?<[^>]*>|\(((?:\\.|[^\\()])*)\)|(?<!<)<([0-9A-Fa-f]+)>", re.S)

    def __init__(self, pdf, encryption=None):
        self._size = len(pdf)
        self._objects = b""
        for stream in re.finditer(
                rb"(\d+) 0 obj\n<< /Type /ObjStm /N \d+ /First (\d+).*?/Length (\d+).*?stream\n", pdf, re.S):
            data, first = pdf[stream.end():stream.end() + int(stream[3])], int(stream[2])
            packed = zlib.decompress(encryption.decrypt(int(stream[1]), data) if encryption else data)
            numbers = list(map(int, packed[:first].split()))
            ends = [*numbers[3::2], len(packed) - first]
            for number, position, end in zip(numbers[::2], numbers[1::2], ends):
                self._objects += b"\n%d 0 obj\n%s\nendobj\n" % (number, packed[first + position:first + end])
        self._first_unpacked = len(self._objects)
        self._encryption = encryption
        self._objects += pdf
        catalog = self._last(int(re.findall(rb"/Root (\d+) 0 R", pdf)[-1]))
        self.text = self._value(catalog, b"/AcroForm")
        listed = re.match(rb"\s*\[([^]]*)\]", self._value(self.text, b"/Fields"))[1]
        self._fields = [self._last(int(number)) for number in re.findall(rb"(\d+) 0 R", listed)]

    def _last(self, number):
        """The newest version of the object, with strings that can be read."""
        found = list(re.finditer(rb"(?:^|\n)%d 0 obj(.*?)endobj" % number, self._objects, re.S))[-1]
        if not self._encryption or found.start() < self._first_unpacked:
            return found[1]

        def decrypted(string):
            if string[1] is None and string[2] is None:
                return string[0]
            escapes = {b"r": b"\r", b"n": b"\n"}
            data = (bytes.fromhex(string[2].decode()) if string[2] else
                    re.sub(rb"\\(.)", lambda escape: escapes.get(escape[1], escape[1]), string[1], flags=re.S))
            return b"(%s)" % self._encryption.decrypt(number, data)
        return self._STRING.sub(decrypted, found[1])

    def _value(self, dictionary, key):
        """An array or a dictionary, wherever it is."""
        text = dictionary[dictionary.index(key) + len(key):]
        reference = re.match(rb"\s*(\d+) 0 R", text)
        return self._last(int(reference[1])) if reference else text

    @staticmethod
    def _name(field):
        return re.search(rb"/T \(([^)]*)\)", field)[1].decode("latin-1")

    @property
    def names(self):
        return [self._name(field) for field in self._fields]

    @property
    def signature(self):
        """Name of the field with the last signature. None if there is none."""
        for field in self._fields:
            signature = re.search(rb"/V (\d+) 0 R", field)
            if signature and (found := _SIGNATURE.search(self._last(int(signature[1])))):
                if int(found[3]) + int(found[4]) == self._size:
                    return self._name(field)
        return None


def signer(signature, root):
    """The certificate that made the signature, as PEM. Raises ValueError if the
    signature does not fit the content, or if openssl cannot get from the signer
    to the root with nothing but the certificates in the signature."""
    with tempfile.TemporaryDirectory() as directory:
        directory = pathlib.Path(directory)
        (directory / "cms").write_bytes(signature.cms)
        (directory / "content").write_bytes(signature.content)
        result = subprocess.run(
            ["openssl", "cms", "-verify", "-binary", "-inform", "DER", "-in", directory / "cms",
             "-content", directory / "content", "-CAfile", root, "-no-CApath", "-no-CAstore", "-purpose", "any",
             "-signer", directory / "signer", "-out", "/dev/null"], capture_output=True, text=True)
        if result.returncode != 0:
            raise ValueError(result.stderr)
        return (directory / "signer").read_text()


def signed_attributes(signature):
    """The names of the attributes that are signed along with the content."""
    text = subprocess.run(["openssl", "cms", "-cmsout", "-print", "-noout", "-inform", "DER"], input=signature.cms,
                          capture_output=True, check=True).stdout.decode()
    signed = text[text.index("signedAttrs:"):text.index("signatureAlgorithm:")]
    return re.findall(r"object: (?:id-(?:smime-aa-)?)?(\w+)", signed)
