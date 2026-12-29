#include <3ds.h>

#include "platform/gfx.h"
#include "ui.h"

int main(int argc, char **argv) {
    if (gfx_init()) { gfxExit(); return 1; }
    httpcInit(0);
    ui_run(argc > 0 ? argv[0] : "");
    httpcExit();
    gfx_exit();
    return 0;
}
