#include <3ds.h>

#include "platform/gfx.h"
#include "ui.h"

int main(void) {
    if (gfx_init()) { gfxExit(); return 1; }
    httpcInit(0);
    ui_run();
    httpcExit();
    gfx_exit();
    return 0;
}
