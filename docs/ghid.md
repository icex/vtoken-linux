# Pas cu pas

*[In English](guide.md)*

vTOKEN pentru Linux **nu este o aplicație oficială**, ci un port neoficial. Nu este
creată de certSIGN și nu beneficiază de asistența certSIGN. Este gratuită și vine fără
nicio garanție: vedeți [declinarea responsabilității](#declinarea-responsabilității).

Aveți nevoie de un certificat certSIGN **Paperless vToken**, de contul de pe site-ul
paperLESS webSIGN și de sursa codurilor: o aplicație de autentificare, SMS sau
e-mail. Pentru ANAF, certificatul trebuie să fie înregistrat acolo.

## 1. Instalarea

**Ubuntu 24.04 sau 26.04**, cu GNOME sau KDE: descărcați fișierul `.deb` de la
[versiunile publicate](https://github.com/icex/vtoken-linux/releases). Apoi, într-un
terminal, cu numele întreg al fișierului (dosarul se poate numi și `Downloads`):

```sh
sudo apt install ~/Descărcări/vtoken-linux_0.1.1_amd64.deb
```

**Arch Linux** și distribuțiile înrudite:

```sh
git clone https://github.com/icex/vtoken-linux.git
cd vtoken-linux
git checkout "$(git describe --tags --abbrev=0 origin/main)"   # cea mai nouă versiune publicată
cd packaging/arch
makepkg -fsi
```

**Alte distribuții**: descărcați fișierul `.AppImage` de la
[versiunile publicate](https://github.com/icex/vtoken-linux/releases) și puneți-l
undeva unde poate rămâne, de exemplu în dosarul personal. În **Proprietăți**, permiteți
executarea lui ca program. Nu este nimic de instalat: pornește cu dublu clic.

În README scrie [cum verificați fișierul](../README.md#is-it-the-right-file) (în engleză).

## 2. Autentificarea

1. Porniți **vTOKEN** din meniul de aplicații, sau AppImage-ul cu dublu clic.
2. Apăsați **Autentificare**. În browser se deschide o pagină webSIGN.
3. Autentificați-vă acolo, comparați codul din pagină cu cel din vTOKEN și permiteți
   accesul dacă sunt la fel.

Fereastra se închide, iar vTOKEN rămâne în zona de notificare (lângă ceas).
Rămâneți autentificat, și după o repornire, până când vă deconectați sau webSIGN
încheie sesiunea. Atunci vTOKEN cere din nou autentificarea, când este nevoie de o
semnătură.

## Introduceți un cod numai pentru ceva ce tocmai ați făcut

Orice program de pe calculator îi poate cere aplicației vTOKEN o semnătură. Introduceți un
cod numai dacă tocmai v-ați autentificat undeva sau ați apăsat chiar dumneavoastră
**Semnează**, iar fereastra numește acel program sau document. Altfel apăsați **Refuză**. Nu
dați niciodată un cod nimănui, nici la telefon: cu un cod se poate semna în numele
dumneavoastră.

## 3. Conectarea browserelor

1. Închideți Brave, Chrome, Chromium și Firefox, toate ferestrele.
2. Faceți clic pe pictograma vTOKEN de lângă ceas și alegeți **Conectează
   browserele…**.
3. Apăsați **Conectează** pe fiecare rând de care aveți nevoie: unul este pentru
   Brave, Chrome, Chromium și browserele înrudite, altul pentru Firefox. Browserele
   din magazinul Snap au rândurile lor. Pe Ubuntu acesta este de obicei
   **Firefox (Snap)**.
4. Porniți din nou browserele.

Acest pas este pentru autentificarea pe site-uri. Semnarea PDF-urilor merge și fără el.

Dacă un browser nu apare în listă, porniți-l o dată și deschideți lista din nou. Sau
conectați totul din terminal, cu `vtoken-setup connect --all`.

Dacă un browser din Snap este **Conectat parțial**, de exemplu pentru că are un profil nou,
apăsați **Conectează** ca să adăugați ce lipsește sau **Deconectează**.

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
   - Faceți clic dreapta pe fișier. În Dolphin alegeți **Semnează cu vTOKEN**, iar în
     managerul de fișiere din GNOME **Deschide cu…** și apoi **Semnează PDF cu vTOKEN**.
2. Puneți semnătura unde doriți.
3. Apăsați **Semnează** și introduceți codul în fereastra care apare.
4. Salvați copia semnată. Originalul nu se modifică.

Și Okular poate semna: **Unelte**, apoi **Semnează digital…**. Cere două coduri: unul
pentru o probă și unul pentru document. Fiecare cod merge o singură dată, așa că
așteptați-l pe următorul.

Dacă Okular nu găsește niciun certificat, cum se întâmplă cu un Firefox din Snap:

1. Rulați `vtoken-setup connect chromium` într-un terminal, chiar dacă nu aveți Chromium.
2. Rulați `vtoken-setup status`. Arată un dosar la `chromium`.
3. În Okular, deschideți configurarea platformelor (**Configure Backends…**) din meniul
   **Configurări**, alegeți **PDF**, scrieți acel dosar ca bază de date de certificate
   proprie (**Custom**) și reporniți Okular.

Nu scrieți un dosar din `~/snap` sau `~/.var`. Browserul căruia îi aparține îl poate
modifica și ar putea face Okular să ruleze orice program.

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
| Fereastra vTOKEN nu mai apare după mai multe încercări | Un program care a cerut de 12 ori într-un minut și nu a primit niciun cod este refuzat până trece minutul. Așteptați puțin, apoi reîncărcați pagina. |
| Pagina spune că un PDF nu poate fi semnat | Arată diferit în programe diferite, conține ceva ce pagina nu poate afișa sau este deteriorat. Tipăriți-l într-un PDF nou, citiți-l și semnați-l pe acela. |
| Pagina arată pătrate în loc de caractere chinezești, japoneze sau coreene | PDF-ul nu își conține fontul, iar calculatorul nu are unul pentru aceste caractere. Instalați unul, de exemplu `fonts-noto-cjk` pe Ubuntu, și deschideți din nou PDF-ul. |
| Un browser din Flatpak | Nu poate folosi certificatul. Instalați browserul din pachetele distribuției sau din Snap. |
| Pe Ubuntu 24.04 pare că nu se întâmplă nimic după **Deschide cu…** | Pagina este deschisă, dar în spatele managerului de fișiere. Faceți clic pe mesajul din partea de sus a ecranului sau pe browser. |
| În GNOME nu apare nicio pictogramă | GNOME arată astfel de pictograme doar cu extensia [AppIndicator](https://extensions.gnome.org/extension/615/appindicator-support/). Ubuntu o are deja; poate este dezactivată. |
| vTOKEN cere autentificarea după fiecare pornire | O păstrează în portofelul de parole al desktopului. Poate ați refuzat să îl deblocați. În Plasma poate fi și dezactivat: căutați în Configurări de sistem **Portofel KDE**. |
| La fel, dar numai uneori, pe Kubuntu 26.04 | Portofelul KDE din această versiune uneori nu dă nimic înapoi, deși are autentificarea. Autentificați-vă din nou. Versiunile mai noi nu mai fac asta. |
| vTOKEN apare lângă ceas cu pictograma altui program | Plasma mai are în memorie pictogramele vechi. Ieșiți din sesiune și intrați din nou, sau rulați `systemctl --user restart plasma-plasmashell`. |
| Altceva | Citiți `~/.local/state/vtoken/vtoken.log` și rulați `vtoken-setup status`. |

Cu AppImage-ul, scrieți calea lui și `setup` în loc de `vtoken-setup`, de exemplu
`~/vTOKEN-0.1.1-x86_64.AppImage setup status`.

## Actualizarea și dezinstalarea

vTOKEN nu caută singur versiuni noi. Ca să aflați de ele, apăsați **Watch** în partea de
sus a [paginii lui de pe GitHub](https://github.com/icex/vtoken-linux), apoi alegeți
**Custom** și **Releases**; aveți nevoie de un cont acolo. Instalați-le curând: fișierul
`.deb` și AppImage-ul au propriile copii ale unor biblioteci, cum sunt Qt și Poppler, care
primesc remedieri de securitate doar pe această cale.

Pentru actualizare, instalați versiunea nouă la fel ca prima dată. Apoi alegeți
**Ieșire** din meniul pictogramei și, dacă vreți să rămâneți autentificat, **Doar închide**.
Porniți din nou vTOKEN și reporniți browserele. Un AppImage nou este alt fișier: bifați din
nou **Pornește odată cu calculatorul** în meniul lui și ștergeți fișierul vechi.

Un browser din Snap pe care l-ați conectat cu versiunea 0.1.0 trebuie conectat încă o dată,
ca la pasul 3. Dacă ați scris în Okular un dosar din `~/snap`, înlocuiți-l ca la pasul 5.

Pentru dezinstalare, deconectați mai întâi browserele:

```sh
vtoken-setup disconnect --all
vtoken-setup autostart off
sudo apt remove vtoken-linux        # Arch Linux: sudo pacman -R vtoken-linux
```

Un AppImage se dezinstalează ștergând fișierul, după primele două comenzi.

## Declinarea responsabilității

Acesta este un proiect personal, oferit gratuit. **Nu are nicio legătură cu certSIGN**,
nici cu ANAF sau cu altcineva menționat aici: niciunul dintre ei nu l-a creat, nu l-a
verificat, nu l-a aprobat și nu răspunde pentru el.

- **Denumirile.** certSIGN, Paperless vToken, paperLESS webSIGN și toate celelalte
  denumiri, sigle și mărci aparțin proprietarilor lor. Sunt menționate doar pentru a
  spune cu ce funcționează aplicația. Proiectul nu revendică niciun drept asupra lor.
- **Fără garanție și fără răspundere.** Folosiți aplicația pe propriul risc. În măsura
  permisă de lege, autorii nu răspund pentru nimic din ce decurge din folosirea ei, fie
  că este vorba de o semnătură refuzată, un termen depășit, date pierdute sau un cont
  blocat. Condițiile exacte sunt în secțiunile 15 și 16 din [licență](../LICENSE).
- **Liberă pentru oricine.** Oricine o poate folosi, studia, modifica și distribui, acasă
  și la serviciu, sub Licența Publică Generală GNU, versiunea 3 sau ulterioară.
