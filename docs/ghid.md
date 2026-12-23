# Pas cu pas

*[In English](guide.md)*

vTOKEN pentru Linux **nu este o aplicație oficială**, ci un port neoficial. Nu este
creată de certSIGN și nu beneficiază de asistența certSIGN.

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
Rămâneți autentificat, și după o repornire, până când vă deconectați sau webSIGN
încheie sesiunea. Atunci vTOKEN cere din nou autentificarea, când este nevoie de o
semnătură.

## 3. Conectarea browserelor

1. Închideți Brave, Chromium și Firefox, toate ferestrele.
2. Faceți clic pe pictograma vTOKEN de lângă ceas și alegeți **Conectează
   browserele…**.
3. Apăsați **Conectează** pe fiecare rând de care aveți nevoie: unul este pentru
   Brave, Chromium și browserele înrudite, celălalt pentru Firefox.
4. Porniți din nou browserele.

Acest pas este pentru autentificarea pe site-uri. Semnarea PDF-urilor merge și fără el.

Sau conectați totul din terminal:

```sh
~/.local/bin/vtoken-setup connect --all
```

## 4. Autentificarea la ANAF

1. Porniți vTOKEN, dacă nu rulează.
2. Deschideți <https://spv.anaf.ro> și alegeți autentificarea cu certificat.
3. Browserul întreabă ce certificat să folosească. Alegeți-l pe al dumneavoastră.
4. Apare fereastra vTOKEN. Introduceți codul și apăsați **OK**. ANAF așteaptă 3
   minute.

Cu Firefox, autentificați-vă mai întâi în vTOKEN. Firefox rămâne blocat până când
introduceți codul, așa că citiți codurile primite prin e-mail pe telefon sau în alt
program.

## 5. Semnarea unui PDF

1. Deschideți pagina de semnare într-unul din aceste moduri. Apare în browserul implicit.
   - Faceți clic pe pictograma de lângă ceas, alegeți **Semnează un PDF…** și trageți
     fișierul în pagină.
   - În Dolphin, faceți clic dreapta pe fișier și alegeți **Semnează cu vTOKEN**.
2. Puneți semnătura unde doriți.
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
| Un browser din Flatpak sau Snap | Nu poate folosi certificatul. Instalați browserul din pachetele distribuției. |
| vTOKEN cere autentificarea după fiecare pornire | O păstrează în portofelul de parole al desktopului. Poate ați refuzat să îl deblocați. În Plasma poate fi și dezactivat: căutați în Configurări de sistem **Portofel KDE**. |
| vTOKEN apare lângă ceas cu pictograma altui program | Plasma mai are în memorie pictogramele vechi. Ieșiți din sesiune și intrați din nou, sau rulați `systemctl --user restart plasma-plasmashell`. |
| Altceva | Citiți `~/.local/state/vtoken/vtoken.log` și rulați `~/.local/bin/vtoken-setup status`. |

## Actualizarea și dezinstalarea

```sh
git pull && packaging/install.sh   # actualizare; apoi reporniți vTOKEN și browserele
packaging/uninstall.sh             # dezinstalare; deconectează și browserele
```
