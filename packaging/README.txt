NeoAI {version} - an AI rewrite for Ready or Not
=============================================

For the Steam version of Ready or Not v1.6.1 only. On any other build NeoAI does nothing
and the game runs as stock. Single player, or co-op when you host; as a client it stays idle.

NEW IN 1.2.0
  Suspects now fight like who they are: 13 factions, from meth addicts to MLO, each with its
  own mix of skill, will to fight and ways of refusing to give up.
  Skill now changes how well they aim, how quickly they react and how steady they stay.
  Suspects and officers with a gun on them duck, lean or step out of its way. Suspects crouch
  under fire too.
  Drugged suspects are erratic, hard to talk down and may shrug off a less-lethal hit.
  Officers have a suspect's health, and flashbangs, gas and tasers stop them. Anti-flash
  goggles and gas masks protect whoever wears them.
  Rounds passing close shake you as well, and the wound rules cover you and your officers.
  NeoAI.ini has many new settings, so use the new file and make your changes in it again.
  [reaction] replaces [trigger].

NEW IN 1.1.1
  Fixed: officers sent to a door one at a time, or told to change sides there, could end up
  standing in each other's place. Each now takes a free one (StackBehind).
  A door standing peeked away from you can be shut: hold the use key at its middle. A press
  there still opens it.
  Fixed: a door you pull peeked can be opened from its middle again: hold for Pull Door
  Open. A press closes it.

NEW IN 1.1.0
  NeoAI now decides when suspects and officers open fire, not the game. The harder the
  difficulty, the less a suspect hesitates. Officers follow NeoAI's rules of engagement.
  Suspects who hear you running nearby brace for contact: rarely on Casual, half the time on
  Standard, nearly always on Hard. Walk if you do not want to be expected.
  Each officer can have their own queued order, apart from their team's.
  Two officers of a team can be sent to different doors and told to go one by one.
  Fixed: a team's queued order took over every officer's own menu, a door order queued for
  one officer had the whole team stack up, one officer's menu kept dropping back to its first
  page while you looked at an officer, and its colour kept changing.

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

IF WINDOWS DEFENDER BLOCKS IT
  Defender may report NeoAI.dll as Trojan:Win32/Wacatac.C!ml. The "!ml" means a machine-learning
  verdict rather than a match with known malware. The game then runs with its stock AI, and
  NeoAI\loader.log shows error 225, or 126 once the file has been removed.

  If you would rather not trust the download, you can read the source and build it yourself; the
  steps are in its README. Defender may flag your own build too.
    https://github.com/yabab/ReadyOrNotAI

  To use the download anyway, open Windows Security, Virus & threat protection:
    1. Manage settings, Add or remove exclusions: add the folder
       ReadyOrNot\Binaries\Win64\NeoAI in the game's folder. Defender no longer scans it.
    2. Protection history: restore NeoAI.dll. If it is not listed, extract the zip again.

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

Source code (MIT License): https://github.com/yabab/ReadyOrNotAI
This mod's code was written by AI (Anthropic's Claude) under the author's direction.
Not affiliated with or endorsed by VOID Interactive.
