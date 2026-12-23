# Step by step

*[În română](ghid.md)*

vTOKEN for Linux is **not an official app** but an unofficial port. certSIGN has not
made it and does not support it.

You need a certSIGN **Paperless vToken** certificate, the account of the paperLESS
webSIGN website, and whatever gives you the codes: an authenticator app, SMS or
e-mail. To log in to ANAF, the certificate has to be registered there.

## 1. Install

```sh
git clone https://github.com/icex/certsign-linux.git
cd certsign-linux
packaging/install.sh
```

If packages are missing, the script says which command installs them. Then run it
again.

## 2. Sign in

1. Start **vTOKEN** from the application menu.
2. Press **Sign in**. A page of webSIGN opens in your browser.
3. Sign in there, compare the code on the page with the one in vTOKEN, and allow
   the access if they are the same.

The window closes and vTOKEN stays in the system tray. You stay signed in, also
after a restart, until you sign out or webSIGN ends the session. Then vTOKEN asks
you to sign in again when a signature needs it.

## 3. Connect the browsers

1. Close Brave, Chromium and Firefox, all windows.
2. Click the vTOKEN icon in the tray and choose **Connect browsers…**.
3. Press **Connect** in every row that you need: one is for Brave, Chromium and
   their relatives, the other for Firefox.
4. Start the browsers again.

This is for logging in to websites. Signing PDFs works without it.

Or connect everything from a terminal:

```sh
~/.local/bin/vtoken-setup connect --all
```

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
   - In Dolphin, right-click the file and choose **Sign with vTOKEN**.
2. Put the signature where you want it.
3. Press **Sign** and enter the code in the popup.
4. Save the signed copy. The original does not change.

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
| A browser from Flatpak or Snap | It cannot use the certificate. Install the browser from the packages of your distribution. |
| vTOKEN asks you to sign in after every start | It keeps the sign-in in the password store of your desktop. Perhaps you have refused to unlock that. In Plasma it can also be turned off: look in System Settings under **KDE Wallet**. |
| The tray shows the icon of another program for vTOKEN | Plasma still has old icons in memory. Log out and in again, or run `systemctl --user restart plasma-plasmashell`. |
| Something else | Look at `~/.local/state/vtoken/vtoken.log`, and run `~/.local/bin/vtoken-setup status`. |

## Update and remove

```sh
git pull && packaging/install.sh   # update; then restart vTOKEN and the browsers
packaging/uninstall.sh             # remove; disconnects the browsers as well
```
