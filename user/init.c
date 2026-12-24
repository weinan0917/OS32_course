#include "os.h"

int main(const char *arg)
{
    u_puts("init started\n");
    for (;;) {
        int shell = u_spawn("/bin/sh", "");
        if (shell < 0) {
            u_puts("init: cannot start /bin/sh\n");
            u_sleep(100);
            continue;
        }
        struct wait_info event;
        while (u_wait(WAIT_ANY, &event) == 0 && event.pid != shell)
            ;
    }
}
