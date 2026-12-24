# Step by step

*[În română](ghid.md)*

vTOKEN for Linux is **not an official app** but an unofficial port. certSIGN has not
made it and does not support it. It is free and comes without any warranty: see the
[disclaimer](../README.md#disclaimer).

You need a certSIGN **Paperless vToken** certificate, the account of the paperLESS
webSIGN website, and whatever gives you the codes: an authenticator app, SMS or
e-mail. To log in to ANAF, the certificate has to be registered there.

## 1. Install

**Ubuntu 24.04 or 26.04**, with GNOME or KDE: download the `.deb` file from the
[releases](https://github.com/icex/vtoken-linux/releases). Then, in a terminal, with the full name
of the file:

```sh
sudo apt install ~/Downloads/vtoken-linux_0.1.1_amd64.deb
```

**Arch Linux** and its relatives:

```sh
git clone https://github.com/icex/vtoken-linux.git
cd vtoken-linux
git checkout "$(git describe --tags --abbrev=0 origin/main)"   # the newest release
cd packaging/arch
makepkg -fsi
```

**Other distributions**: download the `.AppImage` file from the
[releases](https://github.com/icex/vtoken-linux/releases) and put it where it can
stay, for example in your home directory. In its **Properties**, allow it to be
executed as a program. There is nothing to install: a double click starts it.

The README says [how to check the file](../README.md#is-it-the-right-file).

## 2. Sign in

1. Start **vTOKEN** from the application menu, or the AppImage with a double click.
2. Press **Sign in**. A page of webSIGN opens in your browser.
3. Sign in there, compare the code on the page with the one in vTOKEN, and allow
   the access if they are the same.

The window closes and vTOKEN stays in the system tray. You stay signed in, also
after a restart, until you sign out or webSIGN ends the session. Then vTOKEN asks
you to sign in again when a signature needs it.

## Only enter a code for something that you have just done

Any program on your computer can ask vTOKEN for a signature. Enter a code only if you have
just logged in somewhere or pressed **Sign** yourself, and the window names that program or
document. Otherwise press **Refuse**. Never give a code to anybody, not even on the phone:
with a code they can sign in your name.

## 3. Connect the browsers

1. Close Brave, Chrome, Chromium and Firefox, all windows.
2. Click the vTOKEN icon in the tray and choose **Connect browsers…**.
3. Press **Connect** in every row that you need: one is for Brave, Chrome, Chromium
   and their relatives, another for Firefox. Browsers from the Snap store have rows
   of their own. On Ubuntu that is usually **Firefox (Snap)**.
4. Start the browsers again.

This is for logging in to websites. Signing PDFs works without it.

If a browser is not in the list, start it once and open the list again. Or connect
everything from a terminal, with `vtoken-setup connect --all`.

If a browser from Snap is **Partly connected**, for example because it has a new profile,
press **Connect** to add what is missing, or **Disconnect**.

## 4. Log in to ANAF

1. Start vTOKEN if it is not running.
2. Open <https://spv.anaf.ro> and choose to log in with a certificate.
3. The browser asks which certificate to use. Choose yours.
4. The vTOKEN popup appears. Enter the code and press **OK**. ANAF waits 3 minutes.

With Firefox, sign in to vTOKEN first. Firefox stands still until you enter the
code, so read codes that come by e-mail on your phone or in another program.

## 5. Sign a PDF

1. Open the signing page in one of these ways. It appears in your default browser.
   - Click the tray icon, choose **Sign a PDF…** and drop the file on the page.
   - Right-click the file. In Dolphin, choose **Sign with vTOKEN**; in GNOME's file
     manager, **Open With…** and then **Sign PDF with vTOKEN**.
2. Put the signature where you want it.
3. Press **Sign** and enter the code in the popup.
4. Save the signed copy. The original does not change.

Okular can sign as well: **Tools**, then **Digitally Sign…**. It asks for two codes: one
for a trial, and one for the document. Each code works only once, so wait for the next
one.

If Okular finds no certificate, as with a Firefox from Snap:

1. Run `vtoken-setup connect chromium` in a terminal, even if you have no Chromium.
2. Run `vtoken-setup status`. It shows a folder under `chromium`.
3. In Okular, look under **Settings**, **Configure Backends…**, **PDF**, enter that
   folder as a **Custom** certificate database, and start Okular again.

Do not enter a folder in `~/snap` or `~/.var`. The browser that it belongs to can change
it, and could make Okular run any program.

The signing page has an address like `http://127.0.0.1:33245`. That is vTOKEN on your
own computer. Other computers cannot reach it, other users and websites are turned
away, and the address works only once. The document is not uploaded: webSIGN gets
only its fingerprint (a hash).

## If something does not work

| What you see | What to do |
|---|---|
| ANAF says "Utilizator neautorizat" and vTOKEN has not asked for a code | The browser has not used the certificate. Check step 3, close the browser completely, start it again, and log in from <https://spv.anaf.ro>. Reloading the page with the error does not help. |
| The same after you have entered a code | The certificate is probably not registered at ANAF. That can also happen after it was renewed. |
| The browser does not ask for a certificate | As in the first row. A private window rules out old cookies. |
| The popup does not come any more after several attempts | A program that has asked 12 times within a minute and got no code is turned away until the minute is over. Wait a little, then reload the page. |
| The page says that a PDF cannot be signed | It shows different things in different programs, contains something that the page cannot show, or is damaged. Print it to a new PDF, read that, and sign it. |
| The page shows boxes instead of Chinese, Japanese or Korean characters | The PDF does not contain its font, and your computer has none for these characters. Install one, for example `fonts-noto-cjk` on Ubuntu, and open the PDF again. |
| A browser from Flatpak | It cannot use the certificate. Install the browser from the packages of your distribution or from Snap. |
| Nothing seems to happen after **Open With…** on Ubuntu 24.04 | The page is open, but behind the file manager. Click on the message at the top of the screen, or on the browser. |
| There is no icon in GNOME | GNOME shows such icons only with the extension [AppIndicator](https://extensions.gnome.org/extension/615/appindicator-support/). Ubuntu has it already; perhaps it is turned off. |
| vTOKEN asks you to sign in after every start | It keeps the sign-in in the password store of your desktop. Perhaps you have refused to unlock that. In Plasma it can also be turned off: look in System Settings under **KDE Wallet**. |
| The same, but only now and then, on Kubuntu 26.04 | The KDE Wallet of that version sometimes gives nothing back, although it has the sign-in. Sign in again. Later versions do not do that. |
| The tray shows the icon of another program for vTOKEN | Plasma still has old icons in memory. Log out and in again, or run `systemctl --user restart plasma-plasmashell`. |
| Something else | Look at `~/.local/state/vtoken/vtoken.log`, and run `vtoken-setup status`. |

With the AppImage, write its path and `setup` in place of `vtoken-setup`, such as
`~/vTOKEN-0.1.1-x86_64.AppImage setup status`.

## Update and remove

vTOKEN does not look for new versions of itself. To hear of them, press **Watch** at the
top of [its page on GitHub](https://github.com/icex/vtoken-linux), then choose **Custom**
and **Releases**; you need an account there. Install them soon: the `.deb` and the AppImage
have their own copies of libraries such as Qt and Poppler, which get security fixes only in
this way.

To update, install the new version like the first one. Then choose **Exit** in the menu
of the tray icon, and **Just exit** if you want to stay signed in. Start vTOKEN again, and
restart the browsers. A new AppImage is another file: turn on **Start at login** again in
its menu, and delete the old file.

A browser from Snap that you connected with version 0.1.0 has to be connected once more, as
in step 3. If you have entered a folder in `~/snap` in Okular, replace it as in step 5.

To remove it, disconnect the browsers first:

```sh
vtoken-setup disconnect --all
vtoken-setup autostart off
sudo apt remove vtoken-linux        # Arch Linux: sudo pacman -R vtoken-linux
```

An AppImage is removed by deleting the file, after the first two commands.
