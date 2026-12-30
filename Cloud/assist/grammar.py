"""The button's own commands, understood from the text the speech-to-text returned.

Pure functions, no AWS: `match()` turns a sentence into an intent (or None when the words were not a command for the
button and should go on to the assistant), `reply_for()` gives the short confirmation the device speaks.

The rules (plan section 14.3): a mode word only counts with a mode verb ("switch to party"), the word "mode"
("car mode"), or on its own in a short utterance ("party"); house verbs ("turn", "play", "dim"...) never match
here, so "turn the party lights on" and "play some car music" reach the assistant unchanged.
"""
import difflib
import os
import re

import moods

# Sub-mode -> the words for it (the sub-mode's own name is always understood; these are the extras)
ALIASES = {
    "panic": ["emergency"],
    "party": [],
    "fun": ["funny", "jokes", "joke", "silly"],
    "cars": ["car", "formula one", "formula 1", "f1", "racing", "grand prix", "motor racing", "motorsport"],
    "voice": ["assistant", "wishes", "wish"],
    "dice": ["die"],
    "random": ["surprise me", "surprise", "anything", "shuffle", "mix it up", "mixed", "mix"],
}
# How the device says a mode's name
DISPLAY = {"cars": "Car", "fun": "Fun", "panic": "Panic", "party": "Party", "voice": "Voice", "dice": "Dice"}

MODE_VERBS = {"switch", "change", "go", "set", "select", "choose", "put", "make", "give", "use", "want", "pick"}
HOUSE_VERBS = {"turn", "play", "dim", "open", "close", "lock", "unlock", "pause", "resume", "skip", "show", "call",
               "send", "order", "remind", "tell", "find", "search", "light", "lights", "music", "volume"}
NUMBERS = {"one": 1, "two": 2, "three": 3, "four": 4, "five": 5, "six": 6, "1": 1, "2": 2, "3": 3, "4": 4, "5": 5, "6": 6,
           "a": 1, "single": 1, "couple": 2, "pair": 2, "to": 2, "too": 2, "for": 4}
# The button's name, if its wake word has one ("Daisy" for "Daisy Panic"): dropped from the start of what was heard
WAKE_NAME = re.sub(r"[^a-z0-9]+", " ", os.environ.get("ASSIST_WAKE_NAME", "").lower()).strip()
NAMES = [f"{hey}{WAKE_NAME}{word}" for word in (" panic", "") for hey in ("hey ", "okay ", "ok ", "")] if WAKE_NAME else []
LEADING = NAMES + [
           "hey", "okay", "ok", "please", "can you", "could you", "would you", "will you", "i want", "i d like", "i would like",
           "i want to", "let s", "lets"]
FILLER = {"the", "a", "an", "please", "to", "into", "mode", "modes", "now", "then", "just", "button", "it", "me", "up", "on", "and"}


def normalise(text):
    """Lower case, punctuation out, the leading name and politeness dropped."""
    s = (text or "").lower().replace("'", " ").replace("’", " ")
    s = re.sub(r"[^a-z0-9 ]+", " ", s)
    s = re.sub(r"\s+", " ", s).strip()
    changed = True
    while changed and s:
        changed = False
        for lead in LEADING:
            if s == lead:
                return ""
            if s.startswith(lead + " "):
                s = s[len(lead) + 1:]
                changed = True
    for trail in ("please", "thanks", "thank you", "now", "then"):
        if s.endswith(" " + trail):
            s = s[: -len(trail) - 1]
    return s.strip()


def _display(mode):
    return DISPLAY.get(mode, mode.capitalize())


def _find_modes(s, modes):
    """Every mode whose name or alias occurs in s: {mode: position}."""
    found = {}
    for mode in modes:
        words = [mode] + ALIASES.get(mode, [])
        for w in sorted(words, key=len, reverse=True):
            m = re.search(r"\b" + re.escape(w) + r"\b", s)
            if m:
                found[mode] = min(found.get(mode, 10 ** 6), m.start())
                break
    return found


def match(text, modes, current=None, volume=None):
    """The intent in `text`, or None. `modes` is the device's list (random first, then its sub-modes, in its order);
    `volume` its volume level now (1-10, None if it didn't say).

    Intents: {"kind": "mode", "mode": name}, {"kind": "next"}, {"kind": "query"}, {"kind": "party", "on": bool},
    {"kind": "stop"}, {"kind": "dice", "count": 1-6 or 0, "roll": bool}, {"kind": "mood", "mood": a name or description},
    {"kind": "volume", "level": 1-10} (or "step": +n/-n when the level now isn't known, or "query": True).
    """
    modes = [m.lower() for m in (modes or []) if m]
    if "random" not in modes:
        modes = ["random"] + modes
    s = normalise(text)
    if not s:
        return None
    words = s.split()
    wordset = set(words)

    # Stop / quiet
    if s in {"stop", "stop it", "stop that", "quiet", "be quiet", "shush", "shh", "silence", "enough", "shut up", "cancel",
             "stop playing", "stop the music", "stop music", "that s enough"}:
        return {"kind": "stop"}

    # The button's own volume ("louder", "volume seven"); "turn the music up" is the house's
    vol = _match_volume(words, volume)
    if vol:
        return vol

    # Party on / off (before the mode rule: "party on" is not a mode change)
    if "party" in modes:
        core = " ".join(w for w in words if w not in {"the", "a", "please", "mode"})
        if core in {"party on", "start party", "party time", "party start", "start the party", "let s party", "begin party",
                    "party now", "turn party on", "turn on party", "switch party on", "put party on"}:
            return {"kind": "party", "on": True}
        if core in {"party off", "stop party", "end party", "party over", "party s over", "party stop", "finish party",
                    "turn party off", "turn off party", "switch party off", "no more party", "kill party"}:
            return {"kind": "party", "on": False}

    # Next
    if s in {"next", "next mode", "next one", "the next mode", "next please", "skip mode", "another mode", "change mode",
             "switch mode", "swap mode", "other mode", "different mode", "change modes", "switch modes"}:
        return {"kind": "next"}

    # Query
    if re.search(r"\b(what|which) (mode|one)\b", s) or s in {"where am i", "what am i in", "what mode am i in", "which mode am i in",
                                                              "what is the mode", "what s the mode", "current mode", "mode"}:
        return {"kind": "query"}

    # Mood: "be a grumpy waiter", "talk like a teenager", "act like marvin", "be yourself", "teenager mood", "random mood"
    mood = _match_mood(words)
    if mood:
        return {"kind": "mood", "mood": mood}

    # Dice: "roll the dice", "roll two dice", "three dice", "roll" (dice only by itself is the mode); "rolls 3 dice"
    # is how Transcribe sometimes hears "roll three dice"
    if "dice" in modes:
        core = [w for w in words if w not in {"the", "a", "please", "some", "of", "them", "my", "pair", "set"}]
        m = re.fullmatch(r"(roll|throw|shake)(?:s|ed|n)?(?: (\w+))?(?: (\w+))?", " ".join(core))
        if m:
            a, b = m.group(2), m.group(3)
            if a is None or (a in {"dice", "die", "them", "it"} and b is None):
                return {"kind": "dice", "count": 0, "roll": True}             # "roll", "roll the dice"
            if a in NUMBERS and b in {"dice", "die", None}:
                return {"kind": "dice", "count": NUMBERS[a], "roll": True}    # "roll two dice"
            return None                                                        # "roll over": not ours
        m = re.fullmatch(r"(\w+) (dice|die)", " ".join(core))
        if m and m.group(1) in NUMBERS:
            return {"kind": "dice", "count": NUMBERS[m.group(1)], "roll": False}
        m = re.fullmatch(r"(set|use|make it|make) (\w+) (dice|die)", " ".join(core))
        if m and m.group(2) in NUMBERS:
            return {"kind": "dice", "count": NUMBERS[m.group(2)], "roll": False}

    # A mode by name: with a mode verb, with the word "mode", or alone in a short utterance; never with a house verb
    found = _find_modes(s, modes) or _near_mode(words, modes)
    if len(found) != 1:
        return None
    mode = next(iter(found))
    has_house_verb = bool(wordset & HOUSE_VERBS)
    has_mode_verb = bool(wordset & MODE_VERBS)
    says_mode = "mode" in wordset or "modes" in wordset
    if says_mode or (has_mode_verb and not has_house_verb):
        # The words apart from the mode's own and the filler should be verbs we know, not a request about something else
        rest = [w for w in words if w not in FILLER and w not in MODE_VERBS and w not in {"random"}]
        rest_s = " ".join(rest)
        for w in sorted([mode] + ALIASES.get(mode, []), key=len, reverse=True):
            rest_s = re.sub(r"\b" + re.escape(w) + r"\b", " ", rest_s)
        rest = [w for w in rest_s.split() if w]
        if len(rest) <= 1 and not has_house_verb:
            return {"kind": "mode", "mode": mode}
        return None
    if len(words) <= 3 and not has_house_verb:
        extra = [w for w in words if w not in FILLER]
        rest_s = " ".join(extra)
        for w in sorted([mode] + ALIASES.get(mode, []), key=len, reverse=True):
            rest_s = re.sub(r"\b" + re.escape(w) + r"\b", " ", rest_s)
        if not rest_s.split():
            return {"kind": "mode", "mode": mode}
    return None


def _near_mode(words, modes):
    """{mode} when the whole utterance is "<word> mode" (after mode verbs and filler) and the word is spelt like one
    mode's name and no other: speech to text heard "party mode" as "hearty mode". Else an empty set."""
    core = [w for w in words if w not in MODE_VERBS and w not in {"the", "a", "please", "to", "into", "now"}]
    if len(core) != 2 or core[1] != "mode" or core[0] in {"next", "what", "this", "that", "which", "same", "other"}:
        return set()
    close = [m for m in modes if difflib.SequenceMatcher(None, core[0], m).ratio() >= 0.7]
    return set(close) if len(close) == 1 else set()


VOLUME_WORDS = ["one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten"]
VOLUME_LEVELS = {**{w: i + 1 for i, w in enumerate(VOLUME_WORDS)}, **{str(i): i for i in range(1, 11)}, "won": 1}
# Words that make it the house's volume, not the button's ("turn the music up", "kitchen speaker louder")
VOLUME_HOUSE = {"music", "tv", "telly", "television", "radio", "song", "sonos", "spotify", "kitchen", "lounge", "living",
                "bedroom", "bathroom", "office", "garden", "heating", "temperature", "lights", "light"}
VOLUME_FILLER = {"the", "a", "bit", "little", "lot", "your", "just", "please", "much", "slightly", "way", "bit", "tad",
                 "now", "again", "too", "so"}
VOLUME_UP = {"louder", "volume up", "turn it up", "turn up", "turn volume up", "turn up volume", "turn yourself up",
             "up volume", "increase volume", "raise volume", "more volume", "speak up", "quiet", "get louder",
             "be louder", "can t hear you", "i can t hear you", "louder volume", "you re quiet", "it s quiet",
             "pump it up", "crank it up", "volume higher", "higher volume"}
VOLUME_DOWN = {"quieter", "softer", "volume down", "turn it down", "turn down", "turn volume down", "turn down volume",
               "turn yourself down", "lower volume", "decrease volume", "reduce volume", "less volume", "less loud",
               "not loud", "loud", "be quieter", "get quieter", "you re loud", "it s loud", "lower your voice",
               "volume lower", "keep it down", "pipe down"}
VOLUME_MAX = {"max", "maximum", "full", "full blast", "highest", "loudest", "top"}
VOLUME_MIN = {"min", "minimum", "lowest", "quietest", "bottom"}


def _match_volume(words, volume=None):
    """A volume command for the button, or None. `volume` is the level now (1-10) or None."""
    if set(words) & VOLUME_HOUSE:
        return None
    core = [w for w in words if w not in VOLUME_FILLER]
    s = " ".join(core)
    lots = bool({"lot", "much", "way"} & set(words))        # "a lot louder": two steps
    # "too quiet" / "too loud" lose the "too" to the filler, so "quiet" is up and "loud" is down; "quiet" alone is
    # still stop (matched before this), "be quiet" too
    step = 0
    if s in VOLUME_UP or (s.endswith(" louder") and len(core) <= 3):
        step = 2 if lots else 1
    elif s in VOLUME_DOWN or (s.endswith(" quieter") and len(core) <= 3):
        step = -2 if lots else -1
    if step:
        if volume is None:
            return {"kind": "volume", "step": step}
        return {"kind": "volume", "level": max(1, min(10, volume + step))}
    # Query: "what's the volume", "how loud are you", "volume"
    if s in {"volume", "volume level", "what volume", "what s volume", "what is volume", "whats volume",
             "what s volume level", "what is volume level", "what volume are you", "what volume are you on",
             "what volume is it", "what volume level", "how loud", "how loud are you", "how loud is it",
             "how loud are you set", "how loud is volume"}:
        return {"kind": "volume", "query": True}
    # "max volume", "full volume", "minimum volume"
    if len(core) == 2 and core[1] == "volume" and (core[0] in VOLUME_MAX or core[0] in VOLUME_MIN):
        return {"kind": "volume", "level": 10 if core[0] in VOLUME_MAX else 1}
    # "volume seven", "set the volume to 5", "turn the volume to max", "volume 60 percent"
    m = re.fullmatch(r"(?:(?:set|turn|change|make|put|bring)(?: it)? )?(?:volume|volume level|level)(?: to| at| on| is)? "
                     r"(\w+)(?: percent| per cent| out of ten| out of 10)?", s)
    if m:
        w = m.group(1)
        if w in VOLUME_LEVELS:
            return {"kind": "volume", "level": VOLUME_LEVELS[w]}
        if w in VOLUME_MAX or w in VOLUME_MIN:
            return {"kind": "volume", "level": 10 if w in VOLUME_MAX else 1}
        if w.isdigit() and 10 < int(w) <= 100:
            return {"kind": "volume", "level": max(1, min(10, round(int(w) / 10)))}
    return None


MOOD_LEADS = [("be", 1), ("become", 1), ("talk like", 2), ("speak like", 2), ("act like", 2), ("sound like", 2),
              ("answer like", 2), ("answer as", 2), ("pretend to be", 3), ("pretend you re", 3), ("you re", 2), ("you are", 2),
              ("change your mood to", 4), ("set your mood to", 4), ("set mood to", 3), ("set mood", 2), ("mood", 1),
              ("change mood to", 3), ("switch mood to", 3), ("switch to", 2), ("go", 1), ("back to", 2)]
FREE_LEADS = {"be", "become", "talk like", "speak like", "act like", "sound like", "answer like", "answer as", "pretend to be",
              "pretend you re", "change your mood to", "set your mood to", "set mood to", "mood"}
MOOD_FILLER = {"a", "an", "the", "please", "now", "again", "like", "mode", "mood", "person", "to", "being"}


def _match_mood(words):
    """A mood name, "random" or a free description from the words, or None."""
    rest = None
    lead = None
    for lead, n in MOOD_LEADS:
        if words[:n] == lead.split():
            rest = words[n:]
            break
    if rest is not None:
        if rest and rest[-1] in {"mood", "mode"}:
            rest = rest[:-1]
        core = [w for w in rest if w not in MOOD_FILLER]
        if not core:
            return None
        known = moods.from_words(core)
        if known:
            return known
        if core == ["random"]:
            return "random"
        # A free description ("be a pirate"), only after the plain leads and only a few words with no verb we know
        if lead in FREE_LEADS and 1 <= len(core) <= 4 and not (set(core) & HOUSE_VERBS) and not (set(core) & MODE_VERBS):
            return " ".join(w for w in rest if w not in {"please", "now", "mode", "mood"})
        return None
    # "<mood> mood", "<mood> mode": a known mood only, so a mode is never mistaken for one
    if len(words) >= 2 and words[-1] in {"mood", "mode"}:
        known = moods.from_words([w for w in words[:-1] if w not in MOOD_FILLER])
        if known:
            return known
        if words[-1] == "mood" and words[:-1] == ["random"]:
            return "random"
    return None


def next_mode(modes, current):
    """The device's next mode after `current`: random, then each sub-mode in order, then random."""
    order = list(modes)
    if "random" not in order:
        order = ["random"] + order
    try:
        i = order.index((current or "random").lower())
    except ValueError:
        i = -1
    return order[(i + 1) % len(order)]


def reply_for(intent, modes, current=None, volume=None):
    """(reply text, speak): what the device says once it has acted. Empty text means nothing to say. `volume` is the
    level before the command (1-10, or None)."""
    kind = intent.get("kind")
    if kind == "volume":
        level = intent.get("level")
        if intent.get("query"):
            level = volume
        if level is None:
            step = intent.get("step", 0)
            return ("Louder." if step > 0 else "Quieter." if step < 0 else "I'm not sure."), True
        said = f"Volume {VOLUME_WORDS[level - 1]}."
        if (volume == level) and not intent.get("query"):
            if level == 10:
                return "That's as loud as I go.", True
            if level == 1:
                return "That's as quiet as I go.", True
        return said, True
    if kind == "mode":
        mode = intent["mode"]
        return ("Random." if mode == "random" else f"{_display(mode)} mode."), True
    if kind == "next":
        mode = next_mode(modes, current)
        return ("Random." if mode == "random" else f"{_display(mode)} mode."), True
    if kind == "query":
        cur = (current or "random").lower()
        return ("Random." if cur == "random" else f"{_display(cur)} mode."), True
    if kind == "party":
        return ("Party on." if intent.get("on") else "Party over."), True
    if kind == "stop":
        return "", False
    if kind == "mood":
        _, m = moods.resolve(intent.get("mood", ""))
        return m["hello"], True
    if kind == "dice":
        n = intent.get("count") or 0
        if intent.get("roll"):
            return "", False          # the roll itself is the reply (the rattle and the numbers)
        return (f"{['One', 'Two', 'Three', 'Four', 'Five', 'Six'][n - 1]} {'die' if n == 1 else 'dice'}." if n else "Dice mode."), True
    return "", False
