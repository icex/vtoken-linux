// SPDX-License-Identifier: GPL-3.0-or-later
//
// Encrypted by other programs than ours: qpdf, and Python's cryptography.
#pragma once

#include "pdfcipher.h"

/// What a document says about its encryption, and a stream in it. The passwords
/// are "user" and "owner", if nothing else is said.
struct Encryption {
    const char *name;
    QByteArray dictionary;
    QByteArray id; ///< in hexadecimal digits
    vtoken::sign::PdfReference object = {4, 0};
    QByteArray stream = {}; ///< in hexadecimal digits; it says Drawing
    QByteArray user = "user";
    QByteArray owner = "owner";

    vtoken::sign::PdfCipher cipher(const QByteArray &password) const
    {
        vtoken::sign::PdfLimits limits;
        const auto value = vtoken::sign::PdfScanner(dictionary, 0, limits).readValue();
        return vtoken::sign::PdfCipher(value, QByteArray::fromHex(id), password);
    }
};

inline const QByteArray Drawing = "0 0 9 9 re f";

inline const Encryption Rc4With40Bits{
    "RC4, 40 bits",
    "<< /Filter /Standard /V 1 /R 2 /Length 40 /P -12 /U <f65cc3327ec39c500b598c2989971f98aa293ec4c43"
    "558f28b73301c909f729c> /O <94e8094419662a774442fb072e3d9f19e9d130ec09a4d0061e78fe920f7ab62f> >>",
    "26fc81618b6ada77fd04712085c3c192",
    {4, 0},
    "a6fb46b55c9ecdbcc5df02fc",
};

inline const Encryption Rc4With56Bits{
    "RC4, 56 bits, generation 3",
    "<< /Filter /Standard /V 2 /R 3 /Length 56 /P -4 /U <10d1c97d1330286309cf2404e4e8c344000000000000"
    "00000000000000000000> /O <a27a7b650675b4527e798e830f0faa48e71c09d761f15aa15d51758071248e23> >>",
    "000102030405060708090a0b0c0d0e0f",
    {70000, 3},
    "b6415d2e12e3bc9329f146c2",
};

inline const Encryption Rc4With128Bits{
    "RC4, 128 bits",
    "<< /Filter /Standard /V 2 /R 3 /Length 128 /P -1028 /U <c7d2c64463483ad78b874332d9b732a800214469"
    "90b9e4114071a4d9104984c1> /O <0ba3835f88f90388e74e54584125ce142be0de24c6b0d37746e075b891756671> "
    ">>",
    "26fc81618b6ada77fd04712085c3c192",
    {4, 0},
    "007337e377a15cb7ca01201c",
};

inline const Encryption FilterWithRc4{
    "a filter with RC4",
    "<< /Filter /Standard /V 4 /R 4 /Length 128 /P -1028 /EncryptMetadata false /CF << /StdCF << /CFM"
    " /V2 /Length 16 >> >> /StmF /StdCF /StrF /StdCF /U <7f4164b1a668a1502462a5fcf2294fde0021446990b9"
    "e4114071a4d9104984c1> /O <0ba3835f88f90388e74e54584125ce142be0de24c6b0d37746e075b891756671> >>",
    "26fc81618b6ada77fd04712085c3c192",
    {4, 0},
    "1c22c0f60ab5b952f35ed53e",
};

inline const Encryption Aes128{
    "AES-128",
    "<< /Filter /Standard /V 4 /R 4 /Length 128 /P -1028 /CF << /StdCF << /CFM /AESV2 /Length 16 >> >"
    "> /StmF /StdCF /StrF /StdCF /U <c7d2c64463483ad78b874332d9b732a80021446990b9e4114071a4d9104984c1"
    "> /O <0ba3835f88f90388e74e54584125ce142be0de24c6b0d37746e075b891756671> >>",
    "26fc81618b6ada77fd04712085c3c192",
    {4, 0},
    "f7e0007846309b6a6f45b5f426e3fabd902fa6f2385a83f53cd485afff6ecba4",
};

inline const Encryption OldAes256{
    "AES-256, simple hash",
    "<< /Filter /Standard /V 5 /R 5 /Length 256 /P -1028 /CF << /StdCF << /CFM /AESV3 /Length 32 >> >"
    "> /StmF /StdCF /StrF /StdCF /U <4045f0499250a3426a3e24fb46561e2d7b3078fe31a94fd9c24f62506a797f8f"
    "356d81b46238cdf26d23991394c558c3> /UE <68a7439c6cf74dee5987548757b771e66e00fdcb53a4736a0a39074ed"
    "b56b278> /O <d3535884ce54743fe094993eb2481936fc731b21f18b5d7838c4a92b548c787264490a81570a071373b"
    "0fddbc88e13b2> /OE <7d36caa71f737fd1b088be5d52c5b6644a35fbeef0dc9d2dc254a2c3f88e94e4> >>",
    "26fc81618b6ada77fd04712085c3c192",
    {4, 0},
    "d3cfdd76a95368eeefa4fbffe5a8471b790c95f656d70f650e02ec6723758efb",
};

inline const Encryption Aes256{
    "AES-256",
    "<< /Filter /Standard /V 5 /R 6 /Length 256 /P -1028 /CF << /StdCF << /CFM /AESV3 /Length 32 >> >"
    "> /StmF /StdCF /StrF /StdCF /U <20e5e417d3d5fd95c74dc99f4ae9d806d7eb00d07abc4b538a732784634707ed"
    "339920c31ba0b9759aab612f8dde4850> /UE <ec33678ac0bf1f65a2ef55134365a012a8d25f23cd0ff0e63892cee9e"
    "0d1bbab> /O <ef3032095692b7a9fd2dfb5480afa54e94b2a8cc5638d9cbd778bd6c49b41ee0b6c9a31fe2c7d7163db"
    "a3bd4558a86cd> /OE <d9ab678fa25fb4fbb447dd05d97928a41e03fc5d91111e2dbfa9b937f6358ee7> >>",
    "26fc81618b6ada77fd04712085c3c192",
    {4, 0},
    "5d37a46f9bad9c0ca0b356a4840d2535a646cd2d703851e5cb571b54abd5556e",
};

inline const Encryption LongPasswords{
    "AES-256, long passwords",
    "<< /Filter /Standard /V 5 /R 6 /Length 256 /P -1028 /CF << /StdCF << /CFM /AESV3 /Length 32 >> >"
    "> /StmF /StdCF /StrF /StdCF /U <aa38da2562e9a9994ad5095cc769ae7630332f04912f89f8ddd0d8750009ff00"
    "aa179889d6a6d32ae9c043d4274d17d8> /UE <d689c504fc60d46cc13ba8b9d6865f6a5fc9f2abd2836d7427c3723b1"
    "35722b1> /O <a63477e4ddd2072c2624563dfa549fd49d3c5ff48e9223b71c4f6630d0f1cdd65235bb77d0a8735e4bd"
    "bb2258ceb751f> /OE <d73077ae13f0998b652acafc6d8183cfc71006fb9edd3f6e63eaaf6c481b2f16> >>",
    "26fc81618b6ada77fd04712085c3c192",
    {4, 0},
    "3ebdad4b504419e815fdec7ffbc0e8351cbe87b5dc236070e483422f9c8848df",
    QByteArray(127, 'u'),
    QByteArray(127, 'o'),
};

/// Both passwords are "same". The owner's leads to another key.
inline const Encryption TwoKeys{
    "two keys",
    "<< /Filter /Standard /V 5 /R 6 /Length 256 /P -4 /CF << /StdCF << /CFM /AESV3 /Length 32 >> >> /"
    "StmF /StdCF /StrF /StdCF /U <1ce1e964563447d5775d9f4c681af198c5071ce4353495c133ed2408a57046af457"
    "c769f39d8644199c0e5bdbcfbc85b> /UE <dbe36e742e1a406ba040484595002c9e4cc31ef4200fb64fc7483863b25c"
    "da86> /O <71dbbfcf036ddd33f89571683822b3ff91e6ee64bfa945b0b172ffff1f0d0a7337ce91cbde1fc1b0ea6b44"
    "f130436dd7> /OE <22d1a5b37dbe994b63796fcdf8482a0ba639ac93ca5c2e3179525f42cb567e31> >>",
    "",
};
/// The former is in there, the latter would be right.
inline const QByteArray OwnersKey = "22d1a5b37dbe994b63796fcdf8482a0ba639ac93ca5c2e3179525f42cb567e31";
inline const QByteArray UsersKey = "86b014281b0f9884ab7e7b4fa919b69c7fb0ce861238ba485ed4aa6a670e26c4";
