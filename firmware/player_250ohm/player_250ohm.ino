// aka_walkman SD MP3 player, output set up for 250 ohm headphones.
// SW1/SW2: pause   SW3/SW4: next   encoder: volume
// Nokia 5110 LCD: state, track, time, progress, volume, signal level, errors
// Serial 115200: p pause, n next, b previous, + - volume, i status,
//                l LCD backlight level, < > LCD contrast
// Tests:         1 tone 44.1 kHz (PLL), 2 tone 48 kHz (crystal), 3 left only, 4 right only,
//                0 back to music, v verify I2S bits and DAC registers, h class H mode
#include <SD_MMC.h>
#include <algorithm>
#include <vector>
#include "driver/i2s_std.h"
#include "esp_rom_gpio.h"
#include "hal/gpio_ll.h"
#include "soc/gpio_sig_map.h"
#include "mp3dec.h"
#include "cs43131.h"
#include "lcd5110.h"

constexpr int PIN_SDA = 1, PIN_SCL = 2, PIN_BTN_A = 4, PIN_BTN_B = 5, PIN_DAC_RST = 6;
constexpr int PIN_ENC_A = 18, PIN_ENC_B = 8, PIN_1V8 = 48, PIN_KILL = 41;
constexpr int PIN_SD_CLK = 38, PIN_SD_CMD = 42, PIN_SD_D0 = 39;
constexpr int PIN_LCD_RST = 9, PIN_LCD_CE = 10, PIN_LCD_DC = 11, PIN_LCD_DIN = 12, PIN_LCD_CLK = 13, PIN_LCD_BL = 47;
constexpr int SD_KHZ = 10000;                 // plenty for MP3, more timing margin than the default
constexpr gpio_num_t PIN_BCLK = GPIO_NUM_15, PIN_LRCK = GPIO_NUM_16, PIN_DOUT = GPIO_NUM_7;

// Volume in dB below 1.41 Vrms. Start quiet: 0 dB is loud on most headphones.
constexpr int VOL_START = -30, VOL_MIN = -80, VOL_MAX = 0;
constexpr int ENC_STEPS_PER_DB = 4;

CS43131 dac;
i2s_chan_handle_t tx;
std::vector<String> files;
int volDb = VOL_START;
volatile bool paused = false;
volatile int skip = 0;
volatile uint32_t framesOut = 0, underruns = 0, badFrames = 0;
volatile int outRate = 0;
volatile int curFile = 0;
volatile uint32_t trackMs = 0, filePos = 0, fileSize = 0, sdErrors = 0;
volatile int peakLcd = 0, peakStatus = 0;    // loudest decoded sample, 0 to 32768
volatile bool sdFault = false;
volatile int testMode = 0;                       // 0 music, else the test number
Lcd5110 lcd;
int lcdContrast = 60;
bool lcdBl = false;                          // IO47 high pulls the module's light pin low

void applyVolume() { dac.volume(volDb * 2); Serial.printf("Volume %d dB\n", volDb); }
void changeVolume(int d) {
  int v = constrain(volDb + d, VOL_MIN, VOL_MAX);
  if (v != volDb) { volDb = v; applyVolume(); }
}
void togglePause() { paused = !paused; dac.mute(paused); Serial.println(paused ? "Paused" : "Playing"); }

// ---------------- I2S: the DAC is clock master, the ESP32 is slave ----------------
bool IRAM_ATTR onStarved(i2s_chan_handle_t, i2s_event_data_t *, void *) {
  if (!paused) underruns = underruns + 1;
  return false;
}
bool i2sBegin() {
  i2s_chan_config_t c = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_SLAVE);
  c.dma_desc_num = 16;
  c.dma_frame_num = 480;
  c.auto_clear = true;                       // silence, not repeats, if starved
  if (i2s_new_channel(&c, &tx, nullptr) != ESP_OK) return false;
  i2s_std_config_t s = {
    .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(48000),
    .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
    .gpio_cfg = { .mclk = I2S_GPIO_UNUSED, .bclk = PIN_BCLK, .ws = PIN_LRCK, .dout = PIN_DOUT,
                  .din = I2S_GPIO_UNUSED, .invert_flags = {} },
  };
  if (i2s_channel_init_std_mode(tx, &s) != ESP_OK) return false;
  i2s_event_callbacks_t cb = {};
  cb.on_send_q_ovf = onStarved;
  i2s_channel_register_event_callback(tx, &cb, nullptr);
  return i2s_channel_enable(tx) == ESP_OK;
}
bool setRate(int rate) {
  if (rate == outRate) return true;
  if (!dac.start(rate)) { Serial.printf("DAC could not start at %d Hz\n", rate); outRate = 0; return false; }
  outRate = rate;
  return true;
}

// ---------------- MP3 decoding ----------------
bool playable(int r) {
  return r == 8000 || r == 11025 || r == 12000 || r == 16000 || r == 22050 || r == 24000 ||
         r == 32000 || r == 44100 || r == 48000;
}
void writePcm(const short *pcm, int frames, int ch, int up) {
  static int32_t out[480 * 2];
  static int prev[2];
  int n = 0, pk = 0;
  for (int i = 0; i < frames * ch; i++) pk = max(pk, abs((int)pcm[i]));
  if (pk > peakLcd) peakLcd = pk;
  if (pk > peakStatus) peakStatus = pk;
  auto flush = [&] {
    size_t done;
    if (i2s_channel_write(tx, out, n * 8, &done, 1000) != ESP_OK) Serial.println("I2S timeout: no clock from the DAC");
    framesOut = framesOut + n;
    n = 0;
  };
  for (int i = 0; i < frames; i++) {
    int s[2] = { pcm[i * ch], pcm[i * ch + ch - 1] };
    for (int k = 1; k <= up; k++) {          // up > 1 only for 8 to 24 kHz files
      for (int c = 0; c < 2; c++) out[n * 2 + c] = (prev[c] * (up - k) + s[c] * k) * (65536 / up);
      if (++n == 480) flush();
    }
    prev[0] = s[0]; prev[1] = s[1];
  }
  if (n) flush();
}
bool playFile(const String &path) {           // false: the SD card stopped answering
  static uint8_t buf[8192];
  static short pcm[1152 * 2];
  File f = SD_MMC.open(path);
  if (!f) { Serial.printf("Cannot open %s\n", path.c_str()); return false; }
  fileSize = f.size(); filePos = 0; trackMs = 0;
  uint64_t frames = 0;
  uint8_t h[10];
  size_t start = 0;                          // skip the ID3v2 tag and cover art
  if (f.read(h, 10) == 10 && !memcmp(h, "ID3", 3))
    start = 10 + ((h[6] & 127) << 21 | (h[7] & 127) << 14 | (h[8] & 127) << 7 | (h[9] & 127)) + ((h[5] & 16) ? 10 : 0);
  f.seek(start);
  filePos = start;

  HMP3Decoder dec = MP3InitDecoder();
  if (!dec) { Serial.println("No memory for the MP3 decoder"); f.close(); return true; }
  uint8_t *p = buf;
  int left = 0, curRate = 0;
  bool eof = false, ok = true;
  while (!skip && !testMode) {
    if (paused) { delay(20); continue; }
    if (left < 2048 && !eof) {
      memmove(buf, p, left);
      int r = f.read(buf + left, sizeof(buf) - left);
      if (r > 0) { left += r; filePos = filePos + r; }
      else { eof = true; ok = f.position() >= fileSize; }
      p = buf;
    }
    int o = MP3FindSyncWord(p, left);
    if (o < 0) {
      if (eof) break;
      if (left > 1) { p += left - 1; left = 1; }
      continue;
    }
    p += o; left -= o;
    int e = MP3Decode(dec, &p, &left, pcm, 0);
    if (e == ERR_MP3_INDATA_UNDERFLOW) { if (eof) break; if (left >= 2048) { p++; left--; } continue; }
    if (e == ERR_MP3_MAINDATA_UNDERFLOW) continue;     // normal on the first frame
    if (e) { badFrames = badFrames + 1; if (left > 0) { p++; left--; } continue; }
    MP3FrameInfo fi;
    MP3GetLastFrameInfo(dec, &fi);
    if (!fi.outputSamps || !playable(fi.samprate)) continue;
    int up = fi.samprate >= 32000 ? 1 : fi.samprate >= 16000 ? 2 : 4;
    if (fi.samprate != curRate) {
      curRate = fi.samprate;
      Serial.printf("Playing %s | %d Hz | %d ch | %d kb/s | DAC %d Hz\n", path.c_str(), fi.samprate, fi.nChans,
                    fi.bitrate / 1000, curRate * up);
      if (!setRate(curRate * up)) break;
    }
    writePcm(pcm, fi.outputSamps / fi.nChans, fi.nChans, up);
    frames += fi.outputSamps / fi.nChans;
    trackMs = frames * 1000 / fi.samprate;
  }
  MP3FreeDecoder(dec);
  f.close();
  return ok;
}
bool sdMount() {
  SD_MMC.setPins(PIN_SD_CLK, PIN_SD_CMD, PIN_SD_D0);
  return SD_MMC.begin("/sdcard", true, false, SD_KHZ);
}
void sdRecover() {                           // the card needs a fresh init after a dropout
  sdFault = true;
  sdErrors = sdErrors + 1;
  do {
    Serial.println("SD card lost, mounting it again");
    SD_MMC.end();
    delay(500);
  } while (!sdMount());
  Serial.println("SD card is back");
  sdFault = false;
}
// About 1 kHz at -12 dBFS, a whole number of samples per cycle. Left LSB 0, right LSB 1.
int toneLen(int mode) { return mode == 2 ? 48 : 44; }
int32_t toneSample(int i, int ch, int mode) {
  if (mode == 3 + !ch) return 0;             // 3: right silent, 4: left silent
  return ((int32_t)lround(sin(2 * PI * i / toneLen(mode)) * 0.25 * 2147483647.0) & ~1) | ch;
}
void playTone() {
  static int32_t out[480 * 2];
  int mode = testMode, len = toneLen(mode), n = 480 / len * len;
  for (int i = 0; i < n; i++) for (int c = 0; c < 2; c++) out[i * 2 + c] = toneSample(i % len, c, mode);
  outRate = 0;                               // full DAC restart, picks up the class H mode
  if (!setRate(mode == 2 ? 48000 : 44100)) { testMode = 0; return; }
  uint8_t ch = dac.classH;
  while (testMode == mode && dac.classH == ch) {
    size_t done;
    if (i2s_channel_write(tx, out, n * 8, &done, 1000) != ESP_OK) Serial.println("I2S timeout: no clock from the DAC");
    framesOut = framesOut + n;
  }
}
// Records the real level of the data pin with the second I2S port and compares every bit.
void verifyI2s() {
  int mode = testMode;
  if (mode != 1 && mode != 2) { Serial.println("Start tone 1 or 2 first"); return; }
  constexpr int N = 4096;
  int32_t *in = (int32_t *)malloc(N * 8);
  i2s_chan_handle_t rx = nullptr;
  i2s_chan_config_t c = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_SLAVE);
  c.dma_desc_num = 16; c.dma_frame_num = 480;
  i2s_std_config_t s = {
    .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(48000),
    .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
    .gpio_cfg = { .mclk = I2S_GPIO_UNUSED, .bclk = PIN_BCLK, .ws = PIN_LRCK, .dout = I2S_GPIO_UNUSED,
                  .din = I2S_GPIO_UNUSED, .invert_flags = {} },
  };
  if (in && i2s_new_channel(&c, nullptr, &rx) == ESP_OK && i2s_channel_init_std_mode(rx, &s) == ESP_OK) {
    gpio_ll_input_enable(&GPIO, PIN_DOUT);   // listen on the pin, it stays an output
    esp_rom_gpio_connect_in_signal(PIN_DOUT, I2S1I_SD_IN_IDX, false);
    i2s_channel_enable(rx);
    size_t got = 0, all = 0;
    i2s_channel_read(rx, in, 480 * 8, &got, 500);              // drop the start
    while (all < N * 8 && i2s_channel_read(rx, (uint8_t *)in + all, N * 8 - all, &got, 500) == ESP_OK && got) all += got;
    int frames = all / 8, len = toneLen(mode), best = frames + 1;
    for (int p = 0; p < len && frames; p++) {
      int bad = 0;
      for (int i = 0; i < frames; i++)
        bad += in[i * 2] != toneSample((i + p) % len, 0, mode) || in[i * 2 + 1] != toneSample((i + p) % len, 1, mode);
      best = min(best, bad);
    }
    Serial.printf("I2S pin check: %d frames recorded, %d wrong\n", frames, frames ? best : -1);
    if (best) for (int i = 0; i < 6 && i < frames; i++) Serial.printf("  L %08lX R %08lX\n", (unsigned long)in[i * 2], (unsigned long)in[i * 2 + 1]);
    i2s_channel_disable(rx);
  } else Serial.println("I2S pin check could not start");
  if (rx) i2s_del_channel(rx);
  free(in);
}
void audioTask(void *) {
  for (int i = 0;;) {
    if (testMode) { playTone(); outRate = 0; continue; }
    curFile = i;
    if (!playFile(files[i])) { sdRecover(); if (!skip) continue; }
    if (testMode) continue;
    int s = skip ? skip : 1;
    skip = 0;
    i = (i + s + (int)files.size()) % (int)files.size();
    delay(10);
  }
}
void scan(File dir, int depth) {
  while (File f = dir.openNextFile()) {
    String n = f.name(), low = n;
    low.toLowerCase();
    if (n.startsWith(".")) continue;
    if (f.isDirectory()) { if (depth < 5) scan(f, depth + 1); }
    else if (low.endsWith(".mp3") && files.size() < 2000) files.push_back(f.path());
  }
}

// ---------------- controls ----------------
hw_timer_t *encTimer;
volatile int encCount = 0;
void IRAM_ATTR encPoll() {
  static const int8_t step[16] = { 0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0 };
  static uint8_t st = 3;
  st = (st << 2 | digitalRead(PIN_ENC_A) << 1 | digitalRead(PIN_ENC_B)) & 15;
  encCount = encCount + step[st];
}
bool pressed(int pin, bool &was) {           // idle about 3.3 V, any key pulls below 2.5 V
  bool now = analogReadMilliVolts(pin) < 2600, hit = now && !was;
  was = now;
  return hit;
}
void status() {
  uint32_t f0 = framesOut, t0 = micros();
  delay(2000);
  uint32_t rate = (uint64_t)(framesOut - f0) * 1000000 / (micros() - t0);
  Serial.printf("Status: measured %lu Hz (set %d) | underruns %lu | bad frames %lu | heap %lu\n",
                (unsigned long)rate, outRate, (unsigned long)underruns, (unsigned long)badFrames, (unsigned long)ESP.getFreeHeap());
  Serial.printf("Signal peak %d of 32768 | SD dropouts %lu\n", peakStatus, (unsigned long)sdErrors);
  peakStatus = 0;
  Serial.printf("DAC: OUT 0x%02X  CLASSH 0x%02X  VOL 0x%02X  PDN 0x%02X  INT1 0x%02X  INT2 0x%02X  i2c %s\n",
                dac.rd(0x80000), dac.rd(0xB0000), dac.rd(0x90002), dac.rd(0x20000), dac.rd(0xF0000), dac.rd(0xF0001),
                dac.err ? "ERROR" : "ok");
}
void message(const char *msg) {              // wrapped over the LCD rows
  lcd.clear();
  char line[15];
  for (int row = 0; row < 6 && *msg; row++) { strlcpy(line, msg, sizeof(line)); lcd.text(row, line); msg += strlen(line); }
  lcd.show();
}
void drawScreen() {
  static int level = 0, scroll = 0, shown = -1;
  static uint32_t scrollAt = 0;
  static String title;
  char s[24];
  if (shown != curFile) {                    // file name without folder and extension
    shown = curFile; scroll = 0; scrollAt = millis() + 1500; title = "";
    const String &p = files[shown];
    for (int i = p.lastIndexOf('/') + 1; i < (int)p.length() - 4; i++) {
      uint8_t c = p[i];
      if (c < 0x80) title += (char)c; else if (c >= 0xC0) title += '?';   // one mark per UTF-8 letter
    }
  }
  if ((int)title.length() > 14 && (int32_t)(millis() - scrollAt) > 0) {
    scroll++; scrollAt = millis() + 350;
    if (scroll > (int)title.length() - 14) { scroll = 0; scrollAt = millis() + 1500; }
  }
  lcd.clear();
  snprintf(s, sizeof(s), "%-5s %4d/%d", testMode ? "TEST" : sdFault ? "NO SD" : paused ? "PAUSE" : "PLAY", shown + 1, (int)files.size());
  lcd.text(0, s);
  lcd.text(1, title.c_str() + scroll);
  uint32_t sec = trackMs / 1000;
  snprintf(s, sizeof(s), "%02lu:%02lu  %2d.%dkHz", (unsigned long)(sec / 60), (unsigned long)(sec % 60), outRate / 1000, outRate / 100 % 10);
  lcd.text(2, s);
  lcd.bar(3, filePos, fileSize);
  snprintf(s, sizeof(s), "Vol %d dB", volDb);
  lcd.text(4, s);
  level = max((int)peakLcd, level * 3 / 4);  // fast attack, slow decay
  peakLcd = 0;
  lcd.bar(5, level, 32768);
  lcd.show();
}
void halt(const char *msg) {
  message(msg);
  for (;;) { Serial.println(msg); delay(3000); }
}

void setup() {
  pinMode(PIN_KILL, INPUT);                  // never pull this low: it cuts the power
  Serial.begin(115200);
  Serial.println("\naka_walkman MP3 player | 250 ohm output: 1.41 Vrms max, HV mode off");
  pinMode(PIN_ENC_A, INPUT);
  pinMode(PIN_ENC_B, INPUT);
  analogSetAttenuation(ADC_11db);

  pinMode(PIN_LCD_BL, OUTPUT);
  digitalWrite(PIN_LCD_BL, lcdBl);
  lcd.begin(PIN_LCD_CLK, PIN_LCD_DIN, PIN_LCD_DC, PIN_LCD_CE, PIN_LCD_RST, lcdContrast);
  message("aka_walkman   Starting...");

  Wire.begin(PIN_SDA, PIN_SCL, 400000);
  if (!dac.begin(Wire, PIN_1V8, PIN_DAC_RST)) halt("CS43131 did not start");
  applyVolume();
  if (!i2sBegin()) halt("I2S setup failed");

  while (!sdMount()) {
    Serial.println("SD card not found");
    message("SD card not   found");
    SD_MMC.end();
    delay(1000);
  }
  scan(SD_MMC.open("/"), 0);
  if (files.empty()) halt("No MP3 files on the SD card");
  std::sort(files.begin(), files.end());
  Serial.printf("%u MP3 files\n", (unsigned)files.size());

  encTimer = timerBegin(1000000);
  timerAttachInterrupt(encTimer, encPoll);
  timerAlarm(encTimer, 1000, true, 0);
  xTaskCreatePinnedToCore(audioTask, "audio", 12288, nullptr, 10, nullptr, 0);
}

void loop() {
  static int used = 0;
  static bool a = false, b = false;
  int d = (encCount - used) / ENC_STEPS_PER_DB;
  if (d) { used += d * ENC_STEPS_PER_DB; changeVolume(d); }
  if (pressed(PIN_BTN_A, a)) togglePause();
  if (pressed(PIN_BTN_B, b)) skip = 1;
  if (Serial.available()) switch (int key = Serial.read(); key) {
    case 'p': togglePause(); break;
    case 'n': skip = 1; break;
    case 'b': skip = -1; break;
    case '+': changeVolume(1); break;
    case '-': changeVolume(-1); break;
    case 'i': status(); break;
    case '0': case '1': case '2': case '3': case '4': testMode = key - '0'; Serial.printf("Test %d\n", testMode); break;
    case 'v': verifyI2s(); dac.verify(); break;
    case 'h': dac.classH = dac.classH == 0x1C ? 0x04 : dac.classH == 0x04 ? 0x08 : 0x1C;
              Serial.printf("Class H 0x%02X\n", dac.classH); break;
    case 'l': lcdBl = !lcdBl; digitalWrite(PIN_LCD_BL, lcdBl); Serial.printf("LCD IO47 %d\n", lcdBl); break;
    case '<': lcdContrast = max(lcdContrast - 2, 0); lcd.setContrast(lcdContrast); Serial.printf("Contrast %d\n", lcdContrast); break;
    case '>': lcdContrast = min(lcdContrast + 2, 127); lcd.setContrast(lcdContrast); Serial.printf("Contrast %d\n", lcdContrast); break;
  }
  static uint32_t drawnAt = 0;
  if (millis() - drawnAt >= 100) { drawnAt = millis(); drawScreen(); }
  delay(20);
}
