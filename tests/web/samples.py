# SPDX-License-Identifier: GPL-3.0-or-later
"""PDF files for the tests, written by hand because no PDF library is at hand
and because rotated pages have to be exactly what we want them to be."""

import textwrap

A4 = (595.3, 841.9)

# Letters that Helvetica's usual encoding lacks, and their names. They are
# numbered from 128. Poppler knows the widths of the letters by these names; it
# draws the "ț" with a cedilla, though.
EXTRA = {"Ă": "Abreve", "ă": "abreve", "Ș": "Scommaaccent", "ș": "scommaaccent",
         "Ț": "Tcommaaccent", "ț": "tcommaaccent"}


def _encode(text):
    plain = b"".join(bytes([128 + list(EXTRA).index(c)]) if c in EXTRA else c.encode("cp1252") for c in text)
    return b"(" + plain.replace(b"\\", b"\\\\").replace(b"(", b"\\(").replace(b")", b"\\)") + b")"


def pdf(pages):
    """pages: a list of (width, height, rotate, lines) with the size as displayed
    and lines as (x, y from the top, font size, bold, text)."""
    objects = [b"<</Type/Catalog/Pages 2 0 R>>", b""]
    names = "".join(f"/{name}" for name in EXTRA.values())
    encoding = f"<</Type/Encoding/BaseEncoding/WinAnsiEncoding/Differences[128{names}]>>"
    for font in ("Helvetica", "Helvetica-Bold"):
        objects.append(f"<</Type/Font/Subtype/Type1/BaseFont/{font}/Encoding{encoding}>>".encode())
    kids = []
    for width, height, rotate, lines in pages:
        content = b"0.13 0.15 0.16 rg\n"
        box = (width, height) if rotate in (0, 180) else (height, width)
        # Turned the other way first, so that the text is upright when displayed.
        content += {0: b"", 90: b"0 1 -1 0 %.1f 0 cm\n" % box[0],
                    180: b"-1 0 0 -1 %.1f %.1f cm\n" % box,
                    270: b"0 -1 1 0 0 %.1f cm\n" % box[1]}[rotate]
        for x, y, size, bold, text in lines:
            content += b"BT /F%d %.1f Tf %.1f %.1f Td %s Tj ET\n" % (
                2 if bold else 1, size, x, height - y, _encode(text))
        objects.append(b"<</Length %d>>stream\n%sendstream" % (len(content), content))
        objects.append(f"<</Type/Page/Parent 2 0 R/MediaBox[0 0 {box[0]} {box[1]}]/Rotate {rotate}"
                       f"/Contents {len(objects)} 0 R/Resources<</Font<</F1 3 0 R/F2 4 0 R>>>>>>".encode())
        kids.append(f"{len(objects)} 0 R")
    objects[1] = f"<</Type/Pages/Count {len(kids)}/Kids[{' '.join(kids)}]>>".encode()

    data, offsets = b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n", []
    for number, body in enumerate(objects, 1):
        offsets.append(len(data))
        data += b"%d 0 obj%s\nendobj\n" % (number, body)
    start = len(data)
    data += b"xref\n0 %d\n0000000000 65535 f \n" % (len(objects) + 1)
    data += b"".join(b"%010d 00000 n \n" % offset for offset in offsets)
    return data + b"trailer<</Size %d/Root 1 0 R>>\nstartxref\n%d\n%%%%EOF\n" % (len(objects) + 1, start)


CLAUSES = """Obiectul contractului
Prestatorul se obligă să execute lucrările de amenajare a spațiului din Str. Morii nr. 7, Cluj-Napoca, potrivit devizului din Anexa 1, iar beneficiarul se obligă să plătească prețul convenit la termenele de mai jos.
Durata
Lucrările încep la 12 ianuarie 2027 și se încheie cel târziu la 30 aprilie 2027. Termenul se prelungește cu timpul în care lucrările au fost oprite din vina beneficiarului sau din cauza vremii.
Prețul și plata
Prețul total este de 48.600 lei, fără TVA. Se plătește în trei tranșe egale: la semnare, la jumătatea lucrărilor și la recepție. Facturile se achită în 15 zile de la primire, prin transfer bancar.
Obligațiile prestatorului
Prestatorul lucrează cu personal calificat, respectă normele de siguranță și răspunde pentru pagubele produse din vina sa. Materialele au certificate de conformitate, care se predau la recepție.
Obligațiile beneficiarului
Beneficiarul asigură accesul la spațiu, la apă și la curent electric și anunță în scris orice modificare a proiectului. Modificările se execută numai după semnarea unui act adițional.
Garanția
Garanția lucrărilor este de 24 de luni de la recepție. În acest timp prestatorul remediază gratuit defectele, în cel mult zece zile de la anunțarea lor.
Încetarea contractului
Contractul încetează la terminarea lucrărilor sau prin acordul părților. Dacă una dintre părți nu își respectă obligațiile, cealaltă poate cere rezilierea după o notificare de 15 zile.
Litigii
Neînțelegerile se rezolvă pe cale amiabilă. Dacă nu se ajunge la o înțelegere, sunt competente instanțele din Cluj-Napoca.""".split("\n")


def contract(pages=3):
    """A contract that looks like one, with room for signatures at the end."""
    sheets = []
    for number in range(pages):
        lines = [(300, 806, 9, False, f"Pagina {number + 1} din {pages}")]
        y = 80
        if number == 0:
            lines += [(72, 84, 17, True, "Contract de prestări servicii"),
                      (72, 104, 10.5, False, "nr. 114 din 15 decembrie 2026"),
                      (72, 140, 10.5, False, "între Atelier Nordic SRL, prestator, și Casa Verde SRL, beneficiar")]
            y = 176
        clauses = [CLAUSES[(number * 6 + i) % len(CLAUSES)] for i in range(10 if number < pages - 1 else 6)]
        for index, clause in enumerate(clauses):
            title = index % 2 == 0
            y += 16 if title else 0
            for line in textwrap.wrap(clause, 86):
                lines.append((72, y, 11 if title else 10.5, title, line))
                y += 15
        if number == pages - 1:
            lines += [(72, 690, 10.5, True, "Prestator"), (72, 706, 10.5, False, "Atelier Nordic SRL"),
                      (380, 690, 10.5, True, "Beneficiar"), (380, 706, 10.5, False, "Casa Verde SRL")]
        sheets.append((*A4, 0, lines))
    return pdf(sheets)


def rotated():
    """Pages stored turned by 0, 90, 180 and 270 degrees, all upright when displayed."""
    landscape = (A4[1], A4[0])
    return pdf([(*(A4 if rotate in (0, 180) else landscape), rotate,
                 [(60, 80, 20, True, f"Stored turned by {rotate}°"), (60, 110, 12, False, "The top left corner")])
                for rotate in (0, 90, 180, 270)])


def book(pages=500):
    return pdf([(*A4, 0, [(72, 100, 60, True, str(number + 1)), (72, 140, 12, False, "Un document lung")])
                for number in range(pages)])
