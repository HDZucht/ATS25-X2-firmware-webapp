// =====================================================================================
// Haus.ino — Erweiterung der IU4ALH-Firmware 5.3b für das ATS25-X2
//
// 5.3b.2 (HDZ 2026-12-16 abends): „mach eine Webapp, die mit dem gerät verbinden kann … über WLAN
// … aber gleichermaßen über den serial port“, „set time“, EiBi hochladen, LIGHT → EIBI ▼,
// INFO → EIBI ▲, RETRO → PLUGIN („in der USB-App verwalten wir plugins“).
//   4. Ein Befehlssatz für USB und WLAN: hausCommand(); WLAN über /api/cmd?c=…
//   5. Uhr stellen: T <Unix-Sekunden UTC> (die Webapp schickt die Browserzeit beim Verbinden).
//   6. EiBi-Sprung N +/-: nächste Frequenz mit Sendung jetzt (ohne Uhr: nächste Frequenz der Liste).
//   7. Plugins = kleine Befehlsfolgen in /plug/<name>.txt (dieselben Befehle + WAIT/LOOP/BEEP/STOP),
//      PLUGIN-Knopf startet/stoppt das aktive Plugin. Kein Interpreter: passt in 157 KB freien Platz.
//   8. Hochladen über USB: UP eibi|app <Byte>, danach Blöcke zu 1024 Byte, je Block Quittung „OK <n>“.
//
// 5.3b.7 (HDZ 2026-12-16 nachts): „unter dem laut leise schieberegler noch einen schieber für den squelch
// und knöpfe für den agc on off und den att on off und evtl. zugang zur memorybank … dialog für store und del
// mit ner listbox … und einen knopf für edit“; „die verbindung zum frequenzregler und drehregler ist nicht
// 100% echtzeit, die frage ist nach der kadenz“.
//   9. Q <0..50> Squelch (RSSI-Schwelle dBµV wie das Original), AGC AN|AUS, ATT <1..37>|AUS.
//  10. Speicherbank (75 Plätze im EEPROM, Original MemoBank): ML Liste, MR/MS/MN/MD <platz 1..75> [name].
//  11. PUSH AN: über USB eine Zeile „@{…}“, sobald sich Frequenz, Betriebsart, Lautstärke, Squelch, AGC/ATT,
//      EiBi-Zeile oder Menü ändern (Prüfung alle 100 ms). Vorher kam der Stand nur mit der 1-s-Abfrage.
//  12. 5.3b.8: auch während des Suchlaufs (SeekFreq → hausSeekProgress), HDZ: „nur nicht beim scannen in echtzeit“.
//
// HDZ 2026-12-16: „die 5.3b ist gut, eine fernsteuerung braucht nicht so viel
// lautstärke, frequenz, und ich finde der 5.3 fehlt wifi und es fehlt eibi“
//
// Drei Teile, alle aus dem Wartezyklus von loop() über hausLoop() bedient:
//   1. WLAN: Zugangsdaten in NVS (Preferences "haus"), Verbindung im Hintergrund.
//      Kein Netz nach 20 s → eigenes Netz „ATS25-Setup“ (192.168.4.1) mit Einrichtungsseite.
//      Zeit per NTP, Zeitzone Europa/Berlin mit Sommerzeit.
//   2. Fernsteuerung: Webseite http://ats25.local, JSON-API /api/status und /api/set,
//      dieselben Befehle als Textzeilen über USB (115200 Baud).
//   3. EiBi: /eibi.bin im LittleFS (Partition "spiffs"), 48-Byte-Sätze nach kHz sortiert,
//      erzeugt von tools/eibi2bin.py. Anzeige in der RSSI/SNR-Zeile bei AM/SSB.
//
// Why: Die 5.3b wartete in setup() endlos auf ein fest eincodiertes WLAN; das ist entfernt.
// Invariant: Fernsteuerung greift nur, wenn das Hauptbild offen ist (kein Menü), und nutzt
//            denselben Weg wie der Speicherabruf (bandIdx/currentMode → BandSet → setFrequency).
// Pitfall: Keine Struct-Parameter in Funktionen dieser Datei — Arduino setzt Prototypen an
//          den Dateianfang, vor die Struct-Definition.
// =====================================================================================

// HAUS_VERSION steht in ATS25_haus.ino (wird dort schon beim Startbild gebraucht)
#define HAUS_AP_SSID "ATS25-Setup"
#define HAUS_HOST    "ats25"
#define HAUS_TZ      "CET-1CEST,M3.5.0,M10.5.0/3"

String hausCommand(String l, bool fromPlugin);   // Vorabdeklarationen (Arduino erzeugt hier keine)
String hausPlugStart(String n);
void   hausPlugStop(const char* why);
String hausEibiStep(int dir);
void   hausApplyTx();
void   hausWebSetup();
String hausJsonEscape(String s);

struct __attribute__((packed)) HausEibiRec {
  uint16_t khz;
  uint16_t start;      // Minuten UTC
  uint16_t stop;       // Minuten UTC, 1440 = 24:00
  uint8_t  days;       // Bit0 = Mo … Bit6 = So
  uint8_t  flags;      // Bit0 = unregelmäßig
  char     station[28];
  char     lang[4];
  char     target[4];
  char     itu[4];
};

Preferences      hausPrefs;
WebServer        hausWeb(80);
DNSServer        hausDns;
HTTPUpdateServer hausOta;
HausEibiRec      hausRec;
File             hausEibiFile;
File             hausUploadFile;

String   hausSsid, hausPass;
bool     hausWifiOn      = true;
bool     hausApActive    = false;
bool     hausWasUp       = false;
bool     hausMdns        = false;
bool     hausFsOk        = false;
unsigned long hausStaStart = 0, hausLastCheck = 0, hausLastEibi = 0;
uint32_t hausEibiCount   = 0;
char     hausEibiSeason[9] = "";
uint16_t hausEibiLastKhz = 0;
int      hausEibiLastMin = -2;
String   hausEibiText    = "";
bool     hausEibiDirty   = false;
uint16_t hausLastAmKhz   = 0;
String   hausSerialLine  = "";
// Plugins
String   hausPlugActive  = "";          // Name des Plugins am PLUGIN-Knopf (NVS "plug")
String   hausPlugName    = "";          // läuft gerade
String   hausPlugText    = "";
int      hausPlugPos     = 0;
bool     hausPlugRun     = false;
unsigned long hausPlugWaitUntil = 0, hausPlugLoopAt = 0;
// WLAN-Wechsel verzögert: kommt der Befehl über WLAN, muss die Antwort noch raus, bevor die Verbindung fällt
int      hausWifiPend    = 0;           // 1 = neues Netz, 2 = vergessen, 3 = aus
String   hausPendSsid, hausPendPass;
// Sendeleistung in 0,25-dBm-Schritten (wie wifi_power_t). Messung 16.12.: der CH340 des Radios meldet sich
// bei WLAN-Verkehr vom USB ab (an zwei Macs, jedes Kabel, zwei Hubs; WLAN aus → stabil). Weniger Leistung = kleinere
// Stromspitzen. Messreihe 16.12.2026 (je ~3 min): 19,5 und 11 dBm → Ausfall ~1/min;
// 5 und 2 dBm → kein Ausfall, WLAN steht (−63 dBm). Standard daher 5 dBm.
int8_t   hausTxQ         = 20;
bool     hausWebUp       = false;       // Webserver erst starten, wenn WLAN einmal an war (Netzstapel)
unsigned long hausPendAt = 0;
// PUSH (5.3b.7): Webapp schaltet es über USB ein; nach einem Neustart aus, damit ein Terminal nicht zugeschüttet wird
bool     hausPush        = false;
String   hausPushPrev    = "";
unsigned long hausPushLast = 0;

// ------------------------------------------------------------------ Zeit ----------
int hausUtcMinutes() {
  time_t t = time(nullptr);
  if (t < 1700000000) return -1;
  struct tm g;
  gmtime_r(&t, &g);
  return g.tm_hour * 60 + g.tm_min;
}

int hausUtcWeekdayBit() {               // Bit0 = Mo … Bit6 = So
  time_t t = time(nullptr);
  struct tm g;
  gmtime_r(&t, &g);
  return (g.tm_wday + 6) % 7;
}

String hausUtcString() {
  int m = hausUtcMinutes();
  if (m < 0) return "";
  char b[8];
  sprintf(b, "%02d:%02d", m / 60, m % 60);
  return String(b);
}

// ------------------------------------------------------------------ EiBi ----------
void hausEibiOpen() {
  hausEibiCount = 0;
  hausEibiSeason[0] = 0;
  if (hausEibiFile) hausEibiFile.close();
  if (!hausFsOk || !LittleFS.exists("/eibi.bin")) return;
  hausEibiFile = LittleFS.open("/eibi.bin", "r");
  if (!hausEibiFile) return;
  char head[16];
  if (hausEibiFile.read((uint8_t*)head, 16) != 16 || memcmp(head, "EIBI", 4) != 0) {
    hausEibiFile.close();
    return;
  }
  memcpy(&hausEibiCount, head + 4, 4);
  memcpy(hausEibiSeason, head + 8, 8);
  hausEibiSeason[8] = 0;
  if (hausEibiFile.size() != 16 + hausEibiCount * sizeof(HausEibiRec)) hausEibiCount = 0;
  Serial.printf("HAUS EiBi %s: %u Eintraege\n", hausEibiSeason, (unsigned)hausEibiCount);
}

bool hausEibiRead(uint32_t i) {
  if (i >= hausEibiCount) return false;
  hausEibiFile.seek(16 + i * sizeof(HausEibiRec));
  return hausEibiFile.read((uint8_t*)&hausRec, sizeof(HausEibiRec)) == sizeof(HausEibiRec);
}

uint32_t hausEibiLowerBound(uint16_t khz) {
  uint32_t lo = 0, hi = hausEibiCount;
  while (lo < hi) {
    uint32_t mid = (lo + hi) / 2;
    hausEibiRead(mid);
    if (hausRec.khz < khz) lo = mid + 1; else hi = mid;
  }
  return lo;
}

bool hausEibiOnAir(int nowMin, int dayBit) {      // prüft hausRec
  if (nowMin < 0) return false;
  if (hausRec.days && !(hausRec.days & (1 << dayBit))) return false;
  if (hausRec.start <= hausRec.stop) return nowMin >= hausRec.start && nowMin < hausRec.stop;
  return nowMin >= hausRec.start || nowMin < hausRec.stop;   // über Mitternacht
}

String hausRecField(const char* p, int n) {
  char b[32];
  int k = 0;
  while (k < n && k < 31 && p[k]) { b[k] = p[k]; k++; }
  b[k] = 0;
  return String(b);
}

String hausRecTimes() {
  char b[12];
  sprintf(b, "%02d%02d-%02d%02d", hausRec.start / 60, hausRec.start % 60, hausRec.stop / 60, hausRec.stop % 60);
  return String(b);
}

// Displayzeile: max. 29 Zeichen, damit das „KHz“ rechts frei bleibt (RSSI/SNR endete bei x=180).
String hausEibiLookup(uint16_t khz, int nowMin) {
  if (!hausEibiCount) return "";
  int dayBit = nowMin >= 0 ? hausUtcWeekdayBit() : 0;
  uint32_t i = hausEibiLowerBound(khz);
  uint32_t firstIdx = 0xFFFFFFFF;
  for (; i < hausEibiCount && hausEibiRead(i) && hausRec.khz == khz; i++) {
    if (firstIdx == 0xFFFFFFFF) firstIdx = i;
    if (hausEibiOnAir(nowMin, dayBit)) {
      String n = hausRecField(hausRec.station, 28);
      if (n.length() > 18) n = n.substring(0, 18);
      return n + " " + hausRecTimes();
    }
  }
  if (nowMin < 0 && firstIdx != 0xFFFFFFFF) {             // ohne Uhrzeit: erster Eintrag, mit „?“
    hausEibiRead(firstIdx);
    String n = hausRecField(hausRec.station, 28);
    if (n.length() > 17) n = n.substring(0, 17);
    return "?" + n + " " + hausRecTimes();
  }
  return "";
}

void hausEibiUpdate() {
  if (currentMode == FM || !hausEibiCount) {
    if (hausEibiText.length()) { hausEibiText = ""; hausEibiDirty = true; }
    return;
  }
  uint16_t khz = si4735.getCurrentFrequency();
  int nowMin = hausUtcMinutes();
  if (khz == hausEibiLastKhz && nowMin == hausEibiLastMin) return;
  hausEibiLastKhz = khz;
  hausEibiLastMin = nowMin;
  String t = hausEibiLookup(khz, nowMin);
  if (t != hausEibiText) { hausEibiText = t; hausEibiDirty = true; }
}

// Für showRSSI(): true = EiBi-Zeile gezeichnet, RSSI/SNR entfällt.
bool hausDrawEibiLine() {
  if (hausEibiDirty) {
    tft.fillRect(0, YFreqDispl + 75, 182, 9, TFT_BLACK);
    hausEibiDirty = false;
  }
  if (!hausEibiText.length()) return false;
  tft.setTextSize(1);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  tft.drawString(hausEibiText, XFreqDispl + 4, YFreqDispl + 75);
  return true;
}

// ------------------------------------------------------------------ Abstimmen ------
bool hausMenuOpen() {
  if (!(FirstLayer || ThirdLayer)) return true;
  return HamBand || Modebut || FREQbut || STEPbut || BroadBand || BandWidth || PRESbut ||
         SCANbut || RETRObut || MEMObut || SETUPbut || SEEK || VOLbut || AGCgainbut;
}

int hausModeFromString(String m) {
  m.toUpperCase();
  if (m == "AM")  return AM;
  if (m == "LSB") return LSB;
  if (m == "USB") return USB;
  if (m == "FM")  return FM;
  return -1;
}

// f: AM in kHz, FM in 10-kHz-Einheiten (10170 = 101,70 MHz). mode -1 = automatisch.
String hausTune(uint32_t f, bool fm, int mode) {
  if (hausMenuOpen()) return "Menue am Radio offen";
  if (fm) {
    if (f < band[0].minimumFreq || f > band[0].maximumFreq) return "FM-Frequenz ausserhalb";
  } else if (f < 153 || f > 30000) return "Frequenz ausserhalb 153-30000 kHz";
  int nb = fm ? 0 : bandFreq((float)f);
  int nm;
  if (fm) nm = FM;
  else if (mode >= 0 && mode != FM) nm = mode;
  else if (currentMode == FM || currentMode == CW) nm = (bandMode[nb] == CW) ? USB : bandMode[nb];
  else nm = currentMode;
  bool redraw = false;
  if (bandIdx != nb || currentMode != nm) {
    if (nb == 0 && currentAGCgain > 26) currentAGCgain = previousAGCgain = 26;   // wie Bandwahl: FM max. 26
    bandIdx = nb;
    currentMode = nm;
    band[bandIdx].currentFreq = f;
    BandSet();
    redraw = true;
  }
  si4735.setFrequency(f);
  band[bandIdx].currentFreq = si4735.getFrequency();
  currentFrequency = band[bandIdx].currentFreq;
  if (!fm) hausLastAmKhz = currentFrequency;
  if (redraw) returnLayer(); else FreqDispl();
  return "";
}

String hausSetVolume(int v) {
  if (v < 0) v = 0;
  if (v > 63) v = 63;
  si4735.setVolume(v);
  currentVOL = v;
  return "";
}

String hausApply(String f, String m, String v, String d) {
  String err = "";
  if (v.length()) err = hausSetVolume(v.toInt());
  int mode = m.length() ? hausModeFromString(m) : -1;
  if (m.length() && mode < 0) return "Betriebsart unbekannt: " + m;
  bool curFm = (currentMode == FM);
  uint32_t cur = si4735.getCurrentFrequency();
  if (f.length()) {
    f.replace(",", ".");
    float x = f.toFloat();
    if (f.indexOf('.') >= 0 && x < 200) {                  // MHz
      if (x >= 64 && x <= 108 && (mode < 0 || mode == FM)) err = hausTune(lround(x * 100), true, FM);
      else err = hausTune(lround(x * 1000), false, mode);
    } else {
      uint32_t k = (uint32_t)x;
      if (k >= 64000 && k <= 108000) err = hausTune(k / 10, true, FM);
      else err = hausTune(k, false, mode);
    }
  } else if (d.length()) {
    long n = (long)cur + d.toInt();
    if (n > 0) err = hausTune((uint32_t)n, curFm, curFm ? FM : currentMode);
  } else if (mode >= 0) {
    if (mode == FM && !curFm) err = hausTune(band[0].currentFreq, true, FM);
    else if (mode != FM && curFm) {
      uint32_t k = hausLastAmKhz ? hausLastAmKhz : band[2].currentFreq;
      err = hausTune(k, false, mode);
    } else if (mode != FM && mode != currentMode) err = hausTune(cur, false, mode);
  }
  return err;
}

// ------------------------------------------------------------------ Squelch, AGC, ATT (5.3b.7) ---
// Ends:     Squelch und Verstärkungsregelung des SI4732 fernbedienbar machen, ohne den Weg am Radio zu ändern.
// Ways:     dieselben Variablen wie die Knöpfe SQUELCH, AGC, ATT des Originals (currentSquelch, AGCgain, currentAGCgain).
// Provides: hausSetSquelch(), hausSetAgc(); Befehle Q, AGC, ATT in hausCommand(); Felder sq/agc/att/attMax im Status.
// Ensures:  Werte überleben den Neustart, weil das Original storage.SquelchVal/AGCgain/currentAGCgain periodisch ins EEPROM schreibt.
// Why:      HDZ 2026-12-16: „unter dem laut leise schieberegler noch einen schieber für den squelch und knöpfe
//           für den agc on off und den att on off“ (README E24, E25).

/// Squelch-Schwelle setzen.
/// rein: q in dBµV (RSSI), wird auf MinSQUELCH..MaxSQUELCH (0..50) begrenzt; 0 = Squelch offen.
/// raus: "" (kein Fehlerfall). Nebenwirkung: keine Anzeige; das Original prüft alle 150 ms in showtimeRSSI().
/// Pitfall: previousSquelch MUSS mitgezogen werden. Sonst läuft in loop() der Zweig „Squelch Adjustment“, und der
///          schreibt den Squelchwert per ledcWrite(LedChannelforTFT, …) in die Display-Helligkeit (Eigenheit des
///          Originals, am Radio sichtbar als Helligkeitssprung beim Verstellen).
String hausSetSquelch(int q) {
  if (q < MinSQUELCH) q = MinSQUELCH;                   // Grenzen wie der Encoder am Radio
  if (q > MaxSQUELCH) q = MaxSQUELCH;
  currentSquelch = previousSquelch = q;                 // beide gleich → loop() sieht keine Änderung (Pitfall oben)
  return "";
}

/// AGC/ATT setzen, drei Zustände wie AGCgain im Original:
///   mode 1 = AGC an (SI4732 regelt) · mode 0 = AGC aus, volle Verstärkung · mode 2 = feste Dämpfung att.
/// rein: att = Dämpfungsstufe, nur bei mode 2; begrenzt auf 1..37 (AM/SSB) bzw. 1..26 (FM), MaxAGCgainAM/FM.
/// raus: "". Nebenwirkung: SI4732 sofort umgestellt; Hauptbild neu gezeichnet (Kasten AGC/ATT n), wenn kein Menü offen.
/// Why:  direkt setAutomaticGainControl statt checkAGC(): checkAGC() handelt nur, wenn der Chip-Zustand nicht passt,
///       und tut beim Wechsel ATT → AGC aus nichts (AGC ist bei ATT schon „aus“, die Dämpfung bliebe stehen).
/// Invariant: previousAGCgain == currentAGCgain, sonst setzt der Zweig in loop() AGCgain wieder auf 2 (ATT an).
String hausSetAgc(int mode, int att) {
  if (mode == 2) {
    int mx = si4735.isCurrentTuneFM() ? MaxAGCgainFM : MaxAGCgainAM;   // FM hat weniger Stufen
    if (att < MinAGCgain) att = MinAGCgain;
    if (att > mx) att = mx;
    currentAGCgain = previousAGCgain = att;             // Invariant oben
    AGCgain = 2;
    si4735.setAutomaticGainControl(1, currentAGCgain);  // AGCDIS=1, AGCIDX=Stufe
  } else {
    AGCgain = mode ? 1 : 0;
    si4735.setAutomaticGainControl(mode ? 0 : 1, 0);    // an: AGCDIS=0 · aus: AGCDIS=1, Index 0 = keine Dämpfung
  }
  if (!hausMenuOpen()) FreqDispl();                     // in Menüs nicht übermalen (wie hausTune)
  return "";
}

// ------------------------------------------------------------------ Speicherbank (5.3b.7) ---------
// Ends:     die 75 Speicherplätze des Radios aus der App lesen, abrufen, belegen, benennen, löschen.
// Ways:     unmittelbar auf MemoBank[] des Originals, danach saveMemo() (EEPROM ab offsetMemoEEPROM, nur geänderte Bytes).
// Means:    Satz je Platz: freq (uint16: AM kHz, FM 10-kHz-Einheiten) · band (Bandindex + Betriebsart * 32) ·
//           Name[21] (mit Leerzeichen aufgefüllt, ohne Nullbyte). Leer = freq außerhalb 153..30000, so prüft das Original.
// Provides: Befehle ML, MR, MS, MN, MD; Feld memN im Status.
// Expects:  Plätze heißen nach außen 1..75 wie in der MEMO-Liste am Radio (displMEMO zählt ab 1).
// Fails:    "Platz 1-75" · "Platz n ist leer" · "Menue am Radio offen" (Abruf) · "Speicherliste am Radio offen" (Änderung).
// Why:      HDZ 2026-12-16: „zugang zur memorybank … dialog für store und del mit ner listbox … und einen knopf für edit,
//           damit man sendernamen schön editieren kann“ (README E26). Keine eigene Liste im LittleFS: eine Wahrheit
//           mit MEMO am Radio.

/// Platznummer aus dem Befehlsargument. rein: "1".."75" · raus: Index 0..74, -1 = ungültig.
int hausMemSlot(String a) {
  a.trim();
  int n = a.toInt();                                    // toInt liest bis zum ersten Nicht-Ziffer-Zeichen
  return (n >= 1 && n <= lastMemoBank + 1) ? n - 1 : -1;
}

/// Platz belegt? Dieselbe Prüfung wie der Abruf am Radio (sonst ErrorBeep dort).
bool hausMemUsed(int i) { return MemoBank[i].freq >= 153 && MemoBank[i].freq <= 30000; }

/// Namen in einen Platz schreiben. rein: nm beliebig · Ergebnis: höchstens 21 Zeichen ASCII 32..126, Rest Leerzeichen.
/// Why: die Schrift am Radio (tftRusPrint, Tahoma-Fonts) zeigt ASCII sicher; UTF-8-Umlaute ergäben Zeichensalat.
///      Die Webapp schreibt ä → ae schon vorher um, hier fällt alles andere still weg.
/// Invariant: Name[] ist immer voll belegt (wie im Original), nie mit Nullbyte abgeschlossen.
void hausMemSetName(int i, String nm) {
  nm.trim();
  int n = 0;
  for (unsigned k = 0; k < nm.length() && n < 21; k++) {
    uint8_t ch = nm[k];
    if (ch >= 32 && ch < 127) MemoBank[i].Name[n++] = ch;   // Schrift am Radio: ASCII sicher
  }
  while (n < 21) MemoBank[i].Name[n++] = ' ';               // auffüllen wie addMemoName im Original
}

/// Alle Plätze als JSON: {"memN":75,"mem":[{"i":1,"khz":…,"fm":…,"mode":…,"band":…,"name":…}, {"i":2}, …]}.
/// Leere Plätze nur mit "i", damit die Listbox alle 75 Zeilen zeigt. khz wie im Status (FM in kHz, also freq*10).
/// Pitfall: alte Namen aus Memory.h können Bytes ≥ 128 enthalten (Kyrillisch im Fontcode des Originals);
///          die gehen als \u00XX raus, damit das JSON gültig bleibt.
/// Größe: ~3–4 KB, über USB ~0,3 s.
String hausMemListJson() {
  String j = "{\"memN\":" + String(lastMemoBank + 1) + ",\"mem\":[";
  for (int i = 0; i <= lastMemoBank; i++) {
    if (i) j += ",";
    j += "{\"i\":" + String(i + 1);
    if (hausMemUsed(i)) {
      int b = MemoBank[i].band & 0x1F, m = MemoBank[i].band >> 5;   // untere 5 Bit Band, obere 3 Bit Betriebsart
      bool fm = (m == FM);
      j += ",\"khz\":" + String(fm ? MemoBank[i].freq * 10UL : (unsigned long)MemoBank[i].freq);
      j += ",\"fm\":" + String(fm ? "true" : "false");
      j += ",\"mode\":\"" + String(m <= CW ? bandModeDesc[m] : "?") + "\"";      // Schutz gegen kaputte EEPROM-Bytes
      j += ",\"band\":\"" + String(b <= lastBand ? band[b].bandName : "?") + "\"";
      String n = "";
      for (int k = 0; k < 21; k++) {
        uint8_t ch = MemoBank[i].Name[k];
        if (!ch) break;
        if (ch == '"' || ch == '\\') { n += '\\'; n += (char)ch; }              // JSON-Escape
        else if (ch >= 32 && ch < 127) n += (char)ch;
        else if (ch >= 128) { char h[8]; snprintf(h, sizeof h, "\\u%04x", ch); n += h; }   // Pitfall oben
      }
      n.trim();                                                                  // Füll-Leerzeichen weg
      j += ",\"name\":\"" + n + "\"";
    }
    j += "}";
  }
  return j + "]}";
}

/// Platz abrufen (MR n): stimmt das Radio auf Frequenz, Band und Betriebsart des Platzes ab.
/// Ways: Schritt für Schritt wie der Abruf in der MEMO-Liste am Radio (Touch-Zweig MEMObut), Abschluss wie hausTune().
/// raus: "" oder Fehlertext (Fails im Blockkopf). Nebenwirkung: BandSet() bei Band-/Betriebsartwechsel, Bild neu.
/// Invariant: nur ohne offenes Menü (hausMenuOpen), sonst würde ein Menübild übermalt.
String hausMemRecall(String a) {
  int i = hausMemSlot(a);
  if (i < 0) return "Platz 1-" + String(lastMemoBank + 1);
  if (!hausMemUsed(i)) return "Platz " + String(i + 1) + " ist leer";
  if (hausMenuOpen()) return "Menue am Radio offen";
  int nb = MemoBank[i].band & 0x1F, nm = MemoBank[i].band >> 5;
  if (nb > lastBand || nm > CW) return "Platz " + String(i + 1) + " hat ungueltiges Band";   // nie BandSet mit Unsinn
  bool redraw = false;
  if (bandIdx != nb || currentMode != nm) {                  // wie Abruf am Radio (MEMObut-Liste)
    if (nb == 0 && currentAGCgain > 26) currentAGCgain = previousAGCgain = 26;   // FM kennt nur 26 Stufen (wie Bandwahl)
    bandIdx = nb;
    currentMode = nm;
    band[bandIdx].currentFreq = MemoBank[i].freq;            // BandSet() stimmt auf currentFreq ab
    BandSet();
    redraw = true;
  }
  si4735.setFrequency(MemoBank[i].freq);
  band[bandIdx].currentFreq = MemoBank[i].freq;
  currentFrequency = band[bandIdx].currentFreq;
  if (nm != FM) hausLastAmKhz = currentFrequency;            // M AM aus FM kehrt hierher zurück (hausApply)
  if (redraw) returnLayer(); else FreqDispl();               // Bandwechsel: ganzes Bild, sonst nur Frequenz
  return "";
}

/// Platz ändern: op 'S' = laufende Frequenz speichern (MS n [Name]) · 'N' = nur Namen ändern (MN n Name) ·
/// 'D' = löschen (MD n). rein: a = "n [Name]". raus: "" oder Fehlertext. Nebenwirkung: saveMemo() → EEPROM.commit().
/// Why: Ablehnen, solange am Radio die MEMO-Liste offen ist: dort stünde sonst der alte Inhalt, und ein laufendes
///      ADD/EDIT am Radio (MEMOadd) würde unsere Änderung beim OK wieder überschreiben.
/// Pitfall: Betriebsart muss in 3 Bit passen (band = Bandindex + Modus*32); FM 0 … CW 4 tun das.
String hausMemEdit(char op, String a) {
  a.trim();
  int sp = a.indexOf(' ');
  int i = hausMemSlot(sp > 0 ? a.substring(0, sp) : a);
  String nm = sp > 0 ? a.substring(sp + 1) : "";             // Name darf Leerzeichen enthalten
  if (i < 0) return "Platz 1-" + String(lastMemoBank + 1);
  if (MEMObut) return "Speicherliste am Radio offen";
  if (op == 'S') {
    MemoBank[i].freq = si4735.getCurrentFrequency();         // wie ADD am Radio (dort getFrequency, gleicher Wert)
    MemoBank[i].band = bandIdx + currentMode * 32;
    hausMemSetName(i, nm);
  } else if (op == 'N') {
    if (!hausMemUsed(i)) return "Platz " + String(i + 1) + " ist leer";
    hausMemSetName(i, nm);
  } else {
    MemoBank[i].freq = 0;                                    // so löscht das Original (DEL setzt freq = 0)
    MemoBank[i].band = 0;
    hausMemSetName(i, "");                                   // zusätzlich Name leeren: kein Rest in der Liste
  }
  saveMemo();                                                // schreibt nur geänderte Bytes, dann commit
  return "";
}

// ------------------------------------------------------------------ PUSH (5.3b.7) ---------
// Ends:     Drehen am Radio kommt in der App ohne Verzug an (vorher bis zu 1 s, Abfrage 1×/s).
// Ways:     hausLoop() vergleicht alle 100 ms diese kurze Zeile mit der zuletzt gesendeten; bei Unterschied „@{…}“.
// Why:      HDZ 2026-12-16: „die verbindung zum frequenzregler und drehregler ist nicht 100% echtzeit, die frage ist
//           nach der kadenz“ (README E27).
// Pitfall:  Serial.print blockiert, bis die Bytes draußen sind (115200 Baud ≈ 11 Byte/ms). Der volle Status (~700 Byte)
//           hielte loop() ~60 ms an und bremste den Drehgeber-Zweig; diese Zeile hat ~150 Byte (~14 ms).
//           WLAN-/Akku-/Uhr-Felder fehlen absichtlich; die liefert die 1-s-Abfrage S.
// Invariant: Zeile beginnt mit '@' — die Webapp ordnet sie keinem Befehl zu (Antworten beginnen mit { [ OK ERR).

/// Kurzer Zustand für PUSH: khz, fm, mode, band, vol, sq, agc, att, menu, eibi. Dient zugleich als Vergleichsschlüssel.
String hausPushJson() {
  bool fm = (currentMode == FM);
  uint32_t f = si4735.getCurrentFrequency();                 // gepufferter Wert der Bibliothek, kein I2C-Zugriff
  String j = "{\"khz\":" + String(fm ? f * 10 : f);
  j += ",\"fm\":" + String(fm ? "true" : "false");
  j += ",\"mode\":\"" + String(bandModeDesc[currentMode]) + "\"";
  j += ",\"band\":\"" + String(band[bandIdx].bandName) + "\"";
  j += ",\"vol\":" + String(si4735.getVolume());
  j += ",\"sq\":" + String(currentSquelch);
  j += ",\"agc\":" + String(AGCgain) + ",\"att\":" + String(currentAGCgain);
  j += ",\"menu\":" + String(hausMenuOpen() ? "true" : "false");
  j += ",\"eibi\":\"" + hausJsonEscape(hausEibiText) + "\"}";   // EiBi-Zeile folgt der Frequenz bis 250 ms später
  return j;
}

/// Suchlauf-Fortschritt als PUSH (5.3b.8). Aufgerufen aus SeekFreq() des Originals, das die Bibliothek bei jedem
/// Suchschritt ruft (seekStationProgress). rein: f wie si4735 (AM kHz, FM 10-kHz-Einheiten). Sendet höchstens alle 100 ms
/// „@{"khz":…,"seek":true}“ (~30 Byte, ~3 ms bei 115200 Baud).
/// Why: HDZ 2026-12-16: „die instrumente laufen gut mit, nur nicht beim scannen in echtzeit, da wird dann der endstand
///      eingetragen … ein psychologischer glitch“. Während des Suchlaufs läuft hausLoop() nicht (die Bibliothek hält
///      loop() fest), also kam bisher erst der Endstand an.
/// Pitfall: Über WLAN hilft das nicht: SK über /api/cmd blockiert den Webserver bis zum Ende des Suchlaufs, und am Radio
///          gestartete Suchläufe halten ihn ebenso an. Die Webapp zeigt dort weiter nur den Endstand.
/// Invariant: nur wenn PUSH an ist (Webapp über USB); die Endzeile ohne "seek" schickt hausLoop() danach von selbst.
void hausSeekProgress(uint16_t f) {
  static unsigned long last = 0;
  if (!hausPush || millis() - last < 100) return;      // gedrosselt: der Chip meldet Schritte schneller als nötig
  last = millis();
  Serial.println("@{\"khz\":" + String(currentMode == FM ? f * 10UL : (unsigned long)f) + ",\"seek\":true}");
}

// ------------------------------------------------------------------ Status ---------
String hausJsonEscape(String s) {
  s.replace("\\", "\\\\");
  s.replace("\"", "\\\"");
  s.replace("\n", "\\n");
  s.replace("\r", "");
  s.replace("\t", " ");
  return s;
}

String hausStatusJson() {
  bool fm = (currentMode == FM);
  uint32_t f = si4735.getCurrentFrequency();
  String j = "{";
  j += "\"version\":\"" HAUS_VERSION "\",";
  j += "\"up\":" + String(millis() / 1000) + ",";              // Sekunden seit Start: zeigt Neustarts beim Port-Öffnen
  j += "\"khz\":" + String(fm ? f * 10 : f) + ",";
  j += "\"fm\":" + String(fm ? "true" : "false") + ",";
  j += "\"mode\":\"" + String(bandModeDesc[currentMode]) + "\",";
  j += "\"band\":\"" + String(band[bandIdx].bandName) + "\",";
  j += "\"vol\":" + String(si4735.getVolume()) + ",";
  j += "\"rssi\":" + String(NewRSSI) + ",";
  j += "\"snr\":" + String(NewSNR) + ",";
  j += "\"sq\":" + String(currentSquelch) + ",";                                  // Squelch dBµV, 0 = offen
  j += "\"agc\":" + String(AGCgain) + ",";                                        // 1 AGC an · 0 aus · 2 ATT
  j += "\"att\":" + String(currentAGCgain) + ",";
  j += "\"attMax\":" + String(si4735.isCurrentTuneFM() ? MaxAGCgainFM : MaxAGCgainAM) + ",";
  j += "\"memN\":" + String(lastMemoBank + 1) + ",";
  j += "\"menu\":" + String(hausMenuOpen() ? "true" : "false") + ",";
  j += "\"utc\":\"" + hausUtcString() + "\",";
  j += "\"epoch\":" + String((uint32_t)(hausUtcMinutes() < 0 ? 0 : time(nullptr))) + ",";
  j += "\"plugin\":\"" + hausJsonEscape(hausPlugActive) + "\",";
  j += "\"plugRun\":\"" + (hausPlugRun ? hausJsonEscape(hausPlugName) : String("")) + "\",";
  j += "\"eibi\":\"" + hausJsonEscape(hausEibiText) + "\",";
  j += "\"eibiCount\":" + String(hausEibiCount) + ",";
  j += "\"eibiSeason\":\"" + String(hausEibiSeason) + "\",";
  bool wup = hausWifiOn && WiFi.status() == WL_CONNECTED;
  j += "\"won\":" + String(hausWifiOn ? "true" : "false") + ",";                 // WLAN eingeschaltet
  j += "\"wsaved\":\"" + hausJsonEscape(hausSsid) + "\",";                      // gespeichertes Netz
  j += "\"wssid\":\"" + (wup ? hausJsonEscape(WiFi.SSID()) : String("")) + "\",";
  j += "\"wrssi\":" + String(wup ? WiFi.RSSI() : 0) + ",";
  j += "\"wap\":" + String(hausApActive ? "true" : "false") + ",";
  j += "\"wtx\":" + String(hausTxQ / 4.0, 1) + ",";                                 // Sendeleistung dBm (eingestellt)
  j += "\"wtxist\":" + String(hausWifiOn ? WiFi.getTxPower() / 4.0 : 0, 1) + ",";      // tatsächlich im Funkteil
  j += "\"bat\":" + String(3.724 * analogRead(BAT_INFO) / 2047, 2) + ",";            // Akku V, Formel wie Original               // Einrichtungsnetz ATS25-Setup offen
  j += "\"ip\":\"" + (wup ? WiFi.localIP().toString() : String("")) + "\"";
  j += "}";
  return j;
}

// Sender im Bereich [lo, hi] kHz; onlyNow = nur gerade auf Sendung. Max. 120 Einträge.
String hausEibiListJson(uint16_t lo, uint16_t hi, bool onlyNow) {
  int nowMin = hausUtcMinutes();
  int dayBit = nowMin >= 0 ? hausUtcWeekdayBit() : 0;
  String j = "[";
  int n = 0;
  for (uint32_t i = hausEibiLowerBound(lo); i < hausEibiCount && n < 120 && hausEibiRead(i) && hausRec.khz <= hi; i++) {
    bool on = hausEibiOnAir(nowMin, dayBit);
    if (onlyNow && nowMin >= 0 && !on) continue;
    if (n) j += ",";
    j += "{\"khz\":" + String(hausRec.khz) + ",\"t\":\"" + hausRecTimes() + "\",\"s\":\"" +
         hausJsonEscape(hausRecField(hausRec.station, 28)) + "\",\"l\":\"" + hausRecField(hausRec.lang, 4) +
         "\",\"z\":\"" + hausRecField(hausRec.target, 4) + "\",\"c\":\"" + hausRecField(hausRec.itu, 4) +
         "\",\"on\":" + String(on ? 1 : 0) + "}";
    n++;
  }
  return j + "]";
}

// ------------------------------------------------------------------ Webseiten ------
const char HAUS_PAGE[] PROGMEM = R"HTML(<!doctype html><html lang="de"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>ATS25</title><style>
body{font-family:-apple-system,system-ui,sans-serif;background:#111;color:#ddd;margin:0;padding:12px;max-width:560px}
.f{font:600 44px ui-monospace,Menlo,monospace;color:#7fd}.s{color:#999;font-size:14px}.e{color:#6cf;min-height:1.2em}
button{background:#234;color:#eee;border:1px solid #456;border-radius:6px;padding:8px 10px;font-size:15px;margin:2px}
button.on{background:#264;border-color:#4a6}input{font-size:18px;padding:6px;width:9em;background:#222;color:#eee;border:1px solid #555}
input[type=range]{width:100%}table{border-collapse:collapse;width:100%;font-size:13px}td{padding:3px 4px;border-bottom:1px solid #2a2a2a}
tr:hover{background:#1d2a33;cursor:pointer}.off{color:#666}a{color:#6cf}.err{color:#f86}
</style></head><body>
<div class="f" id="f">–</div><div class="s" id="i"></div><div class="e" id="e"></div><div class="err" id="err"></div>
<p><input id="q" placeholder="kHz oder MHz" inputmode="decimal"><button onclick="tune()">Los</button></p>
<p id="st"></p>
<p id="md"></p>
<p>Lautstärke <span id="vv"></span><br><input type="range" id="v" min="0" max="63" oninput="vol(this.value)"></p>
<h3>EiBi in diesem Band <label class="s"><input type="checkbox" id="now" checked onchange="list()" style="width:auto"> nur jetzt</label></h3>
<table id="l"></table>
<p class="s"><a href="/app">Webapp</a> · <a href="/wifi">WLAN</a> · <a href="/eibi">EiBi-Datei</a> · <a href="/update">Firmware</a> · <span id="ver"></span></p>
<script>
let S={},vt=0,lastBand='';
const $=id=>document.getElementById(id);
async function api(q){let r=await fetch('/api/set?'+q);let t=await r.text();$('err').textContent=r.ok?'':t;poll();}
function tune(){api('f='+encodeURIComponent($('q').value));}
function step(d){api('d='+d);}
function mode(m){api('m='+m);}
function vol(v){$('vv').textContent=v;clearTimeout(vt);vt=setTimeout(()=>api('v='+v),120);}
function fmt(s){return s.fm?(s.khz/1000).toFixed(2)+' MHz':s.khz+' kHz';}
async function poll(){try{let s=await (await fetch('/api/status')).json();S=s;
$('f').textContent=fmt(s);$('i').textContent=s.band+' · '+s.mode+' · RSSI '+s.rssi+' dBµV · SNR '+s.snr+' dB'+(s.utc?' · '+s.utc+' UTC':'')+(s.menu?' · Menü am Radio offen':'');
$('e').textContent=s.eibi;$('ver').textContent='v'+s.version+(s.eibiCount?' · EiBi '+s.eibiSeason+' ('+s.eibiCount+')':' · keine EiBi-Datei');
if(document.activeElement!==$('v')){$('v').value=s.vol;$('vv').textContent=s.vol;}
let st=s.fm?[[-10,'−0,1'],[10,'+0,1']]:(s.mode=='AM'?[[-5,'−5'],[-1,'−1'],[1,'+1'],[5,'+5']]:[[-1,'−1'],[1,'+1']]);
$('st').innerHTML=st.map(x=>'<button onclick="step('+x[0]+')">'+x[1]+'</button>').join('');
$('md').innerHTML=['AM','LSB','USB','FM'].map(m=>'<button class="'+(s.mode==m?'on':'')+'" onclick="mode(\''+m+'\')">'+m+'</button>').join('');
if(s.band!==lastBand){lastBand=s.band;list();}}catch(e){}}
async function list(){if(!S.khz||S.fm){$('l').innerHTML='';return;}
let r=await fetch('/api/eibi?band=1&now='+($('now').checked?1:0));let a=await r.json();
$('l').innerHTML=a.map(x=>'<tr class="'+(x.on?'':'off')+'" onclick="api(\'f='+x.khz+'\')"><td>'+x.khz+'</td><td>'+x.s+'</td><td>'+x.l+'</td><td>'+x.z+'</td><td>'+x.t+'</td></tr>').join('')||'<tr><td>nichts</td></tr>';}
poll();setInterval(poll,1000);setInterval(list,60000);
</script></body></html>)HTML";

String hausPageHead(String title) {
  return "<!doctype html><html lang=de><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
         "<title>" + title + "</title><style>body{font-family:-apple-system,system-ui,sans-serif;background:#111;color:#ddd;padding:12px;max-width:520px}"
         "input,select,button{font-size:17px;padding:6px;margin:4px 0;width:100%;box-sizing:border-box}a{color:#6cf}</style></head><body><h2>" + title + "</h2>";
}

void hausHandleWifiGet() {
  int n = WiFi.scanNetworks();
  String h = hausPageHead("ATS25 · WLAN");
  h += "<p>Verbunden: " + (WiFi.status() == WL_CONNECTED ? WiFi.SSID() + " (" + WiFi.localIP().toString() + ")" : String("nein")) + "</p>";
  h += "<form method=post action=/wifi><label>Netz</label><select name=s>";
  for (int i = 0; i < n; i++) {
    String s = WiFi.SSID(i);
    if (!s.length()) continue;
    h += "<option" + String(s == hausSsid ? " selected" : "") + ">" + s + "</option>";
  }
  h += "</select><label>oder Name von Hand</label><input name=s2 placeholder='leer lassen, wenn oben gewählt'>";
  h += "<label>Passwort</label><input name=p type=password><button>Speichern und verbinden</button></form>";
  h += "<p>Danach erreichbar unter <a href='http://" HAUS_HOST ".local'>http://" HAUS_HOST ".local</a>.</p>";
  h += "<form method=post action=/wifi/aus><button>WLAN aus bis zum nächsten Einschalten</button></form>";
  h += "<p><a href=/>zurück</a></p></body></html>";
  WiFi.scanDelete();
  hausWeb.send(200, "text/html; charset=utf-8", h);
}

void hausSaveWifi(String s, String p) {
  hausSsid = s;
  hausPass = p;
  hausPrefs.putString("ssid", s);
  hausPrefs.putString("pass", p);
  WiFi.disconnect(false, false);
  WiFi.begin(hausSsid.c_str(), hausPass.c_str());
  hausStaStart = millis();
}

void hausHandleWifiPost() {
  String s = hausWeb.arg("s2");
  if (!s.length()) s = hausWeb.arg("s");
  if (!s.length()) { hausWeb.send(400, "text/plain; charset=utf-8", "Kein Netz angegeben"); return; }
  String h = hausPageHead("ATS25 · WLAN");
  h += "<p>Gespeichert. Das Radio verbindet sich jetzt mit <b>" + s + "</b>.</p>"
       "<p>Handy oder Mac wieder ins Heimnetz und dann <a href='http://" HAUS_HOST ".local'>http://" HAUS_HOST ".local</a> öffnen. "
       "Die IP-Adresse steht auch im Startprotokoll über USB.</p></body></html>";
  hausWeb.send(200, "text/html; charset=utf-8", h);
  delay(300);
  hausSaveWifi(s, hausWeb.arg("p"));
}

void hausWifiOff() {
  hausWifiOn = false;
  hausApActive = false;
  hausDns.stop();
  if (hausMdns) { MDNS.end(); hausMdns = false; }
  hausWasUp = false;
  WiFi.disconnect(true, false);
  WiFi.mode(WIFI_OFF);
  Serial.println("HAUS WLAN aus");
}

void hausHandleEibiGet() {
  String h = hausPageHead("ATS25 · EiBi");
  h += "<p>Geladen: " + (hausEibiCount ? String(hausEibiSeason) + ", " + String(hausEibiCount) + " Einträge" : String("keine Datei")) + "</p>"
       "<p>Neue Datei (eibi.bin aus <code>tools/eibi2bin.py</code>):</p>"
       "<form method=post action=/eibi enctype=multipart/form-data><input type=file name=f accept=.bin><button>Hochladen</button></form>"
       "<p><a href=/>zurück</a></p></body></html>";
  hausWeb.send(200, "text/html; charset=utf-8", h);
}

// Hochladen per WLAN (multipart), Ziel /eibi.bin oder /app.html; erst nach vollständigem Empfang ersetzt.
void hausHandleUpload(bool eibi) {
  HTTPUpload& up = hausWeb.upload();
  if (up.status == UPLOAD_FILE_START) {
    if (eibi) { if (hausEibiFile) hausEibiFile.close(); hausEibiCount = 0; }
    hausUploadFile = LittleFS.open("/up.tmp", "w");
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (hausUploadFile) hausUploadFile.write(up.buf, up.currentSize);
  } else if (up.status == UPLOAD_FILE_END || up.status == UPLOAD_FILE_ABORTED) {
    if (hausUploadFile) hausUploadFile.close();
    const char* path = eibi ? "/eibi.bin" : "/app.html";
    if (up.status == UPLOAD_FILE_END) {
      LittleFS.remove(path);
      LittleFS.rename("/up.tmp", path);
    } else LittleFS.remove("/up.tmp");
    if (eibi) {
      hausEibiOpen();
      hausEibiLastKhz = 0;
      if (ThirdLayer && !hausMenuOpen()) DrawButThla();
    }
  }
}

void hausWebSetup() {
  hausWeb.on("/", HTTP_GET, []() { hausWeb.send_P(200, "text/html; charset=utf-8", HAUS_PAGE); });
  hausWeb.on("/api/status", HTTP_GET, []() { hausWeb.send(200, "application/json", hausStatusJson()); });
  hausWeb.on("/api/set", HTTP_GET, []() {
    String err = hausApply(hausWeb.arg("f"), hausWeb.arg("m"), hausWeb.arg("v"), hausWeb.arg("d"));
    if (err.length()) hausWeb.send(409, "text/plain; charset=utf-8", err);
    else hausWeb.send(200, "application/json", hausStatusJson());
  });
  hausWeb.on("/api/eibi", HTTP_GET, []() {
    uint16_t lo, hi;
    if (hausWeb.hasArg("band")) {
      lo = band[bandIdx].minimumFreq;
      hi = band[bandIdx].maximumFreq;
    } else {
      lo = hausWeb.arg("von").toInt();
      hi = hausWeb.hasArg("bis") ? hausWeb.arg("bis").toInt() : lo;
    }
    if (currentMode == FM && hausWeb.hasArg("band")) { hausWeb.send(200, "application/json", "[]"); return; }
    hausWeb.send(200, "application/json", hausEibiListJson(lo, hi, hausWeb.arg("now") != "0"));
  });
  hausWeb.on("/wifi", HTTP_GET, hausHandleWifiGet);
  hausWeb.on("/wifi", HTTP_POST, hausHandleWifiPost);
  hausWeb.on("/wifi/aus", HTTP_POST, []() {
    hausWeb.send(200, "text/plain; charset=utf-8", "WLAN aus. Einschalten: Radio aus und wieder an.");
    delay(300);
    hausWifiOff();
  });
  hausWeb.on("/eibi", HTTP_GET, hausHandleEibiGet);
  hausWeb.on("/eibi", HTTP_POST, []() {
    if (hausWeb.hasArg("api")) hausWeb.send(200, "application/json", hausStatusJson());
    else { hausWeb.sendHeader("Location", "/eibi"); hausWeb.send(303); }
  }, []() { hausHandleUpload(true); });
  hausWeb.on("/eibi.bin", HTTP_GET, []() {                 // Webapp holt die Liste fürs Zeitwerkzeug
    if (!hausFsOk || !LittleFS.exists("/eibi.bin")) { hausWeb.send(404, "text/plain", "keine EiBi-Datei"); return; }
    File f = LittleFS.open("/eibi.bin", "r");
    hausWeb.streamFile(f, "application/octet-stream");
    f.close();
  });
  hausWeb.on("/app", HTTP_GET, []() {                      // Webapp vom Radio (ohne USB-Teil)
    if (!hausFsOk || !LittleFS.exists("/app.html")) {
      hausWeb.send(404, "text/plain; charset=utf-8", "Webapp noch nicht aufs Radio gelegt (in der Webapp: Wartung → App aufs Radio)");
      return;
    }
    File f = LittleFS.open("/app.html", "r");
    hausWeb.streamFile(f, "text/html; charset=utf-8");
    f.close();
  });
  hausWeb.on("/app", HTTP_POST, []() { hausWeb.send(200, "text/plain; charset=utf-8", "OK app"); },
             []() { hausHandleUpload(false); });
  hausWeb.on("/api/cmd", HTTP_GET, []() {                  // derselbe Befehlssatz wie über USB
    String r = hausCommand(hausWeb.arg("c"), false);
    String type = (r.startsWith("{") || r.startsWith("[")) ? "application/json" : "text/plain; charset=utf-8";
    hausWeb.send(r.startsWith("ERR") ? 409 : 200, type, r);
  });
  hausWeb.on("/api/cmd", HTTP_POST, []() {                 // wie GET, Befehl im Rumpf (WLAN-Passwort nicht in der URL)
    String r = hausCommand(hausWeb.arg("plain"), false);
    String type = (r.startsWith("{") || r.startsWith("[")) ? "application/json" : "text/plain; charset=utf-8";
    hausWeb.send(r.startsWith("ERR") ? 409 : 200, type, r);
  });
  hausWeb.on("/api/plugin", HTTP_POST, []() {             // Plugin-Text als Rumpf (mehrzeilig)
    String r = hausCommand("PS " + hausWeb.arg("n") + "|" + hausWeb.arg("plain"), false);
    hausWeb.send(r.startsWith("ERR") ? 409 : 200, r.startsWith("{") ? "application/json" : "text/plain; charset=utf-8", r);
  });
  hausWeb.onNotFound([]() {
    if (hausApActive) {                       // Einrichtungsnetz: alles auf die WLAN-Seite
      hausWeb.sendHeader("Location", "http://192.168.4.1/wifi");
      hausWeb.send(302);
    } else hausWeb.send(404, "text/plain", "nicht gefunden");
  });
  hausOta.setup(&hausWeb, "/update");
  hausWeb.enableCORS(true);                 // Webapp aus file:// oder localhost darf zugreifen
  hausWeb.begin();
}

// ------------------------------------------------------------------ WLAN -----------
void hausApStart() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(HAUS_AP_SSID);
  hausApplyTx();
  hausDns.start(53, "*", WiFi.softAPIP());
  hausApActive = true;
  Serial.println("HAUS Einrichtungsnetz " HAUS_AP_SSID " offen, http://192.168.4.1/wifi");
}

void hausApStop() {
  hausDns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  hausApActive = false;
  Serial.println("HAUS Einrichtungsnetz geschlossen");
}

void hausApplyTx() {
  if (hausWifiOn) WiFi.setTxPower((wifi_power_t)hausTxQ);
}

void hausWifiStart() {
  static bool evOn = false;
  if (!evOn) {
    // Gemessen 16.12. 22:20–22:24: nach dem Verbinden sendet das Radio wieder mit voller Leistung
    // (USB-Abrisse alle 6 s, obwohl 5 dBm gesetzt); erneutes Setzen bei stehender Verbindung → 2 min ruhig.
    // Daher die Leistung beim Verbinden und bei der IP-Vergabe nochmals setzen.
    WiFi.onEvent([](WiFiEvent_t e, WiFiEventInfo_t) { WiFi.setTxPower((wifi_power_t)hausTxQ); }, ARDUINO_EVENT_WIFI_STA_CONNECTED);
    WiFi.onEvent([](WiFiEvent_t e, WiFiEventInfo_t) { WiFi.setTxPower((wifi_power_t)hausTxQ); }, ARDUINO_EVENT_WIFI_STA_GOT_IP);
    WiFi.onEvent([](WiFiEvent_t e, WiFiEventInfo_t) { WiFi.setTxPower((wifi_power_t)hausTxQ); }, ARDUINO_EVENT_WIFI_AP_START);
    evOn = true;
  }
  WiFi.persistent(false);
  WiFi.setHostname(HAUS_HOST);              // Kern 2.0.5: vor WiFi.mode, sonst wirkungslos
  WiFi.mode(WIFI_STA);
  hausApplyTx();
  configTzTime(HAUS_TZ, "pool.ntp.org", "time.google.com");
  if (hausSsid.length()) {
    WiFi.begin(hausSsid.c_str(), hausPass.c_str());
    hausStaStart = millis();
  } else {
    hausApStart();
  }
  if (!hausWebUp) { hausWebSetup(); hausWebUp = true; }
}

// ------------------------------------------------------------------ Uhr ------------
// T <Unix-Sekunden UTC>. Ohne WLAN die einzige Zeitquelle; NTP überschreibt später, falls Netz da.
String hausSetTime(String a) {
  a.trim();
  long long t = atoll(a.c_str());
  if (t < 1700000000LL) return "Zeit als Unix-Sekunden UTC, z. B. T 1765900000";
  struct timeval tv = { (time_t)t, 0 };
  settimeofday(&tv, nullptr);
  hausEibiLastMin = -2;                     // EiBi-Zeile neu bewerten
  Serial.println("HAUS Uhr gestellt: " + hausUtcString() + " UTC");
  return "";
}

// ------------------------------------------------------------------ EiBi-Sprung ----
// dir +1/-1: nächste Frequenz oberhalb/unterhalb, auf der laut EiBi jetzt gesendet wird.
// Ohne gültige Uhr zählt jede Frequenz der Liste (HDZ: „auf dem gerät ist das aber fast egal,
// weil es nur darum geht den nächsten sender anzufahren“). Betriebsart bleibt.
String hausEibiStep(int dir) {
  if (!hausEibiCount) return "keine EiBi-Datei";
  if (currentMode == FM) return "EiBi nur bei AM/SSB";
  if (hausMenuOpen()) return "Menue am Radio offen";
  uint16_t cur = si4735.getCurrentFrequency();
  int nowMin = hausUtcMinutes();
  int dayBit = nowMin >= 0 ? hausUtcWeekdayBit() : 0;
  if (dir > 0) {
    for (uint32_t i = hausEibiLowerBound(cur + 1); i < hausEibiCount && hausEibiRead(i); i++)
      if (nowMin < 0 || hausEibiOnAir(nowMin, dayBit)) return hausTune(hausRec.khz, false, -1);
    return "kein Sender oberhalb";
  }
  uint32_t i = hausEibiLowerBound(cur);
  while (i > 0) {
    i--;
    if (!hausEibiRead(i)) break;
    if (nowMin < 0 || hausEibiOnAir(nowMin, dayBit)) return hausTune(hausRec.khz, false, -1);
  }
  return "kein Sender unterhalb";
}

// ------------------------------------------------------------------ Suchlauf -------
// SK +/-: wie die Knöpfe „>> UP“/„<< DN“ der 5.3b (gleiche Abstände, KW über das ganze SW-Band),
// HDZ 16.12.: „neben eibi up und down auch daneben ein scan up und down“. Blockiert bis Sender
// gefunden; Touch oder Drehknopf am Radio bricht ab (checkStopSeeking des Originals).
String hausSeek(int dir) {
  if (hausMenuOpen()) return "Menue am Radio offen";
  if (currentMode == LSB || currentMode == USB || currentMode == CW) return "Suchlauf nicht bei SSB";
  int b = dir > 0 ? B_SEEKUP : B_SEEKDN;
  SEEK = true;
  SEEKdispl(dir > 0 ? 0 : 1);
  if (ThirdLayer) drawButton(L_THIRD, b, B_SELECT);
  if (currentMode != FM) {
    if (band[bandIdx].bandType == MW_BAND_TYPE || band[bandIdx].bandType == LW_BAND_TYPE) {
      si4735.setSeekAmSpacing(seekAccuracy ? 1 : 9);
    } else {
      bandIdx = 29;                                      // ganzes SW-Band, wie im Original
      si4735.setSeekAmSpacing(seekAccuracy ? 1 : 5);
    }
    si4735.setSeekAmLimits(band[bandIdx].minimumFreq, band[bandIdx].maximumFreq);
  }
  si4735.seekStationProgress(SeekFreq, checkStopSeeking, dir > 0 ? SEEK_UP : SEEK_DOWN);
  delay(100);
  SEEK = false;
  if (ThirdLayer) drawButton(L_THIRD, b, B_NORMAL);
  currentFrequency = si4735.getFrequency();
  band[bandIdx].currentFreq = currentFrequency;
  previousFrequency = currentFrequency;
  if (currentMode != FM) hausLastAmKhz = currentFrequency;
  FreqDraw(currentFrequency, 0);
  return "";
}

// ------------------------------------------------------------------ Knöpfe ---------
// Zweiter Bildschirm: LIGHT → EIBI ▼, INFO → EIBI ▲, RETRO → PLUGIN (Beschriftung in key.h).
bool hausIsArrowBut(uint8_t id) {
  return but[id].layout == L_THIRD && (but[id].num == B_LIGHT || but[id].num == B_INFO);
}

int hausButDx(uint8_t id) { return hausIsArrowBut(id) ? -10 : 0; }

void hausButOverlay(uint8_t id, uint8_t state) {
  if (!hausIsArrowBut(id)) return;
  uint16_t c = state == B_BLOCK ? TFT_SILVER : state == B_JAM ? TFT_WHITE : state == B_SELECT ? TFT_YELLOW : TFT_CYAN;
  bool up = (but[id].num == B_INFO);
  int x0 = 60, x1 = 74, xm = 67, yt = 15, yb = 27;
  if (state != B_JAM && state != B_SELECT) {          // Schatten wie beim Text
    if (up) spr.fillTriangle(x0 - 1, yb - 1, x1 - 1, yb - 1, xm - 1, yt - 1, TFT_BLACK);
    else    spr.fillTriangle(x0 - 1, yt - 1, x1 - 1, yt - 1, xm - 1, yb - 1, TFT_BLACK);
  }
  if (up) spr.fillTriangle(x0, yb, x1, yb, xm, yt, c);
  else    spr.fillTriangle(x0, yt, x1, yt, xm, yb, c);
}

void hausDrawThirdButtons() {
  if (currentMode == FM || !hausEibiCount) {
    drawButton(L_THIRD, B_LIGHT, B_BLOCK);
    drawButton(L_THIRD, B_INFO, B_BLOCK);
  }
  if (hausPlugRun) drawButton(L_THIRD, B_RETRO, B_SELECT);
}

void hausDrawPluginBut() {
  if (ThirdLayer && !hausMenuOpen()) drawButton(L_THIRD, B_RETRO, hausPlugRun ? B_SELECT : B_NORMAL);
}

bool hausThirdButton(int n) {
  if (n == B_LIGHT || n == B_INFO) {
    String e = hausEibiStep(n == B_INFO ? 1 : -1);
    if (e.length()) { ErrorBeep(); Serial.println("HAUS EIBI " + e); }
    if (ThirdLayer) {
      drawButton(L_THIRD, n, (currentMode == FM || !hausEibiCount) ? B_BLOCK : B_NORMAL);
    }
    return true;
  }
  if (n == B_RETRO) {
    if (hausPlugRun) hausPlugStop("Knopf");
    else {
      String e = hausPlugStart("");
      if (e.length()) { ErrorBeep(); Serial.println("HAUS PLUGIN " + e); }
    }
    hausDrawPluginBut();
    return true;
  }
  return false;
}

// ------------------------------------------------------------------ Plugins --------
// Ein Plugin ist eine Textdatei /plug/<name>.txt, eine Zeile je Schritt:
//   jeder Befehl von hausCommand (F, M, V, D, N, T, S …)
//   WAIT <ms> · LOOP (von vorn) · BEEP · STOP · # Kommentar
// Läuft im Leerlauf-Zyklus, ein Schritt je Durchgang; ist am Radio ein Menü offen, wartet der Schritt.
String hausPlugPath(String n) { return "/plug/" + n + ".txt"; }

bool hausPlugNameOk(String n) {
  if (!n.length() || n.length() > 24) return false;
  for (unsigned i = 0; i < n.length(); i++) {
    char c = n[i];
    if (!(isalnum(c) || c == '-' || c == '_')) return false;
  }
  return true;
}

void hausPlugWrite(String n, String t) {
  t.replace(";", "\n");
  File f = LittleFS.open(hausPlugPath(n), "w");
  if (f) { f.print(t); f.close(); }
}

void hausPlugSeed() {                           // Beispiele beim ersten Start
  if (!hausFsOk || LittleFS.exists("/plug")) return;
  LittleFS.mkdir("/plug");
  hausPlugWrite("rundgang", "# EiBi-Rundgang: jede laufende Sendung oberhalb 8 s anspielen;N +;WAIT 8000;LOOP");
  hausPlugWrite("schlaf30", "# Schlaftimer: nach 30 Minuten leise;WAIT 1800000;V 0;BEEP");
  hausPlugWrite("favoriten", "# Favoriten im Kreis, je 15 s;F 6005;WAIT 15000;F 9420;WAIT 15000;F 7440;WAIT 15000;LOOP");
  hausPlugActive = "rundgang";
  hausPrefs.putString("plug", hausPlugActive);
}

String hausPlugListJson() {
  String j = "{\"active\":\"" + hausJsonEscape(hausPlugActive) + "\",\"run\":\"" +
             (hausPlugRun ? hausJsonEscape(hausPlugName) : String("")) + "\",\"list\":[";
  File d = LittleFS.open("/plug");
  int k = 0;
  if (d && d.isDirectory()) {
    for (File f = d.openNextFile(); f; f = d.openNextFile()) {
      String n = f.name();
      int sl = n.lastIndexOf('/');
      if (sl >= 0) n = n.substring(sl + 1);
      if (!n.endsWith(".txt")) continue;
      n = n.substring(0, n.length() - 4);
      if (k++) j += ",";
      j += "{\"n\":\"" + hausJsonEscape(n) + "\",\"b\":" + String((uint32_t)f.size()) + "}";
    }
  }
  return j + "]}";
}

String hausPlugGet(String n) {
  if (!hausPlugNameOk(n) || !LittleFS.exists(hausPlugPath(n))) return "ERR Plugin unbekannt";
  File f = LittleFS.open(hausPlugPath(n), "r");
  String t = f.readString();
  f.close();
  return "{\"n\":\"" + n + "\",\"t\":\"" + hausJsonEscape(t) + "\"}";
}

String hausPlugStart(String n) {
  if (!n.length()) n = hausPlugActive;
  if (!hausPlugNameOk(n)) return "kein aktives Plugin";
  if (!LittleFS.exists(hausPlugPath(n))) return "Plugin " + n + " fehlt";
  File f = LittleFS.open(hausPlugPath(n), "r");
  hausPlugText = f.readString();
  f.close();
  hausPlugText.replace("\r", "");
  hausPlugName = n;
  hausPlugPos = 0;
  hausPlugWaitUntil = millis();
  hausPlugLoopAt = millis();
  hausPlugRun = true;
  Serial.println("HAUS Plugin " + n + " startet");
  hausDrawPluginBut();
  return "";
}

void hausPlugStop(const char* why) {
  if (!hausPlugRun) return;
  hausPlugRun = false;
  hausPlugText = "";
  Serial.println("HAUS Plugin " + hausPlugName + " endet (" + String(why) + ")");
  hausDrawPluginBut();
}

void hausPlugTick() {
  if (!hausPlugRun) return;
  if ((long)(millis() - hausPlugWaitUntil) < 0) return;
  if (hausPlugPos >= (int)hausPlugText.length()) { hausPlugStop("Ende"); return; }
  int e = hausPlugText.indexOf('\n', hausPlugPos);
  if (e < 0) e = hausPlugText.length();
  String line = hausPlugText.substring(hausPlugPos, e);
  int next = e + 1;
  line.trim();
  if (!line.length() || line[0] == '#') { hausPlugPos = next; return; }
  String c = line, a = "";
  int sp = line.indexOf(' ');
  if (sp > 0) { c = line.substring(0, sp); a = line.substring(sp + 1); a.trim(); }
  c.toUpperCase();
  if (c == "WAIT") { hausPlugWaitUntil = millis() + (unsigned long)a.toInt(); hausPlugPos = next; return; }
  if (c == "LOOP") {                                  // Schleife ohne WAIT nicht schneller als 5/s
    if (millis() - hausPlugLoopAt < 200) hausPlugWaitUntil = hausPlugLoopAt + 200;
    hausPlugLoopAt = millis();
    hausPlugPos = 0;
    return;
  }
  if (c == "STOP") { hausPlugStop("STOP"); return; }
  if (c == "BEEP") { Beep(1, 0); hausPlugPos = next; return; }
  String r = hausCommand(line, true);
  if (r.startsWith("ERR Menue")) { hausPlugWaitUntil = millis() + 500; return; }   // später nochmal
  if (r.startsWith("ERR")) Serial.println("HAUS Plugin " + hausPlugName + ": " + line + " → " + r);
  hausPlugPos = next;
}

// ------------------------------------------------------------------ Hochladen USB --
// UP eibi|app <Byte>: Antwort „OK UP <Byte>“, dann Blöcke zu 1024 Byte (letzter kürzer),
// nach jedem Block „OK <bisher>“. Am Ende „OK UP fertig <Byte>“. Blockiert das Radio für die Dauer
// (423 KB EiBi ≈ 40 s bei 115200 Baud). Quittung je Block, weil der UART-Puffer nur 256 Byte hält.
const char* hausUploadPath(String target) {
  if (target == "eibi") return "/eibi.bin";
  if (target == "app")  return "/app.html";
  return nullptr;
}

String hausSerialUpload(String a) {
  int sp = a.indexOf(' ');
  String target = sp > 0 ? a.substring(0, sp) : a;
  uint32_t size = sp > 0 ? (uint32_t)a.substring(sp + 1).toInt() : 0;
  target.toLowerCase();
  const char* path = hausUploadPath(target);
  if (!path) return "ERR Ziel eibi oder app";
  if (!hausFsOk) return "ERR kein Dateisystem";
  if (size == 0 || size > 1000000) return "ERR Groesse 1..1000000";
  bool eibi = (target == "eibi");
  if (eibi) { if (hausEibiFile) hausEibiFile.close(); hausEibiCount = 0; }
  File f = LittleFS.open("/up.tmp", "w");
  if (!f) { if (eibi) hausEibiOpen(); return "ERR Datei"; }
  Serial.println("OK UP " + String(size));
  static uint8_t buf[1024];
  uint32_t got = 0;
  Serial.setTimeout(5000);
  while (got < size) {
    size_t want = min((uint32_t)sizeof(buf), size - got);
    size_t n = Serial.readBytes(buf, want);
    if (n != want) {
      f.close();
      LittleFS.remove("/up.tmp");
      if (eibi) hausEibiOpen();
      return "ERR Zeitueberschreitung bei " + String(got + n);
    }
    f.write(buf, n);
    got += n;
    Serial.println("OK " + String(got));
  }
  f.close();
  LittleFS.remove(path);
  LittleFS.rename("/up.tmp", path);
  if (eibi) { hausEibiOpen(); hausEibiLastKhz = 0; if (ThirdLayer && !hausMenuOpen()) DrawButThla(); }
  return "OK UP fertig " + String(got);
}

// ------------------------------------------------------------------ Befehle --------
// Gemeinsam für USB (Zeilen, 115200 Baud) und WLAN (/api/cmd?c=…). Antwort: JSON oder „OK …“/„ERR …“.
//   S · F <kHz|MHz> · M <AM|LSB|USB|FM> · V <0-63> · D <±Schritte> · N <+|-> · SK <+|-> Suchlauf · T <Unix-s UTC>
//   E <kHz>[ <bis kHz>] · PL · PG <n> · PS <n>|<Zeile;Zeile> · PD <n> · PA <n> · PR [<n>] · PX
//   UP eibi|app <Byte> (nur USB) · WLAN <ssid>|<passwort> · WLAN AN|AUS (bleibt) · WLAN TX <dBm> · WLAN VERGESSEN · WS · ?
const char HAUS_HELP[] = "S F M V D N SK T E Q AGC ATT MR ML MS MN MD PUSH PL PG PS PD PA PR PX UP WLAN WS ?";

// WS: Netze in Reichweite (nur 2,4 GHz), je SSID das stärkste, mit Verschlüsselung. Blockiert ~2–3 s.
String hausWifiScanJson() {
  if (!hausWifiOn) return "ERR WLAN ist aus (einschalten: WLAN AN)";
  int n = WiFi.scanNetworks();
  String j = "[";
  int k = 0;
  for (int i = 0; i < n; i++) {
    String sid = WiFi.SSID(i);
    if (!sid.length()) continue;
    bool dup = false;
    for (int m = 0; m < i; m++) if (WiFi.SSID(m) == sid) { dup = true; break; }   // Liste ist nach Stärke sortiert
    if (dup) continue;
    const char* a;
    switch (WiFi.encryptionType(i)) {
      case WIFI_AUTH_OPEN:            a = "offen"; break;
      case WIFI_AUTH_WEP:             a = "WEP (geht nicht)"; break;
      case WIFI_AUTH_WPA_PSK:         a = "WPA (geht nicht)"; break;
      case WIFI_AUTH_WPA2_PSK:        a = "WPA2"; break;
      case WIFI_AUTH_WPA_WPA2_PSK:    a = "WPA/WPA2"; break;
      case WIFI_AUTH_WPA2_ENTERPRISE: a = "WPA2-Enterprise (geht nicht)"; break;
      case WIFI_AUTH_WPA3_PSK:        a = "WPA3"; break;
      case WIFI_AUTH_WPA2_WPA3_PSK:   a = "WPA2/WPA3"; break;
      default:                        a = "?"; break;
    }
    if (k++) j += ",";
    j += "{\"s\":\"" + hausJsonEscape(sid) + "\",\"r\":" + String(WiFi.RSSI(i)) + ",\"c\":" + String(WiFi.channel(i)) + ",\"a\":\"" + a + "\"}";
  }
  WiFi.scanDelete();
  return j + "]";
}

String hausCommand(String l, bool fromPlugin) {
  l.trim();
  if (!l.length()) return "ERR leer";
  String c = l, a = "";
  int sp = l.indexOf(' ');
  if (sp > 0) { c = l.substring(0, sp); a = l.substring(sp + 1); a.trim(); }
  c.toUpperCase();
  String err = "";
  if (c == "S") ;
  else if (c == "F") err = hausApply(a, "", "", "");
  else if (c == "M") err = hausApply("", a, "", "");
  else if (c == "V") err = hausApply("", "", a, "");
  else if (c == "D") err = hausApply("", "", "", a);
  else if (c == "N") err = hausEibiStep(a.startsWith("-") ? -1 : 1);
  else if (c == "SK") err = hausSeek(a.startsWith("-") ? -1 : 1);
  else if (c == "T") err = hausSetTime(a);
  else if (c == "E") {
    int sp2 = a.indexOf(' ');
    uint16_t lo = a.toInt(), hi = sp2 > 0 ? a.substring(sp2 + 1).toInt() : lo;
    return hausEibiListJson(lo, hi, false);
  }
  // 5.3b.7: Q, AGC, ATT, MR auch im Plugin erlaubt (nur Zustand, kein EEPROM-Schreiben); ML/MS/MN/MD/PUSH nicht.
  else if (c == "Q") err = hausSetSquelch(a.toInt());
  else if (c == "AGC") {
    if (a.equalsIgnoreCase("AN") || a == "1") err = hausSetAgc(1, 0);
    else if (a.equalsIgnoreCase("AUS") || a == "0") err = hausSetAgc(0, 0);
    else err = "AGC AN|AUS";
  }
  else if (c == "ATT") {
    if (a.equalsIgnoreCase("AUS") || a == "0") err = hausSetAgc(1, 0);          // ATT aus = zurück zur AGC
    else if (a.toInt() > 0) err = hausSetAgc(2, a.toInt());
    else err = "ATT <1..37>|AUS";
  }
  else if (c == "MR") err = hausMemRecall(a);
  else if (c == "?") return String("OK ") + HAUS_HELP;
  else if (fromPlugin) return "ERR im Plugin nicht erlaubt: " + c;
  else if (c == "ML") return hausMemListJson();
  else if (c == "MS" || c == "MN" || c == "MD") {
    String e = hausMemEdit(c[1], a);                 // c[1] = S, N oder D
    return e.length() ? "ERR " + e : hausMemListJson();
  }
  else if (c == "PUSH") {
    hausPush = !(a.equalsIgnoreCase("AUS") || a == "0");
    hausPushPrev = "";                               // erste Zeile sofort, auch ohne Änderung
    return hausPush ? "OK PUSH an" : "OK PUSH aus";
  }
  else if (c == "PL") return hausPlugListJson();
  else if (c == "PG") return hausPlugGet(a);
  else if (c == "PS") {
    int bar = a.indexOf('|');
    String n = bar > 0 ? a.substring(0, bar) : "";
    if (!hausPlugNameOk(n)) return "ERR Name: Buchstaben, Ziffern, - _, max. 24";
    if (!hausFsOk) return "ERR kein Dateisystem";
    if (!LittleFS.exists("/plug")) LittleFS.mkdir("/plug");
    hausPlugWrite(n, a.substring(bar + 1));
    return hausPlugListJson();
  }
  else if (c == "PD") {
    if (!hausPlugNameOk(a) || !LittleFS.exists(hausPlugPath(a))) return "ERR Plugin unbekannt";
    if (hausPlugRun && hausPlugName == a) hausPlugStop("geloescht");
    LittleFS.remove(hausPlugPath(a));
    if (hausPlugActive == a) { hausPlugActive = ""; hausPrefs.putString("plug", ""); }
    return hausPlugListJson();
  }
  else if (c == "PA") {
    if (!hausPlugNameOk(a) || !LittleFS.exists(hausPlugPath(a))) return "ERR Plugin unbekannt";
    hausPlugActive = a;
    hausPrefs.putString("plug", a);
    return hausPlugListJson();
  }
  else if (c == "PR") { String e = hausPlugStart(a); return e.length() ? "ERR " + e : hausPlugListJson(); }
  else if (c == "PX") { hausPlugStop("Befehl"); return hausPlugListJson(); }
  else if (c == "WS") return hausWifiScanJson();
  else if (c == "UP") return "ERR UP nur ueber USB; im WLAN POST /eibi bzw. /app";
  else if (c == "WLAN") {
    if (a.length() > 3 && (a.startsWith("TX ") || a.startsWith("tx "))) {   // WLAN TX <dBm>, z. B. 8.5
      static const int8_t lv[] = {78, 76, 74, 68, 60, 52, 44, 34, 28, 20, 8};
      float want = a.substring(3).toFloat() * 4;
      int8_t best = lv[0];
      for (int8_t q : lv) if (fabs(q - want) < fabs(best - want)) best = q;
      hausTxQ = best;
      hausPrefs.putChar("tx", hausTxQ);
      hausApplyTx();
      return "OK WLAN Sendeleistung " + String(hausTxQ / 4.0, 1) + " dBm";
    }
    if (a.equalsIgnoreCase("AUS")) { hausWifiPend = 3; hausPendAt = millis() + 600; return "OK WLAN geht aus und bleibt aus (einschalten: WLAN AN ueber USB)"; }
    if (a.equalsIgnoreCase("AN")) {
      hausPrefs.putBool("won", true);
      if (hausWifiOn) return "OK WLAN ist an";
      hausWifiOn = true;
      hausWifiStart();
      return "OK WLAN an, verbindet mit " + (hausSsid.length() ? hausSsid : String(HAUS_AP_SSID " (Einrichtungsnetz)"));
    }
    if (a.equalsIgnoreCase("VERGESSEN")) {             // Zugang löschen → Einrichtungsnetz ATS25-Setup
      hausWifiPend = 2; hausPendAt = millis() + 600;
      return "OK WLAN wird vergessen, gleich Einrichtungsnetz " HAUS_AP_SSID;
    }
    int bar = a.indexOf('|');
    if (bar <= 0) return "ERR WLAN <ssid>|<passwort>";
    if (bar > 32) return "ERR SSID hoechstens 32 Zeichen";
    int pl = a.length() - bar - 1;
    if (pl != 0 && (pl < 8 || pl > 63)) return "ERR Passwort 8 bis 63 Zeichen (WPA2), leer = offenes Netz";
    hausPendSsid = a.substring(0, bar);
    hausPendPass = a.substring(bar + 1);
    hausWifiPend = 1; hausPendAt = millis() + 600;
    return "OK WLAN gespeichert, Radio verbindet sich mit " + hausPendSsid;
  }
  else err = "unbekannter Befehl " + c + " (? zeigt alle)";
  if (err.length()) return "ERR " + err;
  return hausStatusJson();
}

void hausSerial() {
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch == '\n' || ch == '\r') {
      if (hausSerialLine.length()) {
        String l = hausSerialLine;
        hausSerialLine = "";
        String t = l;
        t.trim();
        if (t.length() > 3 && (t.startsWith("UP ") || t.startsWith("up "))) Serial.println(hausSerialUpload(t.substring(3)));
        else Serial.println(hausCommand(l, false));
      }
    } else if (hausSerialLine.length() < 2000) hausSerialLine += ch;
  }
}

// ------------------------------------------------------------------ Einstieg -------
void hausSetup() {
  hausPrefs.begin("haus", false);
  hausSsid = hausPrefs.getString("ssid", "");
  hausPass = hausPrefs.getString("pass", "");
  hausFsOk = LittleFS.begin(true, "/littlefs", 5, "spiffs");
  if (!hausFsOk) Serial.println("HAUS LittleFS nicht verfuegbar");
  hausEibiOpen();
  hausPlugActive = hausPrefs.getString("plug", "");
  hausTxQ = hausPrefs.getChar("tx", 20);
  hausPlugSeed();
  setenv("TZ", HAUS_TZ, 1);                 // Zeitzone auch ohne WLAN (Uhr per T aus der App)
  tzset();
  // HDZ 16.12.: „am radio ist ein antennen outlet, aber keine antenne dran, mach es also abschaltbar,
  // mit der app“ → WLAN an/aus bleibt über den Neustart erhalten (NVS "won").
  hausWifiOn = hausPrefs.getBool("won", true);
  if (hausWifiOn) hausWifiStart();
  else Serial.println("HAUS WLAN aus (eingestellt), einschalten: WLAN AN");
  // Pitfall: hier kein WiFi.mode(WIFI_OFF). Gemessen 16.12.: Start mit WIFI_OFF, später WLAN AN →
  // verbindet nie (fällt nach 20 s ins Einrichtungsnetz); Aus/An zur Laufzeit nach WLAN-Start klappt.
}

void hausLoop() {
  unsigned long now = millis();
  if (hausWifiOn) {
    if (hausApActive) hausDns.processNextRequest();
    hausWeb.handleClient();
    if (now - hausLastCheck > 1000) {
      hausLastCheck = now;
      bool up = (WiFi.status() == WL_CONNECTED);
      if (up && !hausWasUp) {
        hausApplyTx();                      // doppelt hält besser, siehe hausWifiStart()
        Serial.printf("HAUS WLAN %s verbunden, IP %s, http://" HAUS_HOST ".local\n", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
        if (!hausMdns) { hausMdns = MDNS.begin(HAUS_HOST); if (hausMdns) MDNS.addService("http", "tcp", 80); }
      }
      if (!up && hausWasUp) hausStaStart = now;
      hausWasUp = up;
      if (up && hausApActive && WiFi.softAPgetStationNum() == 0) hausApStop();
      if (!up && !hausApActive && now - hausStaStart > 20000) hausApStart();
    }
  }
  hausSerial();
  hausPlugTick();
  if (hausPush && now - hausPushLast >= 100) {     // PUSH (5.3b.7): Takt 100 ms, nur bei Änderung senden
    hausPushLast = now;
    String pj = hausPushJson();
    if (pj != hausPushPrev) { hausPushPrev = pj; Serial.println("@" + pj); }
  }
  if (hausWifiPend && (long)(now - hausPendAt) >= 0) {
    if (hausWifiPend == 1) {
      if (!hausWifiOn) { hausWifiOn = true; hausPrefs.putBool("won", true); hausWifiStart(); }
      hausSaveWifi(hausPendSsid, hausPendPass);
      Serial.println("HAUS WLAN neu: " + hausPendSsid);
    } else if (hausWifiPend == 3) {
      hausPrefs.putBool("won", false);
      hausWifiOff();
    } else {
      hausSsid = ""; hausPass = "";
      hausPrefs.remove("ssid"); hausPrefs.remove("pass");
      WiFi.disconnect(false, true);
      if (hausWifiOn && !hausApActive) hausApStart();
    }
    hausWifiPend = 0;
    hausPendPass = "";
  }
  if (now - hausLastEibi > 250) {
    hausLastEibi = now;
    hausEibiUpdate();
  }
}
