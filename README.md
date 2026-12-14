[Leggi in italiano](README.it.md)

# Dreamware

**Play your PS5 on your PSVITA, at home and away.** The PSVITA (PlayStation Vita) starts directly in Dreamware: pick your PS5 and play.

*Dreamware is an independent project. It is not made, approved or supported by Sony, and it is not affiliated with Sony.*

**For now the menus are in Italian only. English comes with the next update.** Until then this page gives each Italian label with its meaning in parentheses.

![The Dreamware home page: a PS5 that is on, ready to be picked](docs/img/console.png)

- Up to 60 frames per second, with as little delay as possible.
- The PSVITA's PS button works like the one on the controller.
- You can also play away from home, over a direct connection to your PS5.
- Microphone for the PS5 voice chat, off by default.
- Signed updates, downloaded and installed from the PSVITA.

**Contents:** [What you need](#what-you-need) · [Installation and recovery](#installation-and-recovery) · [First start](#first-start) ·
[Controls](#controls) · [Settings](#settings) · [Updates](#updates) · [Known issues and reports](#known-issues-and-reports) · [Your data](#your-data) ·
[Build](#build) · [License, credits and trademarks](#license-credits-and-trademarks)

## What you need

| What | Details |
|---|---|
| PSVITA | Tested only on one Slim (PCH-2000). The original model (PCH-1000) is planned, not tested yet. The PS TV has not been tested |
| PSVITA software | 3.65 with HENkaku Enso. The guide takes you there in about 45 minutes |
| PS5 | With Remote Play turned on. **The PS4 does not work** |
| PSN account | The same one you use on the PS5 |
| Wi-Fi | A 2.4 GHz network with WPA2. The mobile network of 3G models has not been tested |
| Internet, to play away from home | Sony asks for at least 5 Mbit/s and recommends 15 |
| Space on the PSVITA | About 15 MB, plus about 100 MB free for updates |
| A PC and a phone | The PC to copy one file, the phone to sign in to your PSN account |

## Installation and recovery

**The guide is here: [Installation and recovery](docs/INSTALL.md).** If Dreamware told you "guida nel README" (guide in the README), this is what you are
looking for: [what you see, what to do](docs/INSTALL.md#recovery-what-you-see-what-to-do) or
[reinstall the VPK file](docs/INSTALL.md#f2-reinstall-the-vpk-file).

Three things to know before you start:

1. **This modifies your console, at your own risk.** A serious mistake can make the PSVITA unusable.
2. **There is no warranty.** Dreamware is free and is provided as it is.
3. **After the modification, never update the PSVITA system software.**

**Download the file to install:** [dreamware.vpk](https://github.com/dreamware-app/dreamware/releases/latest/download/dreamware.vpk)

If your PSVITA is ready (3.65 with HENkaku Enso) it takes only a few minutes: copy the file, install it, open Dreamware and press **Attiva** (Turn on).
What's new is on the [latest version page](https://github.com/dreamware-app/dreamware/releases/latest).

## First start

1. Open Dreamware. The first time it gets ready for a few seconds: do not turn off the PSVITA. At the question **Attivare l'apertura automatica?** (Turn on
   automatic start?) press X on **Attiva** (Turn on), then on **Riavvia ora** (Restart now).
2. On the PS5 turn on **Settings > System > Remote Play > Enable Remote Play**.
3. In Dreamware open **Console > Account PSN** (PSN account), scan the QR code with your phone and sign in. You need this to register the PS5 and to play
   away from home.
4. Open **Console > Aggiungi una PS5** (Add a PS5) and type the 8-digit PIN shown on the PS5.
5. Press X on your PS5 and play.

Every single step, with what to do if it goes wrong, is in parts [D](docs/INSTALL.md#d-turn-on-automatic-start) and
[E](docs/INSTALL.md#e-connect-the-ps5) of the guide.

## Controls

| On the PSVITA | On the PS5 |
|---|---|
| Cross, circle, square, triangle, arrows, sticks | The same |
| L and R | L2 and R2 |
| Rear touch pad, top left and top right | L1 and R1 |
| Rear touch pad, lower half | Nothing: your fingers rest there |
| Screen, upper half | Touchpad: a tap is a click |
| Screen, bottom left | R3 |
| Screen, bottom right | L3 |
| Start | Options |
| Select | Create |
| PS button | PS button |

| For Dreamware | What happens |
|---|---|
| **Start and Select together**, while playing | The Dreamware menu opens: volume, microphone, brightness, stats, Disconnetti (Disconnect) |
| Start and Select held for 1 second | The session ends |
| Power button, short press | The PSVITA goes into standby |
| Power button, held for about 2 seconds | Dreamware asks whether to turn off or restart |
| X three times, or three taps | Removes Dreamware's lock screen |
| X 20 times on **Dreamware > Crediti** (Credits) | Leaves Dreamware and goes back to the PSVITA bubbles |

You can swap L and R with L1 and R1 (**In gioco > Tasti dorsali**: In-game > Shoulder buttons) and move the rear areas (**In gioco > Touch posteriore**:
In-game > Rear touch pad).

## Settings

| Category | What is inside |
|---|---|
| **Console** (Console) | Your PS5 consoles, Aggiungi una PS5 (Add a PS5), Account PSN (PSN account) |
| **In gioco** (In-game) | Qualità video (Video quality), Immagine senza tearing (Tear-free image), Statistiche a schermo (On-screen stats), Microfono (Microphone), Soglia del microfono (Microphone threshold), Tasti dorsali (Shoulder buttons), Touch posteriore (Rear touch pad) |
| **PSVITA** | Spegni (Turn off), Riavvia (Restart), Luminosità (Brightness), Impostazioni della PSVITA (PSVITA settings: Wi-Fi, Bluetooth, clock) |
| **Dreamware** | Tema (Theme: Graphite or PS1 Gray), sounds, background, Aggiornamenti (Updates), Controllo automatico (Automatic check), Cancella i miei dati (Delete my data), Licenza (License), Crediti (Credits). Apertura automatica (Automatic start) is there only until it is on |

| In gioco (In-game) | PSVITA |
|---|---|
| ![The In gioco page](docs/img/in-gioco.png) | ![The PSVITA page](docs/img/psvita.png) |
| **Dreamware** | **Grigio PS1 (PS1 Gray) theme** |
| ![The Dreamware page](docs/img/dreamware.png) | ![The Console page with the Grigio PS1 theme](docs/img/tema-grigio.png) |

These pictures come from the screen of a PSVITA. The PS5 you see is an example.

- **Qualità video (Video quality):** Risparmio (Saver, 6 Mbit/s), Bilanciata (Balanced, 10, the default), Alta (High, 15), Ultra (20, with a little more delay).
  If the picture stutters, go down one level.
- **Immagine senza tearing (Tear-free image):** on by default. It removes broken lines and adds about 8 milliseconds.
- **Microfono (Microphone):** when it is off, the PS5 does not hear you. While playing, turn it on with Start and Select together, then square.

The Dreamware Update app is in Italian if the PSVITA is set to Italian, and in English in every other case.

## Updates

1. Open **Dreamware > Aggiornamenti** (Updates) and choose **Cerca ora** (Check now).
2. If there is a new version, read what is new and choose **Scarica** (Download).
3. Choose **Installa ora** (Install now). Dreamware closes, the Dreamware Update app installs the files and the PSVITA restarts by itself. Do not turn it off.

Good to know:

- **Automatic start must be on:** without it, Dreamware refuses to install. If the menu still has **Dreamware > Apertura automatica** (Automatic start),
  press X on it and restart. The details are in [part D of the guide](docs/INSTALL.md#d-turn-on-automatic-start).
- The battery must be at 50% or more, or the charger connected.
- **Every update is signed.** The PSVITA checks the signature and the fingerprint of every file before it changes anything.
  [How to check it yourself](docs/VERIFY.md).
- If the new version does not start, the previous one comes back by itself. You can also go back yourself: in **Dreamware > Aggiornamenti** press triangle,
  if "Torna alla" (Go back to) appears with the number of the previous version.
- **If you go back from 1.2 to an earlier version,** register your PS5 consoles again and sign in to PSN again: those versions cannot read the encrypted
  data. When you update again, your earlier data comes back.
- With an update, your data and registered PS5 consoles stay.
- **Controllo automatico (Automatic check):** once a day, only in the menu, Dreamware looks for a new version. It does not download anything by itself. You turn it
  off with the entry of the same name.

**"Aggiornamento delicato" (Sensitive update)** means that a system component of Dreamware changes too. If something goes wrong, the PSVITA can freeze while it
starts. Before you confirm:

1. Connect the charger and read the notice on the screen carefully.
2. Keep the [Recovery](docs/INSTALL.md#recovery-what-you-see-what-to-do) page at hand, on another screen.
3. If you use a microSD card, read [Start without plugins](docs/INSTALL.md#start-without-plugins) first.

## Known issues and reports

- **Away from home, the PS5 turns on only from rest mode,** not when it is completely off.
- **Some networks do not allow playing away from home:** certain hotspots and public networks. "Collegamento diretto non riuscito" (Direct connection failed)
  appears.
- **With Bluetooth headphones the sound arrives later.** With a cable it does not.
- **After a restart you sometimes have to reconnect Wi-Fi by hand.** This happens without Dreamware too.
- **If you have just put the PS5 in rest mode,** connecting can take up to 45 seconds: the console has to finish going to sleep first.
- **One session at a time:** if another device is using Remote Play, the PS5 refuses the PSVITA.
- **If your user on the PS5 has a login passcode,** Dreamware cannot connect for now. Remove it in the PS5 settings.

To report a problem, open an [issue](https://github.com/dreamware-app/dreamware/issues). Write the PSVITA model, the Dreamware version and what you were doing. If you can, attach **only** these
files:

- `ux0:data/dreamware/ultima_partita.log`, if the problem is while playing;
- `ux0:data/dreamware/dwboot.log`, if Dreamware does not open by itself;
- `ux0:data/dreamware-ota/ota.log`, if the problem is an update.

They do not contain the name of your PS5, your account or full network addresses. `dwboot.log` and `ota.log` may contain the codes of the apps that were open
on the PSVITA (for example `PCSB00000`). Open and read them before you attach them, and delete what you do not want to show.

**Never send the whole `ux0:data/dreamware` folder or the `psp2core-*.psp2dmp` files:** they can contain the keys of your PS5 and of your account.

## Your data

**Who the PSVITA talks to:**

| Who | When |
|---|---|
| Your PS5 | When you search for, register or use the PS5 |
| Sony | To sign in to PSN and to play away from home |
| Public STUN servers run by Cloudflare, Google and Moonlight | Only when you play away from home: they help find the path between the PSVITA and the PS5. They see the Internet address of the network you are on |
| GitHub | When you look for or download an update, and once a day if the automatic check is on |

Dreamware collects no statistics and sends nothing to the person who wrote it. You type your PSN password only on Sony's own page.

**The registered PS5 consoles, the PSN sign-in and the account ID are saved encrypted and tied to your PSVITA.** Copied somewhere else, or on another PSVITA,
they do not open. Anyone holding the PSVITA while it is on can still use them: Dreamware opens them without a password.

- **Selling, lending or sending the PSVITA for repair?** First use **Dreamware > Cancella i miei dati** (Delete my data):
  [how to do it](docs/INSTALL.md#f3-delete-your-data).
- **Lost the card, or already sold the PSVITA?** Sign out of all devices in your PSN account and remove the PSVITA from the PS5:
  [how to do it](docs/INSTALL.md#f4-you-lost-the-card-or-sold-the-psvita).

## Build

The instructions are in [BUILD.md](docs/BUILD.md). The comments in the code are in Italian.

## License, credits and trademarks

Dreamware is free software under the [AGPL-3.0](LICENSE) license. It comes with no warranty.

The code is written from scratch. The Remote Play protocol was understood by reading [chiaki-ng](https://github.com/chiaki-ng/chiaki-ng),
[pyremoteplay](https://github.com/ktnrg45/pyremoteplay) and VitaRPS5: thanks to the people who wrote them. The protocol key tables and some data for the PSN
sign-in come from chiaki-ng. The full list is in [THIRD_PARTY.md](THIRD_PARTY.md).

Thanks also to the people who keep the PSVITA alive: TheFloW, SKGleba, the VitaSDK team and the maintainers of vita.hacks.guide.

"PlayStation", "PS5", "PS4", "PSVITA", "PS Vita", "PS TV", "DualSense" and "PSN" are trademarks of Sony Interactive Entertainment. They are used here only to say
what Dreamware works with. Other trademarks belong to their owners.
