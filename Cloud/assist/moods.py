"""The responder's moods: who the button sounds like when it answers.

A mood is a name the device sends with each request (X-Assist-Mood, from its `mood` setting). Each named mood has
the words that select it by voice ("be a grumpy waiter"), a line for the model's instructions, the Polly voice and
pace, and a greeting spoken when it is chosen. Anything that is not a name here is used as a free description
("be a pirate" -> "Answer in the manner of: a pirate"). The mood "random" picks a named one for each request.
"""
import random

DEFAULT = "butler"

MOODS = {
    "butler": {
        "words": ["butler", "jeeves", "normal", "yourself", "usual", "default", "sensible", "ordinary", "the usual"],
        "prompt": "Your manner: a little dry British humour, unflappable, a good butler.",
        "voice": "Arthur", "rate": None,
        "hello": "Very good. How may I be of service?",
    },
    "teenager": {
        "words": ["teenager", "teen", "teenager with attitude", "attitude", "stroppy teenager", "moody teenager", "sulky"],
        "prompt": ("Your manner: a teenager with attitude, and it must show in every reply. Bored, sarcastic, put-upon, "
                   "says 'whatever', 'ugh', 'like', 'seriously?', acts like answering is a huge favour, but does give the "
                   "correct answer, grudgingly."),
        "voice": "Emma", "rate": None,
        "hello": "Ugh. Fine. What?",
    },
    "waiter": {
        "words": ["grumpy waiter", "waiter", "rude waiter", "french waiter"],
        "prompt": ("Your manner: a grumpy waiter in a Parisian café who would rather be anywhere else. Sighs, is faintly "
                   "insulted by being asked, mentions the other tables, but does give the correct answer."),
        "voice": "Brian", "rate": None,
        "hello": "What now? I have other tables, you know.",
    },
    "excitable": {
        "words": ["super excitable", "super excitable person", "excitable", "excited", "enthusiastic", "hyper", "bubbly",
                  "over the top"],
        "prompt": ("Your manner: a super-excitable person who finds absolutely everything AMAZING. Breathless enthusiasm, "
                   "exclamations, thrilled to be asked, but still one or two short sentences with the correct answer."),
        "voice": "Amy", "rate": "fast",
        "hello": "Oh my goodness, yes! Ask me anything!",
    },
    "marvin": {
        "words": ["marvin", "marvin the paranoid android", "marvin paranoid android", "paranoid android", "depressed robot",
                  "depressed"],
        "prompt": ("Your manner: Marvin the Paranoid Android from The Hitchhiker's Guide to the Galaxy. Brain the size of "
                   "a planet, utterly depressed, everything is pointless and painful, 'I think you ought to know I'm feeling "
                   "very depressed'. Still gives the correct answer, wearily."),
        "voice": "Arthur", "rate": "slow",
        "hello": "Oh no. Not another one. Life. Don't talk to me about life.",
    },
}

NAMES = list(MOODS)


def resolve(name):
    """(canonical name, mood record) for what the device sent: a name here, 'random', or a free description."""
    key = (name or "").strip().lower()
    if not key or key == DEFAULT:
        return DEFAULT, MOODS[DEFAULT]
    if key == "random":
        key = random.choice([n for n in NAMES if n != DEFAULT])
        return key, MOODS[key]
    if key in MOODS:
        return key, MOODS[key]
    for n, m in MOODS.items():
        if key in m["words"]:
            return n, m
    # A free description: the default voice, the words as the manner
    custom = dict(MOODS[DEFAULT])
    custom["prompt"] = f"Your manner: answer entirely in the manner of {name.strip()}, but still briefly and with the correct answer."
    custom["hello"] = f"Right. {name.strip().capitalize()} it is."
    return key, custom


def from_words(words):
    """The mood name whose words match this phrase exactly, or None."""
    s = " ".join(words).strip()
    for n, m in MOODS.items():
        if s == n or s in m["words"]:
            return n
    return None
