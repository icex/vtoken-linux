# SPDX-License-Identifier: GPL-3.0-or-later
"""What signed PDFs contain, found out without the libraries that made them: the
bytes that are signed come from the file itself, the rest from openssl."""

import dataclasses
import pathlib
import re
import subprocess
import tempfile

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
