#pragma once
/* NES (Famicom, Dendy) games from the card */
const char *cart_load(const char *dir, const char *name); /* opens the game, or returns the reason in words */
