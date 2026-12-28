NeoAI {version} - an AI rewrite for Ready or Not
=============================================

For the Steam version of Ready or Not v1.6.1 only. On any other build NeoAI does nothing
and the game runs as stock. Single player, or co-op when you host; as a client it stays idle.

INSTALL
  1. Close the game.
  2. Extract this zip straight into the game's folder:
       <Steam>\steamapps\common\Ready Or Not
     (in Steam: right-click the game, Manage, Browse local files). The zip holds the folders
     from there down, so the files land in ReadyOrNot\Binaries\Win64. If your unzip tool
     suggests a new folder named after the zip, take that off the destination.
  3. Start the game as usual.

  If you are asked to replace a version.dll and have not had NeoAI before, another mod put it
  there: the two cannot be used together. Updating NeoAI replaces NeoAI.ini: keep a copy if
  you changed it.

UNINSTALL
  Delete version.dll and the NeoAI folder from ReadyOrNot\Binaries\Win64. The four "Command Menu" key
  bindings NeoAI added to your Input.ini stay behind; they do nothing without it.

TURN IT OFF FOR A WHILE
  Insert switches every behaviour change off and on in a mission.
  Enabled=0 in NeoAI\NeoAI.ini loads nothing at all (restart the game).

KEYS
  Insert      NeoAI off / on
  Home        debug readout on / off
  F8 to F11   command menu for Alpha, Bravo, Charlie, Delta (change in Controls, Teamwork)
  F5 to F7    the game's team keys now open the command menu as well

SETTINGS
  ReadyOrNot\Binaries\Win64\NeoAI\NeoAI.ini. Every feature can be switched off under [Features]; saved changes apply
  within a second. PlayerPenalties=1 means your own rounds are also thrown off by stance,
  leaning, stress and wounds; set it to 0 for the stock game's aim.

REPORTING A FAULT
  Set Log=1 under [Debug] in NeoAI.ini, make it happen again, then send NeoAI\neoai.log from
  before you next start the game (each start overwrites it). Say which map and mode. For a
  crash, add the newest folder in %LOCALAPPDATA%\ReadyOrNot\Saved\Crashes.

This mod's code was written by AI (Anthropic's Claude) under the author's direction.
Not affiliated with or endorsed by VOID Interactive.
