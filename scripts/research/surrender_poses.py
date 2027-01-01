"""How the game's give-up animations handle the gun, by their poses: whether it is laid down or tossed, how
long the fake ones pass for the real ones, and when a hand that goes for a sidearm can be seen.

mod/src/handover.cpp has these figures as constants. Exit code 1 when one of them no longer holds.

  tools/pyvenv/Scripts/python.exe -I scripts/research/surrender_poses.py [research/poses/surrender.json]

The poses come from the paks (research/ is never committed): extract the animations named below, their
skeleton, Engine/ and ReadyOrNot/ReadyOrNot.uproject and Engine/Plugins/Animation/ACLPlugin/
ACLPlugin.uplugin into one folder, then

  AnimPose <that folder> <usmap> SKL_RoN_Player_Master_Shared <out.json> 240 <animation>...
"""
import json
import math
import sys

# Animation: when it lets go of the gun (the notify of its montage).
TOSSED = {
    "tp_comply_down_rifle_start_01": 0.282,
    "tp_comply_down_rifle_start_02": 0.477,
    "tp_comply_down_rifle_start_03": 0.453,
    "tp_comply_dn_pistol_start_1": 0.363,
    "tp_comply_dn_pistol_start_2": 0.279,
    "tp_comply_dn_pistol_start_3": 0.486,
}
# ...and for those that lay it down: the fake that goes with it, until when the two are taken for one
# another, where the fake is entered, when its gun is up, and how far apart (cm) the poses may be.
LAID = {
    "GEN_Comp_Drop_A_002_AndrewW_Entry": (6.349, "GEN_Comp_DropFake_A_003_fast", 3.2, 3.05, 3.604, 15),
    "GEN_Comp_Drop_B_003_JoshS_Entry": (2.550, "GEN_Comp_DropFake_B_002_AndrewE", 1.9, 2.45, 3.023, 25),
}
REACHES = ("tp_surrender_exit_fake_1", "tp_surrender_exit_fake_2", "tp_surrender_exit_fake_3")
SEEN = 0.25        # s: from here anybody can see the hand go...
RISES = 0.15       # ...and the gun come back up
IN_HAND = 0.701    # the sidearm is in it
BONES = ("Pelvis", "spine_3", "head", "hand_RI", "hand_LE", "foot_RI", "foot_LE")


def at(clip, seconds, bone):
    poses = clip["poses"]
    frame = min(max(seconds / clip["seconds"] * len(poses), 0), len(poses) - 1.001)
    low = int(frame)
    a, b = poses[low][bone], poses[min(low + 1, len(poses) - 1)][bone]
    return [a[i] + (b[i] - a[i]) * (frame - low) for i in range(3)]


def speed(clip, seconds, bone, over=0.05):
    a, b = max(seconds - over / 2, 0), min(seconds + over / 2, clip["seconds"])
    return math.dist(at(clip, a, bone), at(clip, b, bone)) / (b - a)


def apart(one, other, seconds):
    """Root mean square distance of the bones, the hips on top of each other and turned to fit best."""
    def posed(clip):
        hips = at(clip, seconds, "Pelvis")
        where = {bone: at(clip, seconds, bone) for bone in BONES}
        return [(p[0] - hips[0], p[1] - hips[1], p[2]) for p in where.values()]

    a, b = posed(one), posed(other)
    best = math.inf
    for yaw in range(-60, 61, 5):
        c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
        total = sum(math.dist(p, (q[0] * c - q[1] * s, q[0] * s + q[1] * c, q[2])) ** 2 for p, q in zip(a, b))
        best = min(best, math.sqrt(total / len(BONES)))
    return best


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "research/poses/surrender.json"
    with open(path, encoding="utf-8") as file:
        clips = json.load(file)
    failed = 0

    def check(holds, text):
        nonlocal failed
        failed += not holds
        print(f"{'ok  ' if holds else 'FAIL'} {text}")

    for name, lets_go in TOSSED.items():
        gun = at(clips[name], lets_go, "weapon_right")[2]
        pace = speed(clips[name], lets_go, "weapon_right")
        check(lets_go < 0.5 and gun > 40, f"{name}: let go of at {lets_go:.2f} s, {gun:.0f} cm up, at {pace:.0f} cm/s")
    for name, (lets_go, fake, same_until, enter, ready, limit) in LAID.items():
        gun = at(clips[name], lets_go, "weapon_right")[2]
        pace = speed(clips[name], lets_go, "weapon_right")
        check(gun < 20 and pace < 100, f"{name}: laid down at {lets_go:.2f} s, {gun:.0f} cm up, at {pace:.0f} cm/s")
        worst = max(apart(clips[name], clips[fake], step / 10) for step in range(int(same_until * 10) + 1))
        check(worst <= limit, f"  {fake}: no more than {worst:.0f} cm from it until {same_until:.1f} s")
        rise = at(clips[fake], ready, "hand_RI")[2] - at(clips[fake], enter, "hand_RI")[2]
        moved = math.dist(at(clips[fake], enter, "hand_RI"), at(clips[fake], enter + RISES, "hand_RI"))
        check(7 <= moved <= 20, f"  ...its hand has moved {moved:.0f} cm {RISES:.2f} s after {enter:.2f}")
        check(rise > 20, f"  ...and its hand comes up {rise:.0f} cm between {enter:.2f} and {ready:.2f} s")
    for name in REACHES:
        start = at(clips[name], 0, "hand_RI")
        moved = math.dist(start, at(clips[name], SEEN, "hand_RI"))
        down = start[2] - at(clips[name], IN_HAND, "hand_RI")[2]
        check(8 <= moved <= 20, f"{name}: the hand has moved {moved:.0f} cm at {SEEN:.2f} s")
        check(down > 10, f"  ...and is {down:.0f} cm lower when it has the gun, at {IN_HAND:.2f} s")
    print("all as documented" if not failed else f"{failed} no longer hold")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
