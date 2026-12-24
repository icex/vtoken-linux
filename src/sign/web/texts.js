// SPDX-License-Identifier: GPL-3.0-or-later
//
// Everything the page says, in the languages of the app. The translations of a
// text stand next to each other, so that one cannot be changed without seeing
// the others.

export const texts = {
  // Choosing a document
  startTitle: {
    en: 'Sign a PDF',
    ro: 'Semnați un PDF',
    fr: 'Signer un PDF',
    sq: 'Nënshkruani një PDF',
  },
  startText: {
    en: 'Drop the document anywhere in this window, or choose it on your computer.',
    ro: 'Trageți documentul oriunde în această fereastră sau alegeți-l din calculator.',
    fr: 'Déposez le document n’importe où dans cette fenêtre, ou choisissez-le sur votre ordinateur.',
    sq: 'Hidheni dokumentin kudo në këtë dritare ose zgjidheni nga kompjuteri.',
  },
  staysHere: {
    en: 'The document stays on this computer. Only its digital fingerprint is sent to certSIGN.',
    ro: 'Documentul rămâne pe acest calculator. La certSIGN se trimite doar amprenta lui digitală.',
    fr: 'Le document reste sur cet ordinateur. Seule son empreinte numérique est envoyée à certSIGN.',
    sq: 'Dokumenti mbetet në këtë kompjuter. Te certSIGN dërgohet vetëm gjurma e tij dixhitale.',
  },
  choosePdf: {
    en: 'Choose a PDF…',
    ro: 'Alege un PDF…',
    fr: 'Choisir un PDF…',
    sq: 'Zgjidh një PDF…',
  },
  chooseAnother: {
    en: 'Choose another PDF…',
    ro: 'Alege alt PDF…',
    fr: 'Choisir un autre PDF…',
    sq: 'Zgjidh një PDF tjetër…',
  },
  dropHere: {
    en: 'Release to open the PDF',
    ro: 'Eliberați pentru a deschide PDF-ul',
    fr: 'Relâchez pour ouvrir le PDF',
    sq: 'Lëshojeni për ta hapur dokumentin',
  },
  opening: {
    en: 'Opening “{name}”…',
    ro: 'Se deschide „{name}”…',
    fr: 'Ouverture de « {name} »…',
    sq: 'Po hapet “{name}”…',
  },

  // Files that cannot be opened
  notPdf: {
    en: '“{name}” is not a PDF. If it is a text document or a picture, save or print it as PDF first.',
    ro: '„{name}” nu este un PDF. Dacă este un document text sau o imagine, salvați-l sau tipăriți-l întâi ca PDF.',
    fr: '« {name} » n’est pas un PDF. S’il s’agit d’un texte ou d’une image, enregistrez-le ou imprimez-le d’abord en PDF.',
    sq: '“{name}” nuk është PDF. Nëse është dokument teksti ose figurë, ruajeni ose printojeni më parë si PDF.',
  },
  tooLarge: {
    en: '“{name}” is larger than 200 MB, the most that can be opened here. Make it smaller first, for example by scanning at a lower resolution.',
    ro: '„{name}” depășește 200 MB, limita admisă aici. Micșorați-l întâi, de exemplu scanând la o rezoluție mai mică.',
    fr: '« {name} » dépasse 200 Mo, le maximum accepté ici. Réduisez-le d’abord, par exemple en numérisant à une résolution plus basse.',
    sq: '“{name}” i kalon 200 MB, madhësia më e madhe që mund të hapet këtu. Zvogëlojeni më parë, për shembull duke e skanuar me rezolucion më të ulët.',
  },
  unreadable: {
    en: '“{name}” cannot be read. Check that the file still exists and that you are allowed to open it.',
    ro: '„{name}” nu poate fi citit. Verificați dacă fișierul mai există și dacă aveți dreptul să îl deschideți.',
    fr: '« {name} » ne peut pas être lu. Vérifiez que le fichier existe toujours et que vous avez le droit de l’ouvrir.',
    sq: '“{name}” nuk mund të lexohet. Kontrolloni që skedari ekziston ende dhe që keni të drejtë ta hapni.',
  },
  cannotOpen: {
    en: '“{name}” could not be opened. The file may be damaged; try with another copy of it.',
    ro: '„{name}” nu a putut fi deschis. Este posibil ca fișierul să fie deteriorat; încercați cu altă copie.',
    fr: '« {name} » n’a pas pu être ouvert. Le fichier est peut-être endommagé ; essayez avec une autre copie.',
    sq: '“{name}” nuk mund të hapej. Skedari mund të jetë i dëmtuar; provoni me një kopje tjetër.',
  },
  busyElsewhere: {
    en: 'Another signature is still being made. Finish it or cancel it in the vTOKEN window, then open “{name}” again.',
    ro: 'O altă semnătură este în curs. Terminați-o sau renunțați la ea în fereastra vTOKEN, apoi deschideți din nou „{name}”.',
    fr: 'Une autre signature est en cours. Terminez-la ou annulez-la dans la fenêtre vTOKEN, puis rouvrez « {name} ».',
    sq: 'Një nënshkrim tjetër është ende në vazhdim. Përfundojeni ose anulojeni në dritaren e vTOKEN, pastaj hapeni përsëri “{name}”.',
  },
  severalFiles: {
    en: 'Documents are signed one at a time. Drop a single PDF.',
    ro: 'Documentele se semnează pe rând. Trageți un singur PDF.',
    fr: 'Les documents se signent un par un. Déposez un seul PDF.',
    sq: 'Dokumentet nënshkruhen një nga një. Hidhni vetëm një PDF.',
  },

  // Password
  passwordTitle: {
    en: 'This document is protected',
    ro: 'Documentul este protejat',
    fr: 'Ce document est protégé',
    sq: 'Dokumenti është i mbrojtur',
  },
  passwordText: {
    en: 'Enter the password that opens “{name}”.',
    ro: 'Introduceți parola cu care se deschide „{name}”.',
    fr: 'Saisissez le mot de passe qui ouvre « {name} ».',
    sq: 'Shkruani fjalëkalimin që hap “{name}”.',
  },
  password: { en: 'Password', ro: 'Parola', fr: 'Mot de passe', sq: 'Fjalëkalimi' },
  open: { en: 'Open', ro: 'Deschide', fr: 'Ouvrir', sq: 'Hap' },
  wrongPassword: {
    en: 'This password does not open the document. Check capital letters and the keyboard layout, then try again.',
    ro: 'Documentul nu se deschide cu această parolă. Verificați literele mari și aranjamentul tastaturii, apoi încercați din nou.',
    fr: 'Ce mot de passe n’ouvre pas le document. Vérifiez les majuscules et la disposition du clavier, puis réessayez.',
    sq: 'Ky fjalëkalim nuk e hap dokumentin. Kontrolloni shkronjat e mëdha dhe gjuhën e tastierës, pastaj provoni përsëri.',
  },

  // Looking at the document
  document: { en: 'Document', ro: 'Document', fr: 'Document', sq: 'Dokumenti' },
  openAnother: {
    en: 'Open another…',
    ro: 'Deschide altul…',
    fr: 'En ouvrir un autre…',
    sq: 'Hap një tjetër…',
  },
  page: { en: 'Page', ro: 'Pagina', fr: 'Page', sq: 'Faqja' },
  ofPages: { en: 'of {count}', ro: 'din {count}', fr: 'sur {count}', sq: 'nga {count}' },
  pageNumber: { en: 'Page {page}', ro: 'Pagina {page}', fr: 'Page {page}', sq: 'Faqja {page}' },
  previousPage: { en: 'Previous page', ro: 'Pagina anterioară', fr: 'Page précédente', sq: 'Faqja e mëparshme' },
  nextPage: { en: 'Next page', ro: 'Pagina următoare', fr: 'Page suivante', sq: 'Faqja pasuese' },
  zoom: { en: 'Zoom', ro: 'Mărimea afișării', fr: 'Zoom', sq: 'Zmadhimi' },
  zoomIn: { en: 'Larger', ro: 'Mărește', fr: 'Agrandir', sq: 'Zmadho' },
  zoomOut: { en: 'Smaller', ro: 'Micșorează', fr: 'Réduire', sq: 'Zvogëlo' },
  zoomAuto: { en: 'Automatic', ro: 'Automat', fr: 'Automatique', sq: 'Automatik' },
  zoomWidth: { en: 'Fit width', ro: 'Pe toată lățimea', fr: 'Pleine largeur', sq: 'Sipas gjerësisë' },
  zoomPage: { en: 'Whole page', ro: 'Pagina întreagă', fr: 'Page entière', sq: 'Faqja e plotë' },
  pageFailed: {
    en: 'This page could not be displayed.',
    ro: 'Această pagină nu a putut fi afișată.',
    fr: 'Cette page n’a pas pu être affichée.',
    sq: 'Kjo faqe nuk mund të shfaqej.',
  },
  tryAgain: { en: 'Try again', ro: 'Încearcă din nou', fr: 'Réessayer', sq: 'Provo përsëri' },

  // What to know before signing
  changesForbidden: {
    en: 'An earlier signature forbids any change to this document, so another signature would make it invalid. Ask whoever signed it for a version that can still be signed.',
    ro: 'O semnătură anterioară interzice orice modificare a documentului, așa că o nouă semnătură ar face-o nevalidă. Cereți semnatarului o versiune care mai poate fi semnată.',
    fr: 'Une signature antérieure interdit toute modification de ce document : une nouvelle signature la rendrait non valide. Demandez au signataire une version qui peut encore être signée.',
    sq: 'Një nënshkrim i mëparshëm ndalon çdo ndryshim të dokumentit, prandaj një nënshkrim i ri do ta bënte të pavlefshëm. Kërkojini nënshkruesit një version që mund të nënshkruhet ende.',
  },
  ambiguous: {
    en: 'This document is damaged or unusually built: other programs may show something else than what you see here. That is why it cannot be signed. Print it to a new PDF, then sign that one.',
    ro: 'Documentul este deteriorat sau construit neobișnuit: alte programe pot arăta altceva decât vedeți aici. De aceea nu poate fi semnat. Tipăriți-l într-un PDF nou, apoi semnați-l pe acela.',
    fr: 'Ce document est endommagé ou construit d’une manière inhabituelle : d’autres programmes peuvent afficher autre chose que ce que vous voyez ici. C’est pourquoi il ne peut pas être signé. Imprimez-le dans un nouveau PDF, puis signez celui-ci.',
    sq: 'Ky dokument është i dëmtuar ose i ndërtuar në mënyrë të pazakontë: programe të tjera mund të shfaqin diçka tjetër nga ajo që shihni këtu. Prandaj nuk mund të nënshkruhet. Printojeni në një PDF të ri, pastaj nënshkruani atë.',
  },
  xfa: {
    en: 'This is an interactive form (XFA). You may be signing more than what is shown here, so check the form first in the program in which it was filled in.',
    ro: 'Acesta este un formular interactiv (XFA). Este posibil să semnați mai mult decât se vede aici, așa că verificați-l întâi în programul în care a fost completat.',
    fr: 'Ceci est un formulaire interactif (XFA). Vous signez peut-être plus que ce qui est affiché ici : vérifiez-le d’abord dans le programme où il a été rempli.',
    sq: 'Ky është një formular interaktiv (XFA). Mund të nënshkruani më shumë sesa shfaqet këtu, prandaj kontrollojeni më parë në programin ku është plotësuar.',
  },
  attachments: {
    en: 'Files attached to this document: {names}. They are signed along with it.',
    ro: 'Fișiere atașate documentului: {names}. Se semnează odată cu el.',
    fr: 'Fichiers joints à ce document : {names}. Ils sont signés avec lui.',
    sq: 'Skedarë bashkëngjitur dokumentit: {names}. Nënshkruhen bashkë me të.',
  },

  // Signatures that are already there
  signedBy: { en: 'Already signed by', ro: 'Semnat deja de', fr: 'Déjà signé par', sq: 'Nënshkruar tashmë nga' },
  unknownSigner: {
    en: 'Unknown signer',
    ro: 'Semnatar necunoscut',
    fr: 'Signataire inconnu',
    sq: 'Nënshkrues i panjohur',
  },
  valid: { en: 'Valid signature', ro: 'Semnătură validă', fr: 'Signature valide', sq: 'Nënshkrim i vlefshëm' },
  earlier: {
    en: 'Valid for an earlier version of this document. What was added or changed since then is not covered.',
    ro: 'Validă pentru o versiune anterioară a documentului. Ce s-a adăugat sau s-a modificat de atunci nu este acoperit.',
    fr: 'Valable pour une version antérieure de ce document. Ce qui a été ajouté ou modifié depuis n’est pas couvert.',
    sq: 'I vlefshëm për një version të mëparshëm të dokumentit. Ajo që është shtuar ose ndryshuar që atëherë nuk mbulohet.',
  },
  invalid: {
    en: 'Not valid: what was signed has been changed or damaged',
    ro: 'Nu este validă: conținutul semnat a fost modificat sau deteriorat',
    fr: 'Non valide : le contenu signé a été modifié ou endommagé',
    sq: 'I pavlefshëm: përmbajtja e nënshkruar është ndryshuar ose dëmtuar',
  },
  checkNote: {
    en: 'Only the signed content is checked here, not who issued the certificate.',
    ro: 'Se verifică doar conținutul semnat, nu și cine a emis certificatul.',
    fr: 'Seul le contenu signé est vérifié, pas l’émetteur du certificat.',
    sq: 'Kontrollohet vetëm përmbajtja e nënshkruar, jo kush e ka lëshuar certifikatën.',
  },
  unknown: {
    en: 'This signature could not be checked',
    ro: 'Semnătura nu a putut fi verificată',
    fr: 'Cette signature n’a pas pu être vérifiée',
    sq: 'Ky nënshkrim nuk mund të verifikohej',
  },

  // Who signs
  details: { en: 'Details', ro: 'Detalii', fr: 'Détails', sq: 'Hollësitë' },
  signAs: { en: 'Sign as', ro: 'Semnați ca', fr: 'Signer en tant que', sq: 'Nënshkruani si' },
  validUntil: {
    en: 'Certificate valid until {date}',
    ro: 'Certificat valabil până la {date}',
    fr: 'Certificat valable jusqu’au {date}',
    sq: 'Certifikata vlen deri më {date}',
  },
  certificateChoice: {
    en: '{label}, valid until {date}',
    ro: '{label}, valabil până la {date}',
    fr: '{label}, valable jusqu’au {date}',
    sq: '{label}, vlen deri më {date}',
  },
  expired: {
    en: 'Your certificate expired on {date}. Renew it with certSIGN, then sign in to vTOKEN again.',
    ro: 'Certificatul dvs. a expirat la {date}. Reînnoiți-l la certSIGN, apoi autentificați-vă din nou în vTOKEN.',
    fr: 'Votre certificat a expiré le {date}. Renouvelez-le auprès de certSIGN, puis reconnectez-vous à vTOKEN.',
    sq: 'Certifikata juaj ka skaduar më {date}. Rinovojeni te certSIGN, pastaj identifikohuni përsëri në vTOKEN.',
  },
  signedOut: {
    en: 'To sign, first sign in to vTOKEN.',
    ro: 'Pentru a semna, autentificați-vă întâi în vTOKEN.',
    fr: 'Pour signer, connectez-vous d’abord à vTOKEN.',
    sq: 'Për të nënshkruar, identifikohuni më parë në vTOKEN.',
  },
  notRunning: {
    en: 'To sign, vTOKEN has to be running.',
    ro: 'Pentru a semna, aplicația vTOKEN trebuie să fie pornită.',
    fr: 'Pour signer, l’application vTOKEN doit être lancée.',
    sq: 'Për të nënshkruar, aplikacioni vTOKEN duhet të jetë i hapur.',
  },
  appStarting: {
    en: 'vTOKEN is starting…',
    ro: 'vTOKEN pornește…',
    fr: 'vTOKEN démarre…',
    sq: 'vTOKEN po hapet…',
  },
  signInButton: {
    en: 'Sign in to vTOKEN',
    ro: 'Autentificare în vTOKEN',
    fr: 'Se connecter à vTOKEN',
    sq: 'Identifikohu në vTOKEN',
  },
  startButton: { en: 'Start vTOKEN', ro: 'Pornește vTOKEN', fr: 'Lancer vTOKEN', sq: 'Hap vTOKEN' },
  waitingForSignIn: {
    en: 'Sign in in the vTOKEN window. This page then continues by itself.',
    ro: 'Autentificați-vă în fereastra vTOKEN. Pagina continuă apoi automat.',
    fr: 'Connectez-vous dans la fenêtre vTOKEN. Cette page continue ensuite d’elle-même.',
    sq: 'Identifikohuni në dritaren e vTOKEN. Pastaj kjo faqe vazhdon vetë.',
  },
  openWindowAgain: {
    en: 'Open the window again',
    ro: 'Deschide din nou fereastra',
    fr: 'Rouvrir la fenêtre',
    sq: 'Hap përsëri dritaren',
  },

  // Where the signature goes
  place: {
    en: 'Signature on the page',
    ro: 'Semnătura pe pagină',
    fr: 'Signature sur la page',
    sq: 'Nënshkrimi në faqe',
  },
  placeBox: { en: 'In the blue box', ro: 'În chenarul albastru', fr: 'Dans le cadre bleu', sq: 'Në kutinë blu' },
  placeField: {
    en: 'In the signature field of the document',
    ro: 'În câmpul de semnătură al documentului',
    fr: 'Dans le champ de signature du document',
    sq: 'Në fushën e nënshkrimit të dokumentit',
  },
  placeNone: { en: 'Not visible', ro: 'Invizibilă', fr: 'Invisible', sq: 'I padukshëm' },
  fieldChoice: {
    en: 'Page {page}: {name}',
    ro: 'Pagina {page}: {name}',
    fr: 'Page {page} : {name}',
    sq: 'Faqja {page}: {name}',
  },
  pageOf: {
    en: 'Page {page} of {count}',
    ro: 'Pagina {page} din {count}',
    fr: 'Page {page} sur {count}',
    sq: 'Faqja {page} nga {count}',
  },
  show: { en: 'Show it', ro: 'Arată', fr: 'Afficher', sq: 'Shfaq' },
  moveHere: {
    en: 'Move to page {page}',
    ro: 'Mută pe pagina {page}',
    fr: 'Déplacer vers la page {page}',
    sq: 'Zhvendos te faqja {page}',
  },
  mouseHelp: {
    en: 'Drag the box to move it, or a corner to resize it.',
    ro: 'Trageți chenarul ca să-l mutați sau un colț ca să-i schimbați mărimea.',
    fr: 'Faites glisser le cadre pour le déplacer, ou un coin pour changer sa taille.',
    sq: 'Tërhiqeni kutinë për ta zhvendosur, ose një qoshe për t’ia ndryshuar madhësinë.',
  },
  keyboardHelp: {
    en: 'Arrow keys move the box, with Shift they resize it, with Ctrl in small steps. Page Up and Page Down take it to another page.',
    ro: 'Săgețile mută chenarul, cu Shift îi schimbă mărimea, cu Ctrl fac pași mici. Page Up și Page Down îl duc pe altă pagină.',
    fr: 'Les flèches déplacent le cadre, avec Maj elles changent sa taille, avec Ctrl elles avancent par petits pas. Page préc. et Page suiv. le déplacent vers une autre page.',
    sq: 'Shigjetat e zhvendosin kutinë, me Shift ia ndryshojnë madhësinë, me Ctrl lëvizin me hapa të vegjël. Page Up dhe Page Down e çojnë në një faqe tjetër.',
  },
  invisibleHelp: {
    en: 'The document will be signed, but nothing shows on its pages. PDF readers list the signature.',
    ro: 'Documentul va fi semnat, dar pe pagini nu apare nimic. Cititoarele de PDF arată semnătura în lista lor.',
    fr: 'Le document sera signé, mais rien n’apparaîtra sur ses pages. Les lecteurs PDF affichent la signature dans leur liste.',
    sq: 'Dokumenti do të nënshkruhet, por në faqe nuk duket asgjë. Lexuesit e PDF-ve e shfaqin nënshkrimin në listën e tyre.',
  },
  boxOnPage: {
    en: 'Signature box on page {page}',
    ro: 'Chenarul semnăturii, pagina {page}',
    fr: 'Cadre de signature, page {page}',
    sq: 'Kutia e nënshkrimit, faqja {page}',
  },
  fieldOnPage: {
    en: 'Sign in the field “{name}” on page {page}',
    ro: 'Semnați în câmpul „{name}” de pe pagina {page}',
    fr: 'Signer dans le champ « {name} » de la page {page}',
    sq: 'Nënshkruani në fushën “{name}” në faqen {page}',
  },
  signHere: { en: 'Sign here', ro: 'Semnați aici', fr: 'Signer ici', sq: 'Nënshkruani këtu' },

  // Options
  moreOptions: { en: 'More options', ro: 'Mai multe opțiuni', fr: 'Plus d’options', sq: 'Më shumë opsione' },
  reason: { en: 'Reason (optional)', ro: 'Motivul (opțional)', fr: 'Motif (facultatif)', sq: 'Arsyeja (opsionale)' },
  location: { en: 'Location (optional)', ro: 'Locul (opțional)', fr: 'Lieu (facultatif)', sq: 'Vendi (opsional)' },
  format: {
    en: 'Signature format',
    ro: 'Formatul semnăturii',
    fr: 'Format de la signature',
    sq: 'Formati i nënshkrimit',
  },
  formatPkcs7: {
    en: 'Works everywhere (Adobe, ANAF)',
    ro: 'Acceptat peste tot (Adobe, ANAF)',
    fr: 'Accepté partout (Adobe, ANAF)',
    sq: 'Pranohet kudo (Adobe, ANAF)',
  },
  formatPades: {
    en: 'PAdES, the EU standard',
    ro: 'PAdES, standardul UE',
    fr: 'PAdES, la norme de l’UE',
    sq: 'PAdES, standardi i BE-së',
  },

  // Signing
  sign: { en: 'Sign', ro: 'Semnează', fr: 'Signer', sq: 'Nënshkruaj' },
  copyNote: {
    en: 'You get a signed copy. The original does not change.',
    ro: 'Primiți o copie semnată. Originalul rămâne neschimbat.',
    fr: 'Vous obtenez une copie signée. L’original ne change pas.',
    sq: 'Do të merrni një kopje të nënshkruar. Origjinali nuk ndryshon.',
  },
  waitingTitle: {
    en: 'Enter the code in the vTOKEN window',
    ro: 'Introduceți codul în fereastra vTOKEN',
    fr: 'Saisissez le code dans la fenêtre vTOKEN',
    sq: 'Shkruani kodin në dritaren e vTOKEN',
  },
  waitingText: {
    en: 'It opens in front of the other windows; if the document is long, this can take a moment. If vTOKEN asks you to sign in first, do so; signing then continues by itself.',
    ro: 'Aceasta se deschide în fața celorlalte ferestre; la documentele lungi poate dura puțin. Dacă vTOKEN vă cere întâi să vă autentificați, faceți acest lucru; semnarea continuă apoi automat.',
    fr: 'Elle s’ouvre devant les autres fenêtres ; si le document est long, cela peut prendre un moment. Si vTOKEN vous demande d’abord de vous connecter, faites-le ; la signature se poursuit ensuite d’elle-même.',
    sq: 'Ajo hapet përpara dritareve të tjera; nëse dokumenti është i gjatë, kjo mund të zgjasë pak. Nëse vTOKEN ju kërkon më parë të identifikoheni, bëjeni; nënshkrimi vazhdon pastaj vetë.',
  },
  cancel: { en: 'Cancel', ro: 'Renunță', fr: 'Annuler', sq: 'Anulo' },

  // When signing did not work
  cancelled: {
    en: 'Cancelled. Nothing was signed.',
    ro: 'Ați renunțat. Nu s-a semnat nimic.',
    fr: 'Annulé. Rien n’a été signé.',
    sq: 'U anulua. Nuk u nënshkrua asgjë.',
  },
  signInAgain: {
    en: 'vTOKEN needs you to sign in again. Nothing was signed yet.',
    ro: 'vTOKEN vă cere să vă autentificați din nou. Încă nu s-a semnat nimic.',
    fr: 'vTOKEN vous demande de vous reconnecter. Rien n’a encore été signé.',
    sq: 'vTOKEN kërkon të identifikoheni përsëri. Ende nuk është nënshkruar asgjë.',
  },
  afterSignIn: {
    en: 'Sign in in the vTOKEN window, then press Sign again.',
    ro: 'Autentificați-vă în fereastra vTOKEN, apoi apăsați din nou Semnează.',
    fr: 'Connectez-vous dans la fenêtre vTOKEN, puis appuyez de nouveau sur Signer.',
    sq: 'Identifikohuni në dritaren e vTOKEN, pastaj shtypni përsëri Nënshkruaj.',
  },
  appStopped: {
    en: 'vTOKEN was not running, so nothing was signed.',
    ro: 'Aplicația vTOKEN nu era pornită, așa că nu s-a semnat nimic.',
    fr: 'L’application vTOKEN n’était pas lancée ; rien n’a été signé.',
    sq: 'Aplikacioni vTOKEN nuk ishte i hapur, prandaj nuk u nënshkrua asgjë.',
  },
  chooseCertificate: {
    en: 'The certificate you chose is no longer in vTOKEN. Choose another one, then press Sign again.',
    ro: 'Certificatul ales nu mai este în vTOKEN. Alegeți altul, apoi apăsați din nou Semnează.',
    fr: 'Le certificat choisi n’est plus dans vTOKEN. Choisissez-en un autre, puis appuyez de nouveau sur Signer.',
    sq: 'Certifikata e zgjedhur nuk është më në vTOKEN. Zgjidhni një tjetër, pastaj shtypni përsëri Nënshkruaj.',
  },
  certificateChanged: {
    en: 'The certificate you chose is no longer in vTOKEN. Check the name above, then press Sign again.',
    ro: 'Certificatul ales nu mai este în vTOKEN. Verificați numele de mai sus, apoi apăsați din nou Semnează.',
    fr: 'Le certificat choisi n’est plus dans vTOKEN. Vérifiez le nom ci-dessus, puis appuyez de nouveau sur Signer.',
    sq: 'Certifikata e zgjedhur nuk është më në vTOKEN. Kontrolloni emrin më sipër, pastaj shtypni përsëri Nënshkruaj.',
  },
  refused: {
    en: 'The signature could not be made; the vTOKEN window says why. The code may have been wrong, or webSIGN could not be reached. Press Sign to try again.',
    ro: 'Semnătura nu a putut fi creată; motivul apare în fereastra vTOKEN. Poate codul a fost greșit sau webSIGN nu a putut fi accesat. Apăsați Semnează pentru a încerca din nou.',
    fr: 'La signature n’a pas pu être créée ; la fenêtre vTOKEN dit pourquoi. Le code était peut-être faux, ou webSIGN injoignable. Appuyez sur Signer pour réessayer.',
    sq: 'Nënshkrimi nuk mund të krijohej; dritarja e vTOKEN tregon arsyen. Ndoshta kodi ishte i gabuar ose webSIGN nuk mund të arrihej. Shtypni Nënshkruaj për të provuar përsëri.',
  },
  unsupportedForm: {
    en: 'The form in this document is built in a way that vTOKEN cannot sign. Print the document to a new PDF, then sign that one.',
    ro: 'Formularul din acest document este construit într-un mod pe care vTOKEN nu îl poate semna. Tipăriți documentul într-un PDF nou, apoi semnați-l pe acela.',
    fr: 'Le formulaire de ce document est construit d’une manière que vTOKEN ne peut pas signer. Imprimez le document dans un nouveau PDF, puis signez celui-ci.',
    sq: 'Formulari i këtij dokumenti është ndërtuar në një mënyrë që vTOKEN nuk mund ta nënshkruajë. Printojeni dokumentin në një PDF të ri, pastaj nënshkruani atë.',
  },
  incomplete: {
    en: 'Page {page} could not be drawn reliably: something on it may be missing here or look different. So you cannot be sure what you would sign. Print the document to a new PDF with a program that shows everything, then sign that one.',
    ro: 'Pagina {page} nu a putut fi afișată corect: ceva din ea poate lipsi sau poate arăta altfel. Deci nu puteți ști sigur ce ați semna. Tipăriți documentul într-un PDF nou cu un program care arată tot, apoi semnați-l pe acela.',
    fr: 'La page {page} n’a pas pu être affichée de façon fiable : quelque chose peut y manquer ou avoir un autre aspect. Vous ne pouvez donc pas savoir exactement ce que vous signeriez. Imprimez le document dans un nouveau PDF avec un programme qui montre tout, puis signez celui-ci.',
    sq: 'Faqja {page} nuk mund të shfaqej saktë: diçka në të mund të mungojë ose të duket ndryshe. Pra nuk mund të dini me siguri se çfarë do të nënshkruanit. Printojeni dokumentin në një PDF të ri me një program që tregon gjithçka, pastaj nënshkruani atë.',
  },
  altered: {
    en: 'vTOKEN could not verify that the signed copy looks like the document that you see here. So there is no signed copy. Print the document to a new PDF, then sign that one.',
    ro: 'vTOKEN nu a putut verifica dacă documentul semnat arată la fel ca cel pe care îl vedeți aici. De aceea nu există un document semnat. Tipăriți documentul într-un PDF nou, apoi semnați-l pe acela.',
    fr: 'vTOKEN n’a pas pu vérifier que la copie signée ressemble au document que vous voyez ici. Il n’y a donc pas de copie signée. Imprimez le document dans un nouveau PDF, puis signez celui-ci.',
    sq: 'vTOKEN nuk mundi të verifikonte që kopja e nënshkruar duket si dokumenti që shihni këtu. Prandaj nuk ka kopje të nënshkruar. Printojeni dokumentin në një PDF të ri, pastaj nënshkruani atë.',
  },
  writeFailed: {
    en: 'The signed copy could not be written. Check that there is free disk space, then press Sign again.',
    ro: 'Copia semnată nu a putut fi scrisă. Verificați dacă mai este loc pe disc, apoi apăsați din nou Semnează.',
    fr: 'La copie signée n’a pas pu être écrite. Vérifiez qu’il reste de la place sur le disque, puis appuyez de nouveau sur Signer.',
    sq: 'Kopja e nënshkruar nuk mund të shkruhej. Kontrolloni që ka vend të lirë në disk, pastaj shtypni përsëri Nënshkruaj.',
  },
  internal: {
    en: 'Something went wrong and nothing was signed. Press Sign to try again. If it keeps happening, exit vTOKEN and start it again.',
    ro: 'Ceva nu a mers bine și nu s-a semnat nimic. Apăsați Semnează pentru a încerca din nou. Dacă se repetă, ieșiți din aplicația vTOKEN și porniți-o din nou.',
    fr: 'Un problème est survenu et rien n’a été signé. Appuyez sur Signer pour réessayer. S’il persiste, quittez vTOKEN et relancez-le.',
    sq: 'Diçka nuk shkoi mirë dhe nuk u nënshkrua asgjë. Shtypni Nënshkruaj për të provuar përsëri. Nëse përsëritet, mbylleni vTOKEN dhe hapeni përsëri.',
  },
  busy: {
    en: 'Another signature is still being made. Finish it or cancel it in the vTOKEN window, then press Sign again.',
    ro: 'O altă semnătură este în curs. Terminați-o sau renunțați la ea în fereastra vTOKEN, apoi apăsați din nou Semnează.',
    fr: 'Une autre signature est en cours. Terminez-la ou annulez-la dans la fenêtre vTOKEN, puis appuyez de nouveau sur Signer.',
    sq: 'Një nënshkrim tjetër është ende në vazhdim. Përfundojeni ose anulojeni në dritaren e vTOKEN, pastaj shtypni përsëri Nënshkruaj.',
  },
  documentReplaced: {
    en: 'A different document was opened in the meantime. Look at it, then press Sign.',
    ro: 'Între timp a fost deschis alt document. Verificați-l, apoi apăsați Semnează.',
    fr: 'Un autre document a été ouvert entre-temps. Vérifiez-le, puis appuyez sur Signer.',
    sq: 'Ndërkohë është hapur një dokument tjetër. Shikojeni, pastaj shtypni Nënshkruaj.',
  },
  documentClosed: {
    en: 'The document was closed in the meantime. Choose it again to sign it.',
    ro: 'Între timp documentul a fost închis. Alegeți-l din nou pentru a-l semna.',
    fr: 'Le document a été fermé entre-temps. Choisissez-le de nouveau pour le signer.',
    sq: 'Ndërkohë dokumenti është mbyllur. Zgjidheni përsëri për ta nënshkruar.',
  },
  copyGone: {
    en: '“{name}” was closed or replaced in another tab before the signed copy arrived here. Open it and sign it again.',
    ro: '„{name}” a fost închis sau înlocuit în altă filă înainte ca aici să ajungă copia semnată. Deschideți-l și semnați-l din nou.',
    fr: '« {name} » a été fermé ou remplacé dans un autre onglet avant que la copie signée n’arrive ici. Rouvrez-le et signez-le de nouveau.',
    sq: '“{name}” u mbyll ose u zëvendësua në një skedë tjetër para se kopja e nënshkruar të mbërrinte këtu. Hapeni dhe nënshkruajeni përsëri.',
  },
  appNotOpened: {
    en: 'vTOKEN could not be opened from here. Start it from the application menu.',
    ro: 'vTOKEN nu a putut fi deschis de aici. Porniți-l din meniul de aplicații.',
    fr: 'vTOKEN n’a pas pu être ouvert d’ici. Lancez-le depuis le menu des applications.',
    sq: 'vTOKEN nuk mund të hapej që këtej. Hapeni nga menyja e aplikacioneve.',
  },
  interrupted: {
    en: 'The connection to vTOKEN was interrupted for a moment. Please try again.',
    ro: 'Legătura cu vTOKEN s-a întrerupt pentru o clipă. Încercați din nou.',
    fr: 'La liaison avec vTOKEN a été interrompue un instant. Veuillez réessayer.',
    sq: 'Lidhja me vTOKEN u ndërpre për një çast. Provoni përsëri.',
  },

  // Signed
  doneTitle: {
    en: 'The document is signed',
    ro: 'Documentul este semnat',
    fr: 'Le document est signé',
    sq: 'Dokumenti është nënshkruar',
  },
  copyReady: {
    en: 'The signed copy is ready: “{name}” ({size}).',
    ro: 'Copia semnată este gata: „{name}” ({size}).',
    fr: 'La copie signée est prête : « {name} » ({size}).',
    sq: 'Kopja e nënshkruar është gati: “{name}” ({size}).',
  },
  downloadStarted: {
    en: 'The download of “{name}” ({size}) has started.',
    ro: 'A început descărcarea fișierului „{name}” ({size}).',
    fr: 'Le téléchargement de « {name} » ({size}) a commencé.',
    sq: 'Filloi shkarkimi i skedarit “{name}” ({size}).',
  },
  downloadFailed: {
    en: 'The document is signed, but “{name}” could not be downloaded. Please try the download again.',
    ro: 'Documentul este semnat, dar „{name}” nu a putut fi descărcat. Încercați din nou descărcarea.',
    fr: 'Le document est signé, mais « {name} » n’a pas pu être téléchargé. Veuillez relancer le téléchargement.',
    sq: 'Dokumenti është nënshkruar, por “{name}” nuk mund të shkarkohej. Provoni përsëri shkarkimin.',
  },
  download: { en: 'Download', ro: 'Descarcă', fr: 'Télécharger', sq: 'Shkarko' },
  downloadAgain: {
    en: 'Download again',
    ro: 'Descarcă din nou',
    fr: 'Télécharger à nouveau',
    sq: 'Shkarko përsëri',
  },
  saveNextTo: {
    en: 'Save next to the original',
    ro: 'Salvează lângă original',
    fr: 'Enregistrer à côté de l’original',
    sq: 'Ruaj pranë origjinalit',
  },
  savedTo: {
    en: 'Saved as {path}',
    ro: 'Salvat ca {path}',
    fr: 'Enregistré sous {path}',
    sq: 'U ruajt si {path}',
  },
  saveFailed: {
    en: 'It could not be saved next to the original. You may not be allowed to write in that folder; use the downloaded copy instead.',
    ro: 'Nu s-a putut salva lângă original. Poate nu aveți drept de scriere în acel dosar; folosiți copia descărcată.',
    fr: 'L’enregistrement à côté de l’original a échoué. Vous n’avez peut-être pas le droit d’écrire dans ce dossier ; utilisez la copie téléchargée.',
    sq: 'Nuk mund të ruhej pranë origjinalit. Ndoshta nuk keni të drejtë shkrimi në atë dosje; përdorni kopjen e shkarkuar.',
  },
  signAnother: {
    en: 'Sign another PDF',
    ro: 'Semnează alt PDF',
    fr: 'Signer un autre PDF',
    sq: 'Nënshkruaj një PDF tjetër',
  },

  // The server is gone, or never knew us
  expiredTitle: {
    en: 'This page has expired',
    ro: 'Această pagină a expirat',
    fr: 'Cette page a expiré',
    sq: 'Kjo faqe ka skaduar',
  },
  expiredText: {
    en: 'vTOKEN closes the signing page when it has not been used for a while. Your original file has not been changed.',
    ro: 'vTOKEN închide pagina de semnare dacă nu este folosită un timp. Fișierul dvs. original nu a fost modificat.',
    fr: 'vTOKEN ferme la page de signature quand elle n’est pas utilisée pendant un moment. Votre fichier original n’a pas été modifié.',
    sq: 'vTOKEN e mbyll faqen e nënshkrimit kur nuk përdoret për njëfarë kohe. Skedari juaj origjinal nuk është ndryshuar.',
  },
  linkText: {
    en: 'The link to this page works once and only for a short time.',
    ro: 'Linkul către această pagină funcționează o singură dată și doar pentru scurt timp.',
    fr: 'Le lien vers cette page ne fonctionne qu’une fois et pendant peu de temps.',
    sq: 'Lidhja për te kjo faqe punon vetëm një herë dhe për pak kohë.',
  },
  openFromApp: {
    en: 'To sign, open the PDF again: right-click it in the file manager and choose “Sign with vTOKEN”, or click the vTOKEN icon in the system tray.',
    ro: 'Pentru a semna, deschideți din nou PDF-ul: faceți clic dreapta pe el în gestionarul de fișiere și alegeți „Semnează cu vTOKEN” sau faceți clic pe pictograma vTOKEN din tava de sistem.',
    fr: 'Pour signer, rouvrez le PDF : faites un clic droit dessus dans le gestionnaire de fichiers et choisissez « Signer avec vTOKEN », ou cliquez sur l’icône vTOKEN de la zone de notification.',
    sq: 'Për të nënshkruar, hapeni përsëri PDF-në: klikoni me të djathtën mbi të në menaxherin e skedarëve dhe zgjidhni “Nënshkruaj me vTOKEN”, ose klikoni ikonën e vTOKEN në zonën e njoftimeve.',
  },

  // Inside the signature box
  stampSigner: {
    en: 'Digitally signed by\n{name}',
    ro: 'Semnat digital de\n{name}',
    fr: 'Signé numériquement par\n{name}',
    sq: 'Nënshkruar në mënyrë dixhitale nga\n{name}',
  },
  stampReason: { en: 'Reason: {reason}', ro: 'Motiv: {reason}', fr: 'Motif : {reason}', sq: 'Arsyeja: {reason}' },
  stampLocation: { en: 'Location: {location}', ro: 'Loc: {location}', fr: 'Lieu : {location}', sq: 'Vendi: {location}' },

  // Title of the browser tab
  tabSign: { en: 'Sign {name}', ro: 'Semnare {name}', fr: 'Signer {name}', sq: 'Nënshkrimi i {name}' },
  tabWaiting: { en: 'Enter the code', ro: 'Introduceți codul', fr: 'Saisissez le code', sq: 'Shkruani kodin' },
  tabDone: { en: 'Signed: {name}', ro: 'Semnat: {name}', fr: 'Signé : {name}', sq: 'Nënshkruar: {name}' },
};

// Chromium has no Albanian formats. Numbers and dates in digits look the same
// as in Romanian, so those are used.
const locales = { en: 'en-GB', ro: 'ro', fr: 'fr', sq: 'ro' };

let language = 'en';

/** Takes a language code such as "ro" or "ro-RO"; others mean English. */
export function setLanguage(code) {
  const short = String(code).slice(0, 2).toLowerCase();
  language = short in locales ? short : 'en';
  document.documentElement.lang = language;
}

/** The text in the current language, with {placeholders} filled in. */
export function t(key, values = {}) {
  let text = texts[key][language];
  // French sets spaces inside quotes and before some punctuation. No line may
  // begin or end there.
  if (language === 'fr')
    text = text.replace(/ (?=[:;?!»])|(?<=«) /g, '\u00a0');
  return text.replace(/\{(\w+)\}/g, (_, name) => values[name]);
}

/** Fills in the elements that name their text in the markup. */
export function translatePage() {
  for (const element of document.querySelectorAll('[data-text]'))
    element.textContent = t(element.dataset.text);
  // Buttons with an icon tell everybody what they are for. With a label as well,
  // screen readers would say it twice.
  for (const element of document.querySelectorAll('[data-label]'))
    element.setAttribute(element.matches('button') ? 'title' : 'aria-label', t(element.dataset.label));
}

// English gets the name of the month, because readers disagree about the
// order of the numbers.
const day = () => ({ day: '2-digit', month: language === 'en' ? 'short' : '2-digit', year: 'numeric' });

export function formatDate(date) {
  return new Intl.DateTimeFormat(locales[language], day()).format(date);
}

/** Date and time to the minute, with the offset from Greenwich. */
export function formatTime(date) {
  return new Intl.DateTimeFormat(locales[language], {
    ...day(), hour: '2-digit', minute: '2-digit', timeZoneName: 'shortOffset',
  }).format(date);
}

export function formatSize(bytes) {
  const large = bytes >= 1e6;
  return new Intl.NumberFormat(locales[language], {
    style: 'unit',
    unit: large ? 'megabyte' : 'kilobyte',
    maximumFractionDigits: large && bytes < 1e7 ? 1 : 0,
  }).format(Math.max(bytes / (large ? 1e6 : 1e3), 1));
}

export function formatPercent(fraction) {
  return new Intl.NumberFormat(locales[language], { style: 'percent' }).format(fraction);
}
