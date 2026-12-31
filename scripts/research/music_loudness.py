"""How loud the music in the levels is, near it and further off: FMOD plays the game's own banks into nothing.

Usage (tools/pyvenv python; the game is only read, not started, and nothing is heard or written):
    python -I music_loudness.py            loudness of each at 5, 10, 20 and 40 m, some seconds
    python -I music_loudness.py --check    also exit 1 unless what mod/src/music.cpp relies on holds: the two
                                           it knows are louder than the rest by a clear margin 10 and 20 m
                                           off, and their switches silence them
    --game <folder>                        the game's folder; else env RON_GAME, else Steam's usual one

Loudness is the mean power over the first minute (the hard rock takes twenty seconds to get going), dB below
full scale, with every other setting of the sound as the bank has it: good to compare them, not to say how
loud the game is. Three are only heard with the game's area setting (AmbSwitch) right: the loudest of those
is given. Findings: docs/stock-ai/music.md.
"""
import argparse
import ctypes as C
import math
import os
import sys

STEAM = r"C:\Program Files (x86)\Steam\steamapps\common\Ready Or Not"
VERSION = 0x00020310  # FMOD Studio 2.03.10, as shipped
OUTPUT_NONE = 4       # FMOD_OUTPUTTYPE_NOSOUND_NRT: mixes as fast as it is asked to
RATE, BLOCK = 48000, 1024
SECONDS = 60
METRES = (5, 10, 20, 40)
MARGIN = 5.0          # dB the two are to be above any other
SILENT = -80.0

CLUB = "event:/Levels/Club/Diagetic Music/Updated/Club Music Speakers Big"
ROCK = "event:/Levels/DLC 05/Throttle/Throttle Hard Rock"
# (bank, event, (nearest, furthest) where the level sets its own). The first two are the ones the mod knows.
LOUD = [("Club", CLUB, (5, 120)), ("Throttle", ROCK, None)]
REST = [
    ("Valley Level", "event:/Levels/Valley/Valley Pop Song", None),
    ("Valley Level", "event:/Levels/Valley/Valley Interior Dance Song", None),
    ("WetMarket", "event:/Levels/DLC 05/WetMarket/WetMarket SP Amb/WetMarket_amb_car_mariachi_music_SP", None),
    ("WetMarket", "event:/Levels/DLC 05/WetMarket/WetMarket_amb_chinese_rap_music", None),
    ("Dealer Level", "event:/Levels/Dealer/Dealer Garage Rock", None),
    ("Meth Apartments", "event:/Levels/Meth Apartments/Edgeware Muffle Music", None),
    ("Streamer Level", "event:/Levels/Streamer/Streamer Streamer Song", None),
    ("Pier", "event:/Levels/Pier/Attractions/Pier Attr Carousel Music", None),
    ("Pier", "event:/Levels/Pier/Attractions/Pier Attr Alien Cups Music", None),
    ("Fast Food", "event:/Levels/Fast Food/Fast Food Van Music", None),
    ("Narcos", "event:/Levels/Narcos/Narcos Stereo Music", None),
    ("Tower", "event:/Levels/Tower/Tower Piano Wedding SP", None),
]
BY_AREA = [
    ("Fast Food", "event:/Levels/Fast Food/FastFood Restaurant Song", None),
    ("Agency", "event:/Levels/Agency/Agency Store Song", None),
    ("Gas Level", "event:/Levels/Gas/Gas Jukebox", None),
]
AREAS = range(6)


class Vector(C.Structure):
    _fields_ = [("x", C.c_float), ("y", C.c_float), ("z", C.c_float)]


class Place(C.Structure):
    _fields_ = [("position", Vector), ("velocity", Vector), ("forward", Vector), ("up", Vector)]


class Meter(C.Structure):
    _fields_ = [("samples", C.c_int), ("peak", C.c_float * 32), ("rms", C.c_float * 32), ("channels", C.c_short)]


def ok(result, what):
    if result:
        raise RuntimeError("%s: FMOD error %d" % (what, result))


class Player:
    def __init__(self, game):
        libraries = os.path.join(game, "ReadyOrNot", "Plugins", "FMODStudio", "Binaries", "Win64")
        self.banks_at = os.path.join(game, "ReadyOrNot", "Content", "FMOD", "Desktop")
        os.add_dll_directory(libraries)
        self.core = C.CDLL(os.path.join(libraries, "fmod.dll"))
        self.studio = C.CDLL(os.path.join(libraries, "fmodstudio.dll"))
        self.system, self.low, self.meter = C.c_void_p(), C.c_void_p(), C.c_void_p()
        ok(self.studio.FMOD_Studio_System_Create(C.byref(self.system), VERSION), "create")
        ok(self.studio.FMOD_Studio_System_GetCoreSystem(self.system, C.byref(self.low)), "core")
        ok(self.core.FMOD_System_SetOutput(self.low, OUTPUT_NONE), "output")
        ok(self.core.FMOD_System_SetSoftwareFormat(self.low, RATE, 3, 0), "format")
        plugin = C.c_uint()
        ok(self.core.FMOD_System_LoadPlugin(self.low, os.path.join(libraries, "resonanceaudio.dll").encode(),
                                            C.byref(plugin), 0), "resonance plugin")
        # Synchronous, mixing when updated.
        ok(self.studio.FMOD_Studio_System_Initialize(self.system, 512, C.c_uint(0x4 | 0x10), C.c_uint(0x1 | 0x2),
                                                     None), "initialize")
        self.loaded = set()
        for name in ("Master.strings", "Master"):
            self.bank(name)
        group = C.c_void_p()
        ok(self.core.FMOD_System_GetMasterChannelGroup(self.low, C.byref(group)), "master group")
        ok(self.core.FMOD_ChannelGroup_GetDSP(group, -1, C.byref(self.meter)), "master meter")
        ok(self.core.FMOD_DSP_SetMeteringEnabled(self.meter, 0, 1), "metering")
        here = self.place(0, 1)
        ok(self.studio.FMOD_Studio_System_SetListenerAttributes(self.system, 0, C.byref(here), None), "listener")

    @staticmethod
    def place(metres, facing):
        return Place(Vector(0, 0, metres), Vector(0, 0, 0), Vector(0, 0, facing), Vector(0, 1, 0))

    def bank(self, name):
        if name in self.loaded:
            return
        bank = C.c_void_p()
        path = os.path.join(self.banks_at, name + ".bank").encode()
        ok(self.studio.FMOD_Studio_System_LoadBankFile(self.system, path, 0, C.byref(bank)), name)
        if not name.startswith("Master"):
            self.studio.FMOD_Studio_Bank_LoadSampleData(bank)
            self.update(30)
        self.loaded.add(name)

    def update(self, times=1):
        for _ in range(times):
            ok(self.studio.FMOD_Studio_System_Update(self.system), "update")

    def dial(self, name, value):
        ok(self.studio.FMOD_Studio_System_SetParameterByName(self.system, name.encode(), C.c_float(value), 1), name)

    def loudness(self, bank, event, reach, metres, paused=False):
        self.bank(bank)
        made, sound = C.c_void_p(), C.c_void_p()
        ok(self.studio.FMOD_Studio_System_GetEvent(self.system, event.encode(), C.byref(made)), event)
        ok(self.studio.FMOD_Studio_EventDescription_CreateInstance(made, C.byref(sound)), event)
        there = self.place(metres, -1)
        self.studio.FMOD_Studio_EventInstance_Set3DAttributes(sound, C.byref(there))
        for which, value in zip((3, 4), reach or ()):  # its own nearest and furthest
            self.studio.FMOD_Studio_EventInstance_SetProperty(sound, which, C.c_float(value))
        self.studio.FMOD_Studio_EventInstance_Start(sound)
        self.studio.FMOD_Studio_EventInstance_SetPaused(sound, 1 if paused else 0)
        power = blocks = 0
        for step in range(SECONDS * RATE // BLOCK):
            self.update()
            meter = Meter()
            self.core.FMOD_DSP_GetMeteringInfo(self.meter, None, C.byref(meter))
            if step < 15:
                continue  # it is still coming in
            channels = max(meter.channels, 1)
            power += sum(meter.rms[c] ** 2 for c in range(channels)) / channels
            blocks += 1
        self.studio.FMOD_Studio_EventInstance_Stop(sound, 1)
        self.studio.FMOD_Studio_EventInstance_Release(sound)
        self.update(60)
        mean = power / max(blocks, 1)
        return 10 * math.log10(mean) if mean > 1e-12 else -120.0


def main():
    arguments = argparse.ArgumentParser()
    arguments.add_argument("--check", action="store_true")
    arguments.add_argument("--game", default=os.environ.get("RON_GAME", STEAM))
    given = arguments.parse_args()
    player = Player(given.game)
    print("%-42s" % "" + "".join("%6d m" % m for m in METRES))
    table = {}

    def show(event):
        print("%-42s" % event.rsplit("/", 1)[1] + "".join("%8.0f" % level for level in table[event]), flush=True)

    for bank, event, reach in LOUD + REST:
        table[event] = [player.loudness(bank, event, reach, m) for m in METRES]
        show(event)
    player.dial("DiegeticMusicController", 1)
    for bank, event, reach in BY_AREA:
        table[event] = [-120.0] * len(METRES)
        for area in AREAS:
            player.dial("AmbSwitch", area)
            here = [player.loudness(bank, event, reach, m) for m in METRES]
            table[event] = [max(pair) for pair in zip(table[event], here)]
        show(event)
    player.dial("MasterZackVolume", 0)
    club_off = player.loudness(*LOUD[0], 5)
    player.dial("MasterZackVolume", 1)
    club_on = player.loudness(*LOUD[0], 5)
    rock_off = player.loudness(*LOUD[1], 5, paused=True)
    print("switched off: the club %.0f, the hard rock %.0f; the club on again %.0f" % (club_off, rock_off, club_on))

    wrong = []
    for metres in (10, 20):
        column = METRES.index(metres)
        least = min(table[event][column] for _, event, _ in LOUD)
        name, most = max(((event, table[event][column]) for _, event, _ in REST + BY_AREA), key=lambda one: one[1])
        print("at %d m: the two at least %.0f, the next %.0f (%s)" % (metres, least, most, name.rsplit("/", 1)[1]))
        if least < most + MARGIN:
            wrong.append("at %d m the two are not %.0f dB above the rest" % (metres, MARGIN))
    if club_off > SILENT or rock_off > SILENT or club_on < SILENT:
        wrong.append("a switch does not do what it did")
    for line in wrong:
        print("WRONG: " + line)
    return 1 if given.check and wrong else 0


if __name__ == "__main__":
    sys.exit(main())
