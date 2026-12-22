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

typedef enum { LANG_DE = 0, LANG_EN = 1, LANG_COUNT } Lang;

#define I18N_LIST(X) \
    X(S_TAB_DISCOVER, "Entdecken", "Discover") \
    X(S_TAB_GALLERY, "Cover-Galerie", "Cover gallery") \
    X(S_HOME_TITLE, "Willkommen in JuiceBox", "Welcome to JuiceBox") \
    X(S_HOME_TRACKER_DESC, "Songs & Versionen", "Songs & versions") \
    X(S_HOME_GALLERY_DESC, "Originale & Fan-Art", "Official art & fan art") \
    X(S_HOME_LIBRARY_DESC, "Deine lokale Musik", "Your local music") \
    X(S_HOME_ALBUMS_DESC, "Veröffentlichte Alben", "Released albums") \
    X(S_GALLERY_LOADING, "Cover werden geladen …", "Loading cover art …") \
    X(S_GALLERY_ERROR, "Cover derzeit nicht erreichbar", "Cover art is unavailable") \
    X(S_GALLERY_RETRY, "Viereck  Neu laden", "Square  Retry") \
    X(S_GALLERY_EMPTY, "Keine Cover in dieser Ansicht", "No covers in this view") \
    X(S_GALLERY_ALL, "Alle Cover", "All covers") \
    X(S_GALLERY_OFFICIAL, "Offizielle Cover", "Official covers") \
    X(S_GALLERY_OFFICIAL_ONE, "Offizielles Cover", "Official cover") \
    X(S_H_GALLERY, "L2 / R2  Seiten     Dreieck  Filter     X  Cover ansehen     R3  Song-Menü     O  Zurück", "L2 / R2  Pages     Triangle  Filter     X  View cover     R3  Song menu     O  Back") \
    X(S_H_GALLERY_DETAIL, "R3  Song-Menü     O  Zur Galerie", "R3  Song menu     O  Gallery") \
    X(S_H_DISCOVER, "L2 / R2  Bereich in der Liste, Seite im Ergebnis     X / Rechts  Öffnen     Links / O  Zurück", "L2 / R2  Categories in menu, pages in results     X / Right  Open     Left / O  Back") \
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
    X(S_H_PROFILE_ICON, "X  Profil öffnen     O / Runter  Navigation", "X  Open profile     O / Down  Navigation") \
    X(S_PROFILE_NAME, "Namen eingeben", "Enter a name") \
    X(S_PROFILE_SAVE_KEY, "Fertig-Taste oder OPTIONS: Namen speichern", "Done key or OPTIONS: save name") \
    X(S_KEY_DELETE, "Löschen", "Delete") \
    X(S_KEY_DONE, "Fertig", "Done") \
    X(S_KEY_SEARCH, "Suchen", "Search") \
    X(S_KEY_SPACE, "Leer", "Space") \
    X(S_H_PROFILE_KEYBOARD, "Steuerkreuz  Zeichen    X  Eingeben    Viereck  Löschen    L1  Groß/Klein    OPTIONS  Fertig    O  Abbrechen", "D-pad  Character    X  Type    Square  Delete    L1  Case    OPTIONS  Done    O  Cancel") \
    X(S_H_SEARCH_KEYBOARD, "Steuerkreuz  Zeichen    X  Eingeben    Viereck  Löschen    OPTIONS  Suchen    O  Abbrechen", "D-pad  Character    X  Type    Square  Delete    OPTIONS  Search    O  Cancel") \
    X(S_SEARCH_RUN_KEY, "Suchen-Taste oder OPTIONS: Suche starten", "Search key or OPTIONS: run search") \
    X(S_H_PROFILE_LIST, "In einer Liste: Dreieck  Titel speichern    Viereck  Titel entfernen", "In a list: Triangle  Save track    Square  Remove track") \
    X(S_H_HOME_VERTICAL, "Hoch / Runter  Titel wählen    X  Abspielen    Dreieck  Details    Links / Rechts  Seite    O  Navigation", "Up / Down  Select track    X  Play    Triangle  Details    Left / Right  Page    Circle  Navigation") \
    X(S_H_HOME_SECTIONS, "Links / Rechts  Kategorie (oben)    L1 / R1  Bereich    L2  Schnellzugriff    R2  Titelliste    L3  Mini-Player    R3  Profil", "Left / Right  Category (top row)    L1 / R1  Section    L2  Shortcuts    R2  Tracks    L3  Mini player    R3  Profile") \
    X(S_H_BROWSE, "Hoch / Runter  Eintrag wählen    X  Ordner öffnen / Titel abspielen    Links / O  Zurück", "Up / Down  Select entry    X  Open folder / Play track    Left / Circle  Back") \
    X(S_H_TRACKER_PLAY, "Viereck  Zugeordneten Titel abspielen    L3  Mini-Player", "Square  Play matched track    L3  Mini player") \
    X(S_H_NAV_SEARCH, "L2 + R2  Suche    L3  Mini-Player    Über Start: Hoch zum Profil-Symbol", "L2 + R2  Search    L3  Mini player    From Home: Up to profile") \
    X(S_H_GLOBAL, "L1 / R1  Bereich    L2 + R2  Suche    L3  Mini-Player    R3  Profil", "L1 / R1  Section    L2 + R2  Search    L3  Mini player    R3  Profile") \
    X(S_RADIO_PLAY, "999 FM einschalten", "Tune in to 999 FM") \
    X(S_RADIO_STOP, "999 FM ausschalten", "Stop 999 FM") \
    X(S_HEADER_TABS, "L1 / R1  Bereiche", "L1 / R1  Sections") \
    X(S_HEADER_SEARCH, "Musik durchsuchen", "Search music") \
    X(S_TAB_EXTRAS, "999 Modus", "999 Mode") \
    X(S_LIBRARY_SECTION, "BIBLIOTHEK", "LIBRARY") \
    X(S_SEARCH_PLACEHOLDER, "Song, Album, Session oder Version suchen …", "Search for a song, album, session or version …") \
    X(S_DEVICE_SECTION, "GERÄT", "DEVICE") \
    X(S_DNA_DESC, "Klangmuster deiner Songs", "See the shape of your song") \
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
    X(S_EXTRAS_OPEN, "Steuerkreuz  Auswählen     X  Öffnen     O  Navigation", "D-pad  Select     X  Open     O  Navigation") \
    X(S_QUIZ, "Rate den Song", "Guess the Song") \
    X(S_QUIZ_DESC, "10 Fragen für mehr XP", "Earn XP in 10 rounds") \
    X(S_QUIZ_STATS, "Runde %d / 10      Punkte %d      Serie %d", "Round %d / 10      Score %d      Streak %d") \
    X(S_QUIZ_SHORT, "1 Sekunde   /   100 Punkte", "1 second   /   100 points") \
    X(S_QUIZ_LONG, "3 Sekunden   /   50 Punkte", "3 seconds   /   50 points") \
    X(S_QUIZ_RETRY, "Leider falsch. Zweiter Versuch mit 3 Sekunden für 50 Punkte.", "Try again with 3 seconds for 50 points.") \
    X(S_QUIZ_YES, "Richtig!", "Correct!") \
    X(S_QUIZ_NO, "Leider falsch. Die richtige Antwort ist markiert.", "Incorrect. The correct answer is highlighted.") \
    X(S_QUIZ_ERROR, "Audio nicht verfügbar. Mit X erneut versuchen.", "Audio unavailable. Press X to retry.") \
    X(S_QUIZ_EMPTY, "Quiz nicht verfügbar. Prüfe Katalog und lokale Wiedergabe.", "Quiz unavailable. Check the catalogue and local playback.") \
    X(S_QUIZ_KEYS, "Steuerkreuz  Auswählen     X  Antworten     Viereck  3 Sekunden hören     O  Zurück", "D-pad  Select     X  Answer     Square  Listen for 3 seconds     O  Back") \
    X(S_QUIZ_NEXT, "X  Weiter     O  Zurück", "X  Continue     O  Back") \
    X(S_QUIZ_EXIT, "O  Zurück", "O  Back") \
    X(S_QUIZ_RESULT, "%d Punkte     /     Bestwert %d", "%d points     /     Best score %d") \
    X(S_QUIZ_SHARE, "SHARE-Taste drücken zum Teilen", "Press SHARE to share") \
    X(S_DNA_EMPTY, "Starte zuerst einen Titel im Player.", "Play a track in the player first.") \
    X(S_LIGHT_ON, "Licht an", "Light on") \
    X(S_LIGHT_OFF, "Licht aus", "Light off") \
    X(S_VIBE_ON, "Vibration an", "Vibration on") \
    X(S_VIBE_OFF, "Vibration aus", "Vibration off") \
    X(S_CHARTS_DAILY, "Song des Tages", "Song of the day") \
    X(S_CHARTS_PLAYS, "Wiedergaben", "Plays") \
    X(S_CHARTS_ERA, "Ära", "Era") \
    X(S_CHARTS_TITLE, "Titel", "Title") \
    X(S_CHARTS_LOADING, "Wird geladen …", "Loading …") \
    X(S_CHARTS_ERROR, "Nicht verfügbar. Mit X erneut laden.", "Unavailable. Press X to retry.") \
    X(S_H_CHARTS, "Hoch / Runter  Titel    X  Abspielen / Pause    O / Links  Navigation", "Up / Down  Track    X  Play / Pause    O / Left  Navigation") \
    X(S_H_CHARTS_RETRY, "Hoch / Runter  Auswahl    X  Neu laden    O / Links  Navigation", "Up / Down  Select    X  Retry    O / Left  Navigation") \
    X(S_TAB_TRACKER, "Tracker", "Tracker") \
    X(S_H_TRACKER, "Dreieck  Suchen     L2 / R2  Seite     X  Details     R3  Song-Menü     O  Zurück", "Triangle  Search     L2 / R2  Page     X  Details     R3  Song menu     O  Back") \
    X(S_TRACKER_NO_AUDIO, "Keine eindeutige Audiodatei im Katalog.", "No unique audio match in the library.") \
    X(S_TAB_ALBUMS, "Alben", "Albums") \
    X(S_CATALOG_COVER, "JuiceBox-Cover", "JuiceBox cover") \
    X(S_COMMUNITY_COVER, "Community-Cover", "Community cover") \
    X(S_FAMILY_COVER, "Cover einer anderen Version", "Artwork from another version") \
    X(S_TAB_HOME, "Start", "Home") \
    X(S_EXPLORE, "Titel entdecken", "Discover tracks") \
    X(S_HOME_ALL, "Alle Titel", "All tracks") \
    X(S_HOME_VERSIONS, "Versionen", "Versions") \
    X(S_HOME_SONG_ROWS, "Aus der Mediathek", "From the library") \
    X(S_HOME_FEATURED, "Weitere Titel", "More tracks") \
    X(S_HOME_UNRELEASED, "Unreleased", "Unreleased") \
    X(S_HOME_RELEASED, "Released", "Released") \
    X(S_HOME_SESSIONS, "Sessions", "Sessions") \
    X(S_HOME_INSTRUMENTALS, "Instrumentals", "Instrumentals") \
    X(S_HOME_EDITS, "Remixes & Edits", "Remixes & Edits") \
    X(S_HOME_MORE, "Weitere Titel", "More tracks") \
    X(S_HOME_EMPTY, "Keine Titel in dieser Kategorie", "No tracks in this category") \
    X(S_HOME_NO_AUDIO, "Keine eindeutige Audiodatei. Dreieck öffnet die Songdetails.", "No unique audio file. Triangle opens the song details.") \
    X(S_H_HOME, "Steuerkreuz  Filter und Titel     X  Abspielen     O  Navigation", "D-pad  Filters and tracks     X  Play     O  Navigation") \
    X(S_H_CATEGORIES, "Links / Rechts  Kategorie wechseln     X / Runter  Titel auswählen", "Left / Right  Switch category     X / Down  Select tracks") \
    X(S_H_MINI, "Links / Rechts  Steuerung     X  Ausführen     Touchpad  Warteschlange     O  Zurück", "Left / Right  Select control     X  Activate     O  Back") \
    X(S_TAB_RADIO, "Radio", "Radio") \
    X(S_TUNE, "Radio einschalten", "Tune in") \
    X(S_LEAVE, "Radio ausschalten", "Stop radio") \
    X(S_ON_AIR, "Jetzt auf Sendung", "On air now") \
    X(S_NEXT_AIR, "Demnächst", "Coming up") \
    X(S_RADIO_WAIT, "Senderdaten ausstehend", "Waiting for station info") \
    X(S_RADIO_OFF, "Sender offline", "Station offline") \
    X(S_H_RADIO, "X  Radio ein/aus     L1 / R1  Wechseln     O  Navigation", "X  Tune in / stop     L1 / R1  Switch tab     O  Navigation") \
    X(S_AD_MUTED, "Werbung stumm", "Ad muted") \
    X(S_MUTED_SEC, "Stumm noch %d s", "Muted for %d s") \
    X(S_LOCAL_EMPTY, "Noch keine gespeicherten Titel", "No saved tracks yet") \
    X(S_LOCAL_HELP, "Lege MP3- oder WAV-Dateien in /data/music ab.", "Add MP3 or WAV files to /data/music.") \
    X(S_LOCAL_FOLDER, "Musikordner  %s", "Music folder  %s") \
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
    X(S_HDR_NOW,         "Läuft gerade",                   "Now Playing") \
    X(S_N_TRACKS,        "%d Tracks",                      "%d tracks") \
    X(S_N_HITS,          "%d Treffer",                     "%d results") \
    X(S_ST_PAUSED,       "PAUSIERT",                       "PAUSED") \
    X(S_ST_PLAYING,      "LÄUFT GERADE",                   "NOW PLAYING") \
    X(S_ST_STOPPED,      "GESTOPPT",                       "STOPPED") \
    X(S_LBL_DURATION,    "DAUER",                          "DURATION") \
    X(S_LBL_FORMAT,      "FORMAT",                         "FORMAT") \
    X(S_NOTHING,         "Nichts ausgewählt",              "Nothing selected") \
    X(S_PICK1,           "Wähle rechts einen Track",       "Pick a track on the right") \
    X(S_PICK2,           "und drücke X.",                  "and press X.") \
    X(S_BUFFERING,       "Puffern...",                     "Buffering...") \
    X(S_SET_RELOAD_CAT,  "Songliste neu laden", "Reload song list") \
    X(S_SET_CLEAR_CACHE, "Katalog-Cache löschen",          "Clear catalog cache") \
    X(S_SET_STOP,        "Wiedergabe stoppen",             "Stop playback") \
    X(S_SET_INSTALL_BG,  "Hintergrund-Plugin installieren","Install background plugin") \
    X(S_SET_UPDATE_BG,   "Hintergrund-Plugin aktualisieren","Update background plugin") \
    X(S_SET_REMOVE_BG,   "Hintergrund-Plugin entfernen",   "Remove background plugin") \
    X(S_SET_LANGUAGE,    "Sprache:  Deutsch",              "Language:  English") \
    X(S_SET_REPORT,      "Diagnosebericht speichern",      "Save diagnostic report") \
    X(S_SET_BG_INFO,     "Hintergrund (Media Player): aus", "Background (Media Player): off") \
    X(S_SET_BG_ON,       "Hintergrund (Media Player): an",  "Background (Media Player): on") \
    X(S_REPORT_SAVED,    "Bericht gespeichert: %s",        "Report saved: %s") \
    X(S_REPORT_FAILED,   "Bericht konnte nicht gespeichert werden", "Could not save report") \
    X(S_TRACKS_IN_CAT,   "Tracks im Katalog: %d%s",        "Tracks in catalog: %d%s") \
    X(S_LOADING_SUFFIX,  "  (lädt...)",                    "  (loading...)") \
    X(S_CACHE_LINE,      "Cache: %s (max. 7 Tage)",        "Cache: %s (max. 7 days)") \
    X(S_SOURCE_LINE,     "Quelle: %s",                     "Source: %s") \
    X(S_DIAG_TITLE,      "HINTERGRUND-WIEDERGABE  -  DIAGNOSE", "BACKGROUND PLAYBACK  -  DIAGNOSTICS") \
    X(S_LOADING_CAT,     "Songliste wird geladen",         "Loading song list") \
    X(S_FIRST_START,     "Die Mediathek wird vom Musikanbieter geladen.", "Getting the song list from the music provider.") \
    X(S_LOAD_ERROR,      "Fehler beim Laden (%d). X = erneut versuchen", "Loading failed (%d). X = try again") \
    X(S_PLEASE_WAIT,     "Bitte warten...",                "Please wait...") \
    X(S_LOADING_OPTIONS, "OPTIONS  Einstellungen / Diagnose", "OPTIONS  Settings / diagnostics") \
    X(S_T_CAT_RELOADING, "Katalog wird neu geladen...",    "Reloading catalog...") \
    X(S_T_CACHE_CLEARED, "Katalog-Cache gelöscht",         "Catalog cache cleared") \
    X(S_T_STOPPED,       "Wiedergabe gestoppt",            "Playback stopped") \
    X(S_T_BG_INSTALLED,  "Plugin eingetragen. JuiceBox schließen und erneut öffnen.", "Plugin registered. Close and reopen JuiceBox.") \
    X(S_T_BG_REMOVED,    "Plugin entfernt",                     "Plugin removed") \
    X(S_T_BG_FAILED,     "Plugin-Installation fehlgeschlagen",   "Plugin install failed") \
    X(S_T_BG_INFO,       "Hintergrund (Media Player) aus", "Background (Media Player) off") \
    X(S_T_BG_ON,         "An. In der PS4-Mediathek unter Netzwerk-Server \"JuiceBox\" wählen - ungetestet.", "On. In the PS4 Media Player, under network servers, choose \"JuiceBox\" - unconfirmed.") \
    X(S_T_CAT_UPDATED,   "Katalog aktualisiert",           "Catalog updated") \
    X(S_T_CAT_FAILED,    "Katalog konnte nicht geladen werden", "Could not load the catalog") \
    X(S_T_BG_ACTIVE,     "Wiedergabe-Plugin antwortet", "Playback plugin is responding") \
    X(S_T_SHUFFLE_ON,    "Shuffle an",                     "Shuffle on") \
    X(S_T_SHUFFLE_OFF,   "Shuffle aus",                    "Shuffle off") \
    X(S_T_REPEAT_ON,     "Repeat an",                      "Repeat on") \
    X(S_T_REPEAT_OFF,    "Repeat aus",                     "Repeat off") \
    X(S_SB_BACKGROUND,   "Hintergrund",                    "Background") \
    X(S_SB_STARTING,     "startet...",                     "starting...") \
    X(S_SB_APP_ONLY,     "App-Player",                     "app player") \
    X(S_H_SIDEBAR,       "Hoch / Runter  Bereich wählen     X / Rechts  Öffnen     R3  Profil", "Up / Down  Choose section     X / Right  Open     R3  Profile") \
    X(S_H_LIST_PLAYER,   "Dreieck  Lyrics    X  Abspielen / Pause    Hoch/Runter  Auswahl    Links  Steuerung    O  Navigation    Viereck  Zurück", \
                         "Triangle  Lyrics    X  Play / Pause    Up/Down  Select    Left  Controls    O  Navigation    Square  Previous") \
    X(S_H_LYRICS, "Dreieck  Titelliste    Links  Steuerung    O  Navigation", "Triangle  Track list    Left  Controls    O  Navigation") \
    X(S_H_LYRICS_SCROLL, "Dreieck  Titelliste    Hoch/Runter  Scrollen    Links  Steuerung    O  Navigation", "Triangle  Track list    Up/Down  Scroll    Left  Controls    O  Navigation") \
    X(S_LYRICS_HINT, "Starte einen Titel außerhalb des Radios.", "Play a track outside radio mode.") \
    X(S_LYRICS_INSTRUMENTAL, "Instrumental", "Instrumental") \
    X(S_LYRICS_ERROR, "Ladefehler. Lyrics erneut öffnen.", "Load failed. Reopen lyrics to retry.") \
    X(S_LYRICS_NONE, "Keine Lyrics gefunden.", "No lyrics found.") \
    X(S_H_LIST_OTHER,    "X  Abspielen / Pause     Hoch/Runter  Auswahl     Links / O  Menü     Dreieck  Weiter     Viereck  Zurück", \
                         "X  Play / Pause     Up/Down  Select     Left / O  Menu     Triangle  Next     Square  Previous") \
    X(S_H_CONTROLS,      "Links/Rechts  Taste wählen     X  Ausführen     Hoch  Spulen     Runter  Lautstärke     O  Menü", \
                         "Left/Right  Choose button     X  Activate     Up  Seek     Down  Volume     O  Menu") \
    X(S_H_PROGRESS,      "Links/Rechts  10 s spulen     X  Play/Pause     Runter / O  Steuerung", \
                         "Left/Right  Seek 10 s     X  Play/Pause     Down / O  Controls") \
    X(S_H_VOLUME,        "Links/Rechts  Lautstärke     Hoch / O  Steuerung", \
                         "Left/Right  Volume     Up / O  Controls") \
    X(S_H_LETTERS,       "Links/Rechts  Buchstabe     Runter / X  Treffer     Dreieck  Texteingabe     O  Menü", \
                         "Left/Right  Letter     Down / X  Results     Triangle  Type search     O  Menu") \
    X(S_H_SETTINGS,      "Hoch/Runter  Auswahl     X  Ausführen     Links / O  Menü", \
                         "Up/Down  Select     X  Activate     Left / O  Menu") \
    X(S_H_DOWNLOADS,     "X  Abspielen / Pause     Links  Player     Hoch / Runter  Titel wählen     Dreieck  USB-Export     O  Navigation", \
                         "X  Play / pause     Left  Player     Up / Down  Select track     Triangle  USB export     O  Navigation") \
    X(S_EX_HINT,         "Dreieck: MP3s auf USB-Stick kopieren (Hintergrundmusik)", "Triangle: copy MP3s to USB drive (background music)") \
    X(S_EX_RUNNING,      "USB-Export %d / %d - Stick nicht abziehen", "USB export %d / %d - do not remove the drive") \
    X(S_EX_DONE,         "Fertig: %d kopiert, %d vorhanden, %d Fehler", "Done: %d copied, %d present, %d failed") \
    X(S_EX_NO_USB,       "Kein USB-Stick erkannt (FAT32/exFAT)", "No USB drive detected (FAT32/exFAT)") \
    X(S_EX_NO_FILES,     "Keine MP3-Dateien zum Kopieren", "No MP3 files to copy") \
    X(S_EX_ABORTED,      "Abgebrochen nach %d Dateien (Stick voll oder entfernt?)", "Stopped after %d files (drive full or removed?)") \
    X(S_T_DL_QUEUED,     "Download gestartet",             "Download started") \
    X(S_T_DL_EXISTS,     "Schon gespeichert",              "Already saved") \
    X(S_T_DL_FULL,       "Warteschlange voll",             "Queue full") \
    X(S_DL_HDR,          "Download für Hintergrund-Wiedergabe", "Download for background playback") \
    X(S_DL_FOLDER,       "Ordner: %s",                     "Folder: %s") \
    X(S_DL_USB_OK,       "USB erkannt - der PS4-Musikplayer spielt diese Dateien im Hintergrund.", "USB detected - the PS4 music player plays these files in the background.") \
    X(S_DL_NO_USB,       "Kein USB-Stick - Dateien liegen intern (kein Hintergrund). Stick einstecken und App neu starten.", "No USB drive - files are stored internally (no background). Insert a drive and restart the app.") \
    X(S_DL_CURRENT,      "Lädt: %s",                      "Downloading: %s") \
    X(S_DL_IDLE,         "Kein Download aktiv",            "No download running") \
    X(S_DL_STATS,        "Gespeichert: %d    Fehler: %d    Warteschlange: %d", "Saved: %d    Failed: %d    Queued: %d") \
    X(S_DL_HOWTO1,       "So hörst du die Musik im Hintergrund:", "How to play the music in the background:") \
    X(S_DL_HOWTO2,       "USB in die PS4 stecken, den USB-Musikplayer öffnen und abspielen - läuft im Spiel weiter.", "Plug the USB into the PS4, open the USB Music Player and play - it keeps going in games.") \
    X(S_DL_SAVEDMARK,    "Gespeichert",                    "Saved") \
    X(S_BR_ROOT,         "Alle Alben",                     "All albums") \
    X(S_BR_ALBUM_N,      "%d Titel",                       "%d tracks") \
    X(S_DL_SORTED,       "Wird nach Alben in /data/music gespeichert.", "Saved by album under /data/music.") \
    X(S_DL_LATER,        "Hintergrund-Wiedergabe folgt in einem spaeteren Update.", "Background playback is coming in a later update.") \
    X(S_UI_SEEK,         "<  Spulen 10 s  >",              "<  Seek 10 s  >") \
    X(S_UI_NO_TRACKS,    "Keine Tracks",                   "No tracks") \
    X(S_UI_VOLUME,       "Lautstärke  %d%%",               "Volume  %d%%") \
    X(S_P_CONNECTING,    "Verbinde...",                    "Connecting...") \
    X(S_P_HTTP,          "HTTP-Fehler %d",                 "HTTP error %d") \
    X(S_P_CONN,          "Verbindung fehlgeschlagen (%d)", "Connection failed (%d)") \
    X(S_P_WAV,           "WAV-Format nicht unterstützt",   "WAV format not supported") \
    X(S_P_FAILED,        "Wiedergabe fehlgeschlagen",      "Playback failed") \
    X(S_P_NOAUDIO,       "Audioausgabe nicht verfügbar",   "Audio output not available") \
    X(S_R_SHELL,         "Wiedergabe-Plugin bereit", "Playback plugin ready") \
    X(S_R_LOCAL_WAITING, "App-Player aktiv, kein Signal vom Plugin", "App player active, no plugin heartbeat") \
    X(S_R_LOCAL_OFF,     "App-Player aktiv", "App player active") \
    X(S_D_INSTALLED,     "Plugin: installiert (plugins.ini)", "Plugin: installed (plugins.ini)") \
    X(S_D_UPDATE_BG,     "Plugin: installierte Datei ist veraltet", "Plugin: installed file is out of date") \
    X(S_D_NOT_INSTALLED, "Plugin: nicht installiert",       "Plugin: not installed") \
    X(S_R_SHELL_RUNNING, "Hintergrund (SceShellUI, lief bereits)", "Background (SceShellUI, already running)") \
    X(S_R_PENDING,       "Hintergrund-Modul startet (%s)...", "Background module starting (%s)...") \
    X(S_R_LOCAL,         "Nur in der App (%s)",            "App only (%s)") \
    X(S_R_WHY_COPY,      "Modul nicht kopierbar",          "module could not be copied") \
    X(S_R_WHY_LOAD,      "Laden fehlgeschlagen 0x%08X",    "loading failed 0x%08X") \
    X(S_R_WHY_AUDIO,     "Audio in der Shell abgelehnt 0x%08X", "audio refused in the shell 0x%08X") \
    X(S_R_WHY_NORESP,    "Modul antwortet nicht (Phase: %s)", "module not responding (phase: %s)") \
    X(S_R_WHY_DISABLED,  "Hintergrund-Modul deaktiviert", "background module disabled") \
    X(S_R_NOT_STARTED,   "nicht gestartet",                "not started") \
    X(S_D_MODE,          "Modus: %s",                      "Mode: %s") \
    X(S_D_ALREADY,       "Modul lief bereits, nicht neu geladen", "Module was already running, not reloaded") \
    X(S_D_MODULE,        "Modul v%d  Phase: %s  Audio-Port: %d  Lebenszeichen vor %lld s", \
                         "Module v%d  phase: %s  audio port: %d  last sign of life %lld s ago") \
    X(S_D_NO_STATUS,     "Modul: keine lesbare Statusdatei", "Module: no readable status file") \
    X(S_D_NO_LOG,        "bgm.log: nicht lesbar", "bgm.log: unavailable") \
    X(S_D_COPYERR,       "Kopierfehler",                   "copy error") \
    X(S_PH_NONE,         "keine",                          "none") \
    X(S_PH_START,        "Start",                          "start") \
    X(S_PH_NET,          "Netz",                           "network") \
    X(S_PH_READY,        "bereit",                         "ready")

#define I18N_ENUM(id, de, en) id,
typedef enum { I18N_LIST(I18N_ENUM) S_COUNT } StrId;
#undef I18N_ENUM

void i18n_init(void);              /* Sprache laden (settings.txt oder Systemsprache) */
Lang i18n_lang(void);
/* Kurzer zweisprachiger Text an Ort und Stelle. */
#define KZ_TR(de, en) (i18n_lang() == LANG_DE ? (de) : (en))
void i18n_set(Lang lang);          /* setzen und speichern */
const char *T(StrId id);

/* Statuscode aus player.c ("@http 404") in Anzeigetext uebersetzen */
const char *i18n_status(const char *code, char *buf, int size);
/* Modul-Phase ("netz", "bereit" ...) uebersetzen */
const char *i18n_phase(const char *phase);

#endif
