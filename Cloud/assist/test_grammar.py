"""The grammar's table test: python test_grammar.py (no AWS, no dependencies)."""
import os
import sys

os.environ["ASSIST_WAKE_NAME"] = "Daisy"      # before the import: the grammar reads it once
import grammar  # noqa: E402

MODES = ["random", "panic", "party", "fun", "cars", "voice", "dice"]

# (what the speech-to-text returned, the intent expected; None = not a command for the button, goes to the assistant)
CASES = [
    # modes by name
    ("party mode", {"kind": "mode", "mode": "party"}),
    ("Party mode.", {"kind": "mode", "mode": "party"}),
    ("switch to party", {"kind": "mode", "mode": "party"}),
    ("switch to party mode please", {"kind": "mode", "mode": "party"}),
    ("change to car mode", {"kind": "mode", "mode": "cars"}),
    ("go to cars", {"kind": "mode", "mode": "cars"}),
    ("formula one mode", {"kind": "mode", "mode": "cars"}),
    ("set it to panic mode", {"kind": "mode", "mode": "panic"}),
    ("panic", {"kind": "mode", "mode": "panic"}),
    ("Daisy Panic, fun mode", {"kind": "mode", "mode": "fun"}),
    ("hey daisy, random please", {"kind": "mode", "mode": "random"}),
    ("random", {"kind": "mode", "mode": "random"}),
    ("surprise me", {"kind": "mode", "mode": "random"}),
    ("voice mode", {"kind": "mode", "mode": "voice"}),
    ("dice mode", {"kind": "mode", "mode": "dice"}),
    ("dice", {"kind": "mode", "mode": "dice"}),
    ("I want fun mode", {"kind": "mode", "mode": "fun"}),
    ("can you put it in party mode", {"kind": "mode", "mode": "party"}),
    # next / query
    ("next mode", {"kind": "next"}),
    ("next", {"kind": "next"}),
    ("change mode", {"kind": "next"}),
    ("what mode is it", {"kind": "query"}),
    ("which mode am I in?", {"kind": "query"}),
    # party toggle
    ("party on", {"kind": "party", "on": True}),
    ("start the party", {"kind": "party", "on": True}),
    ("party off", {"kind": "party", "on": False}),
    ("stop the party", {"kind": "party", "on": False}),
    # stop
    ("stop", {"kind": "stop"}),
    ("be quiet", {"kind": "stop"}),
    ("shut up", {"kind": "stop"}),
    # dice
    ("roll the dice", {"kind": "dice", "count": 0, "roll": True}),
    ("roll two dice", {"kind": "dice", "count": 2, "roll": True}),
    ("Rolls 3 dice.", {"kind": "dice", "count": 3, "roll": True}),
    ("Rolled 2 dice", {"kind": "dice", "count": 2, "roll": True}),
    ("Hearty mode", {"kind": "mode", "mode": "party"}),
    ("switch to manic mode", {"kind": "mode", "mode": "panic"}),
    ("run mode", None),
    ("roll", {"kind": "dice", "count": 0, "roll": True}),
    ("three dice", {"kind": "dice", "count": 3, "roll": False}),
    ("2 dice", {"kind": "dice", "count": 2, "roll": False}),
    ("one die", {"kind": "dice", "count": 1, "roll": False}),
    # not for the button: these go to the assistant
    ("turn the party lights on", None),
    ("play some car music", None),
    ("what's the weather like", None),
    ("tell me a joke", None),
    ("I had a panic attack about the cars on the motorway yesterday", None),
    ("panic stations everyone the party is at six", None),
    ("what is a car", None),
    ("how many dice are in a backgammon set", None),
    ("roll over", None),
    ("turn the music up", None),
    ("turn the volume up", {"kind": "volume", "step": 1}),
    ("is the random number generator fair", None),
    ("", None),
    ("daisy", None),
]


VOLUME_CASES = [
    ("louder", {"kind": "volume", "level": 6}),
    ("Louder please.", {"kind": "volume", "level": 6}),
    ("a bit louder", {"kind": "volume", "level": 6}),
    ("a lot louder", {"kind": "volume", "level": 7}),
    ("much louder", {"kind": "volume", "level": 7}),
    ("make it louder", {"kind": "volume", "level": 6}),
    ("turn it up", {"kind": "volume", "level": 6}),
    ("turn up the volume", {"kind": "volume", "level": 6}),
    ("volume up", {"kind": "volume", "level": 6}),
    ("you're too quiet", {"kind": "volume", "level": 6}),
    ("I can't hear you", {"kind": "volume", "level": 6}),
    ("quieter", {"kind": "volume", "level": 4}),
    ("a little quieter", {"kind": "volume", "level": 4}),
    ("turn it down", {"kind": "volume", "level": 4}),
    ("volume down", {"kind": "volume", "level": 4}),
    ("too loud", {"kind": "volume", "level": 4}),
    ("not so loud", {"kind": "volume", "level": 4}),
    ("Daisy Panic, turn the volume down", {"kind": "volume", "level": 4}),
    ("volume seven", {"kind": "volume", "level": 7}),
    ("volume 3", {"kind": "volume", "level": 3}),
    ("set the volume to eight", {"kind": "volume", "level": 8}),
    ("turn the volume to two", {"kind": "volume", "level": 2}),
    ("volume 60 percent", {"kind": "volume", "level": 6}),
    ("volume ten out of ten", {"kind": "volume", "level": 10}),
    ("maximum volume", {"kind": "volume", "level": 10}),
    ("full volume", {"kind": "volume", "level": 10}),
    ("volume to max", {"kind": "volume", "level": 10}),
    ("minimum volume", {"kind": "volume", "level": 1}),
    ("what's the volume", {"kind": "volume", "query": True}),
    ("how loud are you", {"kind": "volume", "query": True}),
    # still stop, or the house's
    ("quiet", {"kind": "stop"}),
    ("be quiet", {"kind": "stop"}),
    ("turn the music up", None),
    ("turn the TV volume down", None),
    ("make the kitchen speaker louder", None),
    ("how loud is a jet engine", None),
]


def main():
    CASES.extend([
        # moods
        ("be a grumpy waiter", {"kind": "mood", "mood": "waiter"}),
        ("Be a teenager with attitude.", {"kind": "mood", "mood": "teenager"}),
        ("talk like a teenager", {"kind": "mood", "mood": "teenager"}),
        ("act like Marvin the Paranoid Android", {"kind": "mood", "mood": "marvin"}),
        ("be marvin", {"kind": "mood", "mood": "marvin"}),
        ("be a super excitable person", {"kind": "mood", "mood": "excitable"}),
        ("be yourself", {"kind": "mood", "mood": "butler"}),
        ("back to normal", {"kind": "mood", "mood": "butler"}),
        ("teenager mood", {"kind": "mood", "mood": "teenager"}),
        ("grumpy waiter mode", {"kind": "mood", "mood": "waiter"}),
        ("random mood", {"kind": "mood", "mood": "random"}),
        ("be a pirate", {"kind": "mood", "mood": "a pirate"}),
        ("talk like a Shakespearean actor", {"kind": "mood", "mood": "a shakespearean actor"}),
        # not moods
        ("be quiet", {"kind": "stop"}),
        ("go to cars", {"kind": "mode", "mode": "cars"}),
        ("switch to party", {"kind": "mode", "mode": "party"}),
        ("be a dear and turn the lights off", None),
        ("mood", None),
    ])
    fails = 0
    for text, want in CASES:
        got = grammar.match(text, MODES, "random")
        if got != want:
            fails += 1
            print(f"FAIL  {text!r}: got {got}, wanted {want}")
    # volume, with the device saying it is at level 5 now
    for text, want in VOLUME_CASES:
        got = grammar.match(text, MODES, "random", 5)
        if got != want:
            fails += 1
            print(f"FAIL  {text!r} (volume 5): got {got}, wanted {want}")
    total = len(CASES) + len(VOLUME_CASES)
    # the replies
    assert grammar.reply_for({"kind": "mode", "mode": "cars"}, MODES) == ("Car mode.", True)
    assert grammar.reply_for({"kind": "mode", "mode": "random"}, MODES) == ("Random.", True)
    assert grammar.reply_for({"kind": "next"}, MODES, "random") == ("Panic mode.", True)
    assert grammar.reply_for({"kind": "next"}, MODES, "voice") == ("Dice mode.", True)
    assert grammar.reply_for({"kind": "next"}, MODES, "dice") == ("Random.", True)
    assert grammar.reply_for({"kind": "next"}, MODES, "cars") == ("Voice mode.", True)
    assert grammar.reply_for({"kind": "query"}, MODES, "party") == ("Party mode.", True)
    assert grammar.reply_for({"kind": "dice", "count": 2, "roll": False}, MODES) == ("Two dice.", True)
    assert grammar.reply_for({"kind": "dice", "count": 0, "roll": True}, MODES) == ("", False)
    assert grammar.reply_for({"kind": "stop"}, MODES) == ("", False)
    assert grammar.reply_for({"kind": "mood", "mood": "waiter"}, MODES) == ("What now? I have other tables, you know.", True)
    assert grammar.reply_for({"kind": "mood", "mood": "a pirate"}, MODES) == ("Right. A pirate it is.", True)
    assert grammar.reply_for({"kind": "volume", "level": 6}, MODES, volume=5) == ("Volume six.", True)
    assert grammar.reply_for({"kind": "volume", "level": 10}, MODES, volume=10) == ("That's as loud as I go.", True)
    assert grammar.reply_for({"kind": "volume", "level": 1}, MODES, volume=1) == ("That's as quiet as I go.", True)
    assert grammar.reply_for({"kind": "volume", "query": True}, MODES, volume=3) == ("Volume three.", True)
    assert grammar.reply_for({"kind": "volume", "step": 1}, MODES) == ("Louder.", True)
    assert grammar.reply_for({"kind": "volume", "step": -1}, MODES) == ("Quieter.", True)
    print(f"{total - fails} of {total} phrases as expected" + ("" if not fails else f", {fails} FAILED"))
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
