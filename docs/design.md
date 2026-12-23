# Design

This app lets a certSIGN *Paperless vToken* certificate, whose private key stays
on certSIGN's servers (webSIGN), be used on Linux as if it were in a smart card
reader. certSIGN ships such an app for Windows and macOS only.

What it is for, in order of importance:

1. Log in to ANAF, and to any other site that asks for a certificate, in Brave,
   Chromium and Firefox.
2. Sign PDFs in the browser, with the document staying on this computer.
3. Feel like the original: a tray app, a sign-in window, and a popup that asks
   for the 2FA code **every time** the certificate is used.

It targets KDE Plasma 6 on Wayland. Nothing of certSIGN's is included: no code,
no logo, no icons. The app says it is unofficial.

## Parts

| Part | What it is | Source |
|---|---|---|
| `libvtoken-pkcs11.so` | PKCS#11 module that browsers load. C, only libc and pthreads. Knows nothing about webSIGN; it asks the app over a Unix socket. | `src/module` |
| `vtoken` | Tray app: sign-in, certificates, 2FA popup, webSIGN client, socket server. C++20, Qt 6 Widgets, KDE Frameworks 6. | `src/core`, `src/app` |
| `vtoken-sign` | Serves the PDF signing page on loopback, for one document, then exits. A separate process so that PDF parsing never happens next to the session token. C++20, libmicrohttpd, Poppler, NSS. | `src/sign` |
| browser extension | Button for Brave and Chromium: signs the PDF open in the current tab. | `src/browser/extension` |
| `vtoken-browser-host` | Native messaging host: takes the PDF from the extension and starts `vtoken-sign`. C++20, QtCore only. | `src/browser/host` |
| `vtoken-setup` | Connects the module to browsers, reversibly. C++20, QtCore only. | `src/setup` |

```
Brave / Firefox ──C_Sign──► libvtoken-pkcs11.so ──socket──► vtoken ──https──► webSIGN
                                    ▲                          │
page in the browser ──http──► vtoken-sign ──NSS────────────────┘ popup asks for the code
```

`vtoken-sign` uses the same module as the browsers, so every signature goes
through the same popup.

## Installed files

Relative to the prefix (`~/.local` or `/usr`). Programs find their prefix from
`/proc/self/exe`, never from a compiled-in absolute path; `src/common/paths.h`
does this for all of them.

```
bin/vtoken  bin/vtoken-sign  bin/vtoken-setup
lib/vtoken/libvtoken-pkcs11.so
lib/vtoken/vtoken-browser-host
share/applications/vtoken.desktop           tray app
share/applications/vtoken-sign.desktop      "Sign PDF with vTOKEN", MimeType=application/pdf
share/icons/hicolor/scalable/apps/vtoken.svg
share/icons/hicolor/symbolic/apps/vtoken-symbolic.svg, vtoken-off-symbolic.svg, vtoken-attention-symbolic.svg
share/knotifications6/vtoken.notifyrc
share/kio/servicemenus/vtoken-sign.desktop  Dolphin; must be executable
share/locale/<lang>/LC_MESSAGES/vtoken.mo
share/vtoken/extension/                     the unpacked browser extension
```

User data:

| Path | Content |
|---|---|
| `$XDG_CONFIG_HOME/vtokenrc` | settings, below |
| `$XDG_CONFIG_HOME/vtoken/sign.json` | preferences of the signing page |
| `$XDG_DATA_HOME/vtoken/certificates.json` | public certificates from the last sign-in, mode 0600 |
| `$XDG_CACHE_HOME/vtoken/issuers/<sha256>.der` | issuer certificates |
| `$XDG_STATE_HOME/vtoken/vtoken.log` | log, 0600, rotated at 1 MiB to `.1` |
| `$XDG_RUNTIME_DIR/vtoken/` | mode 0700: `agent.sock` (0600), temporary PDFs |

`vtokenrc`:

```ini
[General]
Language=            ; en, ro, fr, sq; empty follows the desktop
[Session]
ClientId=            ; account GUID remembered by webSIGN's sign-in
[Server]
RootUrl=https://websign.ro
CompatVersion=1.0.9581.20968   ; version of the original app we speak like
CaFile=              ; extra PEM root for tests
```

The interface between the core and the windows is `src/core/agent.h` and
`src/core/state.h`, plus `src/core/startup.h` for `main()`.

## Behaviour of the app

### Start and exit

- Single instance (`KDBusService::Unique`, D-Bus name `local.vtoken.vtoken`). A
  second start hands its arguments to the first and exits.
- `vtoken`: tray icon plus the sign-in window, like the original.
- `vtoken --background`: tray icon only. Used for autostart and by `vtoken-sign`.
- `vtoken --sign-in`, `--sign-pdf [FILE]`, `--connect-browsers`: do that, now.
- Exit from the tray menu asks "Do you want to log out …?" when signed in:
  yes signs out first, no just exits, cancel stays.

### Certificates outlive the sign-in

webSIGN's access token lives in memory only and expires. The *public*
certificates are remembered on disk until sign-out, so the token stays visible
to browsers while the app runs, and a sign-in happens when a signature needs
one. Without this, a site would answer "no certificate" whenever the sign-in had
lapsed, with no hint why.

- Token present ⇔ the app runs and has at least one certificate.
- `generation` in the protocol is derived from the certificate ids, so
  restarting the app does not invalidate anything.
- Only RSA certificates are offered; others are logged and skipped. Expired
  certificates are skipped as well, unless there is no valid one.
- Labels are the holder's common name; when two certificates share it, the year
  of expiry and then the end of the serial number make them unique. `:` becomes
  a space.
- Issuers: follow the AIA `caIssuers` URL (http or https, at most 3 redirects,
  64 KiB, 10 s), up to 4 levels, stop before the self-signed root. Accept a
  certificate only if it verifies the signature of the one below it. Failing to
  get an issuer is not an error.

### Sign-in

OAuth device flow, so the app never sees the password.

1. Fetch the configuration and check the version.
2. Ask for a device code, open the approval page in the browser, poll.
3. Take `base_uri` and `issued_for` from the token: load the configuration again
   from that root and remember the client id.
4. Load the certificates, then their issuers. Show the notification "The virtual
   token was connected automatically."

### Signing

One request at a time, others queue (at most 8, then `VTK_ERR_BUSY`).

1. Validate: known key id; for PKCS#1 v1.5 a well-formed DigestInfo for SHA-1,
   256, 384 or 512; for PSS a hash of the right length, and mgf hash equal to
   hash. Anything else is `VTK_ERR_BAD_DATA`, without a popup.
2. If there is no valid access token, emit `signInNeeded` and wait for the
   sign-in; the sign-in window says who is waiting, and there is no popup yet.
   Exception: **Firefox** (see below).
3. Show the popup **at once** in phase `Preparing`, so the user sees who is
   asking while webSIGN is contacted.
4. CreateSession → uploadjson → sign → signingParams → phase `EnterCode`.
5. The code: spaces are stripped. The code accepted last is refused locally with
   `CodeAlreadyUsed`, because an authenticator code works only once.
6. authorize. If refused: `WrongCode`, up to 3 tries on the same session. The
   original gives up after one. If webSIGN answers a later try with an HTTP
   error, start over with a new session.
7. Download the signature and verify it with the requested certificate's public
   key before handing it out. The request does not tell webSIGN which
   certificate to use, so a mismatch is possible in principle; it is reported as
   `CertificateMismatch` and the log says which certificate matched, if any.

- HTTP 401 at any step: drop the access token, take the popup away, sign in as
  in step 2, restart the request. Once per request.
- The popup gives up 5 minutes after the code prompt appeared; "Resend" starts
  the 5 minutes again.
- If the program hangs up, the popup closes.
- After the user refuses a request, further requests from the same process
  within 3 seconds are refused too, so that a browser's automatic retry does not
  bring the popup straight back.
- On failure the program is told immediately; the popup stays in phase `Failed`
  with the reason until dismissed or replaced by the next request.

**Firefox** runs C_Sign on the thread that does all its networking. If the
sign-in page then opens in that same Firefox, neither can finish. So when a
Firefox-family process (`firefox*`, `librewolf`, `waterfox`, `zen*`,
`floorp`, `thunderbird*`) needs a sign-in first, it is answered
`VTK_ERR_LOGIN_REQUIRED` at once and `signInNeeded(…, mustRetry = true)` is
emitted.

**ANAF** closes the connection 180 seconds after asking for the certificate
(measured). For a browser request the popup says so when that time is up: the
page has probably stopped waiting.

### Who is asking

From `SO_PEERCRED`: pid → `/proc/<pid>/exe` → a friendly name and icon (Brave,
Chromium, Google Chrome, Firefox, Vivaldi, Microsoft Edge, Opera, Thunderbird,
LibreOffice, Okular), else the file name. `vtoken-sign` sends the document's
name. Names are for display: control and bidirectional characters are removed
and long names shortened. This informs the user; it is not an access check.

## User interface

KDE palette, fonts and icons, so it follows light and dark themes. Layout and
wording follow the original. Primary buttons keep the original's look: #007FFF,
hover #003FBF, disabled #BFBFBF, white text, radius 5. Languages: English,
Romanian, French, Albanian.

**Sign-in window.** 500×540, fixed, centred. Language selector top right. Centre
column 340 wide: logo and "vTOKEN" (24 px, medium), the description, the "Sign
in" button (200×50, 20 px) with the failure text in red under it, then the
instructions. "User manual" link bottom right. While something is going on a
translucent overlay covers the window, with eight dots fading in a circle
(1.6 s); while waiting for approval it also shows what to do, the user code,
"Open the page again" and "Cancel". An optional panel at the bottom, with a line
above it, carries one message at a time: a required update (red), browsers not
connected yet, or an optional update (grey).

**2FA popup.** Always on top, centred, in the task bar, on all desktops, focus in
the code field. Margin 24, content 360 wide. From top to bottom: who asks and
for what; the instruction for the kind of code; for e-mail and SMS an orange
clock and a mm:ss countdown from 5:00; the code field (120×40, 18 px), which
accepts digits only and needs at least 4 (red border and tooltip otherwise); a
red line for problems; OK (60×40, the default button, disabled while the code is
missing or invalid); "Resend Code" for e-mail and SMS. Closing the window or
pressing Esc refuses the request.

Wayland does not let a program put its own window on top, so the popup asks KWin
through its scripting interface (`org.kde.kwin.Scripting`): find the window by
pid and caption, set `keepAbove` and `onAllDesktops`, activate it. The script is
unloaded a second or more later; unloading it immediately stops it from running.
Where that interface is missing the popup is an ordinary window.

**Tray menu.** State line ("Signed in as …" / "Not signed in"), Sign in… / Sign
out, Sign a PDF…, Connect browsers…, Start at login (checkbox), User manual,
About, Exit. Left click opens the menu. Tooltip "Paperless vToken" and the state.

**Connect browsers dialog.** One row per target from `vtoken-setup status
--json`, each with Connect or Disconnect, and a note that the browser has to be
restarted. Offered on the sign-in window while nothing is connected. The app
never changes a browser's certificate store without that click.

**Notifications** (`vtoken.notifyrc`): `ready`, `signInNeeded`, `problem`.

## webSIGN protocol

Observed from the original app, version 1.0.9581.20968. All URLs must be https.

Every request carries

- `User-Agent: vToken-x64/<CompatVersion> (Linux; x64) vtoken-linux/<version>`.
  The server answers 404 to user agents it does not know, and decides from the
  version whether an update is needed.
- `X-Machine-Id: value <64 hex digits>`: SHA-256 of `/etc/machine-id` and the
  text "vtoken-linux", so the real machine id is not disclosed.

Redirects are not followed; cookies are kept for the lifetime of the app.

**Configuration**: `GET {root}/assets/data/appConfig.json` → `apiUrl`,
`authorizationServerUrl` (and more).

**Version**: `GET {api}/api/vToken/CheckVersion` →
`{"response":{"upgrade":"no|can|must","downloadURL":"…","upgradeMandatoryDate":"…"}}`.
"must" is shown but does not block the sign-in button: this app cannot install
the update, and the server decides anyway (427).

**Sign-in**

- `POST {auth}/oauth2/device?group_id=FC8CBC92-38FC-439D-A3B2-E063E1F82181&applicationName=paperLESS%20vTOKEN`
  with an empty body. With a remembered client id, `client_id=<id>` replaces
  `group_id`. → `device_code`, `user_code`, `verification_uri`,
  `verification_uri_complete`, `expires_in`; `interval` is missing, use 5 s.
- `POST {auth}/oauth2/token`, form encoded: `grant_type=urn:ietf:params:oauth:grant-type:device_code`,
  `device_code`, and `group_id` or `client_id` as above. 400 with `error`
  `authorization_pending` → keep polling; `slow_down` → 5 s longer interval;
  anything else is final. 200 → `access_token` (a JWT), `expires_in`.
- Sign-out: open `{auth}/account/forcelogout?{group_id|client_id}=…&disableLoginRedirect=True`
  in the browser.

**API**, with `Authorization: Bearer <token>`. JSON unless noted; responses wrap
their data in `response`.

| Call | Body → answer |
|---|---|
| `GET api/certificates/get` | → `response.certificates[]`: `value` (base64 DER), `keyId.value`, `issuer.value`, `serial.value`, `subject.value` |
| `POST api/signingsession/CreateSession` | `{}` → `response.signingSessionId` |
| `POST api/file/uploadjson` | `{signingSessionId, files:[{name, content}]}` → `response.fileId`. PKCS#1 v1.5: name `data.digestinfo.pkcs1`, content the DigestInfo. PSS: name `data.hash.pkcs1`, content the hash. Content is base64. |
| `POST api/paperlessfilessign/sign` | `{signingSessionId}`, for PSS also `pssparams:{hashalgorithm:"sha256", maskalgorithm:"mgf1sha256", saltlength:"32"}` (a string) |
| `GET api/paperlessfilessign/signingParams/{session}` | → `authorizationMechanism`: `TOTP`, `OTP over email`, `OTP over SMS`, `No OTP`; `censoredPhoneNumber`. **Not** wrapped in `response`. |
| `POST api/paperlessfilessign/resendAuthorizationCode` | `{signingSessionId}` |
| `POST api/paperlessfilessign/authorize` | `{signingSessionId, authorizationCode}` → `response.authorizationSucceded` (sic) |
| `GET api/file/download/{fileId}` | `Accept: application/octet-stream` → the raw signature |

401: sign in again. 404: not found. 427: update required.

Nothing after the sign-in page has been tried against the real server yet.
Everything there is from reading the original, so answers must be parsed
defensively and problems logged in enough detail to fix them from the log alone.

## Between module and app

See `src/common/vtoken_ipc.h`.

The module exports `C_GetFunctionList` and two helpers for `vtoken-sign`, which
finds them with `dlsym`:

```c
void vtoken_set_document(const char *utf8);  /* name sent with later VTK_SIGN requests; NULL clears */
void vtoken_cancel_pending(void);            /* makes running C_Sign calls return CKR_FUNCTION_CANCELED */
```

One slot, with `CKF_REMOVABLE_DEVICE`; one token, without `CKF_LOGIN_REQUIRED`.
Per user certificate: a certificate, a private and a public key object with the
same `CKA_ID`; per issuer: a certificate with category "authority". Mechanisms:
`CKM_RSA_PKCS` and `CKM_RSA_PKCS_PSS`, signing only. The module never starts the
app. When the app goes away or the generation changes, open sessions become
invalid, which is how NSS notices a changed token.

## PDF signing

### `vtoken-sign`

`vtoken-sign [--name NAME] [--take] [--print-url] [FILE]`

- Listens on 127.0.0.1, random port. Opens
  `http://127.0.0.1:<port>/#<launch code>` in the default browser.
- `--print-url`: print that URL as one line on stdout instead, after detaching,
  so that the caller can wait for end of file.
- `--name`: name to show and to derive the result's name from.
- `--take`: FILE is a private temporary copy; delete it once loaded, and do not
  offer to save next to it.
- Starts `vtoken --background` if the app is not running.
- Exits 15 s after the page said goodbye, or after 10 minutes without a request,
  but not while a signature is under way.

NSS is initialised with `NSS_NoDB_Init` and `SECMOD_LoadUserModule` before
Poppler first uses it. Poppler's own initialisation then changes nothing, so no
browser certificate store is opened. Checked with Poppler 26.12 and NSS 3.135.
NSS and Poppler calls run on one worker thread.

Two formats. The default is `adbe.pkcs7.detached`, what Adobe Reader produces by
default and what ANAF's instructions assume. The other is PAdES
(`ETSI.CAdES.detached`), the EU standard. Signing appends to the file, so earlier
signatures stay valid.

### Loopback protections

- `Host` must be exactly `127.0.0.1:<port>`. `Origin`, if sent, must be
  `http://127.0.0.1:<port>`. `Sec-Fetch-Site`, if sent, must be `same-origin` or
  `none`. Otherwise 403.
- The launch code (32 random bytes, base64url) works once, for 2 minutes. It is
  exchanged for a session key that every other `/api/` call sends in
  `X-VToken-Key`. So neither browser history nor the process list gives access.
- `Content-Security-Policy: default-src 'none'; script-src 'self'; style-src
  'self'; img-src 'self' blob:; connect-src 'self'; font-src 'self';
  base-uri 'none'; form-action 'none'; frame-ancestors 'none'`, plus
  `X-Content-Type-Options: nosniff`, `Referrer-Policy: no-referrer`,
  `Cross-Origin-Opener-Policy: same-origin`,
  `Cross-Origin-Resource-Policy: same-origin`, `Cache-Control: no-store`.
- No CORS headers, ever.

### HTTP API

Errors are `{"error":"<code>"}` with a 4xx or 5xx status.

| Call | Meaning |
|---|---|
| `POST /api/session` `{"code":"…"}` | → `{"key":"…"}`; 403 `bad-code` |
| `GET /api/state` | → State, below. The page calls it at least once a minute; that is the sign of life. |
| `PUT /api/document?name=…` | body: the PDF, at most 200 MiB → Document; 413 `too-large`, 415 `not-a-pdf` |
| `POST /api/document/password` `{"password":"…"}` | → Document; 403 `wrong-password` |
| `DELETE /api/document` | → 204 |
| `GET /api/pages/<index>?width=<50…3000>` | → PNG of the page, index from 0 |
| `POST /api/sign` | body: SignRequest → 202; 409 `busy`; 400 `bad-request`; 404 `unknown-certificate` |
| `GET /api/sign` | → SignStatus |
| `DELETE /api/sign` | cancel → 204 |
| `GET /api/result` | the signed PDF as an attachment; 404 `no-result` |
| `POST /api/result/save` | save next to the original, never overwriting → `{"path":"…"}`; 409 `no-path`; 500 `write-failed` |
| `PUT /api/prefs` | body: any JSON object up to 16 KiB, returned in State → 204 |
| `POST /api/app` `{"action":"sign-in"}` | open the app's sign-in window → 202 |
| `POST /api/bye` | the page is closing → 204 |

```jsonc
// State
{ "version": "0.1.0",
  "language": "ro",                       // from vtokenrc, else the desktop's
  "token": "ready",                       // "signed-out" (no certificates), "not-running"
  "certificates": [{ "id": "<hex>", "label": "…", "name": "…", "issuer": "…",
                     "notAfter": "2027-03-01T10:00:00Z", "expired": false }],
  "document": null,                       // or Document
  "prefs": {} }

// Document
{ "name": "contract.pdf", "size": 48213, "canSaveNextToOriginal": true,
  "needsPassword": false,                 // true: nothing below is present
  "pages": [{ "width": 595.3, "height": 841.9 }],          // points, as displayed
  "signatures": [{ "field": "…", "signer": "…", "time": "…Z", "reason": "", "location": "",
                   "status": "valid",     // "invalid", "unknown"
                   "coversWholeDocument": true }],
  "fields": [{ "name": "…", "page": 0, "rect": Rect }] }    // empty signature fields

// Rect: fractions of the displayed page, origin top left
{ "x": 0.6, "y": 0.85, "width": 0.33, "height": 0.08 }

// SignRequest
{ "certificate": "<hex>", "format": "pkcs7",               // or "pades"
  "reason": "", "location": "",
  "field": null,                          // name of an existing empty field, or
  "appearance": { "page": 0, "rect": Rect, "text": "Semnat digital de …", "fontSize": 9 } }
                                          // field and appearance both null: invisible signature

// SignStatus
{ "state": "idle",                        // "working", "done", "failed"
  "error": null,                          // failed: "cancelled", "sign-in-required", "not-running",
                                          // "certificate-gone", "refused", "write-failed", "internal"
  "result": { "name": "contract-semnat.pdf", "size": 61022, "savedTo": null,
              "signature": { … } } }      // done: like an entry of signatures
```

### Browser extension and native host

Manifest V3, name "vTOKEN PDF signing", with a fixed id through `key`.
Permissions: `activeTab`, `contextMenus`, `nativeMessaging`, `scripting`; no
permanent host permissions. A click on the button, or "Sign this PDF with
vTOKEN" in the context menu, reads the PDF of the current tab with the user's
cookies and hands it to the native host. If the tab is not a PDF, it opens the
signing page empty. If the PDF cannot be read again (one-time links), it says so
and opens the empty page, where the downloaded file can be dropped.

Host name `local.vtoken.sign`. Messages, over `connectNative`:

```jsonc
{"type":"open"}                                   // empty page
{"type":"file","path":"/home/…/x.pdf"}            // for file:// tabs
{"type":"begin","name":"x.pdf","size":48213}      // then
{"type":"data","base64":"…"}                      // at most 512 KiB of PDF each, then
{"type":"end"}
// each of open, file, end is answered by one of
{"type":"page","url":"http://127.0.0.1:…/#…"}
{"type":"error","error":"too-large"}              // "not-a-pdf", "unreadable", "cannot-start", "bad-message"
```

## `vtoken-setup`

```
vtoken-setup status [--json]
vtoken-setup connect [--all | ID…]
vtoken-setup disconnect [--all | ID…]
vtoken-setup autostart on|off
```

```jsonc
{ "module": "/home/…/libvtoken-pkcs11.so",
  "moduleExists": true,
  "autostart": false,
  "targets": [
    { "id": "chromium", "name": "Brave, Chromium", "kind": "nss",
      "paths": ["/home/…/.pki/nssdb"], "connected": false, "outdated": false },
    { "id": "firefox:a1b2c3d4.default-release", "name": "Firefox (default-release)", "kind": "nss",
      "paths": ["…"], "connected": false, "outdated": false },
    { "id": "extension", "name": "PDF signing button in Brave, Chromium", "kind": "extension",
      "paths": ["…/NativeMessagingHosts/local.vtoken.sign.json"], "connected": false, "outdated": false,
      "folder": "/home/…/share/vtoken/extension" }
  ] }
```

- `chromium`: every shared NSS database that exists. Chromium 159 uses
  `~/.pki/nssdb` when it exists, else `$XDG_DATA_HOME/pki/nssdb` (measured with
  Brave). If neither exists, create the second.
- `firefox:<profile directory>`: profiles from `profiles.ini` in
  `~/.mozilla/firefox` and `$XDG_CONFIG_HOME/mozilla/firefox`, except Flatpak
  and Snap, which cannot load the module.
- `extension`: native messaging manifests for the installed Chromium-family
  browsers. Loading the extension itself takes a click in the browser.
- `outdated`: registered, but pointing to a different file.
- Registers with `modutil`, under the name "Paperless vToken (Linux)". Before the
  first change `pkcs11.txt` is copied to `pkcs11.txt.before-vtoken`. Disconnect
  removes only our entry.
- Exit status 0 on success, 1 on failure with the reason on stderr, 2 for wrong
  usage.

## Security rules

- Access token, device code and 2FA codes: in memory only, never logged, never
  on a command line, wiped when no longer needed. Core dumps are disabled
  (`RLIMIT_CORE`).
- The log has methods, paths, status codes, timing, error texts from the server
  and our decisions. Tokens, codes, account ids and certificate contents are
  left out; personal names appear in the UI, not in the log.
- The original writes the 2FA code to its log. We do not.
- The socket, runtime files and stored certificates are readable by the user only.
- The module runs inside the browser: it must not crash, block other threads
  while waiting for a signature, touch signal handlers, or print anything.

## Tests

- `tests/mock`: a webSIGN server that is strict about what the original sends,
  and a small PKI.
- Unit tests next to each part, run by `ctest`.
- `vtoken-headless` (built from `tests/core`, not installed): the real core
  without windows, answering prompts from the command line. It lets the module,
  the signing page and the browsers be tested without the GUI.
- `tests/anaf`: a TLS 1.2 server that behaves like ANAF's (renegotiation for
  `/my.policy`, PKCS#1 v1.5 only, the CA list), and a TLS 1.3 variant that needs
  PSS.
- `tests/e2e`: the installed tree in a throwaway home, inside a private D-Bus
  session and an invisible KWin, with the real Brave and Firefox. Tests must
  never touch the user's own profiles, NSS databases, session bus or display.

`tests/tools/private-session.sh` runs a command in such a desktop, and
`kwinshot` takes screenshots of it.

Tests drive the windows through the accessibility bus, so these widgets keep
their `objectName`:

| Window | Names |
|---|---|
| sign-in, `loginWindow` | `languageBox`, `signInButton`, `signInProblem`, `userCode`, `openPageAgainButton`, `cancelSignInButton`, `manualLink`, `panelText`, `panelButton` |
| popup, `codeWindow` | `requesterText`, `instructionText`, `countdown`, `codeField`, `problemText`, `okButton`, `resendButton`, `closeButton` (phase `Failed`) |
| `browsersDialog` | `connect:<target id>`, `disconnect:<target id>` |
