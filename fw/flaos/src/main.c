#include "board.h"
#include "sys.h"

int main(void)
{
    lv_init();
    board_init();
    sys_start();
    while(board_run()) {}
    return 0;
}
