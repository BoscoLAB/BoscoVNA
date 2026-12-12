/*
 * BoscoVNA by DA6BOC: German user interface. The program is written with English text;
 * gfx_text() passes every text through lang(), which looks it up here when Deutsch is chosen.
 * Text that is put together at run time translates its fixed parts with lang() itself.
 * Copyright (C) 2026 BoscoLab (DA6BOC). GPL v3 or later.
 */
#include <string.h>
#include "ui.h"

typedef struct { const char *en, *de; } tr_t;
static const tr_t de[] = {
  /* tabs and common */
  {"ANTENNA", "ANTENNE"}, {"CABLE", "KABEL"}, {"SPECTRUM", "SPEKTRUM"}, {"CAL", "KAL"},
  {"NO CAL", "KEINE KAL"}, {"HOLD", "HALT"}, {"CAL ?", "KAL ?"}, {"CAL ~", "KAL ~"},
  {"on", "an"}, {"off", "aus"}, {"running", "läuft"}, {"on hold", "angehalten"},
  {"RUN / HOLD", "LAUF / HALT"}, {"CANCEL", "ABBRUCH"}, {"\x85 BACK", "\x85 ZURÜCK"},
  {"Measuring\x82", "Messe\x82"}, {"exact", "exakt"}, {"interpolated", "interpoliert"},
  {"not calibrated", "nicht kalibriert"}, {"CALIBRATE", "KALIBRIEREN"}, {"CURSOR", "CURSOR"},
  {"Cursor", "Cursor"}, {"Cursor  ", "Cursor  "}, {"manual", "manuell"},
  /* VNA screen */
  {"TRACE", "KURVE"}, {"FORMAT", "FORMAT"}, {"CHANNEL", "KANAL"}, {"SCALE", "SKALA"},
  {"MARKER", "MARKER"}, {"STIMULUS", "FREQUENZ"}, {"TRACE 1", "KURVE 1"}, {"TRACE 2", "KURVE 2"},
  {"TRACE 3", "KURVE 3"}, {"TRACE 4", "KURVE 4"}, {"Phase", "Phase"}, {"All traces off", "Alle Kurven aus"},
  {"AUTO SCALE", "AUTOSKALA"}, {"SCALE +", "SKALA +"}, {"SCALE -", "SKALA -"}, {"REF UP", "REF HOCH"},
  {"REF DOWN", "REF RUNTER"}, {"DEFAULT", "STANDARD"}, {"SMOOTH", "GLÄTTEN"}, {"AVERAGE", "MITTELN"}, {"3 points", "3 Punkte"}, {"5 points", "5 Punkte"}, {"9 points", "9 Punkte"}, {"2 sweeps", "2 Sweeps"}, {"4 sweeps", "4 Sweeps"}, {"8 sweeps", "8 Sweeps"}, {"MARKER 1", "MARKER 1"},
  {"DELTA", "DELTA"}, {"to M1, on", "zu M1, an"}, {"SEARCH MIN", "SUCHE MIN"}, {"SEARCH MAX", "SUCHE MAX"},
  {"TO CENTER", "ZUR MITTE"}, {"ZOOM AT MARKER", "ZOOM AM MARKER"}, {"span / 4", "Spanne / 4"},
  {"START", "START"}, {"STOP", "STOPP"}, {"CENTER", "MITTE"}, {"SPAN", "SPANNE"}, {"POINTS", "PUNKTE"},
  {"SPEED", "TEMPO"}, {"Fast", "Schnell"}, {"Normal", "Normal"}, {"Precise", "Genau"},
  {"START FREQUENCY", "STARTFREQUENZ"}, {"STOP FREQUENCY", "STOPPFREQUENZ"},
  {"CENTER FREQUENCY", "MITTENFREQUENZ"},
  /* antenna */
  {"LOWEST SWR", "NIEDRIGSTES SWR"}, {"SWR AT CURSOR", "SWR AM CURSOR"}, {"Impedance", "Impedanz"},
  {"Return loss", "Rückflussdämpfung"}, {"2:1 bandwidth", "Bandbreite SWR 2"}, {"Resonance", "Resonanz"},
  {"SWR never below 2", "SWR nie unter 2"}, {"outside the sweep", "außerhalb des Sweeps"},
  {"very good match", "sehr gut angepasst"}, {"good match", "gut angepasst"},
  {"usable, tuner advised", "brauchbar, Tuner empfohlen"}, {"poor match", "schlecht angepasst"},
  {"Choose a band", "Band wählen"}, {"BAND", "BAND"}, {"WIDER", "BREITER"}, {"BAND ONLY", "NUR BAND"},
  {"follows minimum", "folgt dem Minimum"}, {"not for this band", "nicht für dieses Band"},
  {"Calibrated for this band", "Für dieses Band kalibriert"},
  /* cable */
  {"Largest reflection at", "Größte Reflexion bei"}, {"At the reflection", "An der Reflexion"},
  {"Cable, velocity factor", "Kabel, Verkürzungsfaktor"}, {"Reflection (impulse)", "Reflexion (Impuls)"},
  {"Impedance (step), \x80", "Impedanz (Sprung), \x80"}, {"CABLE TYPE", "KABELTYP"}, {"LENGTH", "LÄNGE"},
  {"VIEW", "ANSICHT"}, {"impedance", "Impedanz"}, {"reflection", "Reflexion"}, {"Custom", "Eigener"},
  {"Ladder line", "Hühnerleiter"}, {"not for this range", "nicht für diesen Bereich"},
  {"Calibrated for this range", "Für diesen Bereich kalibriert"}, {"0 to ", "0 bis "},
  /* spectrum */
  {"EXPERIMENTAL", "EXPERIMENTELL"}, {"Peak  ", "Spitze  "}, {"  max 0 dBm", "  max. 0 dBm"},
  {"REF LEVEL", "REF-PEGEL"}, {"OFFSET +1", "OFFSET +1"}, {"OFFSET -1", "OFFSET -1"},
  {"MAX HOLD", "MAX HALTEN"}, {"PEAK TO CENTER", "SPITZE ZUR MITTE"}, {"auto ", "auto "},
  /* calibration */
  {"Calibration", "Kalibrierung"}, {"  to  ", "  bis  "}, {" points", " Punkte"},
  {"Sweep differs from the calibration: values are interpolated", "Sweep weicht von der Kalibrierung ab: Werte werden interpoliert"},
  {"PORT 1 + 2", "PORT 1 + 2"}, {"measured", "gemessen"}, {"tap to measure", "zum Messen tippen"},
  {"optional", "optional"}, {"Open standard on PORT 1", "Open-Standard an PORT 1"},
  {"Short standard on PORT 1", "Short-Standard an PORT 1"}, {"50 \x80 load on PORT 1", "50-\x80-Last an PORT 1"},
  {"Cable from PORT 1 to PORT 2", "Kabel von PORT 1 zu PORT 2"}, {"Loads on PORT 1 and PORT 2", "Lasten an PORT 1 und PORT 2"},
  {"Tap APPLY to use it, then SAVE it to a slot", "APPLY tippen, dann in einem Slot SPEICHERN"},
  {"Connect each standard and tap its card.", "Standard anschließen und seine Karte antippen."},
  {"OPEN, SHORT and LOAD correct S11. THRU (and ISOLATION) correct S21.", "OPEN, SHORT und LOAD korrigieren S11, THRU (und ISOLATION) S21."},
  {"SLOT ", "SLOT "}, {"empty", "leer"}, {"NEW", "NEU"}, {"APPLY", "ANWENDEN"}, {"SAVE", "SPEICHERN"},
  {"LOAD", "LOAD"}, {"RECALL", "LADEN"}, {"OFF", "AUS"}, {"no correction", "keine Korrektur"}, {"active", "aktiv"},
  {"outside range", "außerhalb"}, {"SAVE 1", "SPEICHERN 1"}, {"SAVE 2", "SPEICHERN 2"}, {"SAVE 3", "SPEICHERN 3"},
  {"LOAD 1", "LADEN 1"}, {"LOAD 2", "LADEN 2"}, {"LOAD 3", "LADEN 3"}, {"MEASURE", "MESSEN"},
  {"Step ", "Schritt "}, {" of ", " von "},
  {"Measure the standards first", "Erst die Standards messen"}, {"Calibration applied", "Kalibrierung angewendet"},
  {"Correction off", "Korrektur aus"}, {"Apply a calibration first", "Erst eine Kalibrierung anwenden"},
  {"Saving\x82", "Speichere\x82"}, {"Saved", "Gespeichert"}, {"Save failed", "Speichern fehlgeschlagen"},
  {"Loaded, sweep set to its range", "Geladen, Sweep auf ihren Bereich gesetzt"}, {"Slot is empty", "Slot ist leer"},
  {"No signal, check the hardware", "Kein Signal, Hardware prüfen"},
  /* setup */
  {"Device", "Gerät"}, {"Firmware", "Firmware"}, {"Hardware", "Hardware"}, {"Processor", "Prozessor"},
  {"Display", "Display"}, {"Generator", "Generator"}, {"Receiver", "Empfänger"}, {"Sampling", "Abtastung"},
  {"Battery", "Akku"}, {"Range", "Bereich"}, {"Touch", "Touch"}, {"stopped", "gestoppt"},
  {"Si5351 found", "Si5351 gefunden"}, {"Si5351 missing", "Si5351 fehlt"},
  {"AIC3204 found", "AIC3204 gefunden"}, {"AIC3204 missing", "AIC3204 fehlt"},
  {"10 kHz to 1.5 GHz", "10 kHz bis 1,5 GHz"}, {"calibrated", "kalibriert"}, {"Controls", "Bedienung"},
  {"Tap a tab to change the screen.", "Tab antippen wechselt die Ansicht."},
  {"Drag on a chart to move the marker.", "Ziehen im Diagramm: Marker."},
  {"Rocker up and down: marker step.", "Wippe hoch und runter: Marker."},
  {"Rocker press: run or hold.", "Wippe drücken: Lauf oder Halt."},
  {"Rocker press long: menu back.", "Wippe lang drücken: Menü zurück."},
  {"Settings are kept only after", "Einstellungen bleiben nur nach"},
  {"SAVE. Calibrations are", "SPEICHERN erhalten. Kalibrierungen"},
  {"kept in their slots (CAL screen).", "liegen in ihren Slots (KAL)."},
  {"TOUCH CAL", "TOUCH KAL"}, {"SCREEN", "BILD"}, {"ports left", "Ports links"}, {"ports right", "Ports rechts"},
  {"settings to flash", "Einstellungen"}, {"RESET", "ZURÜCKSETZEN"}, {"defaults", "Standard"},
  {"tap again", "nochmal tippen"}, {"PAGE", "SEITE"}, {"device", "Gerät"}, {"credits", "Info"},
  {"LANGUAGE", "SPRACHE"}, {"USB", "USB"}, {"connected", "verbunden"}, {"waiting", "wartet"},
  {"Settings saved", "Einstellungen gespeichert"}, {"Defaults restored (not saved yet)", "Standard geladen (noch nicht gespeichert)"},
  {"Touch calibration", "Touch-Kalibrierung"}, {"Press the rocker to cancel", "Wippe drücken bricht ab"},
  {"Touch the centre of the cross  (", "Mitte des Kreuzes berühren  ("}, {" of 4)", " von 4)"},
  {"Touch calibrated and saved", "Touch kalibriert und gespeichert"}, {"Touch calibrated, save failed", "Touch kalibriert, Speichern fehlgeschlagen"},
  {"Touch calibration failed", "Touch-Kalibrierung fehlgeschlagen"},
  {"Touch calibration failed, try again", "Touch-Kalibrierung fehlgeschlagen, nochmal"},
  {"Touch not calibrated yet, see SETUP", "Touch noch nicht kalibriert, siehe SETUP"},
  {"Si5351 not found", "Si5351 nicht gefunden"}, {"Codec not found", "Codec nicht gefunden"},
  {"Written from scratch by Rudolf Schuba, DA6BOC (BoscoLab).", "Komplett neu geschrieben von Rudolf Schuba, DA6BOC (BoscoLab)."},
  {"BoscoFab is a company of BoscoLab, Rudolf Schuba, DA6BOC.", "BoscoFab ist eine Firma von BoscoLab, Rudolf Schuba, DA6BOC."},
  {"Free software under the GNU GPL version 3 or later.", "Freie Software unter der GNU GPL Version 3 oder neuer."},
  {"No warranty. Source code: github.com/BoscoLAB", "Ohne Gewähr. Quelltext: github.com/BoscoLAB"},
  {"With thanks to:", "Dank an:"},
  {"edy555 and the NanoVNA community for the original design,", "edy555 und die NanoVNA-Community für das Original,"},
  {"BH5HNU for the NanoVNA-F hardware,", "BH5HNU für die NanoVNA-F-Hardware,"},
  {"DiSlord for the Si5351 frequency plan (NanoVNA-D, GPL),", "DiSlord für den Si5351-Frequenzplan (NanoVNA-D, GPL),"},
  {"HamRadioDude for DipStick, which this device ran before.", "HamRadioDude für DipStick, das vorher hier lief."},
  {"Typefaces Inter and Overpass (SIL Open Font License).", "Schriften Inter und Overpass (SIL Open Font License)."},
  {"by DA6BOC for the NanoVNA-F HW3.1, version " BOSCOVNA_VERSION, "von DA6BOC für den NanoVNA-F HW3.1, Version " BOSCOVNA_VERSION},
  {"by DA6BOC", "von DA6BOC"}, {"for NanoVNA-F HW3.1", "für NanoVNA-F HW3.1"},
  {"Version " BOSCOVNA_VERSION "   GPL v3", "Version " BOSCOVNA_VERSION "   GPL v3"},
  {"A company of BoscoLab, Rudolf Schuba, DA6BOC", "Eine Firma von BoscoLab, Rudolf Schuba, DA6BOC"},
  {"BoscoVNA stopped", "BoscoVNA angehalten"},
  {"Please send a photo of this screen to da6boc@darc.de. Power off and on to restart.", "Bitte ein Foto an da6boc@darc.de schicken. Aus- und einschalten zum Neustart."},
  {"Contact: da6boc@darc.de", "Kontakt: da6boc@darc.de"},
};

const char *lang(const char *s) {
  if (cfg.lang != 1 || !s || !*s) return s;
  for (unsigned i = 0; i < sizeof de / sizeof de[0]; i++)
    if (de[i].en[0] == s[0] && !strcmp(de[i].en, s)) return de[i].de;
  return s;
}
