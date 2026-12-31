"""What the game does to a free lean, worked out from its code (docs/leaning.md, "The game's own lean").
Usage: python -I lean_model.py     Exits 1 if the fixes do not come out as they should.

The player: the camera's easing (4B40800) runs once for every sweep for room and once for the frame's
view; the first-person animation copies it in between, which is what is drawn. An officer: the stock
tick cuts the lean to the room beside the chest on every second frame. A suspect: bent only on the
frames the engine evaluates the animation, which further off is not every one."""
import math
import random
import sys

EASE, FULL, RATE = 8.0, 40.0, 150.0


def player(held, fixed, fps, wander=0.15, seconds=10):
    """Full free lean in the open: the largest and the usual change a frame of the drawn height, cm."""
    random.seed(4)
    z, drawn = 0.0, []
    for _ in range(int(fps * seconds)):
        a = min(EASE * max(random.gauss(1, wander), 0.3) / fps, 1)
        if held:
            z -= z * a  # LeanRight's sweep: the quick lean is still 0
        z += ((-FULL / 2 if held and not fixed else 0) - z) * a  # Lean's: it is the whole lean
        drawn.append(z)
        z -= z * a  # the view's own
    drawn = drawn[2 * fps:]
    steps = sorted(abs(p - q) for p, q in zip(drawn, drawn[1:]))
    return sum(drawn) / len(drawn), steps[len(steps) // 2], steps[-1]


def officer(wall, stock, fps=60, seconds=5):
    """NeoAI holding a full lean `wall` cm from a wall: how much the chest moves a frame, cm."""
    share, chest, out = 0.0, 0.0, []
    curve = (0, 0, 0.37, 0.85, 1)  # kLeftShare in mod/src/lean.cpp
    for f in range(int(fps * seconds)):
        lean, room = FULL, max(wall - 5 - chest, 0)
        if stock and f % 2 and room < 2 * FULL:
            lean = min(max(room - FULL, 0), FULL)
        share += (lean / FULL - share) * min(EASE / fps, 1)
        at = min(share, 1) * 4
        i = min(int(at), 3)
        chest = 49 * (curve[i] + (curve[i + 1] - curve[i]) * (at - i))
        out.append(chest)
    out = out[2 * fps:]
    return sum(abs(p - q) for p, q in zip(out, out[1:])) / (len(out) - 1)



THRESHOLDS = (0.0035, 0.0005)  # set by 4EC0FB0: how large on screen for a pose every frame, every second


def rate(metres, fov=90, radius=120):
    """Every how many frames the engine evaluates a body that far off (2DE6FE0), 16:9."""
    size = (0.5 * 16 / 9 / math.tan(math.radians(fov / 2)) * radius / (metres * 100)) ** 2
    return next((i + 1 for i, least in enumerate(THRESHOLDS) if size > least), len(THRESHOLDS) + 1)


def suspect(metres, fixed, fps, seconds=20):
    """NeoAI holding a suspect in a full lean: the share of frames they are drawn upright on."""
    random.seed(4)
    throttled, last, upright, frames = False, -1.0, 0, int(fps * seconds)
    for f in range(frames):
        clock = int(f / fps / 0.015625) * 0.015625  # GetTickCount64
        ours = clock - last >= 0.016                # NeoAI's own frame, which has the throttle off
        early = random.random() < 0.5               # ...before the character's tick or after it
        if ours and early:
            throttled = False
        throttled = not fixed                       # the character's tick: 4EC0FB0
        if ours and not early:
            throttled = False
        if ours:
            last = clock
        if throttled and f % rate(metres):
            upright += 1                            # worked out between two poses: no bend
        else:
            throttled = False                       # evaluated: bent, and the throttle off again
    return upright / frames


def main():
    ok = True
    for fps in (35, 60, 100):
        for name, held, fixed in (("let go", 0, 0), ("held, the game's", 1, 0), ("held, fixed", 1, 1)):
            height, usual, worst = player(held, fixed, fps)
            print(f"player  {fps:3} fps  {name:17} view {height:5.1f} cm, moves {usual:.2f} a frame, at most {worst:.2f}")
            ok &= worst > 0.2 if held and not fixed else worst == 0
    for wall in (60, 80, 100, 130):
        was, now = officer(wall, True), officer(wall, False)
        print(f"officer {wall:3} cm from a wall: chest moves {was:.1f} cm a frame, left alone {now:.1f}")
        ok &= now < 0.01 and was > now
    for metres in (10, 25, 60):
        for fps in (60, 100):
            was, now = suspect(metres, False, fps), suspect(metres, True, fps)
            print(f"suspect {metres:3} m off, {fps:3} fps: posed every {rate(metres)}, drawn upright on {was:.0%} of frames, fixed {now:.0%}")
            ok &= now == 0 and (was > 0.1 if rate(metres) > 1 else was == 0)
    print("as expected" if ok else "NOT as expected")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
