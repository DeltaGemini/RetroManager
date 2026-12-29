#include <3ds.h>

#include "platform/gfx.h"
#include "platform/http_3ds.h"
#include "ui.h"

int main(int argc, char **argv) {
    if (gfx_init()) { gfxExit(); return 1; }
    http_3ds_init();
    ui_run(argc > 0 ? argv[0] : "");
    http_3ds_exit();
    gfx_exit();
    return 0;
}
