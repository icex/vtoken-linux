# End-to-end tests

The real Brave and Firefox log in to a server that behaves like ANAF's, with the
app, the module and a stand-in for webSIGN between them. Nothing here touches
your own browsers, certificates, windows or network: everything runs in a
container that is gone when the test ends, also after Ctrl-C.

## Running them

Build the whole project first; the tests install it into the container by
themselves.

```sh
cmake -S . -B build && cmake --build build -j
tests/e2e/run.py --build build                      # all, about 5 minutes
tests/e2e/run.py --build build test_module          # one file
tests/e2e/run.py --build build test_module.BraveTest
tests/e2e/run.py --build build test_module.BraveTest.test_login
ctest --test-dir build -L e2e -j4                   # all, several at a time
```

A test whose browser or part of the project is missing is skipped and says what
it missed. If all are skipped, the exit status is 77 and ctest says "Skipped".

A browser cannot load a module that was built with `VTOKEN_SANITIZE=ON`. In such
a build the logins with the module are skipped, the other tests run.

The .deb and the AppImage have a test of their own in `../package`, which uses the
servers and the windows of this bench.

## What is in the files

| File | Shows | Needs |
|---|---|---|
| `test_bench.py` | that the container is tight and the tools below tell the truth | KWin, kdialog |
| `test_software_certificate.py` | that simulator and browsers get along, with an ordinary certificate and none of our code | Brave, Firefox, KWin |
| `test_module.py` | logins with the certificate in the cloud, and what can go wrong on the way | Brave, Firefox; `src/module`, `src/core`, `tests/core` |
| `test_pdf_signing.py` | signing a PDF in Brave, from the file to the signed copy | Brave; also `src/sign` |
| `test_windows.py` | the whole way with real windows and a keyboard: connecting the browser, signing in, choosing the certificate, typing the code; and signing a PDF from a file, after a restart of the app | Brave, KWin, KWallet 6.10; also `src/app`, `src/setup`, `src/sign` |

All of them need bubblewrap 0.11 or later, unprivileged user namespaces, `ip`
and the kernel's `dummy` network interface, the NSS tools (`certutil`,
`modutil`, `pk12util`), and the Python modules `cryptography`, `aiohttp` and
`gi`. Brave is expected in `/opt/brave-bin`, Firefox in `/usr/lib/firefox`.

The browser tests differ in one thing only: `database.import_key(…)` gives the
browser a certificate of its own, `database.add_module(MODULE)` gives it ours.
So if a test in `test_module.py` fails, look at its counterpart in
`test_software_certificate.py` first.

## Logs and screenshots

They are in `build/tests/e2e/out/<file>.<class>.<test>/`, or below the directory
given with `--out`. Each run of a test replaces those of the run before.

| File | From |
|---|---|
| `anaf.jsonl` | the simulator: every handshake, with the signature algorithm and the certificate, and every request |
| `vtoken/vtoken.log` | the app's own log |
| `vtoken-events.jsonl` | the app without windows: every sign-in, popup and signature |
| `brave.log`, `firefox.log`, `kwin.log`, `websign.log`, … | what the program printed |
| `downloads/` | what Brave has downloaded |
| `*.png` | screenshots of the invisible desktop |

## Writing one

`bench/` has a module for each thing that a test uses: `home` starts programs in
a throwaway home, `servers` the two servers, `app` the app, `brave` and `firefox`
the browsers, `desktop` a screen with a keyboard, `wallet` opens KWallet,
`windows` finds and presses what is on the screen, `pdf` judges signed PDFs. Derive
from `BenchTest`; it cleans up, and gives each test its own home and log directory.

## What the browsers do by themselves

Measured with this bench, with Brave on Chromium 159 and Firefox 162.

- **Loading the module.** Firefox does it when it starts, Brave with the first
  https page. Of all their processes only the main one talks to the app. It reads
  the certificates once, and asks several times for each login whether they are
  still there.
- **Choosing.** Brave breaks off the connection when the server asks for a
  certificate, lets the user choose, and signs on a new connection. So ANAF's
  180 seconds begin after the choice. Firefox signs on the same connection.
- **No certificate.** When none fits, both go on without one and say nothing.
  Until it is restarted, Brave remembers for each site that there was none: a
  token that appears later is offered to other sites only. Firefox looks again
  every time.
- **A signature that fails**, because the user refused or the app has gone.
  Brave shows an error page at once and leaves it at that. Firefox does so over
  TLS 1.3. With ANAF, which asks in the middle of a TLS 1.2 connection, it does
  not notice: the page seems to load until ANAF hangs up, then Firefox tries
  again by itself, ten times in all, and each time the popup is back. Reloading
  the page starts a proper new attempt.
- **A user who is slower than ANAF.** The signature is wasted. Both load the page
  again by themselves, so the popup returns: Firefox at once, Brave after 1, 5
  and 30 seconds. Brave does so only if it believes that there is a network,
  which is why the container has an interface that leads nowhere.
- **Other tabs** cannot load anything in Firefox while it waits for a code. In
  Brave they can.
