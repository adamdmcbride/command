#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    if (strlen(argv[1]) >= sizeof(addr.sun_path)) return 2;
    strcpy(addr.sun_path, argv[1]);
    int ctl = socket(AF_UNIX, SOCK_STREAM, 0);
    if (ctl < 0 || connect(ctl, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("session bridge");
        return 1;
    }
    const char *names[] = {"WAYLAND_DISPLAY", "DISPLAY", "XAUTHORITY"};
    for (size_t i = 0; i < 3; ++i) {
        const char *value = getenv(names[i]);
        if (value && strchr(value, '\n')) return 1;
        if (dprintf(ctl, "%s\n", value ? value : "") < 0) return 1;
    }
    char buf;
    while (read(ctl, &buf, 1) < 0 && errno == EINTR) {}
    close(ctl);
    return 0;
}
