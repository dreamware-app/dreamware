# IBM Plex Sans (font dei titoli)

`IBMPlexSans.ttf` è il font variabile `IBMPlexSans[wdth,wght].ttf` di
[Google Fonts](https://github.com/google/fonts/tree/main/ofl/ibmplexsans) (progetto originale
[IBM/plex](https://github.com/IBM/plex)), **senza modifiche**: è cambiato solo il nome del file.
Licenza **SIL Open Font License 1.1** (`OFL.txt`), con il nome riservato "Plex".

Scelto dall'utente il 2026-12-08 dopo un confronto con Barlow, Rubik e Space Grotesk sulle
catture del tema Grafite. In Dreamware serve solo ai titoli: nomi delle categorie e titoli grandi
(peso 600) e orologio della schermata di blocco (peso 400), con FreeType
(`vita/common/font_vita.c`, `fnt_open_ttf`). Il resto del testo usa il font di sistema della Vita.
`scripts/build-vita.ps1` lo mette nel VPK in `fonts/` e la licenza in `licenses/`.
