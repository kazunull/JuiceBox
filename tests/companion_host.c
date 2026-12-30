/* PC-Test des Hintergrund-Teils (eboot2.bin): dieselben Dateien mit seinen Schaltern, Ausgabe ueber den BGM-Port. */
#define main app_main
#include "audio_host.c"
#undef main

int sceCustomMusicCoreBgmOutput(const void *samples) { return samples ? sceAudioOutOutput(7, samples) : 0; }

static void tick_for(int ms, int (*until)(void))
{
    for (ULONGLONG end = GetTickCount64() + ms; GetTickCount64() < end; Sleep(1)) { remote_tick(); if (until && until()) return; }
}
static int second_song(void) { return remote_status()->index == 1 && remote_status()->pos > 0; }
static int second_dj(void) { return remote_radio_active() == 2 && remote_status()->pos > 0; }
static int dj_over(void) { return !remote_radio_active(); }

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    kz_log_init_file("companion.log");
    kz_set_dir("queue");
    assert(remote_init() == REMOTE_LOCAL);
    paced = 4;
    use(LOCAL("tone.wav"), LOCAL("tone.mp3"));
    remote_send("fade 8");                              /* der Ring ist klein: der Befehl darf nichts aendern */
    remote_send("play 0"); assert(hear(3000));
    remote_send("pause"); Sleep(30); { LONG quiet = blocks; Sleep(50); assert(blocks == quiet); }
    remote_send("seek 3"); remote_send("resume"); assert(hear(3000));
    tick_for(20000, second_song); assert(second_song());                    /* Liedende: von selbst weiter */
    remote_send("prev"); assert(hear(3000)); remote_send("stop"); assert(settle(1000));
    puts("ok: Warteschlange, Pause, Spulen, naechstes Lied");

    FILE *f = fopen("queue/dj.txt", "wb"); assert(f); fprintf(f, "%s\n%s\n", ONLINE, ONLINE); fclose(f);
    engine_command("dj"); assert(hear(3000)); remote_tick(); assert(remote_radio_active());
    engine_command("seek 18");
    engine_command("next"); assert(hear(3000));
    { EngineStatus st; engine_get_status(&st); assert(st.dj == 2); }
    engine_command("seek 18");
    tick_for(20000, dj_over); assert(dj_over());                            /* Ende der Liste: Ruhe */
    puts("ok: Auto-DJ ohne die App, Schnellmenue, Ende der Liste");

    f = fopen("queue/clip.txt", "wb"); assert(f); fprintf(f, "%s\n", ONLINE); fclose(f);
    engine_command("clip 1"); assert(hear(3000)); assert(settle(5000));
    for (int i = 0; i < 200; i++) { engine_command(i & 1 ? "play 1" : "radio"); Sleep(i % 7); }
    net_mode = NET_REFUSED; engine_command("play 1"); engine_command("radio"); tick_for(300, NULL);
    net_mode = NET_OK; tick_for(3000, NULL); assert(hear(3000));            /* Radio kommt von selbst wieder */
    engine_shutdown(); kz_log_close();
    puts("companion_host: OK");
    return 0;
}
