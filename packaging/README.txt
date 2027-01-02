NeoAI {version} - an AI rewrite for Ready or Not
=============================================

For the Steam version of Ready or Not v1.6.1 only. On any other build NeoAI does nothing
and the game runs as stock. Single player, or co-op when you host; as a client it stays idle.

NEW IN 1.3.1
  What suspects, civilians and your officers hear now depends on what lies in between. Every wall,
  floor, ceiling and shut door takes more from a sound, until nobody hears it. Behind three walls
  a jog is gone (at low ready behind four), behind seven a kicked door, behind nine a gunshot, and
  sooner from further off. Furniture, glass and people no longer keep a yell from being heard.
  How you move decides how far your steps carry. With nothing in the way a crouched walk is heard
  from 1.5 m, a walk from 3 m, a crouched jog from 4 m, a jog from 8 m and a jog at low ready from
  12 m. Low ready makes the slower ones a little louder too. From up to half as far again they
  only get wary. A walk, with the walk key held or toggled, is not heard through any wall, floor or
  shut door. A jog is, less far with each wall.
  Fixed: suspects never braced for somebody coming at speed, because nobody can move as fast as
  they listened for. Now a jog at low ready sets it off: rarely on Casual, half the time on
  Standard, nearly always on Hard.
  Fixed: suspects shot at walls, floors and ceilings over footsteps, gunfire or a kicked door
  somewhere else in the building. Kicking the door of the room they are in can still draw fire
  for a few seconds, and so can stepping behind a thin wall in front of their eyes. Suspects who
  fire in a panic no longer do it through more than one wall.
  Suspects who know of nobody fire at random round them on six maps only: Elephant and No Good
  Deed, where the game has it, and now Neon Tomb, Relapse, No Reservations and Mirage at Sea too.
  On Mirage at Sea nobody starts before the Sheik has ordered the civilians killed. Overdrive no
  longer has it. You can change the list of maps: Levels under [RandomFire].
  Loud music covers other sounds. On Overdrive and Neon Tomb everybody hears less the closer they
  are to the speakers, steps and doors above all. Turn the music off and they hear normally
  again. A shot or a shout close by is noticed all the same.
  Your officers throw stingers and CS gas well into the room when they breach: near the suspects
  they know of, or else near the middle. Flashbangs and 9-bangs still land by the door, but go
  deeper when your team has just seen that nobody is holding it: through an open door, with your
  wand or with an officer's mirror. Grenade launchers are as before.
  Suspects who are only just talked into giving up hesitate and lay their gun on the ground again.
  Since 1.2.2 all of them tossed it. Those who are broken or stunned mostly still do.
  Fixed: a suspect faking a surrender tossed a gun that then stuck to their hand. Now they only
  come back up with it while they are still laying it down.
  A suspect who gives up their gun but carries a sidearm may go for it once on their knees. Keep a
  gun on them, or get close. Your officers shoot as soon as the move shows, and not before.
  Fixed: C2 on a door often only knocked over somebody who stood right behind it, because its
  blast starts at the floor and anything low could stop it. It now hurts everybody in the open
  within 3 m behind the door. Walls, cupboards and whoever is in front still protect. Civilians
  are hurt as well, and a healthy one dies of it: look under the door first, or set
  ChargeHitsCivilians=0 to spare them this.
  NeoAI.ini has new settings: LoudMusic, GrenadesDeeper, ChargeHits, ChargeHitsCivilians, the
  sections [RandomFire], [random_fire], [hearing], [throwing] and [charge], and more in [resolve]
  and [penetration]. A file you kept from 1.3.0 still works, but set fake_seconds in it to
  1.2, 3.1, or suspects who fake a surrender give themselves away too soon. run_speed_cm and
  hear_cm under [brace] do nothing any more: steps_cm under [hearing] has taken their place.

NEW IN 1.3.0
  Suspects come for a VIP you escort, on the maps that have one: No Reservations, Overdrive and
  Exodus. Set off with the VIP once every suspect is dealt with, or with only a few left, and
  more come in, one by one and all over the map. The few who were left join the search. How few
  is drawn anew each mission. TOC warns you. It happens once for a VIP.
  They do not know where the VIP is: they search, and go by what they see and hear. They fight
  you first, but do not hold their fire for the VIP's sake. A VIP left alone they shoot.
  If the VIP dies the escort fails, and the mission stays open until you leave. A new objective,
  Extract Manually, tells you so. Bring Order to Chaos stays done once you have it.
  Escorting somebody no longer slows you down. You still have to use your sidearm. A VIP can
  only be escorted, not carried.
  Officers give a suspect the chance to give up before they shoot. One who aims at somebody or
  goes for a weapon gets a moment after a yell, or with a gun on them. One who shoots, attacks or
  comes at you with a weapon up does not. A suspect who breaks off a fight gets a new chance.
  It means that a suspect who aims at you gets the first shot more often.
  Officers hold their fire at a suspect with a hostage and go on yelling, unless they are all but
  sure to hit. If the suspect kills the hostage, they fire at once.
  Officers no longer count a gun pointed at somebody through a wall as a threat.
  A few suspects play dead when they are shot from a distance and live: more of the amateurs than
  of the professionals, and more on Casual than on Hard. Officers fall for it. They get up when
  nobody is looking. Aim at them from close by, yell at them or hit them and they may get up
  sooner, to give up, to fight or to fake that too.
  Fixed: stuns did little to make anybody give up. Flashbangs, 9-bangs, stingers, CS gas, tasers
  and pepper spray now break most suspects and civilians, but never all of them. Beanbags and
  pepperballs help too, though less. Gas does nothing to somebody with a gas mask on.
  Flash, stinger and CS gas rounds from a grenade launcher frighten people as the grenades do.
  They only stunned before.
  Civilians run out of CS gas, as suspects do. They used to stand in it.
  9-bangs stun your officers too, unless they wear anti-flash goggles.
  Coming out of a stun they need a moment to find their feet before they aim, shoot or run, and
  so do your officers. That is your time to get a gun on them and yell.
  C2 on a door shakes whoever is near it, so that they give up more easily.
  Fixed: grenades your officers threw frightened nobody near them. They stunned as they should,
  but the scare that makes people give up went to the wrong place on the map.
  Fixed: firing put your free lean back upright.
  NeoAI.ini has new settings: VipHunt, EscortSpeed, the sections [hunt] and [stun], and more in
  [factions], [resolve], [surrender], [stress], [civilians] and [roe]. A file you kept from 1.2.5
  still works, but set escort_factor in it to 1, or the AI still slow down when they escort.

NEW IN 1.2.5
  Fixed: officers never switched on their infrared lasers with yours, or lit up the visible one
  instead. It is a bug of the game's own. They now go by your infrared laser as they do by your
  light and visible laser, within 5 seconds, if their gun has one. You need your night vision on
  to see it.
  NeoAI.ini has one new setting, OfficerLasers. A file you kept from 1.2.4 still works.

NEW IN 1.2.4
  Civilians no longer give up the moment you turn up, or to somebody they never saw. Yelled at,
  they turn to you, take a moment and make up their mind.
  Those who will not give up hesitate, argue, back away or run for it. Tell them again.
  Coming from behind, bringing more officers and using less-lethal help with suspects and
  civilians alike. With civilians so do a gun on them and standing close. Nothing is certain.
  A suspect who will not give up may go for a civilian nearby and take them hostage. An officer
  within 5 m of a civilian keeps them safe from that.
  Suspects who back off and lose you may lie in wait for whoever follows.
  Suspects who pass for civilians have a gun out of sight, and may draw it on you. They used to
  give up more easily than anybody.
  NeoAI.ini has new settings, and some old names now mean something else: use the new file and
  make your changes in it.

NEW IN 1.2.3
  Fixed: your view sank and shook while you kept holding left or right at the end of a free
  lean. It is a bug of the game's own: PlayerLeanFix=0 puts it back.
  Fixed: suspects and civilians leaning some way off flickered between leaning and upright.
  Fixed: officers leaning close to a wall could jump back and forth.
  NeoAI.ini has one new setting, PlayerLeanFix. A file you kept from 1.2.2 still works.

NEW IN 1.2.2
  Suspects surrender only to an officer who has a gun on them with nothing in between, you or
  one of yours. A yell round a corner no longer brings anybody to their knees.
  Yelled at with nobody on them, the scared ones hide in a closet, under a bed or wherever the
  map has a spot nearby, or get away. Others stay put or cover the way in.
  With a gun on them they may give up, stall, back away, turn on you or fake it. It helps to
  catch them from behind, to have more officers on them, to hit them with less-lethal, to
  shake them and to tell them again. If one of you is behind them, that is the one who counts.
  A suspect can fake a surrender with the gun still in hand: once, and rarely.
  Suspects and civilians do not stay hidden for ever: they come out when found, after a while,
  or when they hear nobody around. Check a room before you turn your back on it.
  NeoAI.ini has new settings again: use the new file and make your changes in it.

NEW IN 1.2.1
  Officers can pull doors: "Pull Door..." is a new last line on the menu of a door, for a team
  or for one officer. Suspects now choose between pulling and pushing a door too.
  A door held shut from the other side no longer stops the AI: they pull it or kick it.
  A door kicked open stuns whoever it hits and throws them back: suspects, civilians,
  officers and you.
  Suspects know the traps their own side has set: they go round, or take one off first.
  Leaning is by degrees now: the skilled show only as much of themselves as a look takes.
  The AI reload with the type of ammunition they have loaded. Change yours and your officers
  change to the same kind, if they carry it.
  Suspects fire through cover more often, also on the move. Officers can do it too, at a
  suspect they had just seen and were allowed to shoot.
  Officers treat a suspect who comes at them or you with a gun up as a threat.
  Fixed: one officer's menu dropped back to its first page, or missed the door or suspect you
  looked at, while the team picked had an order waiting.
  Fixed: the heading of one officer's menu could have the wrong colour.
  NeoAI.ini has new settings again: use the new file and make your changes in it.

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
  It may report version.dll, which loads NeoAI, in the same way (Wacatac.B!ml).

  If you would rather not trust the download, you can read the source and build it yourself; the
  steps are in its README. Defender may flag your own build too.
    https://github.com/yabab/ReadyOrNotAI

  To use the download anyway, open Windows Security, Virus & threat protection:
    1. Manage settings, Add or remove exclusions: add the folder
       ReadyOrNot\Binaries\Win64\NeoAI in the game's folder. Defender no longer scans it.
       If it was version.dll, add that file too: ReadyOrNot\Binaries\Win64\version.dll.
    2. Protection history: restore the file. If it is not listed, extract the zip again.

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
