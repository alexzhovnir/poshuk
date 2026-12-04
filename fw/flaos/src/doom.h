#pragma once
/* Doom: .wad games from the card */
/* two: 0 = alone, 1 = with a second player in the network, 2 = against them */
const char *doom_load(const char *dir, const char *name, int two); /* opens the game, or returns the reason in words */
