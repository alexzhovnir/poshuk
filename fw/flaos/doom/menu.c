/* The menu of PrBoom, and a way to know that it asks a question */
#include "m_menu.c"
bool doom_asks(void) { return messageToPrint && messageNeedsInput; }

void doom_fair(void)                    /* cheats and the choice of a level would change the game of one player only */
{
    for(size_t i = 0; i < sizeof OptionsMenu / sizeof *OptionsMenu; i++)
        if(OptionsMenu[i].routine == M_Cheats || OptionsMenu[i].routine == M_LevelSelect) OptionsMenu[i] = (menuitem_t){-1, "", 0};
}
