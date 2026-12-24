#!/bin/sh
# The app's service (spec 30 section 10): the player. Python and its modules are read once; nothing on the card stays
# open while no music plays.
export PYTHONDONTWRITEBYTECODE=1
exec python "$G80_APP_DIR/lib/surroundd.py"
