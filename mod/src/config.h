// NeoAI.ini, next to the DLL. Re-read while the game runs whenever the file changes.
// The capitalised sections belong to the mod; the lowercase ones are the decision core's
// tuning (core/include/neoai/tuning.h).
#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

#include <neoai/core.h>
#include <neoai/wounds.h>

namespace mod {

struct Config {
    // [General]
    bool enabled = true;          // 0: the DLL loads but hooks nothing
    bool overlay = false;         // overlay visible at start
    int overlayKey = 0x24;        // Home
    int masterKey = 0x2D;         // Insert: turns every behaviour change off and on

    // [Features]
    bool stress = true;
    bool shareStress = true;      // write it into the game's own value, so stock reactions see it
    bool fireDiscipline = true;
    bool aimModel = true;
    bool fireModes = true;        // burst and automatic fire when the odds call for it
    bool ownTrigger = true;       // NeoAI fires for suspects and officers; the game's pulls only say at whom
    bool lean = true;             // free lean in six directions for every AI
    bool placement = true;        // AI pick spots and leans from which to watch and shoot
    bool senses = true;           // AI target and move on what they saw and heard, not on the truth
    bool melee = true;            // suspects and civilians swing only when they think it will land
    bool orders = true;           // the SWAT order menus and member keys (docs/design.md, "SWAT orders")
    bool movement = true;         // AI go no faster than the player can, and hold fire while running
    bool yield = true;            // out of doorways, the player's way and lines of fire
    bool crouchUnderFire = true;  // get down when rounds come close
    bool dodge = true;            // suspects and officers get out from under a gun that is on them
    bool civilians = true;        // civilians act on what they have seen and heard (needs senses)
    bool company = true;          // others of their side about calm them and lift their morale
    bool defiance = true;         // who gives up, and what they do instead, is NeoAI's to decide
    bool hiding = true;           // suspects may use the game's hiding spots, and nobody stays in one
    bool drugged = true;          // some suspects are, and act it ([drugged])
    bool ambush = true;           // suspects who hear a fight go and lie in wait (needs senses)
    bool brace = true;            // suspects who hear running close by make ready for it (needs senses)
    bool doorPull = true;         // a hold of the use key opens or peeks a door towards you
    bool aiDoorPull = true;       // the AI can too: officers on orders, suspects as they see fit
    bool blockedDoors = true;     // an AI pulls or kicks a door somebody holds shut
    bool kickStun = true;         // a door kicked open stuns whoever it hits
    bool ownTraps = true;         // suspects do not set off the traps on their own doors
    bool officerAmmo = true;      // officers' reloads use up what they carry
    bool ammoTypes = true;        // AI go on loading the type of ammunition they have in the gun
    bool officerHealth = true;    // officers have a suspect's health
    bool officerStuns = true;     // what stops a suspect without killing stops officers too
    bool officerLasers = true;    // officers follow your infrared laser as they do your visible one
    bool vipHunt = true;          // suspects come for a VIP under escort (docs/design-vip.md; needs senses),
                                  // who cannot be carried instead
    bool escortSpeed = true;      // escorting somebody slows nobody down

    // [Doors] (docs/design-doors.md)
    float doorHoldSeconds = 0.45f;   // how long a hold is; the game's own for Check Lock
    float doorTapSeconds = 0.25f;    // the longest from one tap up to the next down that makes a
                                     // double tap, which checks the lock
    bool doorStepBack = true;        // you step out of the leaf's way; false: it opens as far
                                     // as there is room for

    // [Orders]: open the command menu for one SWAT member. Defaults F8..F11.
    std::array<int, 4> memberKeys{0x77, 0x78, 0x79, 0x7A};
    bool codenameVoice = true;  // a member's key: the player says their codename, not the team's
    // The flash of an order to one officer, linear red green blue; empty: as the game has it.
    std::optional<std::array<float, 3>> individualColour = std::array<float, 3>{1.0f, 0.905f, 0.091f};
    bool loudMusic = true;        // loud music round an AI covers other sounds (music.h)
    bool threatChoice = true;     // which enemy in view to take on is NeoAI's, not the nearest
    bool search = true;           // suspects who lose their enemy may go looking
    bool g3a3LowReady = false;    // AI obey the player G3A3's extra wall distance
    bool lowReadyByLength = true;  // the player's weapons are lowered by their own length
    // Your own aim. The game puts nothing on the player's for stress, injury or posture; on,
    // yours suffers what theirs does.
    bool playerPenalties = false;
    bool playerLeanFix = true;  // no shaking at the end of a free lean, and no casing cuts one short
    // Suspect tactics (docs/design-tactics.md); all three need Senses.
    bool coverFire = true;        // fire through cover at where they sensed someone
    bool tactics = true;          // push, hold, give ground, take doors, stay together
    bool throwables = true;       // grenades and launchers a suspect carries, used by choice
    // Wounds (docs/design.md, "Wounds"): these change your own rounds too.
    bool wounds = true;           // the third round to flesh kills, hollow points kill sooner
    bool battleRifleLimbs = true; // battle rifle rounds hurt limbs as they do the torso
    bool incapArrest = true;      // somebody incapacitated counts as arrested for the score
    bool chargeHits = true;       // a C2 charge hurts whoever stands in the open behind the door
    bool chargeHitsCivilians = true;  // ...civilians its own blast missed among them

    // [Wounds]: the numbers of the above.
    neoai::wounds::Rules woundRules;
    neoai::wounds::Limbs limbs;
    bool incapArrestNeedsCuffs = true;  // false: counted as soon as they are down

    // [Suspects]: how the above is carried out, so that each part the game may not allow
    // (docs/TESTING.md, the P1-P8 probes) can be turned off on its own.
    bool suspectCoverCap = false;  // the game's 4.5 damage cap through cover, stock when true
    bool useActivities = true;     // movement by the game's own move activity; false: a plain order
    bool vetoStockMoves = true;    // no stock combat move is picked while NeoAI is moving them
    bool kickActivity = true;      // the game's kick-door activity; false: just open
    bool launchers = true;         // fire a launcher a suspect carries
    bool roomMoves = true;         // plan by rooms and doors; false: straight at the spot

    // [RandomFire]: the levels where suspects who know of nobody fire at random round them (aimless.h).
    std::vector<std::string> randomFireLevels{"Elephant", "No Good Deed", "Neon Tomb",
                                              "Relapse",  "No Reservations", "Mirage at Sea"};

    // [Officers] (docs/design.md, "SWAT officers").
    bool fallInSecures = false;    // falling in, they restrain and collect as in the game
    bool officerCoverFire = true;  // officers fire through thin cover at whom they had just seen
    bool followAmmo = true;        // you change the type of ammunition, they change to its like
    bool followUps = true;         // what follows from an order stays with whoever got it
    bool waitForTeam = true;       // a Move and Clear: nobody goes in until all ordered are stacked
    bool stackBehind = true;       // sent to a door where others stack, they take a free place
    bool moveThroughDoorways = true;  // Move To looked through an open doorway goes beyond it
    bool searchPassesOver = true;     // a search leaves alone what officers cannot deal with
    bool grenadesDeeper = true;       // thrown through a door, grenades go into the room (breachthrow.h)

    // [Breach]: who may get through a locked door, by archetype.
    std::vector<std::string> kickers{       // kicks it
        "Suspect_Tactical",     "Suspect_Terrorist",       "Suspect_Professional", "Suspect_ActiveShooter",
        "Suspect_RoamingShooter", "Suspect_Sentry",        "Suspect_Common",       "Suspect_Irrational",
        "Suspect_Twitchy",      "Suspect_Noncompliant",    "Suspect_Sneaky",       "Suspect_Disguised",
        "Ridgeline_Suspect_Gerard", "Club_Suspect_Bomber", "Gas_Suspect_ActiveShooter",
        "Default_Suspect_ActiveShooter"};
    std::vector<std::string> shooters{      // shoots the lock out, when they carry a shotgun
        "Suspect_Tactical", "Suspect_Terrorist", "Suspect_Professional", "Suspect_Common", "Suspect_Irrational"};
    std::vector<std::string> civilianKickers{"Civilian_Noncompliant"};  // ...kicks it to get away

    // [Grenades]: soldiers and terrorists the game arms without one (kit.h).
    float grenadeChance = 0.15f;  // of each carrying one; 0 gives none
    std::string grenadeItem = "Grenade_Flashbang_V2";
    std::vector<std::string> grenadeRows{  // entries of the game's mission rosters
        "sp_m_mlo", "sp_m_mlo_guard", "sp_blacksentinel", "sp_blacksentinel_guard",             // A New America
        "sp_m_hired", "sp_m_hired_pro",                                                         // 3 Letter Triad
        "sp_m_bankrobber_professional",                                                         // All Gods Burn
        "sp_m_penthouse_rif", "sp_m_penthouse_smg", "sp_m_penthouse_pistol", "sp_m_penthouse_lmg",  // Ides of March
        "sp_m_club_01", "sp_m_club_02", "sp_m_club_03", "sp_m_club_03_Zahir",                   // Neon Tomb
        "sp_hospital_attackers", "sp_hospital_sneaky", "sp_hospital_elites"};                  // Relapse

    // [Launchers]: now and then a soldier carries one, always with a pistol (kit.h).
    float launcherChance = 0.05f;  // of each soldier; 0 gives none
    int launcherMax = 1;           // in one mission
    bool launcherKeepsLongGun = false;
    std::string launcherItem = "Launcher_M320_Bang";
    std::string sidearmItem = "Secondary_G19_V2";  // for one who has no pistol
    std::vector<std::string> launcherRows{
        "sp_m_mlo", "sp_m_mlo_guard", "sp_blacksentinel", "sp_blacksentinel_guard",  // A New America
        "sp_m_hired", "sp_m_hired_pro",                                              // 3 Letter Triad
        "sp_m_bankrobber_professional",                                              // All Gods Burn
        "sp_m_penthouse_rif", "sp_m_penthouse_smg", "sp_m_penthouse_pistol", "sp_m_penthouse_lmg"};  // Ides of March

    // [Mod]
    float overlayRange = 4000.0f;      // cm
    int overlayMaxAgents = 8;
    float sightRange = 6000.0f;        // cm
    float sightHalfAngle = 75.0f;      // degrees
    float lostSightSeconds = 1.0f;     // unseen this long before the stock AI is denied a target

    std::string defianceLevel = "auto";  // the difficulty defiance plays to; auto: the game's
    int traceBudget = 200;             // line traces NeoAI may spend in one frame
    int decisionsPerFrame = 4;         // engagement decisions in one frame

    // [Lean]: how the bodies of suspects and civilians are bent (SWAT use the player's own
    // animation). The defaults were set against what the player animation does.
    float leanSideDegrees = 15;    // of the spine, at a full side lean
    float leanSideShift = 28;      // cm the hips go the same way
    float leanSideStep = 28;       // cm the foot on that side steps out
    float leanSideDrop = 10;       // cm the hips sink with it
    float leanHeadLevel = 0.2f;    // share of the bend the neck takes back
    float leanDownDrop = 22;       // cm the hips sink at a full down lean
    float leanDownHunch = 12;      // degrees
    float leanUpRise = 8;          // cm, up on the toes
    float leanUpStretch = 6;       // degrees
    bool crouchAnimation = true;   // suspects crouch in the game's animation; false: bent, by these
    float crouchDrop = 36;         // cm the hips sink when crouched
    float crouchHunch = 14;        // degrees
    float crouchSeconds = 0.35f;   // to get down or up
    float leanSpeed = 130;         // lean units per second; a full side lean is 40

    // [Placement]
    float peekRange = 3500.0f;      // cm: threats further off are not peeked at
    float peekSearch = 400.0f;      // cm a suspect goes for a better spot
    float civilianSearch = 150.0f;  // ...a civilian, never towards the threat
    float swatStep = 100.0f;        // ...SWAT, only while engaging someone in view; 0 = lean only
    int peekTraces = 60;            // line traces per frame for choosing spots and leans
    bool beforeContact = true;      // suspects who have heard something, or wait, set up on a way in

    // [Debug]
    bool log = false;                  // neoai.log gets everything, not only what is not working
    bool trace = false;                // log hook events and every AI shot
    bool survey = false;               // log every AI's raw game state periodically
    bool shotLog = false;              // one record per AI round: odds, conditions, what it hit
    bool stage = false;                // test staging from stage.cmd (scripts/tests); not for play
    bool sensesLog = false;            // log every change the senses make and what is heard
    std::string leanTest;              // a direction or "cycle": AI just lean, to look at
    std::string leanTestRole;          // suspect, civilian, swat; empty = all
};

enum class WeaponKind { Pistol, Smg, Rifle, Shotgun, Lmg, Sniper, LessLethal, Pdw, BattleRifle };

// A recoil block for a weapon the game gives none, in the same terms as the game's own.
struct Recoil {
    std::vector<neoai::AimOffset> pattern;  // kick of each round in degrees, repeating
    float firstShot = 1.0f;                 // FirstShotRecoil
    float ads = 1.0f;                       // ADSRecoilMultiplier
    float growthPitch = 0, growthYaw = 0;   // RecoilMultiplierPitch / Yaw
    float returnShare = 0, returnSpeed = 0;  // RecoilReturnPercentage / InterpSpeed
    bool dropYaw = true;                    // as the game does for assault rifles
    bool replace = false;                   // take the place of recoil the game does give,
};                                          // in the weapon too, so its player feels it

void ConfigInit(const std::wstring& path);
// Returns true when the file changed and was read again. Game thread only.
bool ConfigPoll();
// Counts the times it has been read: what was worked out from it is worked out again.
int ConfigReads();
const Config& Cfg();
// The folder NeoAI.ini is in, with a trailing backslash.
const std::wstring& ConfigFolder();

// Whether the archetype is on one of the [Breach] lists.
bool Listed(const std::vector<std::string>& list, const std::string& archetype);

// From [Skills]: the archetype's own entry, else the role's default. For civilians, the player
// and the suspects of levels NeoAI does not know; the rest get theirs from identity.h.
neoai::Skill SkillFor(const std::string& archetype, neoai::Role role);
// Fill-ins for what the game leaves unset on a weapon, by its short name ("M249"): a weight
// in kg from [WeaponWeight] (0 = none), a recoil block from [WeaponRecoil.<name>].
float WeightFor(const std::string& weapon);
const Recoil* RecoilFor(const std::string& weapon);
// What a weapon's own numbers do not say, from [WeaponClass], else built-in per kind.
neoai::WeaponProfile WeaponDefaults(WeaponKind kind);

}  // namespace mod
