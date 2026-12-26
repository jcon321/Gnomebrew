Gnomebrew @VERSION@
====================

Gnomebrew is an EverQuest client for the Al'kabor era (the Mac client's), written from scratch. It
plays with the art, sounds and zones of a TAKP client install, which it needs but doesn't change.

  https://github.com/jcon321/Gnomebrew

Getting started
---------------

1. Unzip this folder somewhere you can write to (not under Program Files): Gnomebrew keeps its
   settings, logs and single player server next to Gnomebrew.exe.
2. Run Gnomebrew.exe. Windows may say it's from an unknown publisher (it isn't signed):
   More info, then Run anyway.
3. The first time, it asks for your TAKP install folder (the one with eqgame.exe and
   eqfeart1.pak): Browse... and pick it.
4. Then either:
   - SINGLE PLAYER: your own private server on this computer. It shows the server releases to
     pick from and everything it will download and make before you say OK, and keeps the one
     you start until you pick another.
   - CONNECT: an EQMacEmu server of your own or a friend's. Type its address (host:port, like
     192.168.0.18:6000) in the setup panel left of the start screen first. Gnomebrew doesn't
     connect to The Al'kabor Project's live servers.

What it makes, all next to Gnomebrew.exe
----------------------------------------

  Gnomebrew.ini          your settings (each one explained in the file)
  Gnomebrew.log          what happened last run
  character-ini\         window layouts, hot buttons, friends and the rest, per character
  crashes\               crash dumps, if it crashes
  singleplayer-data\     Single Player's server, database (your characters) and logs

Nothing is installed into Windows. To remove Gnomebrew, delete the folder.

License
-------

Gnomebrew is free software: you can redistribute it and/or modify it under the terms of the GNU
General Public License as published by the Free Software Foundation, either version 3 of the
License, or (at your option) any later version. It comes with ABSOLUTELY NO WARRANTY. See
LICENSE.txt, and the source at https://github.com/jcon321/Gnomebrew.

LICENSES\ has the licenses of the libraries built into Gnomebrew.exe.
