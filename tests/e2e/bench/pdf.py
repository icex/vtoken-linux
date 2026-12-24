# SPDX-License-Identifier: GPL-3.0-or-later
"""A PDF to sign, and a check of the result that shares nothing with the program
that signed it: only the byte range is read from the file, the rest is openssl."""

import re
import subprocess
import tempfile


def sample():
    """A PDF with one A4 page. For the Chinese line, \u5408\u540c, a program needs a table that is not in the file."""
    text = b"BT /F1 24 Tf 72 760 Td (Contract) Tj /F2 24 Tf 0 -40 Td <BACFCDAC> Tj ET"
    objects = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Contents 4 0 R"
        b" /Resources << /Font << /F1 5 0 R /F2 6 0 R >> >> >>",
        b"<< /Length %d >>\nstream\n%s\nendstream" % (len(text), text),
        b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
        b"<< /Type /Font /Subtype /Type0 /BaseFont /SimSun /Encoding /GBK-EUC-H /DescendantFonts [7 0 R] >>",
        b"<< /Type /Font /Subtype /CIDFontType2 /BaseFont /SimSun /FontDescriptor 8 0 R"
        b" /CIDSystemInfo << /Registry (Adobe) /Ordering (GB1) /Supplement 2 >> >>",
        b"<< /Type /FontDescriptor /FontName /SimSun /Flags 4 /FontBBox [0 -141 1000 859] /ItalicAngle 0"
        b" /Ascent 859 /Descent -141 /CapHeight 683 /StemV 80 >>",
    ]
    pdf = b"%PDF-1.7\n"
    table = b"0000000000 65535 f \n"
    for number, content in enumerate(objects, 1):
        table += b"%010d 00000 n \n" % len(pdf)
        pdf += b"%d 0 obj\n%s\nendobj\n" % (number, content)
    return pdf + (b"xref\n0 %d\n%strailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n"
                  % (len(objects) + 1, table, len(objects) + 1, len(pdf)))


def signer(pdf, authority):
    """The subject of the certificate that signed a PDF.

    Raises ValueError unless there is exactly one signature, it covers the
    whole file and the certificate was issued by the given authority.
    """
    ranges = re.findall(rb"/ByteRange\s*\[\s*(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s*\]", pdf)
    if len(ranges) != 1:
        raise ValueError(f"{len(ranges)} signatures instead of one")
    start, length, start2, length2 = map(int, ranges[0])
    if start != 0 or start2 + length2 != len(pdf):
        raise ValueError(f"the signature covers {ranges[0]} of {len(pdf)} bytes")
    signature = bytes.fromhex(pdf[length:start2].strip(b"<>").decode())

    with tempfile.TemporaryDirectory() as directory:
        def write(name, data):
            with open(f"{directory}/{name}", "wb") as file:
                file.write(data)
            return file.name

        certificate = f"{directory}/signer.pem"
        result = subprocess.run(
            ["openssl", "cms", "-verify", "-binary", "-inform", "DER", "-in", write("signature", signature),
             "-content", write("content", pdf[:length] + pdf[start2:]), "-CAfile", authority, "-partial_chain",
             "-purpose", "any", "-signer", certificate, "-out", "/dev/null"], capture_output=True, text=True)
        if result.returncode:
            raise ValueError(result.stderr)
        return subprocess.run(["openssl", "x509", "-in", certificate, "-noout", "-subject", "-nameopt", "utf8"],
                              capture_output=True, text=True, check=True).stdout
