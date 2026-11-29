/**
 * @file i18n.c
 * @brief Minimal UI translation: English strings are the keys.
 * @ingroup menu
 */

#include <string.h>

#include "i18n.h"

typedef struct {
    const char *en;
    const char *de;
} translation_t;

static const translation_t german[] = {
    /* Tabs */
    { "Files", "Dateien" },
    { "History", "Verlauf" },
    { "Favorites", "Favoriten" },
    { "General", "Allgemein" },
    { "Browser", "Browser" },
    { "Audio", "Audio" },
    { "System", "System" },

    /* Settings rows */
    { "Setting                       Value", "Einstellung                   Wert" },
    { "Theme", "Design" },
    { "Language", "Sprache" },
    { "Animation Frame Rate", "Animations-Bildrate" },
    { "Screen Saver", "Bildschirmschoner" },
    { "Default Directory", "Standardordner" },
    { "Use Saves Folder", "Ordner für Spielstände" },
    { "Save Backups", "Spielstand-Backups" },
    { "Wrap File List", "Liste endlos blättern" },
    { "Show Full ROM Descriptions", "Volle Spielbeschreibung" },
    { "Show Hidden Files", "Versteckte Dateien zeigen" },
    { "Show Saves Folder", "Spielstand-Ordner zeigen" },
    { "Show Save Files", "Spielstand-Dateien zeigen" },
    { "Show Cheat Files", "Cheat-Dateien zeigen" },
    { "Sound Effects", "Soundeffekte" },
    { "Background Music", "Hintergrundmusik" },
    { "Background Music Track", "Musikstück" },
    { "In-Game Reset (L+R+Z+Start)", "Reset im Spiel (L+R+Z+Start)" },
    { "PAL60 Mode", "PAL60-Modus" },
    { "Fast Reboot ROM", "Schneller Neustart ins Spiel" },
    { "Autoload ROM", "Spiel automatisch laden" },
    { "ROM Loading Bar", "Ladebalken" },
    { "Show ROM Extensions", "Dateiendungen zeigen" },
    { "Show ROM Tags", "ROM-Tags zeigen" },
    { "Rumble Feedback", "Rumble-Feedback" },
    { "On", "An" },
    { "Off", "Aus" },
    { "Apply", "Anwenden" },
    { "A: Change\nB: Exit", "A: Ändern\nB: Zurück" },
    { "R: Options", "R: Optionen" },
    { "◀ Tabs ▶ | ▼/▲: Settings", "◀ Tabs ▶ | ▼/▲: Einstellungen" },
    { "Reset settings?\n\nA: Yes, B: Back", "Einstellungen zurücksetzen?\n\nA: Ja, B: Zurück" },
    { "Remove the background image?\n\nA: Yes        B: No", "Hintergrundbild entfernen?\n\nA: Ja        B: Nein" },
    { "Change %s from %s to %s?\n\n%s\n\nA: Yes        B: No", "%s von %s auf %s ändern?\n\n%s\n\nA: Ja        B: Nein" },
    { "Change %s from %s to %s?\n\nA: Yes        B: No", "%s von %s auf %s ändern?\n\nA: Ja        B: Nein" },
    { "Reset Settings", "Einstellungen zurücksetzen" },
    { "Remove Background", "Hintergrund entfernen" },
    { "Reboot N64 to take effect!", "N64 neu starten, um das zu übernehmen!" },

    /* Setting descriptions */
    { "Applies to the Console themes. Use 30 fps if fast motion looks combed on your TV.",
      "Gilt für die Konsolen-Designs. 30 fps wählen, falls schnelle Bewegungen am Fernseher streifig wirken." },
    { "Console themes: dims the screen after a while without input (protects plasma and OLED TVs).",
      "Konsolen-Designs: dunkelt das Bild nach einer Weile ohne Eingabe ab (schützt Plasma- und OLED-Fernseher)." },
    { "Keeps the last 5 versions of each save in the backups folder next to your saves.",
      "Bewahrt die letzten 5 Versionen jedes Spielstands im Ordner backups neben deinen Spielständen auf." },
    { "Experimental: hold L+R+Z+Start in a game to return to the menu. Needs an Expansion Pak. Turn off if a game misbehaves.",
      "Experimentell: Im Spiel L+R+Z+Start halten, um ins Menü zurückzukehren. Braucht ein Expansion Pak. Ausschalten, falls ein Spiel Probleme macht." },
    { "Warning: PAL60 may darken the display; edit menu/config.ini to recover.",
      "Achtung: PAL60 kann das Bild verdunkeln; zum Zurücksetzen menu/config.ini bearbeiten." },

    /* Context menus */
    { "Controller Pak manager", "Controller Pak verwalten" },
    { "Menu settings", "Menü-Einstellungen" },
    { "Time (RTC) settings", "Uhrzeit (RTC) einstellen" },
    { "Device information", "Geräte-Infos" },
    { "Show entry properties", "Eigenschaften anzeigen" },
    { "Delete selected entry", "Eintrag löschen" },
    { "Set current directory as default", "Ordner als Standard setzen" },
    { "Extract selected entry", "Eintrag entpacken" },
    { "Add to favorites", "Zu Favoriten hinzufügen" },
    { "Set CIC Type", "CIC-Typ festlegen" },
    { "Set Save Type", "Speichertyp festlegen" },
    { "Set TV Type", "TV-Norm festlegen" },
    { "Use Cheats", "Cheats verwenden" },
    { "Use Patches", "Patches verwenden" },
    { "Clear RDRAM on boot", "RDRAM beim Start leeren" },
    { "In-game reset", "Reset im Spiel" },
    { "Save backups", "Spielstand-Backups" },
    { "Cover", "Cover" },
    { "Box back", "Rückseite" },
    { "Spine", "Seite" },
    { "Cartridge", "Modul" },
    { "Screenshot", "Screenshot" },
    { "No backups yet", "Noch keine Backups" },
    { "Restore the save from %s?\n\nYour current save is kept as the newest backup.\n\nA: Yes        B: No",
      "Spielstand vom %s wiederherstellen?\n\nDein aktueller Spielstand bleibt als neuestes Backup erhalten.\n\nA: Ja        B: Nein" },
    { "Save restored.\n\nA: OK", "Spielstand wiederhergestellt.\n\nA: OK" },
    { "Restoring the save failed.\n\nA: OK", "Wiederherstellen fehlgeschlagen.\n\nA: OK" },
    { "Datel Code Editor", "Datel-Code-Editor" },
    { "Set ROM to autoload", "Spiel automatisch laden" },
    { "Automatic", "Automatisch" },
    { "Enabled", "Aktiviert" },
    { "Disabled", "Deaktiviert" },
    { "None", "Keiner" },

    /* Classic browser / lists */
    { "%s\n^%02XB: Back^00", "%s\n^%02XB: Zurück^00" },
    { "^%02XStart: Settings^00\n^%02XR:  Options^00", "^%02XStart: Einstellungen^00\n^%02XR:  Optionen^00" },
    { "C-▼/▲ Fast Scroll | ◀ Tabs ▶ \n%s", "C-▼/▲ Schnell | ◀ Tabs ▶ \n%s" },
    { "C-▼/▲ Fast Scroll | ◀ Tabs ▶ \n\n", "C-▼/▲ Schnell | ◀ Tabs ▶ \n\n" },
    { "A: Enter", "A: Öffnen" },
    { "A: Load", "A: Laden" },
    { "A: Show", "A: Anzeigen" },
    { "A: View", "A: Ansehen" },
    { "A: Play", "A: Spielen" },
    { "A: Open", "A: Öffnen" },
    { "A: Info", "A: Infos" },
    { "** no entries **", "** keine Einträge **" },
    { "A: Load Game\n\n", "A: Spiel laden\n\n" },
    { "R: Remove item\n\n", "R: Eintrag entfernen\n\n" },
    { "▼/▲ Scroll | ◀ Tabs ▶\n%s", "▼/▲ Blättern | ◀ Tabs ▶\n%s" },
    { "No favorites yet - press Z on a game to add it", "Noch keine Favoriten - Z auf einem Spiel drücken" },
    { "No games played yet", "Noch keine Spiele gespielt" },

    /* Console / Showcase browser */
    { "A: Start", "A: Starten" },
    { "A: Versions", "A: Versionen" },
    { "A: Continue", "A: Weiter" },
    { "Continue", "Weiter" },
    { "Continue: %s", "Weiter: %s" },
    { "Folder", "Ordner" },
    { "N64 game", "N64-Spiel" },
    { "N64 game  |  %s  |  %.4s  |  %s", "N64-Spiel  |  %s  |  %.4s  |  %s" },
    { "N64 game  |  %.4s  |  %s", "N64-Spiel  |  %.4s  |  %s" },
    { "%s\nB: Back", "%s\nB: Zurück" },
    { "N64 game  |  %s", "N64-Spiel  |  %s" },
    { "This folder is empty", "Dieser Ordner ist leer" },
    { "Added to favorites", "Zu Favoriten hinzugefügt" },
    { "Removed from favorites", "Aus Favoriten entfernt" },
    { "%d versions - choose one to start", "%d Versionen - eine zum Starten wählen" },
    { "A: Start    B: Back    ▲▼: Choose", "A: Starten    B: Zurück    ▲▼: Wählen" },
    { "N64 game  |  %d versions%s%s", "N64-Spiel  |  %d Versionen%s%s" },
    { "%d versions", "%d Versionen" },
    { "Last played%s%s  |  %.4s", "Zuletzt gespielt%s%s  |  %.4s" },
    { "Last played%s%s", "Zuletzt gespielt%s%s" },
    { "Played recently (#%d)%s%s  |  %.4s", "Kürzlich gespielt (#%d)%s%s  |  %.4s" },
    { "Played recently (#%d)%s%s", "Kürzlich gespielt (#%d)%s%s" },
    { "Recently Played in Row", "Zuletzt gespielte vorne" },
    { "8 games", "8 Spiele" },
    { "4 games", "4 Spiele" },
    { "1 game", "1 Spiel" },
    { "Time (RTC)", "Uhrzeit" },
    { "Settings", "Einstellungen" },
    { "Device info", "Geräte-Infos" },
    { "◀ ▶ Shortcuts\n▲ Games", "◀ ▶ Symbole\n▲ Spiele" },
    { "◀ ▶ Browse  C◀▶: A-Z\n▼ Shortcuts  Z: Favorite", "◀ ▶ Blättern  C◀▶: A-Z\n▼ Symbole  Z: Favorit" },
    { "Start: Menu\nR: Options", "Start: Menü\nR: Optionen" },
    { "◀ ▶ Shortcuts\nB: List", "◀ ▶ Symbole\nB: Liste" },
    { "▲▼ Browse  C: A-Z\n◀ Shortcuts  Z: Favorite", "▲▼ Blättern  C: A-Z\n◀ Symbole  Z: Favorit" },

    /* Game details */
    { "Save type", "Speichertyp" },
    { "Search", "Suche" },
    { "No matches", "Keine Treffer" },
    { "Party: show games for", "Party: Spiele zeigen für" },
    { "All games", "Alle Spiele" },
    { "2+ players", "2+ Spieler" },
    { "3+ players", "3+ Spieler" },
    { "4 players", "4 Spieler" },
    { "%d+ players", "%d+ Spieler" },
    { "\"%s\"  |  %d+ players", "\"%s\"  |  %d+ Spieler" },
    { "%s   B: clear", "%s   B: löschen" },
    { "%d games", "%d Spiele" },
    { "Reading player counts... %d%%", "Lese Spielerzahlen... %d%%" },
    { "A: Type   B: Delete   Start: Search", "A: Tippen   B: Löschen   Start: Suchen" },
    { "Space", "Leertaste" },
    { "Delete", "Löschen" },
    { "Played", "Gespielt" },
    { "Never", "Noch nie" },
    
    { "< 1 min", "< 1 Min." },
    { "%d min", "%d Min." },
    { "Startup Animation", "Startanimation" },
    { "On power-on", "Beim Einschalten" },
    { "Always", "Immer" },
    { "Put your own logo at menu/startup_logo.png on the SD card to spin it instead of the cube.", "Eigenes Logo als menu/startup_logo.png auf die SD legen, dann dreht sich dieses statt des Würfels." },
    { "Players", "Spieler" },
    { "Region", "Region" },
    { "Expansion Pak", "Expansion Pak" },
    { "Rumble Pak", "Rumble Pak" },
    { "Transfer Pak", "Transfer Pak" },
    { "Cheats", "Cheats" },
    { "Patches", "Patches" },
    { "Supported", "Unterstützt" },
    { "Not used", "Nicht genutzt" },
    { "Unspecified", "Keine Angabe" },
    { "Recommended", "Empfohlen" },
    { "Required", "Erforderlich" },
    { "May require ROM patch", "Evtl. ROM-Patch nötig" },
    { "Unknown", "Unbekannt" },
    { "Global (Region-free)", "Weltweit (regionsfrei)" },
    { "A   Start game", "A   Spiel starten" },
    { "R   Options", "R   Optionen" },
    { "A: Start\nB: Back\n", "A: Starten\nB: Zurück\n" },
    { "Start: Adv. Info\n◀ Change image ▶\n", "Start: Details\n◀ Bild wechseln ▶\n" },
    { "L|Z: Extra Info\nR: Options\n", "L|Z: Mehr Infos\nR: Optionen\n" },
    { "A: Launch ROM\nB: Back\n", "A: Spiel starten\nB: Zurück\n" },
    { "Start: Adv. Info\n◀ Change game image ▶\n", "Start: Details\n◀ Bild wechseln ▶\n" },
    { "L|Z: Extra Info\nR: Adv. Options\n", "L|Z: Mehr Infos\nR: Optionen\n" },
    { "This ROM requires an Expansion Pak\nwhich was not detected.\n\nIt may not run correctly without one.\n\nA: Continue anyway, B: Cancel\n",
      "Dieses Spiel braucht ein Expansion Pak,\nes wurde aber keins gefunden.\n\nOhne läuft es eventuell nicht richtig.\n\nA: Trotzdem starten, B: Abbrechen\n" },
};

static menu_language_t current_language = LANGUAGE_ENGLISH;

void i18n_set_language (menu_language_t language) {
    current_language = (language >= 0 && language < LANGUAGE_COUNT) ? language : LANGUAGE_ENGLISH;
}

menu_language_t i18n_get_language (void) {
    return current_language;
}

const char *tr (const char *english) {
    if (!english || current_language == LANGUAGE_ENGLISH) {
        return english;
    }
    for (size_t i = 0; i < sizeof(german) / sizeof(german[0]); i++) {
        if (german[i].en[0] == english[0] && strcmp(german[i].en, english) == 0) {
            return german[i].de;
        }
    }
    return english;
}
