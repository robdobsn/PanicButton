"""The texts the wake word model is trained on: ways of saying the wake word (a name and "Panic"), and what is not it.

Set NAME to the name your button answers to, and the lists under it to match: how to spell it as it sounds, and words
that sound like it. Then make the clips and train (README.md).

The negatives are of three kinds: near misses (the same sounds in other words, each word on its own, the word
with another word), the button's own commands and questions people ask it, and everyday sentences so the model
hears plenty of ordinary speech. Every voice says all of the positives and a share of the negatives.
"""

NAME = "Daisy"                  # an example
AS_IT_SOUNDS = "Dayzee"
SOUND_ALIKES = ("crazy", "lazy", "maisie", "hazy")      # lower case; train.py counts texts with these as near misses

# Spellings that make the synthesisers say the word the ways people do
POSITIVE_TEXTS = [
    f"{NAME} Panic",
    f"{NAME}, panic",
    f"{NAME} panic!",
    f"{NAME}. Panic.",
    f"{AS_IT_SOUNDS} panic",
    f"{NAME} Pannick",
]

NEAR_MISSES = [
    f"{NAME}", "Panic", f"{NAME}'s", "panicking", "panicked", f"{NAME} picnic", "crazy panic", f"{NAME} Patrick", f"{NAME} manic",
    f"{NAME}'s panicking again", "don't panic", f"{NAME}, come here", f"{NAME} is here", "a loose panel", f"{NAME}'s bike",
    f"{NAME} pancake", f"{NAME} Pan", "the panic button", f"{NAME}'s pants", "Maisie panic", f"{NAME} fanatic", f"{NAME} Titanic",
    f"{NAME}, be quiet", "Nancy, panic", f"{NAME}, pick one", "loose panic", f"{NAME}'s painting", f"{NAME} and Annie",
    f"{NAME} and Dan", f"{NAME} Pam", "a mechanic", "Hispanic", "organic", f"{NAME}, Nick", f"{NAME}, Pat", f"{NAME}'s panic attack",
    "no need to panic", "panic stations", f"{NAME}, Jane", f"{NAME} loves pancakes", "daisies", f"{NAME} Pan is back",
    "a panoramic view", f"{NAME}, Ben", f"{NAME}, Nan", f"{NAME}, pack it", f"{NAME}'s magic", f"{NAME}, Patty", "pick a panel",
    f"{NAME} Pawlik", "lose the panic", f"{NAME}, panicking?", f"{NAME}'s manic Monday", f"{NAME}, pan it", f"{NAME}, Dad",
    f"{NAME}, Mum", f"oh {NAME}", f"{NAME}, please", f"{NAME}, stop", f"where's {NAME}", f"{NAME}, tea's ready", "panic at the disco",
    f"{NAME} Pancho", f"{NAME} and Nick", f"{NAME}'s attic", f"{NAME}, static", "loosen it", f"{NAME}'s granite",
]

BUTTON_PHRASES = [
    "next mode", "party on", "party mode", "roll two dice", "roll the dice", "stop", "voice mode", "dice mode",
    "what's the capital of France", "turn the lights off", "be a grumpy waiter", "talk like a teenager", "be yourself",
    "random mood", "what time is it", "tell me a joke", "how far is the moon", "who wrote Hamlet", "what is seven times eight",
    "play the jingle", "lights on", "goodnight", "how are you", "what's the weather like", "set a timer for ten minutes",
    "what day is it today", "how many legs has a spider", "what's the tallest mountain", "spell necessary", "sing me a song",
    "be quiet", "louder please", "say that again", "never mind", "thank you", "cancel", "help", "yes", "no", "okay",
]

EVERYDAY = [
    "Could you pass the salt please", "I'll be back in about an hour", "The train was late again this morning",
    "Did anyone feed the cat", "It's going to rain later, take a coat", "We need milk, bread and eggs",
    "Turn left at the second set of lights", "The meeting has moved to Thursday", "I can't find my keys anywhere",
    "That film was much better than I expected", "Have you seen the news today", "Dinner will be ready at seven",
    "The printer is out of paper again", "She's just gone to the shops", "Let's go for a walk after lunch",
    "My phone battery is nearly dead", "What time does the match start", "The garden needs watering",
    "He said he'd call back this afternoon", "I think the oven is still on", "Can you hear that noise",
    "Put the kettle on would you", "The dog wants to go out", "Where did you put the remote", "It's freezing in here",
    "I've got a dentist appointment at three", "Don't forget to lock the back door", "We're out of coffee",
    "The kids are upstairs doing homework", "I'll send you the link later", "That's the third time this week",
    "Pass me the screwdriver", "The bin men come on Tuesdays", "Is the wifi down again", "Happy birthday to you",
    "Hello, how can I help", "Sorry, I didn't catch that", "Good morning everyone", "See you tomorrow then",
    "One two three four five six seven eight nine ten", "The quick brown fox jumps over the lazy dog",
    "Please leave a message after the tone", "Mind the gap between the train and the platform",
    "This is the BBC news at six o'clock", "And now the weather for the week ahead", "Welcome back to the show",
    "Ladies and gentlemen, please take your seats", "In other news, the council has approved the plan",
    "She sells sea shells on the sea shore", "How much wood would a woodchuck chuck", "Peter Piper picked a peck",
    "Red lorry, yellow lorry", "I scream, you scream, we all scream for ice cream", "Round the rugged rock",
    "Can we talk about the budget tomorrow", "The battery is at twenty percent", "Someone's at the door",
    "I'll have the soup and then the fish", "Table for two please", "Is this seat taken", "The bill, please",
    "Turn it up a bit", "Turn it down a bit", "What's for tea", "Who's playing tonight", "Mum, where's my bag",
    "Dad, can you drive me", "Grandma's coming on Sunday", "The baby's finally asleep", "Shh, keep it down",
    "Right, let's get started", "Any questions so far", "Moving on to the next slide", "Let me share my screen",
    "You're on mute", "Can everyone hear me", "I'll follow up by email", "Let's take a five minute break",
    "The cat knocked the plant over", "There's a spider in the bath", "Watch out for the step", "Mind your head",
    "It's a lovely day for it", "Looks like snow", "The sun's out at last", "What a lot of rain",
    "Nice to meet you", "Long time no see", "How was your holiday", "Did you have a good weekend",
    "Panic over, I found them", f"{NAME}'s at school until half three", f"{NAME}, your dinner's on the table",
    "There's no need to shout", "I'm absolutely exhausted", "That was quick", "Easy does it",
]

# More of everything the button will overhear: the television, the radio, the kitchen (added 2026-12-08 after the
# first live tests, which woke on continuous speech from the PC speaker a dozen times in four minutes)
MORE_NEAR_MISSES = [
    f"{NAME}, it's for you", f"{NAME}, your taxi's here", f"{NAME}, hang on a minute", "panic buying", "a moment of panic",
    f"{NAME}'s party", f"{NAME}'s panel", f"{NAME}'s pal Nick", f"{NAME}, Patrick's here", f"{NAME}, Pamela called", f"{NAME}, Pan Am",
    "hazy days", "crazy pancakes", f"{NAME}'s picnic basket", "the panic room", "Nancy's panicking", f"{NAME}, don't panic",
    "a mechanic's panel", f"{NAME} pan fried it", f"{NAME}, Dan is here", f"{NAME}, Annie's here", "a loose panel fell",
    f"{NAME}, planet Earth", f"{NAME}'s planet", f"{NAME} pan", f"{NAME}, panel two", f"{NAME} Pannell", f"{NAME}'s manic", f"{NAME}'s a maniac",
    f"{NAME}'s Titanic poster", f"{NAME} at the picnic", f"{NAME}'s volcanic", f"{NAME}, Sanic", f"{NAME}'s a mechanic", f"{NAME}, Hispanic food",
    f"{NAME}, pan and panic", f"{NAME}, panic? Never", f"{NAME} and Panic", f"{NAME}, pack your bag", f"{NAME}, pat the dog",
    "lazy panic", f"{NAME}'s organic", f"{NAME}, Monica", f"{NAME}, Veronica", f"{NAME}, harmonica", f"{NAME}'s tonic", f"{NAME}'s sonic",
    f"{NAME}, Bannock", f"{NAME}, Janet", f"{NAME}, pan it out", f"{NAME} Pa", f"{NAME}, Patty's here", f"{NAME}, Spanish",
    f"{NAME}, the panel's ready", f"{NAME}, Hannah", f"{NAME}, Danica", f"{NAME}, Pan's labyrinth", f"{NAME}'s panoramic photo",
    f"{NAME} Pannick's", f"{NAME} panicked", f"{NAME}'s panicky", f"{NAME} Pamuk", f"{NAME}, Patton", f"{NAME} packing", f"{NAME}'s pannier",
]
MORE_EVERYDAY = [
    "Good evening, and welcome to tonight's programme", "Here are the headlines at ten o'clock",
    "Shares fell sharply on the London market today", "The prime minister will make a statement this afternoon",
    "Police are appealing for witnesses after a crash on the A40", "Temperatures will drop below freezing overnight",
    "And now over to the sports desk", "It's a goal! What a strike from the edge of the box",
    "The home side are two down with ten minutes to play", "Coming up after the break, the weather where you are",
    "Our reporter is at the scene", "The minister declined to comment", "Tickets go on sale on Friday morning",
    "Thanks for watching, see you next week", "This episode contains strong language from the start",
    "Previously on this programme", "Welcome back, you're listening to the breakfast show",
    "Traffic is heavy on the M25 clockwise this morning", "Coming up, your requests and dedications",
    "That was the news, now the weather", "Chop the onions and fry them gently for five minutes",
    "Add a pinch of salt and stir", "Preheat the oven to one hundred and eighty degrees", "Serve with crusty bread",
    "The sauce needs to simmer for twenty minutes", "Pass me a tea towel", "The dishwasher's finished",
    "Have you emptied the bins", "I'm just popping to the shop", "Can you grab the washing in, it's going to rain",
    "What do you fancy for dinner", "There's leftovers in the fridge", "Who left the lights on in the kitchen",
    "I've lost my glasses again", "The post has come", "There's a parcel for you", "Did you lock the car",
    "Turn the telly down a bit", "What channel is it on", "Rewind that, I missed it", "Skip the adverts",
    "Pause it, I need the loo", "Who's that actor again", "I've seen this one before", "That ending was rubbish",
    "Let's watch something else", "Put the radio on", "Any messages", "Call me back when you get this",
    "Hi, it's me, just checking in", "Are we still on for Saturday", "Running ten minutes late, sorry",
    "Can you send me the address", "I'll meet you at the station", "The train's been cancelled",
    "Platform four for the next service to Paddington", "This is a security announcement",
    "Please do not leave baggage unattended", "The next stop is Oxford Circus", "Stand clear of the doors please",
    "We apologise for the delay to this service", "Your call is important to us", "Press one for sales",
    "All our operators are busy at the moment", "Your order has been dispatched", "Your delivery will arrive today",
    "The battery is low, please charge your device", "Connected to the network", "Software update available",
    "One new message", "Reminder: dentist at three", "Alarm set for seven a.m.", "Timer finished",
    f"Happy birthday, dear {NAME}", "Three cheers for the birthday girl", "Blow out the candles", "Make a wish",
    "Open your presents", "Smile for the camera", "Say cheese", "One more photo", "Everybody in",
    "Once upon a time, in a land far away", "And they all lived happily ever after", "The end",
    "Twinkle twinkle little star", "Row, row, row your boat", "The wheels on the bus go round and round",
    "It's bedtime", "Brush your teeth", "Where are your shoes", "Hurry up, we'll be late for school",
    "Have you got your lunch", "Did you do your homework", "No more screens tonight", "Go and wash your hands",
    "What's the magic word", "Please may I leave the table", "I'm not hungry", "Can I have a biscuit",
    "The cat's been sick", "The dog's barking at the postman", "Someone's at the door again",
    "It's only the wind", "Did you hear that", "I thought I heard something", "Shush, listen",
    "Okay Google, what's the time", "Alexa, play some music", "Hey Siri, set a timer", "Computer, lights on",
    "Jarvis, are you there", "Hey Google, turn off the lights", "Alexa, stop", "Siri, what's the weather",
    "The capital of Spain is Madrid", "Two plus two is four", "The Earth goes round the Sun",
    "Water boils at one hundred degrees", "Shakespeare was born in Stratford", "The Thames flows through London",
    "I don't believe it", "You're having a laugh", "Pull the other one", "Well I never", "Fancy that",
    "Blimey, that was close", "Oh for goodness sake", "Here we go again", "Not again", "Typical",
    "Never mind, eh", "Mustn't grumble", "Could be worse", "Chin up", "It'll be fine",
]
NEAR_MISSES += MORE_NEAR_MISSES
EVERYDAY += MORE_EVERYDAY

NEGATIVE_TEXTS = NEAR_MISSES + BUTTON_PHRASES + EVERYDAY

if __name__ == "__main__":
    print(len(POSITIVE_TEXTS), "positive texts,", len(NEGATIVE_TEXTS), "negative texts",
          f"({len(NEAR_MISSES)} near misses, {len(BUTTON_PHRASES)} button phrases, {len(EVERYDAY)} everyday)")
