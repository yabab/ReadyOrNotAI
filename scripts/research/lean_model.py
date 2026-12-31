"""What the game does to a free lean, worked out from its code (docs/leaning.md, "The game's own lean").
Usage: python -I lean_model.py     Exits 1 if the fixes do not come out as they should.

The player: the camera's easing (4B40800) runs once for every sweep for room and once for the frame's
view; the first-person animation copies it in between, which is what is drawn. An officer: the stock
tick cuts the lean to the room beside the chest on every second frame."""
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
    print("as expected" if ok else "NOT as expected")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
