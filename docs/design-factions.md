# Suspect factions and difficulty

Design for "the AI's difficulty isn't tuned properly" (`TODO`). In progress as of 2026-12-30;
**nothing here is implemented yet**.

The factions below are our own grouping. The game's faction tags and mission briefings were tried
first and do not give usable factions.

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

Proposed effects, not yet agreed: slower and less predictable reactions, shakier aim, worse
judgement of their chances, less willing to surrender.

## 5. Aim and reaction time

Today skill level changes reaction time (`[reaction] base_seconds`: 0.7, 0.55, 0.45, 0.35, 0.28)
and how well a shooter judges their chance (`[perception] band`), among other decisions. It does
not change true aim: `[accuracy] skill_aim_multiplier` is 1 for all five.

To design: aim for each skill level, then reaction time for each.

Reaction times stay humanly possible. About 100 ms is the practical floor (the athletics
false-start limit); a police study of firing reactions averaged about 250 ms, the fastest about
170 ms.

## 6. Telling suspects apart

From the extracted data and the SDK; not yet checked in game.

* A spawn point's entries (`AAISpawn` `SpawnArray[].SpawnedAI`) are `FDataTableRowHandle`s: a
  table and a row. The table gives the level. Both are needed, as row names repeat between tables
  (`Campus` and `Hotel` both have `sp_m_shooter_a`).
* The level to table list is `LevelVisualAIDataTables` in the game's `DefaultGame.ini`.
* A spawn point can offer several rows. Where they belong to different factions, match the
  character's body and head meshes against each row's `RandomCharacterMesh`.
* One pair cannot be told apart that way: `sp_f_junkie` and `sp_f_lookout` (Stolen Valor) share a
  model.

## 7. Open

* The Sins of the Father roster has `sp_m_shooter_llp_a` and `_b`, which wear cartel models. They
  count as military veterans until seen in game.
* Which to assume when the female junkie and lookout cannot be told apart.
* What becomes of the per-archetype `[Skills]` entries for suspects once the faction decides.
* The Drugged effects, and aim and reaction time per skill level.
