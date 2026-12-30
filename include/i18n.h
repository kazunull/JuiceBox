#ifndef KAZU_I18N_H
#define KAZU_I18N_H

/*
 * Zweisprachige Texte (Deutsch / Englisch).
 * Standard ist die Systemsprache der PS4 (Deutsch -> DE, sonst EN); die Wahl
 * unter Optionen/Settings wird in <Datenordner>/settings.txt gespeichert.
 *
 * Statusmeldungen aus player.c sind sprachneutrale Codes ("@connecting",
 * "@http 404" ...), weil sie im Hintergrund-Modul entstehen. i18n_status()
 * uebersetzt sie fuer die Anzeige.
 */

typedef enum { LANG_DE = 0, LANG_EN, LANG_FR, LANG_ES, LANG_RU, LANG_COUNT } Lang;

#define I18N_LIST(X) \
    X(S_TAB_DISCOVER, "Entdecken", "Discover") \
    X(S_H_DISCOVER, "L2 / R2  Bereich in der Liste, Seite im Ergebnis     X  Öffnen     O  Zurück", "L2 / R2  Categories in menu, pages in results     X  Open     O  Back") \
    X(S_HEADER_PLAYER, "L3  Player", "L3  Player") \
    X(S_MINI_QUEUE, "Warteschlange", "Queue") \
    X(S_PROFILE, "Profil", "Profile") \
    X(S_PROFILE_LOCAL, "Lokale Profile auf dieser PS4", "Local profiles on this PS4") \
    X(S_PROFILE_NEW, "Profil erstellen", "Create profile") \
    X(S_PROFILE_FAVORITES, "Favoriten", "Favorites") \
    X(S_PROFILE_LISTS, "Playlists", "Playlists") \
    X(S_PROFILE_NEW_LIST, "Playlist erstellen", "Create playlist") \
    X(S_PROFILE_ACTIVE, "Aktiv", "Active") \
    X(S_PROFILE_EMPTY, "Diese Liste ist leer", "This list is empty") \
    X(S_PROFILE_ADD, "Dreieck  Ausgewählten Titel hier speichern", "Triangle  Save selected track here") \
    X(S_PROFILE_REMOVE, "Viereck  Titel aus Liste entfernen", "Square  Remove track from list") \
    X(S_PROFILE_NO_TRACK, "Wähle zuerst einen Song aus oder spiele ihn ab.", "Select a song or start playback first.") \
    X(S_PROFILE_UNAVAILABLE, "Dieser Titel ist derzeit nicht abspielbar.", "This track is currently unavailable.") \
    X(S_PROFILE_SAVE_ERROR, "Nicht gespeichert. Prüfe den Namen oder den freien Speicher.", "Unable to save. Check the name or available storage.") \
    X(S_PROFILE_ADDED, "Titel gespeichert", "Track saved") \
    X(S_PROFILE_REMOVED, "Titel entfernt", "Track removed") \
    X(S_PROFILE_EXISTS, "Titel ist bereits in dieser Playlist", "Track is already in this playlist") \
    X(S_H_PROFILE, "Steuerkreuz  Auswahl     X  Öffnen     O  Zurück", "D-pad  Select     X  Open     O  Back") \
    X(S_H_PROFILE_ICON, "Links / Rechts  Auswahl     X  Öffnen     O / Runter  Bereiche", "Left / Right  Select     X  Open     O / Down  Sections") \
    X(S_PROFILE_NAME, "Namen eingeben", "Enter a name") \
    X(S_PROFILE_SAVE_KEY, "Fertig-Taste oder OPTIONS: Namen speichern", "Done key or OPTIONS: save name") \
    X(S_KEY_DELETE, "Löschen", "Delete") \
    X(S_KEY_DONE, "Fertig", "Done") \
    X(S_KEY_SEARCH, "Suchen", "Search") \
    X(S_KEY_SPACE, "Leer", "Space") \
    X(S_H_PROFILE_KEYBOARD, "Steuerkreuz  Zeichen    X  Eingeben    Viereck  Löschen    L1  Groß/Klein    OPTIONS  Fertig    O  Abbrechen", "D-pad  Character    X  Type    Square  Delete    L1  Case    OPTIONS  Done    O  Cancel") \
    X(S_H_SEARCH_KEYBOARD, "Steuerkreuz  Zeichen    X  Eingeben    Viereck  Löschen    OPTIONS  Suchen    O  Abbrechen", "D-pad  Character    X  Type    Square  Delete    OPTIONS  Search    O  Cancel") \
    X(S_SEARCH_RUN_KEY, "Suchen-Taste oder OPTIONS: Suche starten", "Search key or OPTIONS: run search") \
    X(S_H_PROFILE_LIST, "Dreieck  In der Liste speichern    Viereck  Aus der Liste entfernen", "Triangle  Save to list    Square  Remove from list") \
    X(S_H_HOME_SECTIONS, "Links / Rechts  Kategorie    L1 / R1  Bereich    L2  Schnellzugriff    R2  Titelliste    L3  Mini-Player    R3  Profil", "Left / Right  Category    L1 / R1  Section    L2  Shortcuts    R2  Tracks    L3  Mini player    R3  Profile") \
    X(S_H_BROWSE, "Hoch / Runter  Eintrag wählen    X  Ordner öffnen / Titel abspielen    O  Zurück", "Up / Down  Select entry    X  Open folder / Play track    O  Back") \
    X(S_H_TRACKER_PLAY, "Viereck  Zugeordneten Titel abspielen    L3  Mini-Player", "Square  Play matched track    L3  Mini player") \
    X(S_H_NAV_SEARCH, "L2 + R2  Suche    L3  Mini-Player    R3  Profil", "L2 + R2  Search    L3  Mini player    R3  Profile") \
    X(S_H_GLOBAL, "L1 / R1  Bereich    L2 + R2  Suche    L3  Mini-Player    R3  Profil", "L1 / R1  Section    L2 + R2  Search    L3  Mini player    R3  Profile") \
    X(S_HEADER_SEARCH, "Musik durchsuchen", "Search music") \
    X(S_TAB_EXTRAS, "999 Arcade", "999 Arcade") \
    X(S_SEARCH_PLACEHOLDER, "Song, Album, Session oder Version suchen …", "Search for a song, album, session or version …") \
    X(S_LEVEL, "Level & Emojis", "Level & Emojis") \
    X(S_CHAT_DESC, "Mit anderen Fans schreiben", "Chat with other fans") \
    X(S_LEVEL_DESC, "18 Emojis freischalten", "Unlock 18 emojis") \
    X(S_LEVEL_UP, "Levelaufstieg!", "Level up!") \
    X(S_QUIZ_SAVE_ERROR, "Speichern fehlgeschlagen. Prüfe den freien Speicher.", "Save failed. Check available storage.") \
    X(S_SPACE, "WRLD Universum", "WRLD Universe") \
    X(S_PARTY_DESC, "Per Handy abstimmen", "Vote on your phone") \
    X(S_PARTY_SCAN, "Im selben WLAN scannen", "Scan on the same Wi-Fi") \
    X(S_PARTY_VOTE, "Eine Stimme pro Gerät und Runde", "One vote per device per round") \
    X(S_PARTY_ERROR, "Party nicht verfügbar. Privates Netz und Zufallsquelle erforderlich.", "Party unavailable. Private network and secure randomness required.") \
    X(S_PARTY_SONG, "Starte zuerst einen Song aus der Mediathek.", "Play a library song first.") \
    X(S_PARTY_KEYS, "X  Pause / Weiter     O  Party beenden", "X  Pause / Resume     O  End party") \
    X(S_PARTY_ROUND, "Runde", "Round") \
    X(S_PARTY_NEXT, "Als Nächstes", "Up next") \
    X(S_PARTY_SENT, "Stimme gezählt", "Vote counted") \
    X(S_SPACE_DESC, "Alben durchblättern", "Browse album covers") \
    X(S_SPACE_KEYS, "Stick / Steuerkreuz  Blättern     X  Album abspielen     O  Zurück", "Stick / D-pad  Browse     X  Play album     O  Back") \
    X(S_SPACE_EMPTY, "Keine Alben im Katalog verfügbar.", "No albums available in the catalogue.") \
    X(S_SPACE_PLAY, "Album gestartet", "Album started") \
    X(S_EXTRAS_OPEN, "Steuerkreuz  Auswählen     X  Öffnen     O  Zurück", "D-pad  Select     X  Open     O  Back") \
    X(S_QUIZ, "Rate den Song", "Guess the Song") \
    X(S_QUIZ_DESC, "3 Leben: Wie viele Songs schaffst du?", "3 lives: how many songs can you get?") \
    X(S_QUIZ_STATS, "Runde %d / 10      Punkte %d      Serie %d", "Round %d / 10      Score %d      Streak %d") \
    X(S_QUIZ_SHORT, "1 Sekunde   /   100 Punkte", "1 second   /   100 points") \
    X(S_QUIZ_LONG, "3 Sekunden   /   50 Punkte", "3 seconds   /   50 points") \
    X(S_QUIZ_RETRY, "Leider falsch. Zweiter Versuch mit 3 Sekunden für 50 Punkte.", "Try again with 3 seconds for 50 points.") \
    X(S_QUIZ_YES, "Richtig!", "Correct!") \
    X(S_QUIZ_NO, "Leider falsch. Die richtige Antwort ist markiert.", "Incorrect. The correct answer is highlighted.") \
    X(S_QUIZ_ERROR, "Audio nicht verfügbar. Mit X erneut versuchen.", "Audio unavailable. Press X to retry.") \
    X(S_QUIZ_EMPTY, "Quiz nicht verfügbar. Prüfe den Katalog.", "Quiz unavailable. Check the catalogue.") \
    X(S_QUIZ_KEYS, "Steuerkreuz  Auswählen     X  Antworten     Viereck  3 Sekunden hören     O  Zurück", "D-pad  Select     X  Answer     Square  Listen for 3 seconds     O  Back") \
    X(S_QUIZ_NEXT, "X  Weiter     O  Zurück", "X  Continue     O  Back") \
    X(S_QUIZ_EXIT, "O  Zurück", "O  Back") \
    X(S_QUIZ_RESULT, "%d Songs erkannt     /     Bestwert %d", "%d songs guessed     /     Best %d") \
    X(S_QUIZ_SHARE, "SHARE-Taste drücken zum Teilen", "Press SHARE to share") \
    X(S_CHARTS_DAILY, "Song des Tages", "Song of the day") \
    X(S_CHARTS_PLAYS, "Wiedergaben", "Plays") \
    X(S_CHARTS_ERA, "Ära", "Era") \
    X(S_CHARTS_TITLE, "Titel", "Title") \
    X(S_CHARTS_LOADING, "Wird geladen …", "Loading …") \
    X(S_CHARTS_ERROR, "Nicht verfügbar. Mit X erneut laden.", "Unavailable. Press X to retry.") \
    X(S_H_CHARTS, "Hoch / Runter  Titel    X  Abspielen / Pause    O  Zurück", "Up / Down  Track    X  Play / Pause    O  Back") \
    X(S_H_CHARTS_RETRY, "Hoch / Runter  Auswahl    X  Neu laden    O  Zurück", "Up / Down  Select    X  Retry    O  Back") \
    X(S_TAB_TRACKER, "Tracker", "Tracker") \
    X(S_H_TRACKER, "Dreieck  Suchen     L2 / R2  Seite     X  Details     R3  Song-Menü     O  Zurück", "Triangle  Search     L2 / R2  Page     X  Details     R3  Song menu     O  Back") \
    X(S_TRACKER_NO_AUDIO, "Keine eindeutige Audiodatei im Katalog.", "No unique audio match in the library.") \
    X(S_TAB_ALBUMS, "Alben", "Albums") \
    X(S_COMMUNITY_COVER, "Community-Cover", "Community cover") \
    X(S_FAMILY_COVER, "Cover einer anderen Version", "Artwork from another version") \
    X(S_TAB_HOME, "Start", "Home") \
    X(S_HOME_EMPTY, "Keine Titel in dieser Kategorie", "No tracks in this category") \
    X(S_HOME_NO_AUDIO, "Keine eindeutige Audiodatei. Dreieck öffnet die Songdetails.", "No unique audio file. Triangle opens the song details.") \
    X(S_H_HOME, "X  Abspielen     Dreieck  Details     O  Leiste", "X  Play     Triangle  Details     O  Sections") \
    X(S_H_MINI, "Links / Rechts  Steuerung     X  Ausführen     Touchpad  Warteschlange     O  Zurück", "Left / Right  Select control     X  Activate     O  Back") \
    X(S_TAB_RADIO, "Radio", "Radio") \
    X(S_H_RADIO, "X  Radio ein/aus     O  Zurück", "X  Tune in / stop     O  Back") \
    X(S_LOCAL_EMPTY, "Noch keine gespeicherten Titel", "No saved tracks yet") \
    X(S_LOCAL_HELP, "Heruntergeladene Titel erscheinen hier.", "Downloaded songs appear here.") \
    X(S_LOCAL_ERROR, "Musikordner nicht lesbar", "Music folder unavailable") \
    X(S_LOCAL_LIST, "Gespeicherte Musik", "Saved music") \
    X(S_SELECT_SONG, "Titel auswählen", "Select a track") \
    X(S_APP_LOG_FAILED, "App-Protokoll konnte nicht angelegt werden", "Could not create app log") \
    X(S_TAB_PLAYER,      "Player",                         "Player") \
    X(S_TAB_LIBRARY,     "Mediathek",                      "Library") \
    X(S_TAB_SEARCH,      "Suche",                          "Search") \
    X(S_TAB_CHARTS,      "Charts",                         "Charts") \
    X(S_TAB_SETTINGS,    "Optionen",                       "Settings") \
    X(S_TAB_FAVORITES,   "Favoriten",                      "Favorites") \
    X(S_TAB_DOWNLOADS,   "Lokale Dateien",                 "Local files") \
    X(S_N_TRACKS,        "%d Tracks",                      "%d tracks") \
    X(S_N_HITS,          "%d Treffer",                     "%d results") \
    X(S_ST_PAUSED,       "PAUSIERT",                       "PAUSED") \
    X(S_ST_PLAYING,      "LÄUFT GERADE",                   "NOW PLAYING") \
    X(S_ST_STOPPED,      "GESTOPPT",                       "STOPPED") \
    X(S_NOTHING,         "Nichts ausgewählt",              "Nothing selected") \
    X(S_REPORT_SAVED,    "Bericht gespeichert: %s",        "Report saved: %s") \
    X(S_REPORT_FAILED,   "Bericht konnte nicht gespeichert werden", "Could not save report") \
    X(S_LOADING_CAT,     "Songliste wird geladen",         "Loading song list") \
    X(S_FIRST_START,     "Die Mediathek wird vom Musikanbieter geladen.", "Getting the song list from the music provider.") \
    X(S_LOAD_ERROR,      "Fehler beim Laden (%d). X = erneut versuchen", "Loading failed (%d). X = try again") \
    X(S_T_CAT_RELOADING, "Katalog wird neu geladen...",    "Reloading catalog...") \
    X(S_T_STOPPED,       "Wiedergabe gestoppt",            "Playback stopped") \
    X(S_T_CAT_UPDATED,   "Katalog aktualisiert",           "Catalog updated") \
    X(S_T_CAT_FAILED,    "Katalog konnte nicht geladen werden", "Could not load the catalog") \
    X(S_T_SHUFFLE_ON,    "Shuffle an",                     "Shuffle on") \
    X(S_T_SHUFFLE_OFF,   "Shuffle aus",                    "Shuffle off") \
    X(S_T_REPEAT_ON,     "Repeat an",                      "Repeat on") \
    X(S_T_REPEAT_OFF,    "Repeat aus",                     "Repeat off") \
    X(S_H_SIDEBAR, "Links / Rechts  Bereich wählen     X / Runter  Öffnen     Hoch  Suche und Profil", "Left / Right  Choose section     X / Down  Open     Up  Search and profile") \
    X(S_H_LIST_PLAYER,   "Dreieck  Lyrics    X  Abspielen / Pause    Hoch/Runter  Auswahl    Links  Steuerung    O  Zurück    Viereck  Voriges Lied", \
                         "Triangle  Lyrics    X  Play / Pause    Up/Down  Select    Left  Controls    O  Back    Square  Previous") \
    X(S_H_LYRICS, "Dreieck  Titelliste    Links  Steuerung    O  Zurück", "Triangle  Track list    Left  Controls    O  Back") \
    X(S_H_LYRICS_SCROLL, "Dreieck  Titelliste    Hoch/Runter  Scrollen    Links  Steuerung    O  Zurück", "Triangle  Track list    Up/Down  Scroll    Left  Controls    O  Back") \
    X(S_LYRICS_HINT, "Starte einen Titel außerhalb des Radios.", "Play a track outside radio mode.") \
    X(S_LYRICS_INSTRUMENTAL, "Instrumental", "Instrumental") \
    X(S_LYRICS_ERROR, "Ladefehler. Lyrics erneut öffnen.", "Load failed. Reopen lyrics to retry.") \
    X(S_LYRICS_NONE, "Keine Lyrics gefunden.", "No lyrics found.") \
    X(S_H_LIST_OTHER,    "X  Abspielen / Pause     Hoch/Runter  Auswahl     O  Zurück     Dreieck  Nächstes Lied     Viereck  Voriges Lied", \
                         "X  Play / Pause     Up/Down  Select     O  Back     Triangle  Next     Square  Previous") \
    X(S_H_CONTROLS,      "Links/Rechts  Taste wählen     X  Ausführen     Hoch  Spulen     Runter  Lautstärke     O  Zurück", \
                         "Left/Right  Choose button     X  Activate     Up  Seek     Down  Volume     O  Back") \
    X(S_H_PROGRESS, "Links/Rechts  Spulen     X  Play/Pause     Runter / O  Steuerung", "Left/Right  Seek     X  Play/Pause     Down / O  Controls") \
    X(S_H_VOLUME,        "Links/Rechts  Lautstärke     Hoch / O  Steuerung     Runter  Herz, Playlist, Download", \
                         "Left/Right  Volume     Up / O  Controls     Down  Like, playlist, download") \
    X(S_H_LETTERS,       "Links/Rechts  Buchstabe     Runter / X  Treffer     Dreieck  Texteingabe     O  Zurück", \
                         "Left/Right  Letter     Down / X  Results     Triangle  Type search     O  Back") \
    X(S_H_SETTINGS, "Hoch / Runter  Auswahl     Links / Rechts  Ändern     X  Ausführen     L2 / R2  Gruppe     O  Zurück", "Up / Down  Select     Left / Right  Change     X  Run     L2 / R2  Group     O  Back") \
    X(S_H_DOWNLOADS,     "X  Abspielen / Pause     Links  Player     Hoch / Runter  Titel wählen     Dreieck  USB-Export     O  Zurück", \
                         "X  Play / pause     Left  Player     Up / Down  Select track     Triangle  USB export     O  Back") \
    X(S_EX_HINT,         "Dreieck: MP3s auf USB-Stick kopieren", "Triangle: copy MP3s to USB drive") \
    X(S_EX_RUNNING,      "USB-Export %d / %d - Stick nicht abziehen", "USB export %d / %d - do not remove the drive") \
    X(S_EX_DONE,         "Fertig: %d kopiert, %d vorhanden, %d Fehler", "Done: %d copied, %d present, %d failed") \
    X(S_EX_NO_USB,       "Kein USB-Stick erkannt (FAT32/exFAT)", "No USB drive detected (FAT32/exFAT)") \
    X(S_EX_NO_FILES,     "Keine MP3-Dateien zum Kopieren", "No MP3 files to copy") \
    X(S_EX_ABORTED,      "Abgebrochen nach %d Dateien (Stick voll oder entfernt?)", "Stopped after %d files (drive full or removed?)") \
    X(S_BR_ROOT,         "Alle Alben",                     "All albums") \
    X(S_BR_ALBUM_N,      "%d Titel",                       "%d tracks") \
    X(S_UI_SEEK,         "<  Spulen 10 s  >",              "<  Seek 10 s  >") \
    X(S_UI_NO_TRACKS,    "Keine Tracks",                   "No tracks") \
    X(S_UI_VOLUME,       "Lautstärke  %d%%",               "Volume  %d%%") \
    X(S_P_CONNECTING,    "Verbinde...",                    "Connecting...") \
    X(S_P_HTTP,          "HTTP-Fehler %d",                 "HTTP error %d") \
    X(S_P_CONN,          "Verbindung fehlgeschlagen (%d)", "Connection failed (%d)") \
    X(S_P_WAV,           "WAV-Format nicht unterstützt",   "WAV format not supported") \
    X(S_P_FAILED,        "Wiedergabe fehlgeschlagen",      "Playback failed") \
    X(S_P_NOAUDIO,       "Audioausgabe nicht verfügbar",   "Audio output not available") \
    X(S_R_LOCAL_OFF,     "App-Player aktiv", "App player active") \
    X(S_R_SHELL,         "Hintergrundwiedergabe bereit", "Background playback ready") \
    X(S_R_LOCAL_WAITING, "App-Player aktiv, kein Signal vom Plugin", "App player active, no plugin heartbeat") \
    X(S_SB_STARTING,     "startet …",                      "starting …") \
    X(S_R_NOT_STARTED,   "nicht gestartet",                "not started") \
    X(S_PH_NONE,         "keine",                          "none") \
    X(S_PH_START,        "Start",                          "start") \
    X(S_PH_NET,          "Netz",                           "network") \
    X(S_PH_READY,        "bereit",                         "ready")

#define I18N_ENUM(id, de, en) id,
typedef enum { I18N_LIST(I18N_ENUM) S_COUNT } StrId;
#undef I18N_ENUM

void i18n_init(void);              /* Sprache laden (settings.txt oder Systemsprache) */
Lang i18n_lang(void);
/* Text an Ort und Stelle. Andere Sprachen stehen in src/i18n_table.inc und werden ueber den englischen Text gefunden. */
const char *i18n_pick(const char *de, const char *en) __attribute__((format_arg(2)));
#define KZ_TR(de, en) i18n_pick(de, en)
const char *i18n_name(Lang lang);  /* Name der Sprache in ihr selbst */
void i18n_set(Lang lang);          /* setzen und speichern */
const char *T(StrId id);

/* Statuscode aus player.c ("@http 404") in Anzeigetext uebersetzen */
const char *i18n_status(const char *code, char *buf, int size);
/* Modul-Phase ("netz", "bereit" ...) uebersetzen */
const char *i18n_phase(const char *phase);

#endif
