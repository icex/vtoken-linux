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

It targets KDE Plasma and GNOME: Arch Linux from source, Ubuntu 24.04 and 26.04 with
a .deb, and other distributions with an AppImage. Nothing of certSIGN's is included:
no code, no logo, no icons. The app says that it is an unofficial port.

## Parts

| Part | What it is | Source |
|---|---|---|
| `libvtoken-pkcs11.so` | PKCS#11 module that browsers load. C, only libc and pthreads. Knows nothing about webSIGN; it asks the app over a Unix socket. | `src/module` |
| `vtoken` | Tray app: sign-in, certificates, 2FA popup, webSIGN client, socket server. C++20, Qt 6 Widgets, KDE Frameworks 6. | `src/core`, `src/app` |
| `vtoken-sign` | Serves the PDF signing page on loopback, for one document, then exits. A separate process, so that a document that crashes it does not take the app with it; it is not confined. C++20, libmicrohttpd, Poppler, NSS. | `src/sign` |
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
share/applications/vtoken.desktop           tray app
share/applications/vtoken-sign.desktop      "Sign PDF with vTOKEN"; no MimeType, or it could become the default
share/icons/hicolor/scalable/apps/vtoken.svg
share/icons/hicolor/symbolic/apps/vtoken-symbolic.svg, vtoken-off-symbolic.svg, vtoken-attention-symbolic.svg
share/knotifications6/vtoken.notifyrc
share/kio/servicemenus/vtoken-sign.desktop  Dolphin; must be executable
share/locale/<lang>/LC_MESSAGES/vtoken.mo
```

The .deb and the AppImage have the libraries as well that Ubuntu 24.04 lacks, in
`lib/vtoken/lib` and `lib/vtoken/plugins`; see "Packages".

User data:

| Path | Content |
|---|---|
| `$XDG_CONFIG_HOME/vtokenrc` | settings, below |
| `$XDG_CONFIG_HOME/vtoken/sign.json` | preferences of the signing page |
| `$XDG_DATA_HOME/vtoken/certificates.json` | public certificates from the last sign-in, mode 0600 |
| `$XDG_CACHE_HOME/vtoken/issuers/<sha256>.der` | issuer certificates |
| `$XDG_STATE_HOME/vtoken/vtoken.log` | log of `vtoken` and `vtoken-sign`, 0600, rotated at 1 MiB to `.1` |
| `$XDG_DATA_HOME/vtoken/libvtoken-pkcs11.so` | only with the AppImage: a copy of the module for the browsers, because the AppImage is mounted somewhere else each time |
| `~/snap/<name>/common/vtoken/libvtoken-pkcs11.so` | a copy of the module for a browser from Snap |
| `$XDG_DATA_HOME/vtoken/snap.<name>` | empty; says that the user has connected this browser from Snap |
| `$XDG_RUNTIME_DIR/vtoken/` | mode 0700: `agent.sock` (0600), PDFs on their way to the signing page |
| `$XDG_RUNTIME_DIR/snap.<name>/vtoken/agent.sock` | another socket for each browser from Snap, if there is Snap |
| `$XDG_CONFIG_HOME/vtoken.notifyrc` | written by KDE when the user changes the notifications |
| password store of the desktop, `vTOKEN` / `webSIGN session` | the tokens, see "The session" |

`packaging/install.sh` also writes `share/vtoken/installed-files.txt`, the list
by which `uninstall.sh` removes what was installed. It leaves the user data. An
update replaces the installed files and does not write into them: a browser that
has the module loaded would crash.

`vtokenrc`:

```ini
[General]
Language=            ; en, ro, fr, sq; empty follows the desktop
[Session]
ClientId=            ; account GUID remembered by webSIGN's sign-in
Kept=false           ; whether the password store has a session of ours
Leftover=false       ; whether it may have one that has to go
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
  second start hands its arguments to the first and exits. KDBusService also exports the
  QApplication; the app takes that back at once, or every program on the session bus
  could change the texts of the popup, or close it.
- `vtoken`: tray icon plus the sign-in window, like the original. While a popup is
  open it is the popup that comes to the front, as it may have been minimized.
- `vtoken --background`: tray icon only. Used for autostart and by `vtoken-sign`.
- `vtoken --sign-in`, `--sign-pdf [FILE]`, `--connect-browsers`: do that, now.
- Pages are opened with `xdg-open`, not with `QDesktopServices`. Qt 6.12 asks the desktop
  portal, which shows a list of programs if the user has never chosen a browser, as on
  a new Kubuntu 24.04. On Wayland a browser that is already running comes to the front
  only with a token from the window that the user is in, so that is passed on. For the
  same reason the `.desktop` files say `StartupNotify=true`: without it GNOME gives no
  token to the program that it starts.
- When it starts, it runs `vtoken-setup update`, so that the copies of the module are of
  its version. Browsers use them after their next start.
- Exit from the tray menu asks a signed-in user whether to sign out as well, like the
  original. Enter means no, so that nobody has to sign in again without having wanted
  it. The question stays on top like the popup, or it would be hidden behind it and
  get the code that is typed.

### Certificates outlive the sign-in

The *public* certificates are remembered on disk until sign-out, so the token
stays visible to browsers while the app runs, and a sign-in happens when a
signature needs one. Without this, a site would answer "no certificate" whenever
the session is over, with no hint why.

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
  get an issuer is not an error. The address, usually with plain http, comes from the
  certificate, so somebody in the network can answer with a forged issuer that has the
  name and the public key of the real one: nobody trusts it because it is on the token,
  but logins may fail until the user signs out and in again. A check against the roots
  that the system trusts would lock people out if theirs is missing there.

### Sign-in

OAuth device flow, so the app never sees the password.

1. Fetch the configuration and check the version.
2. Ask for a device code, open the approval page in the browser, poll.
3. Take `base_uri` and `issued_for` from the token: load the configuration again
   from that root and remember the client id.
4. Load the certificates, then their issuers. Show the notification "The virtual
   token was connected automatically."

### The session

The user signs in once. After that the session goes on until the user signs out or
webSIGN refuses it.

- **webSIGN decides how long.** Its access token is good for an hour, counted from the
  moment when the app asked for the sign-in. Like the original, the app uses the token
  until an answer is 401 or 409.
- **Refresh token**: webSIGN gives one, which is good for new tokens. The hour of the new
  access token counts from when the refresh token was made. If that was longer ago, the
  access token is for 0 seconds, and webSIGN refuses it. The app then uses the refresh
  token that came with it, which is new, once more. If that does not help either, it
  keeps the access token from before.
- The app renews the session every 20 minutes and whenever it starts, and if a call is
  answered with 401 or 409, which it then repeats. Neither the user nor the program that
  waits for a signature notices.
- After how long webSIGN refuses a refresh token is not known.
- **Exit and restart**: both tokens are kept in the password store of the desktop,
  through QtKeychain: KWallet in Plasma, elsewhere the Secret Service, such as
  GNOME Keyring. `Kept` in `vtokenrc` says whether there is something in it. If not,
  the store is left alone, because opening it may ask the user for a password. It
  is also left alone until the next start if it says no. Nothing takes its place:
  without a password store the session ends with the app.
- **Nothing stays behind.** Signing out removes the session from the password store. If
  the store is not there just then, or does not take the next session and still has the
  one before, `Leftover` says so. Such a session is never used again. The next start
  removes it, before anything else happens with the store, and after a sign-out a
  notification tells the user.
- KWallet 6.24, which Kubuntu 26.04 has, sometimes hands out nothing and calls that a
  success, because its two halves have not agreed on a key (3 of 400 starts of
  `kwalletd6`; not in 6.33). The app writes that to the log, and the user has to
  sign in.
- **Going on with it** when the app starts: like a sign-in, but without steps 2 and
  3. If webSIGN refuses the session, or has no certificate for it, that is the end
  of it, and the user is told as soon as a program needs a signature. Without an
  answer the app tries again, after a minute, when a program asks for a signature,
  or when the user presses "Sign in". Programs that ask while this is going on
  wait, also Firefox, and nobody is told to sign in before it is clear.
- **No old session keeps the user from signing in.** If they press "Sign in" and
  webSIGN does not give the certificates, for whatever reason, the browser is next.
- After each renewal the signed-in app asks for the certificates, only to learn whether
  webSIGN still accepts the session. So the tray icon tells the truth.

### Signing

One request at a time, others queue (at most 8, then `VTK_ERR_BUSY`). A program that has
asked 12 times within a minute and got no signature gets `VTK_ERR_BUSY` as well until the
minute is over, before anything is shown or sent to webSIGN: each request may cost the
user an SMS, and brings a window to the front. The log says so once. A signature or a
sign-in ends that at once, because Firefox may have asked eleven times by itself while
nobody was signed in.

1. Validate: known key id; for PKCS#1 v1.5 a well-formed DigestInfo for SHA-1,
   256, 384 or 512; for PSS a hash of the right length, and mgf hash equal to
   hash. Anything else is `VTK_ERR_BAD_DATA`, without a popup.
2. If there is no valid access token, emit `signInNeeded` and wait for the
   sign-in, for up to 10 minutes; the sign-in window says who is waiting, and
   there is no popup yet. A sign-in that fails does not end the wait, the user
   can try again. Closing the sign-in window or "Cancel" ends it with
   `VTK_ERR_CANCELLED`. Exception: **Firefox** (see below).
3. Show the popup **at once** in phase `Preparing`, so the user sees who is
   asking while webSIGN is contacted.
4. CreateSession → uploadjson → sign → signingParams → phase `EnterCode`.
5. The code: spaces are stripped. Unless the method is `No OTP`, the code
   accepted last is refused locally with `CodeAlreadyUsed`, because one-time
   codes work only once.
6. authorize. If webSIGN does not accept the code, the user gets up to 3 tries;
   the original gives up after one. What the refusal means depends on
   `errorCode`, see the protocol below: a wrong code (`WrongCode`) and a code
   that could not be checked (`ServerError`, still in phase `EnterCode`) are
   tried again in the same session; when the session allows no more tries, a new
   one is opened; and if the documents cannot be authorized, the request fails.
   HTTP errors are probably not about the code. After 424 and 429 it can be
   tried again in the same session; after any other status in the 400s, or any
   error after the first try, in a new one. Only 400 is called a wrong code. 403
   and errors of the server at the first try end the request.
7. Download the signature and verify it with the requested certificate's public
   key before handing it out. The request does not tell webSIGN which
   certificate to use, so a mismatch is possible in principle. If another of the
   certificates made it, that is reported as `CertificateMismatch`, and the log
   says which one; anything else is a `ServerError`.

- HTTP 401 or 409 at any step: drop the tokens, take the popup away, sign
  in as in step 2, restart the request. The second time the request fails. For
  Firefox, which asks anew each time, it is the second access token in a row that
  webSIGN refuses without ever having accepted it for a signature.
- When webSIGN gives a reason in words, the popup shows that instead of our own
  text; see "Messages for the user" below.
- The popup gives up 5 minutes after the code prompt appeared; "Resend" starts
  the 5 minutes again. The program gets `VTK_ERR_FAILED`.
- If the program hangs up, the popup closes.
- After the user refuses a request, all other requests of the same program that
  wait are refused too, whichever of its processes they come from. Those of a
  browser are also refused for the next 3 seconds, because it tries again by
  itself, and that would bring the popup straight back. The signing page asks
  only when the user presses the button. All that comes from a browser from Snap
  counts as one program.
- On failure the program is told immediately; the popup stays in phase `Failed`
  with the reason until dismissed or replaced by the next request.

**Firefox** runs C_Sign on the thread that does all its networking. If the
sign-in page then opens in that same Firefox, neither can finish. So when a
Firefox-family process (`firefox`, `librewolf`, `waterfox`, `zen`,
`floorp`, `thunderbird`) needs a sign-in first, it is answered
`VTK_ERR_LOGIN_REQUIRED` at once and `signInNeeded(…, mustRetry = true)` is
emitted.

**ANAF** closes the connection 180 seconds after asking for the certificate
(measured). For a browser request the popup says so when that time is up: the
page has probably stopped waiting.

**Other sites** ask for the certificate at the beginning of the connection. Both
browsers give up such a connection after 30 seconds (measured with a server that
asks in the first handshake). After that time the popup says so, not as a warning,
because at ANAF it is the normal case.

**Firefox** also loads nothing else while it waits, not even a page with the e-mail
that brings the code, and if it is closed then, it hangs and crashes after about 70
seconds (measured with Firefox 162). The module cannot prevent that. For the Firefox
family the popup says that the program stands still.

What browsers do when there is no signature (measured with the simulator in
`tests/anaf`; nothing in the module can change it):

- Firefox leaves the page loading until ANAF hangs up, and then tries again by
  itself, up to ten times. Reloading the page is quicker.
- Brave shows an error page at once. If a site asked for a certificate while
  there was none, Brave remembers that until it is restarted.

### Who is asking

From `SO_PEERCRED`: pid → `/proc/<pid>/exe` → a friendly name and icon (Brave,
Chromium, Google Chrome, Firefox, Vivaldi, Microsoft Edge, Opera, Thunderbird,
LibreOffice, Okular), also if the name of the file goes on after a `-` or `.`, as in
`firefox-esr` or `soffice.bin`. Of any other program the user sees the name of its file, in
quotation marks, or it could read like a sentence of the app. `vtoken-sign` sends the
document's name; from any other program that is ignored, because it could say anything.
Names are for display: control and bidirectional characters are removed and long names
shortened. This informs the user; it is not an access check.

Only for browsers from Snap it is certain. Each has a socket of its own, which nobody
else in a snap can reach, so whatever comes through it is called by the browser's name.
A file name would not do: a browser that somebody has taken over could start a copy of
itself called `vtoken-sign`.

If a browser offers no certificate, the page does not say why. The log shows how
far the browser has come:

- No line about it: it has not loaded the module. It is not connected, or was not
  restarted since. Firefox loads modules when it starts, Brave with the first
  https page.
- `Brave, process 300: has loaded the module`: it has asked whether there is a
  token.
- `Brave, process 300: read 2 certificates, generation ec2753f0`: it knows them,
  issuers included. If no request for a signature follows, the user has chosen
  none, the site accepts only those of another authority, or Brave remembers that
  there was none.

These lines come with the first `VTK_STATUS` and the first `VTK_LIST` of a
process, and with the next `VTK_LIST` when the generation has changed. The others
get no line, because browsers ask all the time. A process is a pid and a start
time, since Linux uses pids again; the app forgets those that have ended. And no program
gets more than about a dozen lines a minute, or by starting again and again it could push
everything else out of the log. The same goes for requests that make no sense.

## User interface

KDE palette, fonts and icons, so it follows light and dark themes. Outside of Plasma the
icons are Breeze's, and so are the colours, light or dark as the desktop says. Layout
and wording follow the original. Primary buttons keep the original's look: #007FFF,
hover #003FBF, disabled #BFBFBF (#46494C in dark themes), white text, radius 5.
Languages: English, Romanian, French, Albanian.

Windows that appear by themselves ignore Return and Space for the first second,
so that somebody who is typing elsewhere does not answer them unread.

**Sign-in window.** 500×540, fixed, centred. Language selector top right. Centre
column 340 wide: logo and "vTOKEN" (24 px, medium), the description, the "Sign
in" button (200×50, 20 px) with the failure text in red under it, then the
instructions. "User manual" link bottom right, which opens our guide on GitHub:
`ghid.md` in Romanian, `guide.md` otherwise. While something is going on a
translucent overlay covers the window, with eight dots fading in a circle
(1.6 s); while waiting for approval it also shows what to do, the user code,
"Open the page again" and "Cancel". An optional panel at the bottom, with a line
above it, carries one message at a time: a required update (red), browsers not
connected yet, or an optional update (grey). It adds to the height.

**2FA popup.** Always on top, centred, in the task bar, on all desktops, focus in
the code field. Margin 24, content 360 wide. From top to bottom: who asks and
for what; the instruction for the kind of code; for e-mail and SMS an orange
clock and a mm:ss countdown from 5:00; the code field (120×40, 18 px), which
accepts digits only and needs exactly 6 from an authenticator, else at least 4
(red border and tooltip otherwise); a red line for problems; OK (60×40, the
default button, disabled while the code is missing or invalid); "Resend Code"
for e-mail and SMS; "Refuse". Closing the window or pressing Esc refuses the
request as well. Return on "Resend Code" and "Refuse" does what they say, and does
not press OK. The field is emptied as soon as the code is of no more use. Names
break across lines anywhere, as the end of a file name can be what matters.

Wayland does not let a program put its own window on top, so the popup asks KWin
through its scripting interface (`org.kde.kwin.Scripting`): find the window by
pid and caption, set `keepAbove` and `onAllDesktops`, activate it. The script is
unloaded two seconds later; unloading it immediately stops it from running. It
is started with `start`, which starts all scripts that are loaded: KWin's number
for a single script can belong to another one. The script knows two sets of names,
because Ubuntu 24.04 has KWin 5.27, where most of them were different. Where the
interface is missing the popup is an ordinary window. GNOME puts that in front by
itself.

**Tray menu.** State line ("Signed in as …" / "Not signed in"), Sign in… / Sign
out, Sign a PDF…, Connect browsers…, Start at login (checkbox), User manual,
About, Exit. Tooltip "vTOKEN for Linux" and the state. A left click opens the menu,
too. Plasma 5 leaves that to the app, which can do it on X11 only; on Wayland it opens
the sign-in window.

**Connect browsers dialog.** One row per target from `vtoken-setup status
--json`, each with Connect or Disconnect, and a note that the browser has to be
restarted. Offered on the sign-in window while nothing is connected. The app
never changes a browser's certificate store without that click.

**Notifications** (`vtoken.notifyrc`): `ready`, `signInNeeded`, `problem`.

## webSIGN protocol

Observed from the original app, version 1.0.9581.20968, and from the public web
app at websign.ro, which talks to the same `api/paperlessfilessign`. All URLs
must be https.

Every request carries

- `User-Agent: vToken-x64/<CompatVersion> (Linux; x64) vtoken-linux/<version>`.
  The server answers 404 to user agents it does not know, and decides from the
  version whether an update is needed.
- `X-Machine-Id: value <64 hex digits>`: SHA-256 of `/etc/machine-id` and the
  text "vtoken-linux", so the real machine id is not disclosed.

Redirects are not followed; cookies are kept until sign-out or exit.

The user is busy after some calls: with the code after `signingParams`,
`resendAuthorizationCode` and a refused `authorize`, or with something else after
`certificates/get` and `download`. The app closes the connection after these,
because until the next call it can die without anybody noticing. (The original
asks webSIGN to do that, with `Connection: close`.) Without a byte from webSIGN the
app gives up after 30 s during the sign-in, and after 100 s in the API, as the
original does.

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
  `verification_uri_complete`, `expires_in`; `interval` is missing, use 5 s. If
  that fails with the remembered client id, use the group id.
- `POST {auth}/oauth2/token`, form encoded: `grant_type=urn:ietf:params:oauth:grant-type:device_code`,
  `device_code`, and `group_id` or `client_id` as above. 400 with `error`
  `authorization_pending` → keep polling; `slow_down` → 5 s longer interval;
  anything else is final. 200 → `access_token` (a JWT), `expires_in`, perhaps
  `refresh_token`.
- `POST {auth}/oauth2/token` with `grant_type=refresh_token`, `refresh_token`, and
  `group_id` or `client_id`: how OAuth gets a new access token. Not yet seen with
  webSIGN, which mentions this grant type in its OpenID configuration.
- Sign-out: open `{auth}/account/forcelogout?{group_id|client_id}=…&disableLoginRedirect=True`
  in the browser.

**API**, with `Authorization: Bearer <token>`. JSON unless noted, with
`Accept: application/json; charset=utf-8`. Most answers wrap their data in an
object called `response`, `signingParams` does not. The app takes them either
way.

| Call | Body → answer |
|---|---|
| `GET api/certificates/get` | → `certificates[]`: `value` (base64 DER), `keyId.value`, `issuer.value`, `serial.value`, `subject.value` |
| `POST api/signingsession/CreateSession` | `{}` → `signingSessionId` |
| `POST api/file/uploadjson` | `{signingSessionId, files:[{name, content}]}` → `fileId`. PKCS#1 v1.5: name `data.digestinfo.pkcs1`, content the DigestInfo. PSS: name `data.hash.pkcs1`, content the hash. Content is base64. |
| `POST api/paperlessfilessign/sign` | `{signingSessionId}`, for PSS also `pssparams:{hashalgorithm:"sha256", maskalgorithm:"mgf1sha256", saltlength:"32"}` (a string) |
| `GET api/paperlessfilessign/signingParams/{session}` | → `authorizationMechanism`: `TOTP`, `OTP over email`, `OTP over SMS`, `No OTP`; `censoredPhoneNumber`. Codes sent by e-mail and SMS are valid for 300 s. |
| `POST api/paperlessfilessign/resendAuthorizationCode` | `{signingSessionId}` |
| `POST api/paperlessfilessign/authorize` | `{signingSessionId, authorizationCode}` → `authorizationSucceded` (sic), `errorCode` |
| `GET api/file/download/{fileId}` | `Accept: application/octet-stream` → the raw signature |

`errorCode` when `authorizationSucceded` is false:

| Code | Meaning |
|---|---|
| `authorization_failed` | wrong code |
| `max_invalid_codes` | no more tries in this session |
| `service_unavailable`, `generic_error` | the code could not be checked, try later |
| `invalid_files` | these files cannot be authorized |

Any other code is taken for a wrong code, and logged.

**Messages for the user**: an answer, also one with status 200, can have
`"notifications":{"errorNotifications":["…"],"warningNotifications":[…],…}` next
to `response`. webSIGN's web app shows them, and also the `error` of a 403. They
are texts, or keys of texts in the web app. All of them are logged. An error that
reads like a sentence is shown to the user, and a call that has nothing to return
(`sign`, `resendAuthorizationCode`) has failed if there is one.

HTTP errors carry `{"error":"<text>"}`, which is logged. 401: sign in again. 404:
not found. 409: another session has taken over and ended this one, sign in
again. 424: a service behind webSIGN has failed. 427: update required.

The sign-in, logging in to ANAF and signing PDFs work with the real server. How it
reports most problems is still unknown, so answers must be parsed defensively and
problems logged in enough detail to fix them from the log alone.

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
invalid, which is how NSS notices a changed token. A `C_Sign` that is waiting
for the user is not interrupted by a new generation.

`C_Sign` returns for the app's answers:

| Answer | Returns |
|---|---|
| `VTK_ERR_NO_TOKEN` | `CKR_DEVICE_REMOVED` |
| `VTK_ERR_UNKNOWN_KEY` | `CKR_KEY_HANDLE_INVALID` |
| `VTK_ERR_BAD_DATA` | `CKR_DATA_INVALID` |
| `VTK_ERR_CANCELLED` | `CKR_FUNCTION_CANCELED` |
| `VTK_ERR_LOGIN_REQUIRED` | `CKR_USER_NOT_LOGGED_IN` |
| `VTK_ERR_BUSY` | `CKR_TOKEN_RESOURCE_EXCEEDED` |
| `VTK_ERR_FAILED` | `CKR_FUNCTION_FAILED` |
| anything else | `CKR_DEVICE_ERROR` |

The module is linked with `-z nodelete`: NSS unloads it right after `C_Finalize`,
which may release a thread from `C_Sign` that has yet to run its last
instructions there.

## PDF signing

### `vtoken-sign`

`vtoken-sign [--print-url] [FILE]`

- Listens on 127.0.0.1, random port. Opens
  `http://127.0.0.1:<port>/#<launch code>` in the default browser.
- `--print-url`: print that URL as one line on stdout instead, after detaching,
  so that the caller can wait for end of file.
- Starts `vtoken --background` if the app is not running.
- Exits 15 s after the page said goodbye, or after 10 minutes without a request,
  but not while a signature is under way.
- If FILE cannot be opened, the page says so: `fileProblem` in the state.

NSS is initialised with `NSS_NoDB_Init` and `SECMOD_LoadUserModule` before
Poppler first uses it. Poppler's own initialisation then changes nothing, so no
browser certificate store is opened. Checked with Poppler 26.12 and NSS 3.135.
Poppler documents never leave the thread they were opened on. One draws pages for
the browser while another one waits for the user's code, and comparing the pages
(below) takes several threads with one each. Poppler writes the signed document
to a path, which is a file in memory (`memfd_create`), not on disk.

Two formats. The default is `adbe.pkcs7.detached`, what Adobe Reader produces by
default and what ANAF's instructions assume. The other is PAdES
(`ETSI.CAdES.detached`), the EU standard; the choice needs Poppler 26.09. Signing
appends to the file, so earlier signatures stay valid. Before a signed document
is handed out it is read again: it must begin with the original, and have one
more signature, which is valid, covers everything and is made with the chosen
certificate.

Poppler writes along the paper, even if the page is turned. New signature fields
do not turn with their page, so their text is upright. For existing fields the
same is done, but only while the document has no signatures, which such a change
could invalidate. Otherwise the text is turned, and the preview shows that.

A document with a password opens with the user's or the owner's, and many need none.
Our own reader (below) decrypts it as well, in `pdfcipher.cpp`, with NSS for the
ciphers: RC4 with 40 to 128 bits, AES-128 and AES-256, which is all that the standard
handler of PDF knows.

Three things need more than Poppler (checked with 26.12):

- If the list of form fields is an object of its own, Poppler adds the new field
  to a copy that it never writes, and nobody else finds the signature. So before
  signing, `withFormForSigning()` appends a revision with the list in the form.
  Strings in it are encrypted for the object that they are written to, because
  they can come from an object stream, where they are not encrypted.
  For existing fields it sets `SigFlags`, which Poppler forgets. Afterwards the
  form must list the field, or the result is discarded (`unsupported-form`).
- Poppler does not tell whether an earlier signature forbids all changes (`P` is
  1 in DocMDP, FieldMDP or the field's lock). `examineForm()` finds out. Not
  examined: other restrictions, such as locks of single fields, and usage rights
  (UR3).
- NSS keeps one object per certificate, and Poppler up to 26.12 lends it the memory
  of the signature, which is freed while NSS may still have the object. So
  `vtoken-sign` has a `CERT_NewTempCertificate()` of its own, which the libraries find
  first, and which makes NSS keep a copy (`certificatecopies.cpp`).

### What is shown is what is signed

Every PDF program repairs damaged files in its own way, and files can be made in
which each program reads something else. Somebody could show one contract here and
present another one with the valid signature. Three things prevent that.

**All programs have to read the same.** `findAmbiguity()` refuses every other
document (`ambiguous`), before signing and once more afterwards. It uses a reader of
its own (`pdfstructure.cpp`), which repairs nothing, has limits for time and memory,
and refuses what it cannot read. So:

- Every object is where the index says, old programs find it, too, and streams have
  the right length and only the usual filters.
- No key has two values, no value, or a short name next to the long one, and the
  list of pages is consistent.
- Nothing else than the version is on the first line where a program could begin to
  read.
- Files for the web ("linearized") begin with a second index. Programs go by it as
  long as the file has its first size, so by the other one after signing. Both have
  to lead to the same objects. `openPdf()` adds a byte, so that Poppler goes by the
  one at the end from the beginning.
- If the document is encrypted, everything in it is, in one way that all programs
  understand alike, and every revision says the same about it. The end of encrypted
  data is as it should be, because programs repair that in different ways. Nothing is
  drawn from a part that some programs do not decrypt, such as metadata, or a text
  that could be taken for a signature.
- Nothing is hidden or depends on the situation: layers that are off, have conditions,
  or could be switched by a script or another action; pictures with another version for
  paper; pages from other documents; annotations that are only printed; actions that
  show hidden annotations.

**Nothing may be missing on a page.** If Poppler has no font for a text, or cannot read
a picture, it leaves that out and writes a complaint, which the user would not see. So
before the code is asked for, all pages are drawn (`looks.cpp`), and if there is any
complaint that is not known to be harmless, the document is not signed (`incomplete`).

**Signing may only add the signature.** Afterwards all pages are drawn again. Apart from
the place of the signature, every picture has to be the same as before, or the result is
discarded (`altered`). A field that already shows something is not offered: that would
disappear with the signature, and what it covers could be seen for the first time.

With AES-256 a document can be made so that the other password shows something else,
and nobody can find that out without knowing both. If one password is valid as both, it
has to lead to the same key.

What this does not cover: how other programs draw. They have their own fonts if a
document does not contain them, and a document can run scripts there. A form field can
have another value than the text that is shown in it. Annotations can be left out on
paper, as the buttons of many real forms are. And anybody can add something after the
signature; programs then say that it does not cover the whole document.

### Other programs

Okular signs through Poppler and NSS, with the module of the database that Poppler opens:
that of a Firefox profile in `~/.mozilla/firefox` or `~/.config/mozilla/firefox` whose
name has "default" in it, else `/etc/pki/nssdb`, else `~/.pki/nssdb`. The user can choose
another one. We never create `~/.pki/nssdb` for it: Brave and Chromium would use that from
then on, instead of the one that they have.

Where that finds no certificate, as with a Firefox from Snap, our documents recommend the
database of `vtoken-setup connect chromium`. It must not be one in `~/snap` or `~/.var`: a
program loads the libraries that its database names, and the browser can write there what
it likes.

### Loopback protections

- Only connections of the same user are accepted: `/proc/net/tcp` and `tcp6` say
  whose socket is at the other end. The address of the page is on the command
  line of the browser, which all users of the computer can read.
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
| `PUT /api/document?name=…` | body: the PDF, at most 200 MiB → Document; 413 `too-large`, 415 `not-a-pdf`, `damaged`, 409 `busy` |
| `POST /api/document/password` `{"password":"…"}` | → Document; 403 `wrong-password`, 409 `busy` |
| `DELETE /api/document` | → 204; 409 `busy` |
| `GET /api/pages/<index>?document=<id>&width=<50…3000>` | → PNG of the page, index from 0; 400 `damaged-page`, 409 `other-document` |
| `POST /api/sign` | body: SignRequest → 202; 409 `busy`, `other-document`, `changes-forbidden`, `ambiguous`; 400 `bad-request`; 404 `unknown-certificate` |
| `GET /api/sign` | → SignStatus |
| `DELETE /api/sign` | cancel → 204 |
| `GET /api/result` | the signed PDF as an attachment; 404 `no-result` |
| `POST /api/result/save` | save next to the original, never overwriting → `{"path":"…"}`; 409 `no-path`; 500 `write-failed` |
| `PUT /api/prefs` | body: any JSON object up to 16 KiB, returned in State → 204 |
| `POST /api/app` `{"action":"sign-in"}` | open the app's sign-in window → 202 |
| `POST /api/bye` | the page is closing → 204 |

`busy` means that a signature is under way. The page can be open twice, and one
copy can open another document at any time; `other-document` keeps the other copy
from signing something else than it displays. Further codes: 403 `forbidden`, 404
`not-found` and `no-document`, 405 `wrong-method`.

```jsonc
// State
{ "version": "0.1.1",
  "language": "ro",                       // from vtokenrc, else the desktop's
  "token": "ready",                       // "signed-out" (no certificates), "not-running"
  "certificates": [{ "id": "<hex>", "label": "…", "name": "…", "issuer": "…",
                     "notAfter": "2027-03-01T10:00:00Z", "expired": false }],
  "document": null,                       // or Document
  "fileProblem": null,                    // or, if FILE could not be opened,
                                          // { "name": "contract.pdf", "error": "not-a-pdf" }
  "prefs": {} }

// Document
{ "id": 1,                                // another one for every document that is opened
  "name": "contract.pdf", "size": 48213, "canSaveNextToOriginal": true,
  "needsPassword": false,                 // true: nothing below is present
  "obstacle": null,                       // or why it cannot be signed: "changes-forbidden", "ambiguous"
  "xfa": false,                           // a form whose real content may not be on the pages
  "attachments": ["…"],                   // files in its list and on its pages
  "pages": [{ "width": 595.3, "height": 841.9,             // points, as displayed
              "damaged": false }],        // cannot be read; the size is a guess
  "signatures": [{ "field": "…", "signer": "…", "time": "…Z", "reason": "", "location": "",
                   "status": "valid",     // "invalid", "unknown"
                   "coversWholeDocument": true }],
  "fields": [{ "name": "…", "page": 0, "rect": Rect,       // empty signature fields that can be used
               "rotation": 0 }] }         // how far text in them will be turned, clockwise

// Rect: fractions of the displayed page, origin top left
{ "x": 0.6, "y": 0.85, "width": 0.33, "height": 0.08 }

// SignRequest
{ "document": 1, "certificate": "<hex>",
  "format": "pkcs7",                      // or "pades"
  "reason": "", "location": "",
  "field": null,                          // name of an existing empty field, else a new one is made
  "appearance": { "page": 0, "rect": Rect, "text": "Semnat digital de\n…", "fontSize": 9 } }
                                          // null: nothing to see; page and rect are for new fields

// SignStatus
{ "state": "idle",                        // "working", "done", "failed"
  "error": null,                          // failed: "cancelled", "sign-in-required", "not-running",
                                          // "certificate-gone", "refused", "unsupported-form",
                                          // "incomplete", "altered", "write-failed", "internal"
  "page": null,                           // the first incomplete one, from 0
  "result": { "name": "contract-semnat.pdf", "size": 61022, "savedTo": null,
              "signature": { … } } }      // done: like an entry of signatures
```

## `vtoken-setup`

```
vtoken-setup status [--json]
vtoken-setup connect --all | ID…
vtoken-setup disconnect --all | ID…
vtoken-setup autostart on | off
vtoken-setup update
```

```jsonc
{ "module": "/home/…/libvtoken-pkcs11.so",
  "moduleExists": true,
  "autostart": false,
  "targets": [
    { "id": "chromium", "name": "Brave, Chrome, Chromium",
      "paths": ["/home/…/.pki/nssdb"], "connected": false, "outdated": false, "incomplete": false },
    { "id": "firefox", "name": "Firefox",
      "paths": ["…/a1b2c3d4.default-release", "…"], "connected": false, "outdated": false, "incomplete": false }
  ],
  "sandboxed": [{ "name": "Brave", "system": "Flatpak" }] }
```

- `chromium`: every shared NSS database that exists. Chromium 159 uses
  `~/.pki/nssdb` when it exists, else `$XDG_DATA_HOME/pki/nssdb` (measured with
  Brave). If neither exists, create the second.
- `sandboxed`: browsers from Flatpak. They cannot load the module, and the user is told.
  If browsers from Flatpak or Snap are the only ones of the Chromium family, `status` and
  `--all` leave the target `chromium` out, unless it is connected. `connect chromium` works
  all the same, for Okular.
- A browser counts if it has run: then a Chromium has written `Local State` into its
  folder, and Flatpak has made `~/.var/app/<id>/cache`. The folders themselves prove
  nothing. Plasma makes them for browsers that are not installed.
- `firefox`: all profiles that Firefox has used, of those that `profiles.ini` names
  in `~/.mozilla/firefox` and `$XDG_CONFIG_HOME/mozilla/firefox`, and of the other
  folders next to it. It names only one of the profiles made in Firefox's own
  profile menu, the one used last. The sign of use is `cert9.db`; `prefs.js` is
  there before such a profile is opened (measured with Firefox 162).
- `firefox-snap`, `chromium-snap`, `brave-snap`, `opera-snap`: the same for browsers from
  Snap, see below.
- `outdated`: registered, but pointing to a different file, or to a copy that is gone.
- A target is connected or outdated only if all its paths are. If they differ,
  `connect` does what is missing.
- `incomplete`: a browser from Snap that the app answers, although its own files say
  something else or cannot be read. The browser could have done that to hide it, so the
  window offers **Disconnect** besides **Connect**.
- `disconnect --all` and `autostart off` are for removing this installation. They
  leave alone what belongs to another one that is still there, and say so.
  `disconnect ID` disconnects in any case.
- Registers the module in `pkcs11.txt`, under the name "Paperless vToken
  (Linux)". `modutil` writes the entry, but into an empty database of ours, which
  also proves that NSS can load the module; then the entry is copied over and
  the file replaced in one step. On the browser's own database `modutil -add` can
  delete the entries of other modules. Before the first change `pkcs11.txt` is
  copied to `pkcs11.txt.before-vtoken`. Disconnect removes only our entry. As
  in NSS, a last entry without a line end does not count; if it is somebody
  else's, it stays last and ignored.
- `autostart on` writes `$XDG_CONFIG_HOME/autostart/vtoken.desktop`. An AppImage can have
  any name, so `Exec` is quoted as the Desktop Entry Specification wants it. Desktops do not
  find a program with `%` or `=` in its name, but they pass it on to `nice`, which starts it.
  Plasma and newer versions of GNOME leave this to systemd, which misreads a backslash, `$`
  or a backtick: an AppImage with one of these does not start at login there.
- `update` replaces copies of the module that are of another version, and forgets browsers
  from Snap that have been removed. The app runs it when it starts; it connects nothing.
- Exit status 0 on success, 1 on failure with the reason on stderr, 2 for wrong
  usage. `disconnect` has another one, 3: the app does not answer a browser from Snap any
  more, but something in its folder cannot be read or changed. `uninstall.sh` goes on then.
- A failure with one browser does not keep the others from being connected, disconnected
  or updated. `status` shows that browser as not connected (or `incomplete`) and has the
  reason on stderr.
  An unknown ID changes nothing at all.

### Browsers from Snap

Ubuntu has Firefox and Chromium only as snaps, so ANAF depends on them there. AppArmor
lets such a browser neither load a module from `/usr/lib/vtoken` nor reach the app's
socket. What it may use is its folder `~/snap/<name>` and its runtime directory
`$XDG_RUNTIME_DIR/snap.<name>`, which is `XDG_RUNTIME_DIR` for programs in there. So
`connect` puts a copy of the module into the folder, and the app has a socket in that
runtime directory, where the module looks for it without knowing about any of this. The
module needs only libc, and nothing newer than the oldest base that browsers use.

Firefox has its home in `~/snap/firefox/common`. Chromium's is
`~/snap/chromium/<revision>`, of which snapd makes a copy for each new version.

**The browser may write in both places, and we are not confined.** If somebody has taken it
over, those must not become their way out:

- The app answers only a browser that the user has connected. That is on record outside of
  the folder: `connect` makes the file `$XDG_DATA_HOME/vtoken/snap.<name>` when everything
  else has worked, and `disconnect` removes it first. The app looks for it each time that
  somebody connects to the socket. Without it the browser is not connected, whatever its
  own files say.
- `snapfolder.cpp` goes from one directory to the next and follows no links, reads only
  ordinary files, and writes by replacing them. So a link cannot make us read or change
  a file outside.
- Files of more than 16 MiB are not read, nor more than about 64 MiB of one browser in all,
  and of more than 1000 profiles the rest does not count. Otherwise the browser could take
  all the memory, or keep us busy for minutes.
- Profiles that `profiles.ini` names outside of the folder do not count, nor do names with
  a null byte: the system would see only what is before it, which can be `..`.
- The browser can give its folders any name. `vtoken-setup` prints them without control
  characters, which a terminal would obey. So they do not get into the log either: the
  app writes there what `vtoken-setup` complains about.
- `modutil` loads the installed module, never the copy, which the browser could have
  replaced. The path in the entry is changed afterwards.
- `status` says of the databases in the folder that they are only for this browser, since
  another program would load the copy.
- Which revision is the current one we learn from the link in `~/snap/<name>/current`,
  which the browser cannot change.
- The app holds on to the directory of its socket instead of looking for it again. So it
  neither makes nor removes a socket elsewhere if there is suddenly a link in its place.
- The popup calls whoever uses that socket by the name of the browser; see "Who is
  asking".

## Security rules

- Tokens, device code and 2FA codes: never logged, never on a command line. The copies
  that the app keeps, and the body of a request that has been sent, are overwritten when
  they are no longer needed. What Qt and OpenSSL copy on the way stays in memory for a
  while: the text of the input field, the JSON around a code, the buffers of a connection.
  A 2FA code is worthless once it has been used. The access token and the refresh token
  are also in the password store of the desktop, and nowhere else. It encrypts them,
  except that GNOME Keyring does not if its password is empty. Whoever gets
  hold of them counts as signed in, but every signature still takes a code. Core dumps are
  disabled: `RLIMIT_CORE` is 1, because 0 does not keep `systemd-coredump` from getting
  one.
- The log has methods, paths, status codes, timing, error texts from the server,
  the programs that use the module and our decisions. The home directory is written `~`. Tokens, codes, account ids
  and certificate contents are left out; personal names appear in the UI, not in
  the log. The same goes for names of documents. Only warnings go to stderr or
  the journal as well.
- The socket, runtime files and stored certificates are readable by the user only.
- The module runs inside the browser: it must not crash, block other threads
  while waiting for a signature, touch signal handlers, or print anything.
- What a confined browser can write is not trusted; see "Browsers from Snap".

## Packages

`packaging/arch` builds a package from the source tree, with the libraries of Arch Linux.
Ubuntu 24.04 has neither KDE Frameworks 6 nor a Qt or a Poppler that is new enough, and
26.04 still has an older Poppler. So `packaging/bundle` builds one set of libraries on
Ubuntu 24.04, for a .deb and an AppImage:

- `build-libraries.sh` gets the sources in `sources.txt`, each with its checksum, and
  builds them. Qt comes as the Qt project's own binaries, since compiling it takes an
  hour. A library is built again only if its version or its recipe has changed.
- `package.sh` builds the app and packs both. Only libraries and plugins that something
  needs get in, with their licences in `share/doc/vtoken-linux/licenses`.
- Qt 6.12.1 sends window icons to the compositor in the wrong format. So the icon in the
  title bar has coloured edges in Plasma, but only with the AppImage: an installed icon is
  found by its name. Qt has corrected that since, for the next version.
- **.deb**: what is not in the bundle comes from Ubuntu's packages, which
  `dpkg-shlibdeps` finds out. The libraries are in `/usr/lib/vtoken`, where no other
  program finds them. It is one package for both versions.
- **Poppler's tables** for Chinese, Japanese and Korean text (`poppler-data`) are in
  `/usr/share/vtoken/poppler` in both. Without them Poppler leaves such text out, if the
  document counts on every program having them. `initialisePoppler()` names the directory
  if there is one; other installations have the tables where their Poppler looks by itself.
- **AppImage**: also has what a desktop may lack, such as NSS, `modutil`, OpenSSL and
  Kerberos. From the system come glibc (2.39 or later), glib, D-Bus, the graphics and
  fonts, and the certificates of the authorities that it trusts.
  `AppRun sign` and `AppRun setup` are the other two programs. Whatever has to survive
  the end of the AppImage names the file itself (`APPIMAGE`), or is a copy. Programs that
  are not ours, such as the browser, get none of its variables (`environment.h`). They
  may still run when it is no longer mounted, and then anybody on the computer can put
  something else in its place.

What the packages bring along gets security fixes only with a new version of vTOKEN. So a
hole in one of these libraries is reason enough for a release.

The .deb's `vtoken-sign.desktop` has a `MimeType`, for "Open With" in GNOME's file
manager. Ubuntu names a default program for PDFs, which stays the default.

On GitHub, `packages.yml` builds both and tries them, and makes a release of them for a tag
such as `v0.1.0`. What is published has to be what the first job has built, by the checksums
that only this job can write, because the tests run images and packages of many others. The
attestation says which commit and workflow the files come from; `tests.yml` runs all tests on Arch Linux.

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
- `tests/package`: installs a package in a fresh container and uses it the way a new
  user does, on Ubuntu once more with KDE's window manager. Needs Docker:
  `in-container.sh ubuntu:26.04 vtoken-linux_….deb`.

`tests/tools/private-session.sh` runs a command in such a desktop, and
`kwinshot` takes screenshots of it.

Tests drive the windows through the accessibility bus, so these widgets keep
their `objectName`:

| Window | Names |
|---|---|
| sign-in, `loginWindow` | `languageBox`, `signInButton`, `signInProblem`, `userCode`, `openPageAgainButton`, `cancelSignInButton`, `signOutButton`, `manualLink`, `panelText`, `panelButton` |
| popup, `codeWindow` | `requesterIcon`, `requesterText`, `certificateText`, `waitingText`, `instructionText`, `countdown`, `codeField`, `problemText`, `okButton`, `resendButton`, `refuseButton`, `standstillText`, `lateText`; in phase `Failed` `failureText`, `closeButton` |
| `browsersDialog` | `connect:<target id>`, `disconnect:<target id>`, `sandboxedText`, `browsersProblem`, `closeButton` |
| `aboutWindow` | `unofficialText`, `licenseText`, `logLink` |
| question at exit | `exitQuestion` |
