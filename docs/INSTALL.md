[Leggi in italiano](INSTALLAZIONE.md) · [Back to the README](../README.md)

# Installation and recovery

This guide starts from a PSVITA that has never been modified and ends with your first game. What to do when something goes wrong is further down:
[Recovery: what you see, what to do](#recovery-what-you-see-what-to-do).

**For now Dreamware's own menus are in Italian only.** English comes with the next update. This guide gives each Italian label first and its
meaning in parentheses. The second app, Dreamware Update, already speaks English, unless your PSVITA is set to Italian.

| Part | What you do | How long it takes |
|---|---|---|
| [A](#a-prepare-the-psvita) | Prepare the PSVITA, once only | about 45 minutes |
| [B](#b-only-if-you-use-a-microsd-card) | Only if you use a microSD card | about 15 minutes, plus the copy |
| [C](#c-install-dreamware) | Install Dreamware | less than 10 minutes |
| [D](#d-turn-on-automatic-start) | Turn on automatic start: press X twice | about 2 minutes |
| [E](#e-connect-the-ps5) | Connect the PS5 and play | about 10 minutes |
| [F](#f-reinstall-delete-your-data-remove-everything) | Reinstall, delete your data or remove everything | when you need it |

**Already on system software 3.65 with HENkaku Enso?** Do step [A7](#a7-check-the-result) and go to part C. You also need VitaShell: if you do
not have it, do step [A9](#a9-install-vitashell) first.

## Before you start

Read these lines even if you are in a hurry: they keep you out of serious trouble.

- **This modifies your console.** Part A changes the PSVITA software permanently. A serious mistake can make it unusable. You do it at your own risk,
  and there is no warranty.
- **After part A, never update the PSVITA system software.** The update removes the modification and Dreamware stops working.
- **Keep the charger connected** during all of part A. The PSVITA must not turn off or go into standby.
- **Do not remove or change the plugins that VitaDeploy installs** (plugins are small extras that load at startup). They do not get in Dreamware's
  way, and some of them handle the memory.
- **Dreamware has been tested only on one PSVITA Slim (PCH-2000).** The original model (PCH-1000) is planned but not tested yet. The PS TV has not
  been tested.

You also need:

- a PC on the same Wi-Fi network as the PSVITA, to copy one file;
- a phone, to sign in to your PSN account;
- a 2.4 GHz Wi-Fi network with WPA2 security: the PSVITA cannot see 5 GHz networks;
- about 15 MB free on the PSVITA to install, and about 100 MB free for updates.

## A. Prepare the PSVITA

This part follows [vita.hacks.guide](https://vita.hacks.guide), a guide maintained by other people. Here you find the steps in the right order.
**If the two guides disagree, follow vita.hacks.guide:** it is updated more often.

### A1. Check the model and the software

1. Turn on the PSVITA. Open **Settings > System > System Information**.
2. Read the system software version.
3. Look at the model on the label on the back: PCH-1000 is the original model, PCH-2000 is the Slim (the last digits can differ).

What to do now:

| Software | Go to step |
|---|---|
| 3.65 with HENkaku Enso already installed | [A7](#a7-check-the-result) |
| 3.74 | [A2](#a2-save-your-data), then skip A3 |
| 3.65 or 3.68, not modified | [A2](#a2-save-your-data), then skip A3 |
| any other version below 3.74 | [A2](#a2-save-your-data), then A3 |

### A2. Save your data

1. Copy the saved games and photos you care about to another place.
2. If the PSVITA belonged to someone else, restore it before you start: follow
   [Restoring System](https://vita.hacks.guide/restoring-system). **This erases everything on the console.**

### A3. Update the software to 3.74

Only if step A1 sent you here. **This is the only time you update the system software: after this, never again.**

1. Connect the PSVITA to Wi-Fi.
2. Open **Settings > System Update** and choose the update over Wi-Fi.
3. Check that the version offered is **3.74**. If it is a different one, stop and read
   [Updating Firmware](https://vita.hacks.guide/updating-firmware-%283.74%29).
4. Wait until it finishes. **System Information** now says 3.74.

### A4. Check the memory

- **Slim:** it already has 1 GB of internal memory. Nothing to do.
- **PCH-1000 with a Sony memory card:** nothing to do.
- **PCH-1000 without a card:** first create the internal memory with
  [Creating an internal memory card](https://vita.hacks.guide/creating-an-internal-memory-card), then come back here.
- **You want to use a microSD card:** leave it out for now. You set it up in part B.

**Decide now which memory you will use.** If you put a Sony card into a Slim after installing Dreamware, the internal memory is no longer visible:
Dreamware and its data disappear until you take the card out.

### A5. Unlock the PSVITA with HENlo

The full page is [Using HENlo](https://vita.hacks.guide/using-henlo).

1. Connect the charger.
2. In **Settings > Power Save Settings** set automatic standby to the longest time.
3. Open the PSVITA browser and go to `http://jailbreak.psp2.dev`.
4. Press **Unlock my Vita**, then **Unlock**. A screen titled "henlo-bootstrap" appears.
5. Press X on **Install henkaku** and wait until it finishes.
6. Press X on **Install VitaDeploy** and wait until it finishes.
7. Press X on **Exit**. VitaDeploy is now among the bubbles (the round icons on the home screen).
8. Open **Settings > HENkaku Settings** and check **Enable Unsafe Homebrew**.

**If it goes wrong:** if the page shows an error, restart the PSVITA, wait five minutes and try again. More remedies are in
[Troubleshooting](https://vita.hacks.guide/troubleshooting). If you restart before step A6, you must do A5 again: until then the unlock does not
last.

### A6. Move to 3.65 with Enso

The full page is [Installing Enso](https://vita.hacks.guide/installing-enso). **This is the delicate step.** Do not put the PSVITA into standby and
do not unplug the charger.

1. Open **VitaDeploy**.
2. Choose **Install a different OS**.
3. Choose **Quick 3.65 install**. It downloads what it needs and opens the installer.
4. Read the **Factory firmware** line. It must be 3.65 or lower. If it is higher, an error appears and nothing changes: Dreamware cannot be used on
   that PSVITA.
5. Press X.
6. Read the notice and wait 20 seconds.
7. Press X again. To give up, press R.
8. Wait. The PSVITA restarts by itself.
9. **If it asks to transfer data from the internal memory to the memory card, answer No.** If you answer Yes, the card is erased.

**If it goes wrong:** if the screen stays black because the PSVITA went into standby, hold the power button until it turns off. Then turn it on and
repeat this step.

### A7. Check the result

1. Open **Settings > System > System Information**: the version must be **3.65**.
2. Open **Settings > HENkaku Settings** and look for the check mark on **Enable Unsafe Homebrew**. If it is missing, add it.

### A8. Stop the system updates

1. Open **Settings > System > Auto-Start Settings**.
2. Uncheck **Download Update File for System Software**.
3. If the PSVITA ever offers a system software update, always say no.

### A9. Install VitaShell

VitaShell is a program that copies, opens and deletes files.

1. Open **VitaDeploy** and choose **App downloader**.
2. Choose **VitaShell**.
3. Press **Download the selected apps** at the top of the list and wait.
4. Leave with the PS button. VitaShell is now among the bubbles.

### A10. Fix Wi-Fi and clock

After moving to 3.65, Wi-Fi may drop often. These steps prevent it.

1. Open **Settings > Network > Wi-Fi Settings** and delete the saved network.
2. Connect to the network again with its password.
3. Open **Settings > Power Save Settings** and look for the check mark on **Use Wi-Fi in Power Save Mode**. If it is missing, add it.
4. Open **Settings > Date & Time** and check that date and time are right. With a wrong clock, the PSN account and the updates do not work.

## B. Only if you use a microSD card

With the internal memory or a Sony card, skip this part. **That is the safest choice.**

### B1. Prepare the microSD card

The full guide is [YAMT](https://vita.hacks.guide/yamt). Skip its section II: YAMT is already there after step A6.

1. Turn off the PSVITA. Put the microSD card into the SD2Vita adapter and the adapter into the game card slot. Turn it on.
2. Do section I of that guide. **Before formatting, check that Target is SD2Vita:** any other choice erases the wrong memory. Filesystem must be
   **TexFAT**.
3. Do section III: copy everything from `ux0:` to `uma0:`.
4. Do section IV: the microSD card becomes `ux0:`.
5. Turn the PSVITA on again. VitaShell must still be among the bubbles.

## C. Install Dreamware

### C1. Download the file

On the PC, click the name and the download starts right away: [dreamware.vpk](https://github.com/dreamware-app/dreamware/releases/latest/download/dreamware.vpk)

This is all you need. It is also on the [latest version page](https://github.com/dreamware-app/dreamware/releases/latest), under **Assets**: you do not need the other files on that page
now, do not download them.

If you like, you can check that it is the real one before you copy it: step [C5](#c5-optional-check-that-the-file-is-the-real-one).

### C2. Connect the PSVITA to the PC

1. On the PSVITA open **VitaShell** and press **START**.
2. Set **SELECT button** to **FTP** (the default is USB), then close the window with O.
3. Press **SELECT**. An address appears that starts with `ftp://` and ends with `:1337`.

**Leave this screen open.** If Wi-Fi is off, turn it on and press SELECT again. The connection has no password: use it only at home.

### C3. Copy the file

1. On the PC open **File Explorer** (not the browser). Type the VitaShell address in the bar at the top and press Enter.
2. A list with `ux0:`, `ur0:` and other folders appears. Open `ux0:`, then `data`.
3. Copy the file from step C1 there.
4. When the copy is done, press O on the PSVITA to close the connection.

**Do not touch the other folders.** Above all `os0:`, `vs0:` and the file `boot_config.txt`: a mistake there can stop the PSVITA from starting.

### C4. Install Dreamware

1. In VitaShell open `ux0:`, then `data`.
2. Go to `dreamware.vpk` and press X. VitaShell asks if you want to install the package: press X.
3. VitaShell warns that the package requests extended permissions. This is normal: they are needed for the plugins, the brightness and the updates.
   Confirm and wait until it finishes.
4. Leave with the PS button. **Dreamware** is now among the bubbles.

**Go straight to part D.** The first time it opens, Dreamware adds a second bubble by itself, **Dreamware Update**: it is the app that installs updates
and repairs Dreamware. You do not have to open it: you only need it if something goes wrong.

**If the installation stops with an error:** check step [A7](#a7-check-the-result) (Enable Unsafe Homebrew), then the free space, then do C3 again.

**If "Dreamware Update non installata" (Dreamware Update not installed) appears when you open Dreamware:** you can play anyway, but updates cannot be
installed. If the message also says "Scheda di memoria piena" (Memory card full), free up space and open Dreamware again. If not, download
`dreamware-update.vpk` too from the [latest version page](https://github.com/dreamware-app/dreamware/releases/latest) and install it in the same way.

### C5. Optional: check that the file is the real one

You do not need this to install. Do it if you want to be sure that nobody changed the file. Do it after step C1, before you copy it.

1. On the PC, open the folder with the file. Right-click an empty spot and choose **Open in Terminal**.
2. Type this command:

   ```
   Get-FileHash .\dreamware.vpk
   ```

3. Compare the result with the SHA-256 fingerprint written on the version page. They must be the same (upper and lower case do not matter).

**If they differ:** delete the file and download it again. If it still differs, do not install it. The full check is in [VERIFY.md](VERIFY.md).

## D. Turn on automatic start

You press X twice: Dreamware does the rest. **This part is required, not optional.** With automatic start on:

- the PSVITA starts directly in Dreamware, without the PSVITA lock screen;
- **updates work:** without it Dreamware refuses them;
- if a new version does not start, the previous one comes back by itself.

### D1. Press "Attiva" (Turn on)

1. Open **Dreamware** from its bubble. If the PSVITA asks to close VitaShell, confirm. The first time, **Preparo Dreamware...** (Getting Dreamware
   ready...) appears for a few seconds: do not turn off the PSVITA. Then the question **Attivare l'apertura automatica?** (Turn on automatic start?)
   appears.
2. Press X on **Attiva** (Turn on). **Apertura automatica attivata** (Automatic start is on) appears.
3. Press X on **Riavvia ora** (Restart now). The screen stays black for a few seconds: this is normal.
4. After about 15 seconds Dreamware is open, with a large clock: that is its lock screen. Press X three times.

**If you use a passcode on the PSVITA,** the PSVITA lock screen stays, with its passcode: Dreamware is right behind it. If you set the
passcode later, restart the PSVITA: until then it is not asked for.

**Done.** From now on, in the Dreamware menu, the PS button no longer takes you to the bubbles. To leave, see step [F1](#f1-leave-dreamware).

If something went differently:

- **You chose "Non ora" (Not now), or the question did not appear:** in the menu go to **Dreamware > Apertura automatica** (Automatic start) and press X.
  If this entry is not there, automatic start is already on.
- **You chose "Più tardi" (Later):** automatic start begins when you restart the PSVITA.
- **Dreamware did not open after the restart:** open it from its bubble and leave it open for a minute. Then restart the PSVITA. If that is not
  enough, do step D2.
- **"Apertura automatica non attivata" (Automatic start not turned on) appears:** do step D2. If the message says that `config.txt` "può essere
  rovinato" (may be damaged), first [put the previous file back](#put-the-previous-file-back).

**What changed on the PSVITA:** Dreamware added two lines at the end of `config.txt`, the PSVITA's list of plugins (usually in `ur0:tai`). The other
lines stay as they were. Next to it there is a copy of the file as it was before: `config.txt.dreamware`.

**To skip the automatic start once,** hold SELECT while the PSVITA starts.

### D2. By hand, only if Dreamware cannot do it

**If Dreamware opens by itself when the PSVITA starts, skip this step** and go to [part E](#e-connect-the-ps5). Here you add the two lines that Dreamware
normally adds for you. It takes about 5 minutes.

#### Find the right file

1. Open **VitaShell**.
2. See if `ux0:tai/config.txt` exists (open `ux0:`, then `tai`).
3. **If it exists,** use that one. **If it does not,** use `ur0:tai/config.txt`. After step A6 there is usually only the second one.

**If both are there,** start with the one in `ux0:`: the PSVITA reads only one of them, usually that one. If in the end Dreamware does not open by
itself, add the two lines to the other one too. **If neither is there,** part A did not finish properly: check step [A7](#a7-check-the-result) again.

#### Make a copy

1. Go to `config.txt` without opening it and press triangle.
2. Choose **Copy**.
3. Go to `ux0:data`, press triangle and choose **Paste**. You now have a copy in `ux0:data/config.txt`.

If the file gets damaged later, use this copy to [put the previous file back](#put-the-previous-file-back).

#### Add two lines

**Do not change or delete the lines that are already there. In the VitaShell editor the LEFT arrow deletes the line:** use only up, down, right, X and O.

The end of the file must have these two lines, identical down to the last letter:

```
*main
ux0:app/DRMW00001/dwboot.suprx
```

1. Go back to the same `config.txt`, the one in the `tai` folder, and press X. The text opens.
2. Go down to the last line. If the two lines are already there, do not add them again: leave with O and restart.
3. Press the **RIGHT** arrow. An empty line appears below.
4. Go to the empty line and press X. Type `*main` and confirm. The asterisk is among the keyboard symbols.
5. Press the **RIGHT** arrow again and go to the new empty line.
6. Press X, type the second line and confirm.
7. Check the second line again. After `DRMW` there are **four zeros** and a one. `ux0` is lower case. There are no spaces. If the keyboard changed
   something, press X on the line and correct it.
8. Press **O**. VitaShell asks if you want to save: confirm with X.

It is fine if the file already has another `*main` line higher up: the section can be repeated.

**If Dreamware said "config.txt ha qualcosa di insolito" (config.txt has something unusual),** the two lines at the end may not be enough. Look at the
text:

- **It is empty or full of strange symbols:** the file is damaged. [Put the previous file back](#put-the-previous-file-back).
- **There is a very long line** (256 characters or more), usually a comment that starts with `#`: the PSVITA stops there and does not read the rest. If
  it is a comment, delete it, then add the two lines at the end.
- **There is a `*!main` or `*!ALL` line:** no lines at the end. Type only `ux0:app/DRMW00001/dwboot.suprx`, right below that line.

**If you deleted a line by mistake:** press O and answer **No** when it asks to save. Then start again.

#### Restart and try

1. Close VitaShell. Turn the PSVITA off and on.
2. Wait for the bubbles. **This first time Dreamware may not open by itself:** this is normal. Open it from its bubble.
3. In Dreamware open the **PSVITA** category and choose **Riavvia la PSVITA** (Restart the PSVITA).
4. After about 15 seconds Dreamware is open.

**If it does not open:** check the two lines again, then restart. Dreamware keeps a startup log in `ux0:data/dreamware/dwboot.log`: if the file does not
exist, the line was not read.

## E. Connect the PS5

### E1. Prepare the PS5

1. Turn on the PS5 and sign in with your PSN account.
2. Open **Settings > System > Remote Play** and turn on **Enable Remote Play**.
3. Open **Settings > System > Power Saving > Features Available in Rest Mode**.
4. Turn on **Stay Connected to the Internet**.
5. Turn on **Enable Turning On PS5 from Network**.

Without the last two, the PSVITA cannot turn on a PS5 in rest mode.

### E2. Link your PSN account

1. In Dreamware open **Console > Account PSN** (PSN account) and choose **Collega** (Link). A QR code appears.
2. Scan the code with your phone.
3. On the phone, sign in to your PSN account. **It is Sony's own page:** your password does not go through Dreamware.
4. At the end the phone shows an almost empty page. Look at the address bar: after `code=` there are **6 characters**.
5. On the PSVITA press X on **Scrivi il codice** (Enter the code) and type those 6 characters.
6. This message appears: **Account PSN collegato: ora puoi giocare anche fuori casa** (PSN account linked: now you can also play away from home).

**If the code is not accepted,** it has expired or was already used: start again from point 1 and type it right away.

### E3. Register the PS5

The PS5 must be on, and on the same home network as the PSVITA.

1. In Dreamware open **Console > Aggiungi una PS5** (Add a PS5). If the PS5 is already in the list marked "da registrare" (not registered), press X on
   it. If there is more than one, choose yours and press X.
2. On the PS5 open **Settings > System > Remote Play > Pair Device** (some versions call it "Link Device"). An 8-digit PIN appears.
3. On the PSVITA press X on **Inserisci il PIN** (Enter the PIN) and type it.
4. Wait a few seconds. The PS5 is now **registrata** (registered).

**If it goes wrong:**

- **"Nessuna PS5 nuova trovata" (No new PS5 found):** turn on the PS5 and check that it is on the same home network.
- **"PIN errato o scaduto" (Wrong or expired PIN):** on the PS5, close and reopen the same page. A new PIN appears.
- **"ID account PSN non valido per questa PS5" (PSN account ID not valid for this PS5):** the PS5 uses another account. Sign in with the same account as
  in step E2.

### E4. Play

1. In **Console** go to your PS5 and press X. If it is in rest mode, it turns on by itself.
2. Wait for the picture. The PSVITA now controls the PS5.
3. Press **Start and Select together**: the Dreamware menu appears over the game. **Disconnetti** (Disconnect) ends the session.

The buttons are explained in the [README](../README.md#controls).

### E5. Try playing away from home

1. At home, put the PS5 in rest mode. Do not turn it off completely: it could not be turned on from outside.
2. Away from home, connect the PSVITA to a Wi-Fi network.
3. If it is a hotel or café network, first leave Dreamware ([step F1](#f1-leave-dreamware)), open the PSVITA browser and sign in to the network. Then open Dreamware again.
4. In Dreamware press X on your PS5. Connecting usually takes about 30 seconds.

**If "Collegamento diretto non riuscito" (Direct connection failed) appears,** that network does not allow it. It happens with some hotspots and public
networks: try another one. With an iPhone hotspot turn on **Maximize Compatibility**: without it the PSVITA may not see it.

## F. Reinstall, delete your data, remove everything

### F1. Leave Dreamware

With automatic start on, the PS button is locked in the Dreamware menu. To reach the bubbles:

1. Open the **Dreamware** category and go to **Crediti** (Credits).
2. Press **X 20 times**, without pausing for more than 3 seconds. After a while it shows how many are left ("Ancora N").

Dreamware closes. It stays closed until you open it again from its bubble or restart the PSVITA. **If Dreamware does not open at all,** follow
[Start without plugins](#start-without-plugins).

### F2. Reinstall the VPK file

You need this when a message says "reinstalla il VPK" (reinstall the VPK) or "guida nel README" (guide in the README). **Registered PS5 consoles and settings
stay.**

1. Leave Dreamware (step F1).
2. Do steps C1 to C4 again. If the PC asks to replace the old file, answer yes.
3. Restart the PSVITA.

Automatic start stays on: you do not have to do part D again.

**If the message says to reinstall Dreamware Update,** before point 3 also install `dreamware-update.vpk` in the same way: you find it on the
[latest version page](https://github.com/dreamware-app/dreamware/releases/latest).

### F3. Delete your data

**Do this before you sell, lend or send the PSVITA for repair.** The registered PS5 consoles, the PSN sign-in and your account ID are saved encrypted and
tied to your PSVITA: copied somewhere else, or on another PSVITA, they do not open. But anyone holding the PSVITA while it is on can use them: Dreamware
opens them without a password.

1. Go to **Dreamware > Cancella i miei dati** (Delete my data) and press X. The question **Cancellare PS5 e account PSN?** (Delete PS5 and PSN account
   data?) appears.
2. Press X on **Cancella** (Delete). Dreamware removes the registered PS5 consoles and the PSN sign-in. The settings stay.
3. **Dati cancellati** (Data deleted) appears. Press X on **Riavvia** (Restart).
4. Leave Dreamware (step F1), open **VitaShell**, then `ux0:`, then `data`. Delete the files that start with `psp2core` and end with `.psp2dmp`, if there
   are any: press triangle, choose **Delete** and confirm. They are created when a program crashes and can contain the same keys.

**If you are giving the PSVITA away,** also remove it from the PS5 and from your PSN account: step [F4](#f4-you-lost-the-card-or-sold-the-psvita).

**If Dreamware does not open, or keeps saying "Non ho cancellato tutto" (Not everything was deleted),** delete the data by hand:

- Leave Dreamware (step F1) and open **VitaShell**.
- Open `ux0:`, then `data`. Go to the `dreamware` folder, press triangle, choose **Delete** and confirm. This deletes the settings too.
- In the same `data` folder also delete the `psp2core` files, as in point 4 above.
- Go back, open `ur0:`, then `data`, and delete the `dreamware` folder there too: it contains the key of the PSN sign-in. **Do not touch anything else in
  `ur0:`.**

**Did you delete by hand, and want to keep using Dreamware?** Open it once **before you restart**: this creates the folder again. Then choose
**Dreamware > Apertura automatica** (Automatic start) and **Riavvia ora** (Restart now). If it does not open by itself after the restart, open it by hand
once more: from then on it opens by itself again.

**Did you use version 1.0 or 1.1?** After the update Dreamware encrypts the data by itself. The copies of the `ux0:data/dreamware` folder made before are
not encrypted: delete them. If you like, to be safe, also sign in to PSN again (step E2) and register the PS5 again (step E3).

### F4. You lost the card or sold the PSVITA

Deleting files is no longer enough: you must remove the access from the other side. **Do it right away.**

From version 1.2 the data on the card is encrypted, and someone who finds only the card usually cannot open it. You must still do these steps if you lost
the whole PSVITA, or if you used a version before 1.2 with that card.

1. On your phone or PC open the [PSN account management page](https://www.playstation.com/acct/management).
2. Under **Security** choose **Sign Out on All Devices**.
3. Change the account password.
4. On the PS5 open **Settings > System > Remote Play > Connection History**. If your PSVITA is in the list and the PS5 lets you remove it, remove it.
5. If you cannot remove it, turn off **Enable Remote Play** until you need it again.

### F5. Remove Dreamware

**Follow this order:** as long as the two lines from part D are there, Dreamware can reopen by itself. You remove these lines by hand.
If you never did part D, skip points 2 to 7.

1. Leave Dreamware (step F1) and open **VitaShell**.
2. Open `ur0:`, then `tai`. Go to `config.txt` and press X.
3. At the end are Dreamware's two lines: `*main` and `ux0:app/DRMW00001/dwboot.suprx`. Delete them with the **LEFT** arrow, once on each. Do not touch
   the other lines. If there are more lines below them, added later, delete only the one with `dwboot.suprx`.
4. Press O and confirm that you want to save.
5. In the same folder you can delete `config.txt.dreamware`, if it is there: it is only the copy of the previous file.
6. See if `ux0:tai/config.txt` exists too. If it does, do the same there.
7. Turn the PSVITA off and on.
8. Delete the **Dreamware** and **Dreamware Update** bubbles: hold your finger on the bubble screen until you can edit it, tap the bubble and choose
   **Delete**.
9. In VitaShell delete the folders `ux0:data/dreamware`, `ux0:data/dreamware-ota` and `ur0:data/dreamware`.
10. Also delete the `psp2core` files from step F3.

The PSVITA stays modified. To go back to the original software, read [Uninstalling CFW](https://vita.hacks.guide/uninstalling-cfw).

## Recovery: what you see, what to do

| What you see | What to do |
|---|---|
| After an update Dreamware closes and a PSVITA error message appears | **Press OK every time it appears.** Dreamware reopens by itself. After four times at most the previous version comes back, if you did part D. Until you press OK nothing happens |
| After an update Dreamware freezes, with no message | Hold the power button until the screen turns off, then let go. Turn it on. If it freezes again, repeat: the third time it opens, it goes back to the previous version by itself |
| "Installazione da finire" (Installation to finish), when you want to update | Automatic start is not on. Choose **Dreamware > Apertura automatica** (Automatic start), then **Riavvia ora** (Restart now): step [D1](#d1-press-attiva-turn-on) |
| "Apertura automatica non attivata" (Automatic start not turned on) | Dreamware could not turn it on. Do it by hand: step [D2](#d2-by-hand-only-if-dreamware-cannot-do-it). If the message says that `config.txt` "può essere rovinato" (may be damaged), first [put the previous file back](#put-the-previous-file-back) |
| "Riavvia la PSVITA" (Restart the PSVITA) and "Il plugin d'avvio non è pronto" (The startup plugin is not ready), even after a restart | Maybe you started holding L: restart without touching anything. If the menu has **Dreamware > Apertura automatica** (Automatic start), press X on it and choose **Riavvia ora** (Restart now) |
| "Aggiornamento non finito" (Update not finished) | Press X on **Apri** (Open). In Dreamware Update choose **Continue the update** |
| The power went out during an update and Dreamware does not open | Open **Dreamware Update** from its bubble and choose **Continue the update** |
| The installation starts again every time you open Dreamware | Open Dreamware and, while the screen is gray, press L several times (do not hold it). "Aggiornamento non finito" (Update not finished) appears |
| Dreamware no longer opens, or works badly after an update | Open **Dreamware Update** and choose **Restore the previous version**. If that is a version before 1.2, then sign in to PSN and register the PS5 again: steps [E2](#e2-link-your-psn-account) and [E3](#e3-register-the-ps5) |
| A message that says "reinstalla" (reinstall) | Step [F2](#f2-reinstall-the-vpk-file) |
| "Dreamware Update non installata" (Dreamware Update not installed) | You can play anyway. If it says "Scheda di memoria piena" (Memory card full), free up space and open Dreamware again. If not, install `dreamware-update.vpk`: end of step [C4](#c4-install-dreamware) |
| Dreamware no longer opens by itself at startup | Open it by hand and leave it open for a minute: "Avvio automatico riattivato" (Automatic start is back on) appears. If that is not enough and the menu has **Dreamware > Apertura automatica** (Automatic start), press X on it: step [D1](#d1-press-attiva-turn-on) |
| "Tasto PS disattivato" (PS button disabled) | Try again from **Dreamware > Tasto PS** (PS button). Meanwhile, in game, Start and Select together act as the PS button; pressed twice they open the Dreamware menu |
| Numbers (FPS, CPU) or a menu with clock speeds appear on the screen | It is PSVshell, an extra installed by VitaDeploy. **Select and Down** together, one or more times, closes it. Select and Up opens it again. Do not change the clock speeds: Dreamware does not need it |
| Wi-Fi keeps dropping, or drops when the screen dims | Step [A10](#a10-fix-wi-fi-and-clock) |
| "L'ora della PSVITA non è giusta" (The PSVITA clock is wrong) | Correct date and time: step [A10](#a10-fix-wi-fi-and-clock), point 4 |
| The PSVITA starts but something is wrong, or you cannot reach the bubbles | Follow [Start without plugins](#start-without-plugins) |
| The screen is black or frozen and nothing responds | Follow [Force it off](#force-it-off) |
| A Sony menu with five entries appears: restart, rebuild the database, format... | It is safe mode: choose **only the first one, the restart**. Read [below](#safe-mode) |

### Force it off

1. Hold the power button.
2. Let go **as soon as the screen turns off**: it takes about 10 seconds. If you hold it longer, safe mode may appear.
3. Turn it on with a normal press.

### Start without plugins

Started this way, the PSVITA skips all plugins and reaches the bubbles, even if Dreamware does not open.

1. Turn off the PSVITA.
2. Hold **L** and turn it on. Let go of L when you see the bubbles.
3. Open **Dreamware Update** and choose **Restore the previous version**, if the trouble started with an update.
4. If instead the trouble started right after part D, [put the previous file back](#put-the-previous-file-back).
5. Restart without touching anything.

**If you use a microSD card** and Dreamware Update is not there at point 2, the microSD card is mounted by a plugin: the recovery cannot be done from there. You can
check this before you need it, with points 1 and 2. If it is not there, the internal memory or a Sony card is a better choice.

### Put the previous file back

You need this only if the PSVITA started having problems right after part D, or if `config.txt` is damaged. The copy that Dreamware made is called
`config.txt.dreamware`.

1. Open **VitaShell**, then `ur0:`, then `tai`. If `config.txt.dreamware` is not here, look in `ux0:tai`. **If it is not there either, do not rename
   anything:** use the copy you made yourself, as explained below.
2. Go to `config.txt`, press triangle, choose **Rename** and call it `config-vecchio.txt`.
3. Go to `config.txt.dreamware`, press triangle, choose **Rename** and call it `config.txt`.
4. If `config.txt.dreamware` is in both folders, do the same in the other one too.
5. Turn the PSVITA off and on.

**If you made the copy yourself** (step [D2](#d2-by-hand-only-if-dreamware-cannot-do-it)): in `ux0:data` go to `config.txt`, press triangle and choose
**Copy**. Then go to the `tai` folder it came from, press triangle, choose **Paste** and confirm that you want to replace the file.

### Safe mode

It is a Sony menu. It can appear if you hold the power button for too long. **Choose only the first entry, the one that restarts the PSVITA.** The other entries
can erase the memory card, erase the internal memory or update the software: after that, Dreamware no longer works.

## Never do this

- Update the system software after part A.
- Choose anything but the restart in safe mode.
- Change `boot_config.txt` or the files in `os0:` and `vs0:`.
- Hold L or R while the VitaDeploy installer opens.
- Format from VitaDeploy without checking which memory is selected.
- Install Enso EX from other guides: Dreamware does not need it, and a mistake there is serious.
- Send anyone the folder `ux0:data/dreamware` or the `.psp2dmp` files: they can contain your keys. What to send when you report a problem is in the
  [README](../README.md#known-issues-and-reports).

## Sources

Pages read on 13 December 2026. If one has changed, follow the page.

- vita.hacks.guide: [Get started](https://vita.hacks.guide/get-started), [Using HENlo](https://vita.hacks.guide/using-henlo),
  [Installing Enso](https://vita.hacks.guide/installing-enso), [Finalizing setup](https://vita.hacks.guide/finalizing-setup),
  [YAMT](https://vita.hacks.guide/yamt), [Troubleshooting](https://vita.hacks.guide/troubleshooting).
- Sony: [PSVITA manual](https://manuals.playstation.net/document/en/psvita/settings/index.html),
  [safe mode (in Japanese)](https://www.playstation.com/ja-jp/support/hardware/psvita-safe-mode/).
- [taiHEN](https://www.gamebrew.org/wiki/TaiHEN_Vita): which `config.txt` counts, and the L button.
- [VitaShell](https://github.com/TheOfficialFloW/VitaShell): editor buttons and FTP connection.
- The rest comes from tests on a PSVITA Slim and from Dreamware's code.
