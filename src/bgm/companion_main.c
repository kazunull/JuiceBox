/*
 * companion_main.c - Einstieg fuer den CustomMusicCore-Companion (eboot2.bin).
 * Startet denselben Wiedergabe-Worker wie das PRX (plugin_load -> start_worker),
 * bleibt dann am Leben. Der Audio-Server (SceMusicCoreServer) startet diesen
 * Prozess als "customcore"-Companion.
 */
#include <unistd.h>
#include <orbis/libkernel.h>

int plugin_load(int argc, char **argv);

int main(int argc, char **argv)
{
    plugin_load(argc, argv);
    for (;;) sceKernelUsleep(1000000);
    return 0;
}
