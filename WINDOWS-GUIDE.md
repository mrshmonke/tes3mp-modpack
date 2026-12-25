# Join Big Dawg's Morrowind server (Windows)

About 10 minutes plus downloads. You paste one line into Windows, answer three questions, and get a desktop icon that
plays on the server.

> Already installed? You don't need to do anything. Keep playing from the **Morrowind Multiplayer (Test Client)** icon.
> It updates the game and the mods by itself every time you start it.

## Before you start
- **Morrowind Game of the Year edition** (includes Tribunal and Bloodmoon), in English. Steam or GOG both work. Install it and start it once.
- **The server password.** Ask Big Dawg.
- Windows 10 or 11 and about 2 GB of free space.

## Install it
1. **Open Windows PowerShell.** Click **Start**, type `powershell`, and click **Windows PowerShell**. Don't use "Command Prompt".
2. **Paste this line** (right-click inside the window, or press Ctrl+V), then press **Enter**:

   ```
   [Net.ServicePointManager]::SecurityProtocol='Tls12'; irm https://raw.githubusercontent.com/mrshmonke/tes3mp-modpack/main/installer/windows-setup.ps1 | iex
   ```
3. **Answer the questions:**
   - *Morrowind folder*: only if it can't find the game. Pick the **Morrowind** folder (the one with **Data Files** inside).
   - *Password*: type the server password and press Enter.
   - *Your screen*: type its number, or just press Enter for your main screen.
   - If Windows asks to install "Microsoft Visual C++", click **Yes**.
4. **Wait for "ALL DONE!"** and press Enter to play. The first start downloads the server's mods (about 330 MB) and
   Big Dawg's custom game (about 30 MB), then the game opens.

## Play
You get two icons on your desktop (also in the Start menu):

- **Morrowind Multiplayer (Test Client)**: play with this one. It is Big Dawg's custom build of the game, with the mechs,
  vehicles and the other things the plain game can't do.
- **Morrowind Multiplayer**: the plain game. A spare, in case the other one gives you trouble.

Both use the same character. Don't start the game from Steam.

The first time you join, make up a character name and a password, and remember the password. You have 60 seconds.
Press **Y** to chat.

- If Windows Firewall asks about tes3mp.exe, click **Allow**. It can ask twice, once for each icon.
- If Windows says "Windows protected your PC", click **More info**, then **Run anyway**.

## If the game runs slowly

Double-click **Morrowind Multiplayer (Graphics)** on your desktop, type 1 for Fast and press Enter, then start the game
again. Fast switches off the fancy lighting, shadows and far view, which is what slows most PCs down. Your choice is
kept, and you can go back to Medium (what setup chose) the same way. The icon shows up after you have started the game
once.

## If something goes wrong
- **"irm is not recognized"**: you're in Command Prompt. Open Windows PowerShell instead.
- **Red text right away, or "Could not create SSL/TLS secure channel"**: part of the line got cut off. Copy and paste the whole line again.
- **"Couldn't find Morrowind"**: normal for GOG or disc copies. Pick the folder in the window that opens. Steam copies are usually in `C:\Program Files (x86)\Steam\steamapps\common\Morrowind`.
- **Warning that your files aren't English or Russian GOTY**: the server will probably refuse you. Use a clean GOTY install.
- **Only one icon, no (Test Client)**: start the game once from the icon you have and close it. The second icon appears.
- **The Test Client closes right away**: the plain game starts by itself. Play on that and tell Big Dawg.
- **Wrong server password**: run the setup line again and type it carefully. Your character is not affected.
- **Can't connect**: check with Big Dawg that the server is running.
- **Wrong screen or size**: run the setup line again and pick another screen, or change it in Options > Video.
- **Anything else**: send Big Dawg the file `launcher-log.txt` from the folder `Games\TES3MP` inside your user folder.
- **To remove it**: delete that `TES3MP` folder and the two desktop icons. Your Morrowind isn't touched.
