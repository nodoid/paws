#!/usr/bin/env python3
"""Build the demo adventure "The Lantern Cellar".

    python3 examples/demo.py build/demo.dat
    make demo

A tiny but complete PAWS game, written to be opened in the editor as well as
played: three locations, three takeable objects, a conditional move (you need
the lit lamp to enter the vault), a wildcard LOOK and EXAMINE per object.  All
55 system messages are filled in so TAKE/DROP/INVENTORY and the error messages
read like the Spectrum game.
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                '..', 'tools'))
from mkdb import DB, VERB, NOUN, ADJECTIVE, NOWORD  # noqa: E402

# --- vocabulary ------------------------------------------------------
# 14/15 are direction words: a verb below 14 is treated as a compass word.
# The values above 14 are just labels, shared by the words and the tables.
NORTH, SOUTH = 14, 15
INVENTORY, QUIT, LOOK, TAKE, DROP, LIGHT = 18, 25, 30, 40, 41, 50
LAMP, TINDERBOX, COIN = 100, 101, 102
BRASS, GOLD = 120, 121

# --- system messages ------------------------------------------------
# The numbering is PAWS' own (see the technical guide): SM1 heads an object
# list, SM9-11 are INVENTORY, SM36/39 the GET/DROP confirmations.  A '_' in
# these texts is replaced by the object's name when printed.
SYSTEM = [
    "It's too dark to see anything.^",
    "I can also see: ",
    "What now? ",
    "What next? ",
    "What should I do now? ",
    "What should I do next? ",
    "I don't understand. Please try again.^",
    "I can't go that way.^",
    "I can't do that.^",
    "I have with me:^",
    " (worn)",
    "nothing at all.^",
    "Are you sure? ",
    "Would you like another go? ",
    "Goodbye.^",
    "OK.^",
    "Press any key to continue.^",
    "You have taken ",
    " turn",
    "s",
    ".",
    "You have scored ",
    "%.",
    "I'm not wearing one of those.^",
    "I can't, I'm wearing it.^",
    "I already have it.^",
    "There isn't one of those here.^",
    "I can't carry any more things.^",
    "I don't have one of those.^",
    "I'm already wearing it.^",
    "Y",
    "N",
    "More...",
    "",
    "",
    "Time passes...^",
    "Taken.^",
    "Worn.^",
    "Removed.^",
    "Dropped.^",
    "I can't wear it.^",
    "I can't remove it.^",
    "I can't remove it. My hands are full.^",
    "It weighs too much for me.^",
    "It is in the ",
    "It isn't in the ",
    ", ",
    " and ",
    ".",
    "I don't have it.^",
    "I'm not wearing it.^",
    ".",
    "There isn't one of those in the ",
    "nothing.^",
    "Type in name of file: ",
]

db = DB()

# --- words ----------------------------------------------------------
db.word(NORTH, VERB, 'NORTH').word(NORTH, VERB, 'N')
db.word(SOUTH, VERB, 'SOUTH').word(SOUTH, VERB, 'S')
db.word(LOOK, VERB, 'LOOK').word(LOOK, VERB, 'EXAMINE')
db.word(LOOK, VERB, 'L')
db.word(TAKE, VERB, 'TAKE').word(TAKE, VERB, 'GET')
db.word(DROP, VERB, 'DROP')
db.word(INVENTORY, VERB, 'INVENTORY').word(INVENTORY, VERB, 'I')
db.word(LIGHT, VERB, 'LIGHT')
db.word(QUIT, VERB, 'QUIT')

db.word(LAMP, NOUN, 'LAMP').word(LAMP, NOUN, 'LANTERN')
db.word(TINDERBOX, NOUN, 'TINDERBOX').word(TINDERBOX, NOUN, 'TINDER')
db.word(COIN, NOUN, 'COIN')
db.word(BRASS, ADJECTIVE, 'BRASS')
db.word(GOLD, ADJECTIVE, 'GOLD')

# --- locations, messages, objects -----------------------------------
for text in (
    "You are in a cold cellar. A wooden door leads north.",
    "A narrow passage with a crack of light overhead. "
    "An archway leads north; the cellar is south.",
    "A small vault. Moonlight falls through a crack.",
):
    db.location(text)

for text in (
    "It is too dark to go on. You need a light.^",          # 0
    "You light the lamp. A warm glow fills the passage.^",  # 1
    "You have nothing to light it with.^",                  # 2
    "You aren't holding the lamp.^",                        # 3
    "A brass lamp, polished and cold.^",                    # 4
    "A tin tinderbox with a flint inside.^",                # 5
    "A gold coin, worn smooth. It looks valuable.^",        # 6
    "You pocket the coin. You have won the demo!^",         # 7
    "The lamp is already lit.^",                            # 8
):
    db.message(text)

db.obj('brass lamp', noun=LAMP, adj=BRASS, start=0, weight=2)
db.obj('tinderbox', noun=TINDERBOX, start=1, weight=1)
db.obj('gold coin', noun=COIN, adj=GOLD, start=2, weight=1)

for i, text in enumerate(SYSTEM):
    db.sysmessage(i, text)

# --- movement -------------------------------------------------------
db.connect(0, NORTH, 1)
db.connect(1, SOUTH, 0).connect(1, NORTH, 2)
db.connect(2, SOUTH, 1)

# --- responses ------------------------------------------------------
# Sorted by verb then noun, as PAWS keeps the table.  Entries with the same
# verb and noun are tried in this order, so the lamp cases form a ladder:
# lit, then no tinderbox, then not carried, then the wildcard.
db.process([
    # The vault is dark: in the passage, north is refused unless flag 5 (the
    # lamp is lit) is set.  Everywhere else AT fails and the connection runs.
    (NORTH, NOWORD, [('AT', 1), ('ZERO', 5), ('MESSAGE', 0), ('DONE',)]),

    (INVENTORY, NOWORD, [('INVEN',)]),
    (QUIT, NOWORD, [('QUIT',)]),

    (LOOK, LAMP, [('MESSAGE', 4), ('DONE',)]),
    (LOOK, TINDERBOX, [('MESSAGE', 5), ('DONE',)]),
    (LOOK, COIN, [('MESSAGE', 6), ('DONE',)]),
    (LOOK, NOWORD, [('DESC',)]),

    (TAKE, LAMP, [('GET', 0), ('DONE',)]),
    (TAKE, TINDERBOX, [('GET', 1), ('DONE',)]),
    (TAKE, COIN, [('GET', 2), ('MESSAGE', 7), ('DONE',)]),

    (DROP, LAMP, [('DROP', 0), ('DONE',)]),
    (DROP, TINDERBOX, [('DROP', 1), ('DONE',)]),
    (DROP, COIN, [('DROP', 2), ('DONE',)]),

    (LIGHT, LAMP, [('ZERO', 5), ('CARRIED', 0), ('CARRIED', 1),
                   ('SET', 5), ('MESSAGE', 1), ('DONE',)]),
    (LIGHT, LAMP, [('NOTZERO', 5), ('MESSAGE', 8), ('DONE',)]),
    (LIGHT, LAMP, [('CARRIED', 0), ('MESSAGE', 2), ('DONE',)]),
    (LIGHT, NOWORD, [('MESSAGE', 3), ('DONE',)]),
]).process([
    # Runs after every description: the standard object list for the room.
    (1, NOWORD, [('LISTOBJ',)]),
]).process([])

if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 else 'build/demo.dat'
    data = db.build()
    with open(out, 'wb') as f:
        f.write(data)
    print('written %s (%d bytes)' % (out, len(data)))
