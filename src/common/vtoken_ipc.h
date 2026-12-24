/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Wire protocol between libvtoken-pkcs11.so (loaded into browsers) and the
 * vtoken app. Plain C so that both sides share one definition.
 *
 * Transport
 *   A SOCK_STREAM Unix socket at $XDG_RUNTIME_DIR/vtoken/agent.sock
 *   (/run/user/<uid>/vtoken/agent.sock when XDG_RUNTIME_DIR is unset). The
 *   environment variable VTOKEN_SOCKET overrides the path; it is ignored in
 *   set-uid programs. Both sides check with SO_PEERCRED that the other end
 *   runs as the same user. Browsers from Snap have a runtime directory of their
 *   own, $XDG_RUNTIME_DIR/snap.<name>, so the app has a second socket for each of
 *   them there; see src/common/snaps.h.
 *
 *   One request per connection: connect, send one request frame, read one
 *   response frame, close. A client that hangs up before the response has
 *   arrived cancels its request, and the app closes the popup.
 *
 * Frame
 *   header   u32 magic, u16 version, u16 type, u32 status, u32 length
 *   payload  <length> bytes, the fields listed below in that order
 *
 *   All integers are big-endian. A "blob" is a u32 byte count followed by the
 *   bytes. Text is UTF-8 without a terminating NUL. Trailing bytes after the
 *   last field are an error.
 *
 *   In a request, status is 0. A response repeats the request's type with
 *   VTK_RESPONSE set. Its payload is empty unless status is VTK_OK.
 */
#ifndef VTOKEN_IPC_H
#define VTOKEN_IPC_H

#include <stdint.h>

#define VTK_MAGIC 0x56544B31u /* "VTK1" */
#define VTK_VERSION 1u
#define VTK_HEADER_SIZE 16u
#define VTK_MAX_PAYLOAD (1024u * 1024u)
#define VTK_MAX_CERTS 64u
#define VTK_KEY_ID_SIZE 32u
#define VTK_RESPONSE 0x8000u

#define VTK_SOCKET_ENV "VTOKEN_SOCKET"
#define VTK_SOCKET_DIR "vtoken"
#define VTK_SOCKET_NAME "agent.sock"

/* What browsers and signing programs see. The label has no ':' because NSS
 * writes nicknames as "token:certificate". */
#define VTK_TOKEN_LABEL "Paperless vToken"

enum vtk_request {
    /* Is there a token? Asked often, so it must be answered at once.
     *   request:  (empty)
     *   response: u32 present     0 or 1
     *             u32 generation  changes whenever the certificates change;
     *                             0 when present is 0 */
    VTK_STATUS = 1,

    /* Everything on the token.
     *   request:  (empty)
     *   response: u32 generation
     *             u32 count (<= VTK_MAX_CERTS), then for each certificate
     *               blob id            SHA-256 of the DER certificate
     *               u32  kind          enum vtk_cert_kind
     *               blob label         unique within the token
     *               blob certificate   DER
     *               blob issuer        DER Name
     *               blob serial        DER INTEGER, including tag and length
     *               blob subject       DER Name
     *               blob start date    8 ASCII digits, YYYYMMDD, UTC
     *               blob end date      same
     *               blob modulus       big-endian, no leading zeros;
     *                                  empty unless kind is VTK_CERT_USER
     *               blob exponent      same */
    VTK_LIST = 2,

    /* Sign with a user certificate's key. Answered only once the user has
     * typed the code or given up, so it can take minutes.
     *   request:  blob key id        VTK_KEY_ID_SIZE bytes, from VTK_LIST
     *             u32  mechanism     enum vtk_mechanism
     *             u32  hash          enum vtk_hash; for VTK_MECH_RSA_PKCS it is
     *                                VTK_HASH_NONE, the data already names it
     *             u32  mgf hash      enum vtk_hash, VTK_HASH_NONE likewise
     *             u32  salt length   bytes, 0 for VTK_MECH_RSA_PKCS
     *             blob data          VTK_MECH_RSA_PKCS: DER DigestInfo
     *                                VTK_MECH_RSA_PSS: the bare hash
     *             blob document      what is being signed, to show to the
     *                                user; may be empty, and is ignored
     *                                unless vtoken-sign sends it
     *   response: blob signature     as long as the modulus */
    VTK_SIGN = 3
};

enum vtk_cert_kind {
    VTK_CERT_USER = 1, /* has a private key */
    VTK_CERT_CA = 2    /* an issuer, for building chains */
};

enum vtk_mechanism { VTK_MECH_RSA_PKCS = 1, VTK_MECH_RSA_PSS = 2 };

enum vtk_hash {
    VTK_HASH_NONE = 0,
    VTK_HASH_SHA1 = 1,
    VTK_HASH_SHA256 = 2,
    VTK_HASH_SHA384 = 3,
    VTK_HASH_SHA512 = 4
};

enum vtk_status {
    VTK_OK = 0,
    VTK_ERR_PROTOCOL = 1,       /* malformed request, or another version */
    VTK_ERR_NO_TOKEN = 2,       /* no certificates: signed out */
    VTK_ERR_UNKNOWN_KEY = 3,    /* the key id is not on the token any more */
    VTK_ERR_BAD_DATA = 4,       /* unsupported mechanism, parameters or data */
    VTK_ERR_CANCELLED = 5,      /* the user closed the popup, or the app quit */
    VTK_ERR_LOGIN_REQUIRED = 6, /* sign in first, then try again */
    VTK_ERR_BUSY = 7,           /* too many requests, waiting or in a short time */
    VTK_ERR_FAILED = 8          /* wrong code, network or server trouble */
};

#endif
