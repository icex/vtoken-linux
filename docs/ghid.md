# Pas cu pas

*[In English](guide.md)*

Aveți nevoie de un certificat certSIGN **Paperless vToken**, de contul de pe site-ul
paperLESS webSIGN și de sursa codurilor: o aplicație de autentificare, SMS sau
e-mail. Pentru ANAF, certificatul trebuie să fie înregistrat acolo.

## 1. Instalarea

```sh
git clone https://github.com/icex/certsign-linux.git
cd certsign-linux
packaging/install.sh
```

Dacă lipsesc pachete, scriptul spune cu ce comandă se instalează. Apoi rulați-l din
nou.

## 2. Autentificarea

1. Porniți **vTOKEN** din meniul de aplicații.
2. Apăsați **Autentificare**. În browser se deschide o pagină webSIGN.
3. Autentificați-vă acolo, comparați codul din pagină cu cel din vTOKEN și permiteți
   accesul dacă sunt la fel.

Fereastra se închide, iar vTOKEN rămâne în zona de notificare (lângă ceas).
Autentificarea ține cam o oră; după aceea vTOKEN o cere din nou când este nevoie de o
semnătură.

## 3. Conectarea browserelor

1. Închideți Brave, Chromium și Firefox, toate ferestrele.
2. Faceți clic pe pictograma vTOKEN de lângă ceas și alegeți **Conectează
   browserele…**.
3. Apăsați **Conectează** pe fiecare rând de care aveți nevoie. Sunt separate:
   - Brave, Chromium etc.: pentru autentificarea pe site-uri
   - Firefox: pentru autentificarea pe site-uri
   - **Butonul de semnare PDF**: pentru semnarea PDF-urilor în Brave sau Chromium
4. Porniți din nou browserele.

Sau conectați totul din terminal:

```sh
~/.local/bin/vtoken-setup connect --all
```

## 4. Butonul PDF în Brave sau Chromium

O singură dată:

1. Deschideți `chrome://extensions`.
2. Activați **Developer mode** (modul pentru dezvoltatori) și lăsați-l activat.
3. Apăsați **Load unpacked** (încărcarea extensiei neîmpachetate) și alegeți
   directorul `~/.local/share/vtoken/extension`. Dacă `.local` nu se vede, apăsați
   Ctrl+H sau Alt+., ori lipiți calea întreagă, afișată de vTOKEN.
4. Fixați pictograma vTOKEN cu butonul de extensii de lângă bara de adrese.

Firefox nu are acest buton. Celelalte căi sunt la pasul 6.

## 5. Autentificarea la ANAF

1. Porniți vTOKEN, dacă nu rulează.
2. Deschideți <https://spv.anaf.ro> și alegeți autentificarea cu certificat.
3. Browserul întreabă ce certificat să folosească. Alegeți-l pe al dumneavoastră.
4. Apare fereastra vTOKEN. Introduceți codul și apăsați **OK**. ANAF așteaptă 3
   minute.

Cu Firefox, autentificați-vă mai întâi în vTOKEN. Firefox rămâne blocat până când
introduceți codul, așa că citiți codurile primite prin e-mail pe telefon sau în alt
program.

## 6. Semnarea unui PDF

1. Deschideți PDF-ul într-unul din aceste moduri:
   - în Brave sau Chromium, apăsați butonul vTOKEN în fila în care se vede PDF-ul
   - în Dolphin, faceți clic dreapta pe fișier și alegeți **Semnează cu vTOKEN**
   - faceți clic pe pictograma de lângă ceas și alegeți **Semnează un PDF…**
2. Pagina de semnare se deschide în browserul implicit. Puneți semnătura unde doriți.
3. Apăsați **Semnează** și introduceți codul în fereastra care apare.
4. Salvați copia semnată. Originalul nu se modifică.

Pagina de semnare are o adresă de felul `http://127.0.0.1:33245`. Este vTOKEN, pe
calculatorul dumneavoastră. Alte calculatoare nu pot ajunge la ea, alți utilizatori și
site-urile sunt refuzate, iar adresa funcționează o singură dată. Documentul nu este
încărcat nicăieri: webSIGN primește doar amprenta lui (un hash).

## Dacă ceva nu merge

| Ce vedeți | Ce faceți |
|---|---|
| ANAF spune „Utilizator neautorizat”, iar vTOKEN nu a cerut niciun cod | Browserul nu a folosit certificatul. Verificați pasul 3, închideți complet browserul, porniți-l din nou și autentificați-vă de la <https://spv.anaf.ro>. Reîncărcarea paginii cu eroarea nu ajută. |
| Același mesaj după ce ați introdus codul | Probabil certificatul nu este înregistrat la ANAF. Se poate întâmpla și după reînnoire. |
| Browserul nu întreabă ce certificat să folosească | Ca pe primul rând. O fereastră privată exclude cookie-urile vechi. |
| Butonul vTOKEN din Brave nu găsește aplicația vTOKEN | Conectați rândul **Butonul de semnare PDF** de la pasul 3, apoi reporniți Brave. |
| Butonul a dispărut | Modul pentru dezvoltatori a fost dezactivat. Repetați pasul 4. |
| Un browser din Flatpak sau Snap | Nu poate folosi certificatul. Instalați browserul din pachetele distribuției. |
| vTOKEN apare lângă ceas cu pictograma altui program | Plasma mai are în memorie pictogramele vechi. Ieșiți din sesiune și intrați din nou, sau rulați `systemctl --user restart plasma-plasmashell`. |
| Altceva | Citiți `~/.local/state/vtoken/vtoken.log` și rulați `~/.local/bin/vtoken-setup status`. |

## Actualizarea și dezinstalarea

```sh
git pull && packaging/install.sh   # actualizare; apoi reporniți vTOKEN și browserele
packaging/uninstall.sh             # dezinstalare; deconectează și browserele
```
