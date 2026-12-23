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


def signature_in_form(pdf):
    """Name of the field with the last signature, looked up from the catalog as
    most programs do it. None if the form does not lead there. Can read what
    Poppler and pdfs.py write."""
    objects = b""
    for stream in re.finditer(rb"/Type /ObjStm /N \d+ /First (\d+).*?stream\n", pdf, re.S):
        packed, first = zlib.decompressobj().decompress(pdf[stream.end():]), int(stream[1])
        numbers = list(map(int, packed[:first].split()))
        ends = [*numbers[3::2], len(packed) - first]
        for number, position, end in zip(numbers[::2], numbers[1::2], ends):
            objects += b"\n%d 0 obj\n%s\nendobj\n" % (number, packed[first + position:first + end])
    objects += pdf

    def last(number):
        return re.findall(rb"(?:^|\n)%d 0 obj(.*?)endobj" % number, objects, re.S)[-1]

    def value(dictionary, key):
        """An array or a dictionary, wherever it is."""
        text = dictionary[dictionary.index(key) + len(key):]
        reference = re.match(rb"\s*(\d+) 0 R", text)
        return last(int(reference[1])) if reference else text

    catalog = last(int(re.findall(rb"/Root (\d+) 0 R", pdf)[-1]))
    listed = re.match(rb"\s*\[([^]]*)\]", value(value(catalog, b"/AcroForm"), b"/Fields"))[1]
    for number in map(int, re.findall(rb"(\d+) 0 R", listed)):
        field = last(number)
        signature = re.search(rb"/V (\d+) 0 R", field)
        if signature and (found := _SIGNATURE.search(last(int(signature[1])))):
            if int(found[3]) + int(found[4]) == len(pdf):
                return re.search(rb"/T \(([^)]*)\)", field)[1].decode("latin-1")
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
