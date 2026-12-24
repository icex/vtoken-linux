# vTOKEN for Linux

> **This is not an official app.** It is an unofficial port for Linux of the
> *Paperless vToken* app that certSIGN makes for Windows and macOS. I built it for
> my own use migrating fully from Windows / Mac to Linux. certSIGN has
> not made it, does not endorse it and will not help you with it. It was written
> anew, without any code, logo or icon of certSIGN's.
>
> It is free for everybody and comes without any warranty: see the
> [disclaimer](#disclaimer).

Makes a certSIGN **Paperless vToken** certificate, the kind that is kept in the
cloud, usable on Linux:

- **log in** to ANAF and other sites that ask for a certificate, with Brave, Chrome,
  Chromium or Firefox
- **sign PDFs in the browser**, while the documents stay on your computer
- confirm **every use** with a code in a popup, like the original on Windows and
  macOS

It lives in the system tray, looks at home in KDE Plasma and works in GNOME as
well, in English, Romanian, French and Albanian.

**Step by step: [English](docs/guide.md) · [română](docs/ghid.md)**

![A contract open for signing in the browser, and in front of it the window of vTOKEN that asks for the code](docs/images/signing.png)

| Signing in | Logging in to a website | In the system tray |
|:---:|:---:|:---:|
| ![The window with the button Sign in](docs/images/sign-in.png) | ![Firefox asks for the certificate, and vTOKEN asks for the code](docs/images/code-login.png) | ![The menu: Sign out, Sign a PDF, Connect browsers, Start at login, User manual, About, Exit](docs/images/menu.png) |

The same in GNOME, with the dark style:

![The signing page and the window that asks for the code, both dark, on Ubuntu with GNOME](docs/images/gnome.png)

The person, the companies and the contract in these pictures are invented.

## Installing

### Ubuntu 24.04 and 26.04

Download the file that ends in `.deb` from the
[releases](https://github.com/icex/vtoken-linux/releases) and install it from the directory
where it is. Write its full name, because a website may have put a similar file there:

```sh
sudo apt install ./vtoken-linux_0.1.1_amd64.deb
```

It is the same package for GNOME and KDE. To update, install the next one the same
way.

### Arch Linux and its relatives

```sh
git clone https://github.com/icex/vtoken-linux.git
cd vtoken-linux
git checkout "$(git describe --tags --abbrev=0 origin/main)"   # the newest release
cd packaging/arch
makepkg -fsi
```

To update, run `git fetch --tags`, and then the commands from `git checkout` on in the same
directory. The `f` matters: without it, makepkg installs the package of the last time once
more.

### Other distributions

Download the AppImage from the
[releases](https://github.com/icex/vtoken-linux/releases) and start it:

```sh
chmod +x vTOKEN-0.1.1-x86_64.AppImage
./vTOKEN-0.1.1-x86_64.AppImage
```

It needs a 64-bit PC (x86-64) and glibc 2.39 or later, which Fedora 40, Debian 13
and everything newer have. In GNOME it also needs the extension
[AppIndicator](https://extensions.gnome.org/extension/615/appindicator-support/),
or there is no tray icon. Ubuntu has that extension already.

Put the file where it can stay before you turn on **Start at login**. What this page
calls `vtoken-setup` is `./vTOKEN-….AppImage setup` there, and `vtoken-sign` is
`./vTOKEN-….AppImage sign`.

### From source, for you alone

`packaging/install.sh` builds vTOKEN and installs it into `~/.local`, without root. It
needs Qt 6, KDE Frameworks 6.19, Poppler 26.09 with its Qt 6 and C++ libraries and
poppler-data, QtKeychain, NSS, OpenSSL, libmicrohttpd and zlib, or later versions of them. On Arch Linux it says which
packages are missing.

### Is it the right file?

Everything in the releases was built on GitHub from this repository. With the
[GitHub CLI](https://cli.github.com) you can check that a file is unchanged:

```sh
gh attestation verify vtoken-linux_0.1.1_amd64.deb --repo icex/vtoken-linux
```

It works from version 0.1.1 on. Do not install a file for which it fails.

### New versions

vTOKEN does not look for new versions of itself. To hear of them, press **Watch** at the
top of [its page on GitHub](https://github.com/icex/vtoken-linux), then choose **Custom**
and **Releases**. Install them soon: the .deb has its own Qt and Poppler, the AppImage also
NSS and OpenSSL, and those get security fixes only with a new version of vTOKEN.

## Using it

### Sign in and connect the browsers

1. Start **vTOKEN** from the application menu and press **Sign in**. A page of
   webSIGN opens in your browser. Sign in there with your paperLESS webSIGN
   account, and allow the access if the page shows the same code as vTOKEN. The
   app never sees your password.
2. Choose **Connect browsers…** from the menu of the tray icon, press
   **Connect** for each browser that you use, and restart those browsers.

Now open a site that wants your certificate, such as
[ANAF's private space](https://www.anaf.ro). The browser asks which certificate
to use, and vTOKEN asks for the code from your authenticator app, SMS or e-mail.

**Start at login** in the same menu has vTOKEN ready whenever you need it. You stay
signed in, also after a restart, until you sign out or webSIGN ends the session;
then vTOKEN asks you to sign in again when a signature needs it. The session is
kept in the password store of your desktop, KWallet or GNOME Keyring: encrypted,
unless you gave the keyring an empty password.

### Only enter a code for something that you have just done

Any program on your computer can ask vTOKEN for a signature. Enter a code only if you
have just logged in somewhere or pressed **Sign** yourself, and the window names that
program or document. Otherwise press **Refuse**. Never give a code to anybody, not even on
the phone: with a code they can sign in your name.

### Sign PDFs

There are two ways to the signing page, which opens in your default browser:

- **Sign a PDF…** in the menu of the tray icon. Then drop the PDF on the page.
- **In the file manager**: right-click a PDF and choose **Sign with vTOKEN** in
  Dolphin, or **Open With** and **Sign PDF with vTOKEN** in GNOME Files.

Nothing has to be added to the browser for this. Save a PDF from a website first.

On the page, put the signature where you want it, press **Sign** and enter the
code. You get a signed copy; the original does not change. webSIGN receives only
the fingerprint of the document (a hash), never the document.

Under **More options** you can add a reason and a place, and choose the format.
The default is the one that Adobe Reader uses and that ANAF's instructions
describe. The other one is PAdES, the European standard.

Some documents cannot be signed here: those that show different things in different
programs, that contain something the page cannot show, or that are damaged. The page says
so, instead of having you sign what you have not seen. Print such a document to a new PDF
and sign that one, after you have read it.

**Okular** can sign with the certificate as well, once the browsers are connected:
choose **Tools**, then **Digitally Sign…**. It asks for **two codes**, because it tries the
certificate out before it signs the document. Each code works only once, so wait for the
next one.

Okular uses the certificates of Firefox. If it finds none, for example because Firefox
comes from Snap, run `vtoken-setup connect chromium`, even if you have no Chromium. Then
choose **Settings**, **Configure Backends…** and **PDF** in Okular, enter a **Custom**
certificate database, and start Okular again. The folder to enter is the one that
`vtoken-setup status` shows under `chromium`. Do not take one in `~/snap` or `~/.var`:
the browser that it belongs to can change it, and could make Okular run any program.

## Good to know

- **ANAF waits 3 minutes** for the code. If you take longer, reload the page.
- **If you refuse a request, or something fails,** Brave shows an error page and
  Firefox keeps loading. Reload the page to try again, or close it: otherwise
  Firefox asks once more by itself when ANAF has given up waiting.
- **Firefox stands still while a request waits.** If the code comes by e-mail, read
  it on your phone or in another program. Answer or refuse the request before you
  close Firefox, or it hangs for a minute and then crashes.
- **Many other websites wait only 30 seconds.** If the page shows an error, refuse
  the request and open the page again.
- **Firefox needs you to be signed in before** it asks for a signature. If you are
  not, vTOKEN opens its window; sign in, then reload the page.
- **A new Firefox profile** is not connected by itself. Open it once, then press
  **Connect** for Firefox again.
- **If a site says that there is no certificate** although vTOKEN is running,
  restart the browser. Brave remembers that there was none.
- **Browsers from Flatpak** cannot use the certificate, because they cannot load
  modules from outside. Those from **Snap** can, such as the Firefox that Ubuntu
  comes with. If you connected one with version 0.1.0, connect it once more.

## If something does not work

The log is `~/.local/state/vtoken/vtoken.log`; the window **About** has a link to
it. It contains no passwords, codes or names of persons. `vtoken-setup status` shows what is
connected to what.

If a site does not find your certificate, look for your browser in the log.
`Brave, process 300: read 2 certificates` means that the browser knows it; then
the site accepts only others, or Brave remembers that there was none. Without
such a line the browser is not connected, or was not restarted since.

vTOKEN speaks the protocol of the original app, as worked out from that app and what it
sends. It also introduces itself to webSIGN the way the original does, because the service
expects that, and adds its own name. If certSIGN changes something there, it can stop working until it is adapted.

## Removing

Disconnect the browsers first, then remove the package:

```sh
vtoken-setup disconnect --all
vtoken-setup autostart off
sudo apt remove vtoken-linux        # Arch Linux: sudo pacman -R vtoken-linux
```

For the AppImage, `./vTOKEN-….AppImage setup` takes the place of `vtoken-setup`; then
delete the file. `packaging/uninstall.sh` removes what `packaging/install.sh` has
installed, and disconnects the browsers by itself.

Browsers that are connected to another installation stay connected, for example to the
package while you remove the copy in `~/.local`.

## Security

If you find a hole, please [report it privately](SECURITY.md) and not as an issue.

## Working on it

[docs/design.md](docs/design.md) explains how everything fits together, the
protocol of webSIGN and the reasons behind it all.

```sh
cmake -S . -B build && cmake --build build -j
ctest --test-dir build -j4
```

The tests need a few more packages and say which. They never touch your own
browsers, certificates or windows, and never contact certSIGN or ANAF: there are
stand-ins for both. [tests/e2e/README.md](tests/e2e/README.md) is about the tests
with real browsers.

## Disclaimer

This is a personal project, given away for nothing. It has **no connection with
certSIGN**, nor with ANAF or anybody else who is named here: none of them has made,
checked or approved it, and none of them answers for it.

- **Names.** certSIGN, Paperless vToken, paperLESS webSIGN and all other names, logos
  and trademarks belong to their owners. They are mentioned, also by the app itself, only
  to say what it works with. This project claims no right to any of them.
- **No warranty, no liability.** You use the app at your own risk. As far as the law
  allows, its authors are not responsible for anything that comes of it, be it a
  signature that is refused, a missed deadline, lost data or a blocked account. The
  exact terms are in sections 15 and 16 of the [license](LICENSE).
- **Free for everybody.** Anyone may use, study, change and share it, at home and at
  work, under the GNU General Public License, version 3 or later.
