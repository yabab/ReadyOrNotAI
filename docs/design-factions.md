# Suspect factions and difficulty

Design for "the AI's difficulty isn't tuned properly" (`TODO`). In progress as of 2026-12-30;
**nothing here is implemented yet**. Aim and reaction time (sections 5 to 7) are settled.

The factions below are our own grouping. The game's faction tags and mission briefings were tried
first and do not give usable factions.

## Everything is a distribution

No two characters are alike. A trait is drawn from chances or from a range, not set.

Where a section gives one number per skill level (aim build time, what is kept on switching parts,
trailing, gun raise, turning and settling, suppression), it is the middle of a range 20% either
way (no share above 100%), and each character draws their own once. The one fixed mapping is an
officer's skill level in Commander Mode (section 8).

## 1. Factions

Ranked from least to most dangerous, by how well they shoot and how quickly they react. Names in
brackets are the roster tables, where they differ from the level title. "Part" means section 2
splits the level.

| Rank | Faction | Levels |
|---|---|---|
| 1 | Meth addicts | Twisted Nerve (`Meth`, part), Dorms, Stolen Valor (`Meth_Apartments`, part) |
| 2 | Untrained young adults | Elephant (`Campus`), Ends of the Earth (`Beachfront`, part) |
| 3 | Cultists | Carriers of the Vine (`Farm`, part) |
| 4 | Eco terrorists | Lawmaker, Leviathan (`Rig`) |
| 5 | Street thugs | Thank You, Come Again (`Gas`), 23 Megabytes a Second (`Streamer`), Stolen Valor (part), All Gods Burn (`Bank`, part), No Reservations (`Lantern`) |
| 6 | Biker gang | Overdrive (`Throttle`), Twisted Nerve (part) |
| 7 | Mobsters | Buy Cheap, Buy Twice (`Dealer`), Hide and Seek (`Port`), Exodus (`WetMarket`) |
| 8 | Pirates | 3 Letter Triad (`Island`, part), No Good Deed (`Pier`) |
| 9 | Cartel | Greased Palms (`Importer`, part), Rust Belt (`Coyote`), Narcos, Hunger Strike (`FastFood`), Ends of the Earth (part) |
| 10 | Foreign terrorists | Neon Tomb (`Club`), Relapse (`Hospital`) |
| 11 | Private security | Sinuous Trail (`Datacenter`), Valley of the Dolls (`Valley`), Mirage at Sea (`Boat`), The Spider (`Agency`, part) |
| 12 | Military veterans | A Lethal Obsession (`Ridgeline`), Ides of March (`Penthouse`), Sins of the Father (`Hotel`), and lone agents and officers from section 2 |
| 13 | MLO | A New America (`Tower`), All Gods Burn (part), 3 Letter Triad (part) |

There is no separate PMC faction: every PMC is MLO.

The game tags the VIPs of No Reservations (`sp_lantern_vip`) and Exodus (`sp_wetmarket_VIP`) as
civilians. They are suspects, and take their level's faction.

## 2. Levels with more than one faction

| Level | Roster rows |
|---|---|
| Twisted Nerve | `sp_m_meth_rebelsreject`: biker gang. All others, including the cook and the armored man: meth addicts |
| Ends of the Earth | `sp_m_thao`, `sp_m_vinh`, `sp_m_andy`, `sp_m_diego`: young adults. `sp_m_importer_guard`: cartel |
| Greased Palms | `sp_m_jackadams` (FISA): military veterans. All others: cartel |
| The Spider | `sp_agency_brixley`: military veterans. `sp_agency_agent_a`, `_b`, `_c`: private security |
| Carriers of the Vine | `sp_f_raskin_rif` (USIA): military veterans. All others: cultists |
| Stolen Valor | `sp_m_junkie`, `sp_f_junkie`: meth addicts. Gang, lookout and Dylon Parker rows: street thugs |
| All Gods Burn | `sp_m_bankrobber_professional`: MLO. Looters and rioters: street thugs |
| 3 Letter Triad | `sp_m_ganger`, `_cowardly`, `_sneaky`: pirates. `sp_m_hired`, `sp_m_hired_pro`, `sp_island_vip`: MLO |
| Valley of the Dolls | `cv_m_valley_amos` (warrant target): no faction. All others: private security |
| Mirage at Sea | `sp_m_oligarch` (Sah'id): no faction. All others: private security |

## 3. Skill level chances

A faction has no fixed skill level. Each suspect draws one, with their faction's chances (percent).

| Faction | Untrained | Amateur | Trained | Professional | Elite |
|---|---|---|---|---|---|
| Meth addicts | 70 | 20 | 7 | 2 | 1 |
| Untrained young adults | 50 | 50 | 0 | 0 | 0 |
| Cultists | 50 | 32 | 13 | 4 | 1 |
| Eco terrorists | 30 | 45 | 18 | 6 | 1 |
| Street thugs | 25 | 45 | 22 | 6 | 2 |
| Biker gang | 15 | 45 | 28 | 10 | 2 |
| Mobsters | 10 | 25 | 45 | 17 | 3 |
| Pirates | 8 | 22 | 45 | 21 | 4 |
| Cartel | 5 | 18 | 45 | 26 | 6 |
| Foreign terrorists | 5 | 10 | 25 | 45 | 15 |
| Private security | 0 | 0 | 30 | 55 | 15 |
| Military veterans | 0 | 0 | 15 | 60 | 25 |
| MLO | 0 | 0 | 10 | 30 | 60 |

Rules to keep when tuning:

* MLO, military veterans and private security are never Untrained or Amateur.
* Untrained young adults are only ever Untrained or Amateur.
* Every other faction can draw any of the five.
* Amos Voll and Sah'id have no faction and are always Untrained.

The numbers go in `NeoAI.ini`, like the rest of the tuning.

## 4. Drugged

A modifier on one suspect, on top of faction and skill level. It should make suspects **less
rational and more erratic**. Any faction can be given a chance of it.

| Faction | Chance, percent |
|---|---|
| Meth addicts | 100 |
| Street thugs | 20 |
| Biker gang | 15 |
| All others | 0 |

Thank You, Come Again uses the street thug chance: its briefing only says they may be drugged.

### Effects

On top of the suspect's skill level: unpredictable, not simply worse.

| Effect | What it does |
|---|---|
| Swinging reactions | Each sighting, the delay is multiplied by anything from 0.5 to 2. Never under 0.17 s |
| Reckless fire | All the time, they fire as a highly stressed Untrained does, whatever their level. Somewhat shakier aim |
| Wild targets | They choose what to shoot as an Untrained does (section 5) |
| Numb to pain | A single beanbag, taser or pepper hit may not stop them. Lethal rounds kill them the same |
| Bad judgement | Shouting works less reliably; more likely to turn on you than back away |
| Rushing (rare) | Charges with whatever they hold instead of taking cover |
| Paranoia | Hearing running close by, may fire at the way in instead of waiting with the gun up |

**Reckless fire** builds on what stress does today: it lowers the chance they insist on before
firing (at full stress an Untrained's drops from 20% to 5%, an Elite's only from 43% to 34%),
makes them less willing to wait for a better aim and more likely to fire longer, and above 0.6 an
Untrained sprays through cover at where you just were. It must not be done by raising their stress
itself, which also makes surrender likelier.

**Paranoia** is the other answer to what `[brace]` already listens for: running, 12 m in the open
or half that through a wall. A kick or ram on their door sets it off too. They shoot through a
closed door, with no warning, and do not hold back for a civilian in the way. First value: half
of those who would brace shoot instead. Walking does not set it off.

## 5. Aim

The rule: the hardest difficulty is always challenging without being bullshit. An Elite hits a
fully exposed target about 99% of the time. Leaning is the counterplay to highly skilled shooters,
but attack always wins out: it buys time, not safety.

Today every level aims alike (`[accuracy] skill_aim_multiplier` is 1 for all five), aim settles
within about a second, and only walking speed counts as the target moving.

### Aim error by skill level

Each suspect draws a value once, when they appear. The gun's own spread is not affected.

| Level | Less aim error than Untrained | Against today's error |
|---|---|---|
| Untrained | none | 3 times |
| Amateur | 15 to 25% | about 2.4 times |
| Trained | 35 to 50% | about 1.7 times |
| Professional | 55 to 65% | about 1.2 times |
| Elite | 70 to 80% | about 0.75 times |

### Body parts

The part aimed at adds its own difficulty. For the head and limbs it is the same amount for every
level, added to the shooter's error in quadrature (`sqrt(shooter² + part²)`), so it is most of a
steady shooter's error and barely matters to a shaky one. Close, easy shots stay easy for anyone.

| Aimed at | With nothing built |
|---|---|
| Torso, pelvis | 1.5 times the shooter's own error |
| Arms, legs | 0.57 degrees extra |
| Head | 0.93 degrees extra |

The penalty fades as aim builds. The torso's is a multiple, not a fixed amount: a fixed amount
would hardly change a shaky shooter's torso shot, and would cost an Elite too much.

The hold-fire bar (`[fire]`) has to drop to about 15% for skilled
suspects, or they hold fire at a head at 10 m instead of shooting at it.

### Aim builds with time

* A shooter builds aim on the person they are shooting at, from nothing to full. With nothing
  built the part's penalty applies in full; fully built, none of it does. The torso included.
* Time to full: Untrained 4 s, Amateur 3, Trained 2, Professional 1.5, Elite 1.
* The aimed part moving across the shooter's view, free lean and crouching included, slows the
  build. A brisk lean halves it. Movement never stops or reverses it.
* Out of sight, the build drains over about 2 s. Another person starts from nothing.
* Firing does not reset it; recoil is handled separately.
* Switching to another body part keeps only some of it:

| Untrained | Amateur | Trained | Professional | Elite |
|---|---|---|---|---|
| 0% | 25% | 50% | 70% | 85% |

### A moving target

The sights trail a target that is moving across them. Today only walking counts, and every level
trails alike. A change of lean or a crouch counts too, both against the target and against the
shooter's own aim. Skilled shooters trail less. As a share of today's:

| Untrained | Amateur | Trained | Professional | Elite |
|---|---|---|---|---|
| 1 | 0.9 | 0.75 | 0.6 | 0.5 |

First shot at 5 m with aim built, with today's trailing and then skill's (from the aim model, not
checked in game):

| Level | A head changing lean | A body walking |
|---|---|---|
| Untrained | 3 to 3% | 10 to 10% |
| Trained | 11 to 17% | 26 to 37% |
| Elite | 40 to 76% | 64 to 95% |

### Choosing what to shoot

Chosen afresh for every attack (each single shot or new burst). The rounds of a burst stay on the
same part.

| | Untrained | Amateur | Trained | Professional | Elite |
|---|---|---|---|---|---|
| The best shot | 50% | 65% | 80% | 95% | 100% |
| The head instead | 20% | 15% | 10% | 5% | 0% |
| A limb instead | 30% | 20% | 10% | 0% | 0% |

### What this gives

A still head, one rifle round, nothing built to fully built. Worked out with the mod's aim model
and a test rifle; not checked in game.

| Level | 3 m | 5 m | 10 m |
|---|---|---|---|
| Untrained | 65 to 77% | 32 to 43% | 10 to 14% |
| Amateur | 73 to 88% | 40 to 57% | 12 to 20% |
| Trained | 83 to 97% | 50 to 78% | 16 to 34% |
| Professional | 88 to 100% | 56 to 90% | 19 to 48% |
| Elite | 91 to 100% | 61 to 98% | 22 to 66% |

A still torso in full view at 10 m, the same way:

| Untrained | Amateur | Trained | Professional | Elite |
|---|---|---|---|---|
| 38 to 59% | 49 to 72% | 70 to 89% | 85 to 96% | 97 to 99% |

Repeated attacks do the rest. At 10 m with aim built, an Elite's chance of at least one headshot
is 66% with one shot, 88% with a burst of three and 96% with three separate shots.

## 6. Reaction time

The rule: Elite on HARD gets a random reaction time hovering around the peak of human
performance, and the rest is designed down from there. About 100 ms is the practical floor (the
athletics false-start limit); a police study of firing reactions averaged about 250 ms, the
fastest about 170 ms.

Today skill level sets `[reaction] base_seconds` (0.7, 0.55, 0.45, 0.35, 0.28), but NeoAI's
trigger also waits a time that ignores skill (`[trigger]`): 0.2 to 1.9 s, one time in five up to
8 s, cut to 8 / 3.5 / 1.0 s on CASUAL / STANDARD / HARD. On HARD that wait, not skill, is what
mostly delays a suspect.

That wait goes. Skill sets the delay before firing.

| Level | Delay to decide, HARD |
|---|---|
| Untrained | 0.70 to 1.10 s |
| Amateur | 0.50 to 0.75 s |
| Trained | 0.35 to 0.55 s |
| Professional | 0.25 to 0.40 s |
| Elite | 0.18 to 0.30 s |

* Drawn afresh at each sighting.
* Raising and turning the gun take their time on top. Raising a lowered gun takes 0.3 s for
  everyone today; it goes by level: Untrained 0.5 s, Amateur 0.4, Trained 0.3, Professional 0.25,
  Elite 0.2. Difficulty does not change it.
* Turning the gun onto a target, and the unsteadiness just after it arrives, take a time set by
  the weapon alone today. Level scales both, by the same shares as the raise:

| Untrained | Amateur | Trained | Professional | Elite |
|---|---|---|---|---|
| 1.67 | 1.33 | 1 | 0.83 | 0.67 |

* Surprise still stretches the delay, up to 2.5 times, so flanking and flashing keep paying off.
* STANDARD 1.5 times the HARD delays, CASUAL 2.5 times.
* A barely visible target takes longer to notice. First value: up to 1.5 times the delay when
  only a head shows.
* A suspect already holding an angle reacts faster, also when you peek at it again. First value:
  three quarters of the delay, never under 0.17 s.

## 7. Dodging

An AI with a gun on it defends itself by moving, suspects and SWAT alike. Elite and Professional
should be hard for a human player to aim at.

* **Noticing:** only an attacker they can see, whose gun has stayed on them for their reaction
  delay (section 6).
* **Shooting comes first:** with a decent shot ready they take it. They dodge between attacks,
  and while raising the gun, reloading or facing a poor shot.
* **Which way:** duck into cover if they have it; otherwise change lean; in the open, step aside.

| Level | Chance to dodge | Pause between dodges |
|---|---|---|
| Untrained | 15% | 3.0 to 5.0 s |
| Amateur | 30% | 2.5 to 4.0 s |
| Trained | 55% | 1.5 to 2.5 s |
| Professional | 80% | 0.7 to 1.3 s |
| Elite | 95% | 0.4 to 0.9 s |

* The pause is drawn afresh each time, so it cannot be timed.
* STANDARD pauses 1.5 times as long, CASUAL 2.5 times, as for reaction.
* Every number here goes in `NeoAI.ini`.
* An officer under a Move or stack order changes lean but does not step: a step can take the
  order's place.
* Co-op: clients are not sent the lean of suspects (`docs/leaning.md`), so their shots can miss
  one who looks upright to them.

## 8. Parity

SWAT AI follow every rule suspect AI do, and get **no benefits of any kind**. This covers
everything above: skill level, aim, body parts, aim build-up, choice of target and reaction time.

The point of the mod is that the AI use all the tools there are. Where one side lacks a tool, give
it to them; do not take it from the other.

### SWAT skill level

SWAT AI are only ever Trained, Professional or Elite.

In Commander Mode an officer's stress sets it:

| Officer | Level |
|---|---|
| Content | Elite |
| Anxious | Professional |
| Crisis | Trained |

Elsewhere they draw it: Trained 30%, Professional 55%, Elite 15% (private security's chances).

### What changes from today

| Today | Change |
|---|---|
| Officers open fire at once; suspects wait (`[trigger]`) | Both get the delay for their skill level |
| Officers are always Professional (`Swat=Professional`) | As above |
| `[Wounds]` rules (AP, JHP and limb rounds) apply to suspects and civilians only | They apply to SWAT AI **and the player** too |
| Only officers crouch under fire (`CrouchUnderFire`) | Suspects crouch under fire too |
| Officers are not startled by a breach, or by a grenade from an unknown thrower | The same rule for both: only your own side's does not startle you |
| The game raises suspects' stress for gunshots and damage, not officers' | The same sources for both (section 9) |
| Officers never duck back from an angle they are working | They duck back as suspects do |

The game's own treatment of officers (damage taken, flashbangs, gas) has not been checked.

### Suspects crouching under fire

Their animations have no crouch. Free lean is made for them by bending the evaluated pose, with
the hitboxes following (`docs/leaning.md`), so a crouch should be possible the same way: hips
down, knees bent. Not tried yet.

A crouch, going down or coming up, counts as movement for the shooter's aim build-up.

## 9. Stress

One number from 0 to 1, raised by events, scaled by skill level, and calmed by time and company.
It stays one number. Three points from a pass over it:

* **The game adds its own, to suspects only.** NeoAI takes whichever is higher. From our reading
  of the game's code: a gunshot heard 0.1 and damage taken 0.5, flat, whatever the skill level,
  and officers get neither. Being aimed at (0.15 a second) is counted only when the player aims.
  NeoAI counts everything itself, with new events for being aimed at (by anyone on the other
  side) and being stunned, and stops reading the game's value. It goes on writing its own into
  the game. Suspects stay calmer under fire than today, so they give up somewhat less.
* **Drugged** needs stress to mean different things in different places: decisions to
  fire read it as 1, aim reads at least 0.45 (about 30% more error), surrender reads the real
  number.
* **Stress and aim** stay as they are. After a kick, a flashbang and a shout (calm, then after),
  a still head at 5 m with aim built: Untrained 43 to 17%, Trained 78 to 58%, Elite 98 to 97%.
  The tables in section 5 are for calm shooters.

Company calms whoever has it. Officers move as a team, so in practice they calm about three times
as fast as a lone suspect. The rule is the same for both; left as it is.

## 10. Suppression

Rounds passing close. It can double aim error, and enough of it puts a character down into a
crouch. Today every level takes it alike (2.5 m, wearing off by half in 2 s).

| Level | Reaches | Build-up, share of today's | Wears off by half in | Rounds 0.5 m away to crouch |
|---|---|---|---|---|
| Untrained | 2.5 m | 1.3 | 3 s | 2 |
| Amateur | 2.1 m | 1.1 | 2.5 s | 3 |
| Trained | 1.7 m | 1.0 | 2 s | 3 |
| Professional | 1.3 m | 0.9 | 1.5 s | 4 |
| Elite | 0.9 m | 0.85 | 1 s | 5 |

Build-up is gentler here than stress's share by level (0.5 for an Elite): together with the
shorter reach that would take 9 rounds, which is as good as never.

* **Walls:** a round counts only as far as it travels, through what it can penetrate. One hitting
  the wall beside someone still counts. Today walls are ignored.
* **Your own side:** fire past someone counts, fire from beside them does not. First value: they
  count only if at least 1 m ahead of the muzzle.
* **The player** is affected like everyone else, as Professional. Today the player's own rounds
  are not affected, and the mod never wears their suppression off; it has to.
* The same wall and own-side rules go for the stress of being shot at and for noticing the
  shooter. Those keep reaching 2.5 m.

## 11. Surrender

Today skill level alone sets the odds of giving up when caught out, and a shout is ignored with
the same chance by everyone (80% on HARD, before wounds, surprise and the like).

NeoAI makes the whole surrender decision itself, on every difficulty (today CASUAL is left to the
game). Each suspect has a will to fight, drawn once from their faction's chances. What a fallen or
surrendered friend does to them, and what they do when they refuse, is drawn each time.

| Faction | Will: very low / low / medium / high / fanatical | A friend falls: loses heart / unmoved / rallies | Refusing: stalls / backs away / turns on you |
|---|---|---|---|
| Meth addicts | 30/35/20/10/5 | 50/20/30 | 34/33/33 |
| Untrained young adults | 60/30/10/0/0 | 85/15/0 | 35/60/5 |
| Cultists | 2/3/10/25/60 | 10/60/30 | 30/5/65 |
| Eco terrorists | 10/25/40/20/5 | 60/30/10 | 60/25/15 |
| Street thugs | 25/45/22/6/2 | 70/20/10 | 30/50/20 |
| Biker gang | 5/10/25/45/15 | 20/30/50 | 20/15/65 |
| Mobsters | 10/20/45/20/5 | 55/35/10 | 60/25/15 |
| Pirates | 10/25/40/20/5 | 55/30/15 | 25/50/25 |
| Cartel | 5/10/25/45/15 | 30/50/20 | 25/20/55 |
| Foreign terrorists | 2/3/10/25/60 | 10/60/30 | 15/10/75 |
| Private security | 5/25/45/20/5 | 40/55/5 | 35/50/15 |
| Military veterans | 2/8/20/50/20 | 20/70/10 | 20/55/25 |
| MLO | 0/0/10/30/60 | 5/70/25 | 20/15/65 |

Percent. The refusal chances and the table below are for HARD; STANDARD and CASUAL are softer, by
amounts not set yet.

| Will | Ignores your first shout | An Amateur caught out gives up |
|---|---|---|
| Very low | 30 to 50% | 65 to 85% |
| Low | 50 to 70% | 55 to 75% |
| Medium | 65 to 85% | 40 to 60% |
| High | 80 to 90% | 25 to 45% |
| Fanatical | 90 to 97% | 10 to 30% |

Flashbangs, wounds, coming from behind and shouting again wear them down as they do today.

## 12. Telling suspects apart

From the extracted data and the SDK; not yet checked in game.

* A spawn point's entries (`AAISpawn` `SpawnArray[].SpawnedAI`) are `FDataTableRowHandle`s: a
  table and a row. The table gives the level. Both are needed, as row names repeat between tables
  (`Campus` and `Hotel` both have `sp_m_shooter_a`).
* The level to table list is `LevelVisualAIDataTables` in the game's `DefaultGame.ini`.
* A spawn point can offer several rows. Where they belong to different factions, match the
  character's body and head meshes against each row's `RandomCharacterMesh`.
* One pair cannot be told apart that way: `sp_f_junkie` and `sp_f_lookout` (Stolen Valor) share a
  model.

## 13. Open

All numbers are first values, to be settled by playtesting.

* Where the game draws the lines between Content, Anxious and Crisis. An officer's stress can be
  read (`ASWATCharacter::RosterCharacter->StressLevel`).
* Whether the game can leave the player incapacitated, which the limb rules need.
* Whether a bent-pose crouch holds up while a suspect walks.
* What advantages the game itself gives officers.
* Fake surrender: the game has it; what triggers it has not been looked at.
* How quickly a sidestep starts in game.
* Whether the game starts a stressed officer's mission with stress already on them, which would
  count it twice (lower skill level and more stress).
* The Sins of the Father roster has `sp_m_shooter_llp_a` and `_b`, which wear cartel models. They
  count as military veterans until seen in game.
* Which to assume when the female junkie and lookout cannot be told apart.
* What becomes of the per-archetype `[Skills]` entries for suspects once the faction decides.
* How likely Rushing, and shrugging off a less-lethal hit, are.
