// M5Stack AtomS3U: USBシリアル ⇔ ESP-NOW の無線モデム（2026-11-29）
//   機体のことは何も知らない。1行 = 1パケット、中身は16進の文字。機体の選択やコマンドの中身は PC / CardputerZero 側で決める。
//
//   PC → アダプタ
//     S <mac> <hex>   その MAC へ送る（ff:ff:ff:ff:ff:ff で全員宛て。peer の登録はここでやる）
//     M               アダプタの MAC         → M <mac>
//     C <ch>          チャンネル（1〜13）    → # ch=<ch>
//     P <dBm>         送信出力（2〜20）      → # txp=<dBm>
//     B <Mbps>        送る速さ（1,2,5,6,11,12,24,54）→ # rate=<Mbps>
//     I               状態                  → I v=<版> ch=.. rx=.. drop=.. tx=.. fail=..
//     ?               使い方（# で始まる行）
//   アダプタ → PC
//     R <mac> <rssi> <hex>   受けた（rssi は dBm、分からなければ 0）
//     T <mac> <1|0>          送信の結果（1 = 届いた。全員宛ては相手を待たないので常に 1）
//     E <理由>               エラー
//     # ...                  説明・起動時の表示（PC 側は読み飛ばしてよい）
//
//   作り:
//     - 受信・送信完了のコールバック（Wi-Fi のタスク）では箱に入れるだけ。USB への書き出しは loop()
//     - USB への書き込みは setTxTimeoutMs(1)。PC が読んでいなくても固まらない（0 は桁あふれで止まる）
//     - ESP-NOW の送る速さが勝手に戻ることがあるので5秒ごとにかけ直す
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

#define FW_VERSION "1.0"
// ESP32-S3 で USB を直に使う機種向け（古い ESP32 の USB 変換チップは映像に細すぎる: Atom Matrix で 1 秒 ~36 KB、2026-12-25）
// 機種ごとの違いは LED だけ: platformio.ini の build_flags で -DLED_PIN=<WS2812 のピン>（-1 で LED 無し）
#ifndef LED_PIN
#define LED_PIN 35        // WS2812（AtomS3U の G35）
#endif
static inline void ledWrite(uint8_t r, uint8_t g, uint8_t b) { if (LED_PIN >= 0) neopixelWrite(LED_PIN, r, g, b); }

// ── 受信・送信完了の箱 ───────────────────────────────────
struct RxPkt { uint8_t mac[6]; int8_t rssi; uint8_t len; uint8_t data[250]; };
struct TxRes { uint8_t mac[6]; bool ok; };
static QueueHandle_t rxQ = nullptr;
static QueueHandle_t txQ = nullptr;
static volatile uint32_t rx_count = 0, rx_drop = 0, tx_count = 0, tx_fail = 0;

static int     cur_channel = 1;
static float   cur_txp     = 20.0f;
static int     cur_rate    = 24;
static wifi_phy_rate_t cur_rate_enum = WIFI_PHY_RATE_24M;

// ── 送信元ごとの RSSI（IDF 4.4 の受信コールバックには RSSI が無いので、プロミスキャスで拾う）──
struct RssiEnt { uint8_t mac[6]; int8_t rssi; };
static RssiEnt rssiTab[16];
static int rssiN = 0;
static portMUX_TYPE rssiMux = portMUX_INITIALIZER_UNLOCKED;

static void IRAM_ATTR promiscCb(void* buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_MGMT) return;
  const wifi_promiscuous_pkt_t* p = (const wifi_promiscuous_pkt_t*)buf;
  const uint8_t* h = p->payload;
  if (h[0] != 0xD0 || h[24] != 0x7F) return;   // ESP-NOW = アクションフレーム、カテゴリ 127（ベンダー固有）
  const uint8_t* src = h + 10;
  portENTER_CRITICAL_ISR(&rssiMux);
  int i = 0;
  while (i < rssiN && memcmp(rssiTab[i].mac, src, 6) != 0) i++;
  if (i == rssiN) {
    if (rssiN < 16) rssiN++;
    else i = 15;   // いっぱいなら最後を使い回す
    memcpy(rssiTab[i].mac, src, 6);
  }
  rssiTab[i].rssi = (int8_t)p->rx_ctrl.rssi;
  portEXIT_CRITICAL_ISR(&rssiMux);
}

static int8_t lookupRssi(const uint8_t* mac) {
  int8_t r = 0;
  portENTER_CRITICAL(&rssiMux);
  for (int i = 0; i < rssiN; i++) if (memcmp(rssiTab[i].mac, mac, 6) == 0) { r = rssiTab[i].rssi; break; }
  portEXIT_CRITICAL(&rssiMux);
  return r;
}

// ── ESP-NOW コールバック（箱に入れるだけ）──────────────────
static void onRecv(const uint8_t* mac, const uint8_t* data, int len) {
  RxPkt p;
  memcpy(p.mac, mac, 6);
  p.rssi = 0;
  p.len  = (uint8_t)min(len, (int)sizeof(p.data));
  memcpy(p.data, data, p.len);
  if (xQueueSend(rxQ, &p, 0) == pdTRUE) rx_count++;
  else rx_drop++;
}

static void onSent(const uint8_t* mac, esp_now_send_status_t status) {
  TxRes r;
  memcpy(r.mac, mac, 6);
  r.ok = (status == ESP_NOW_SEND_SUCCESS);
  if (!r.ok) tx_fail++;
  xQueueSend(txQ, &r, 0);
}

// ── peer（ESP-NOW は登録した相手にしか送れない。最大 20。いっぱいなら古いものから外す）──
static uint8_t peerList[20][6];
static int peerN = 0;

static bool ensurePeer(const uint8_t* mac) {
  if (esp_now_is_peer_exist(mac)) return true;
  if (peerN >= 19) {   // 1つ空けておく
    esp_now_del_peer(peerList[0]);
    memmove(peerList[0], peerList[1], 6 * (peerN - 1));
    peerN--;
  }
  esp_now_peer_info_t p = {};
  memcpy(p.peer_addr, mac, 6);
  p.channel = 0;   // 今のチャンネル
  p.encrypt = false;
  if (esp_now_add_peer(&p) != ESP_OK) return false;
  memcpy(peerList[peerN++], mac, 6);
  return true;
}

// ── 文字の変換 ─────────────────────────────────────────
static const char HEXCH[] = "0123456789abcdef";

static int macToStr(const uint8_t* mac, char* out) {
  return sprintf(out, "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

static bool parseMac(const char* s, uint8_t* mac) {
  unsigned v[6];
  if (sscanf(s, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) return false;
  for (int i = 0; i < 6; i++) { if (v[i] > 255) return false; mac[i] = (uint8_t)v[i]; }
  return true;
}

static int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// ── LED（待機は暗い青、送受信で緑、エラーで赤）────────────────
static unsigned long led_until = 0;
static uint8_t led_r = 0, led_g = 0, led_b = 0;
static void ledFlash(uint8_t r, uint8_t g, uint8_t b, int ms) {
  led_r = r; led_g = g; led_b = b;
  led_until = millis() + ms;
  ledWrite(r, g, b);
}
static void ledTask() {
  static bool idle = false;
  if (led_until && millis() > led_until) { led_until = 0; idle = false; }
  if (!led_until && !idle) { ledWrite(0, 0, 6); idle = true; }
}

// ── 設定 ───────────────────────────────────────────────
static bool setRate(int mbps) {
  wifi_phy_rate_t r;
  switch (mbps) {
    case 1:  r = WIFI_PHY_RATE_1M_L;  break;
    case 2:  r = WIFI_PHY_RATE_2M_L;  break;
    case 5:  r = WIFI_PHY_RATE_5M_L;  break;
    case 6:  r = WIFI_PHY_RATE_6M;    break;
    case 11: r = WIFI_PHY_RATE_11M_L; break;
    case 12: r = WIFI_PHY_RATE_12M;   break;
    case 24: r = WIFI_PHY_RATE_24M;   break;
    case 54: r = WIFI_PHY_RATE_54M;   break;
    default: return false;
  }
  if (esp_wifi_config_espnow_rate(WIFI_IF_STA, r) != ESP_OK) return false;
  cur_rate = mbps;
  cur_rate_enum = r;
  return true;
}

static void printHelp() {
  Serial.println("# AtomS3U ESP-NOW bridge v" FW_VERSION);
  Serial.println("# S <mac> <hex>  send (ff:ff:ff:ff:ff:ff = broadcast)");
  Serial.println("# M  my mac | C <ch> | P <dBm> | B <Mbps> | I  status");
  Serial.println("# out: R <mac> <rssi> <hex> | T <mac> <1|0> | E <reason>");
}

// ── PC から届いた1行 ─────────────────────────────────────
static void handleLine(char* line) {
  while (*line == ' ') line++;
  if (!*line) return;
  char cmd = line[0];
  char* arg = line + 1;
  while (*arg == ' ') arg++;
  char buf[48];

  switch (cmd) {
    case 'S': case 's': {
      uint8_t mac[6];
      if (strlen(arg) < 17 || !parseMac(arg, mac)) { Serial.println("E mac"); ledFlash(40, 0, 0, 200); return; }
      char* hex = arg + 17;
      while (*hex == ' ') hex++;
      int n = strlen(hex);
      while (n > 0 && (hex[n - 1] == ' ' || hex[n - 1] == '\r')) n--;
      if (n == 0 || (n & 1) || n / 2 > 250) { Serial.println("E len"); ledFlash(40, 0, 0, 200); return; }
      uint8_t data[250];
      for (int i = 0; i < n / 2; i++) {
        int hi = hexVal(hex[2 * i]), lo = hexVal(hex[2 * i + 1]);
        if (hi < 0 || lo < 0) { Serial.println("E hex"); ledFlash(40, 0, 0, 200); return; }
        data[i] = (uint8_t)(hi * 16 + lo);
      }
      if (!ensurePeer(mac)) { Serial.println("E peer"); ledFlash(40, 0, 0, 200); return; }
      esp_err_t e = esp_now_send(mac, data, n / 2);
      if (e != ESP_OK) {
        Serial.printf("E send %s\n", e == ESP_ERR_ESPNOW_NO_MEM ? "busy" : esp_err_to_name(e));
        ledFlash(40, 0, 0, 200);
        return;
      }
      tx_count++;
      ledFlash(0, 30, 0, 30);
      break;
    }
    case 'M': case 'm': {
      uint8_t mac[6];
      esp_wifi_get_mac(WIFI_IF_STA, mac);
      macToStr(mac, buf);
      Serial.printf("M %s\n", buf);
      break;
    }
    case 'C': case 'c': {
      int ch = atoi(arg);
      if (ch < 1 || ch > 13 || esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE) != ESP_OK) { Serial.println("E ch"); return; }
      cur_channel = ch;
      Serial.printf("# ch=%d\n", ch);
      break;
    }
    case 'P': case 'p': {
      float dbm = atof(arg);
      int q = constrain((int)lroundf(dbm * 4), 8, 80);
      esp_wifi_set_max_tx_power(q);
      int8_t got = 0;
      esp_wifi_get_max_tx_power(&got);
      cur_txp = got / 4.0f;
      Serial.printf("# txp=%.2f\n", cur_txp);
      break;
    }
    case 'B': case 'b': {
      if (!setRate(atoi(arg))) { Serial.println("E rate"); return; }
      Serial.printf("# rate=%d\n", cur_rate);
      break;
    }
    case 'I': case 'i':
      Serial.printf("I v=%s ch=%d txp=%.2f rate=%d rx=%lu drop=%lu tx=%lu fail=%lu peers=%d\n",
                    FW_VERSION, cur_channel, cur_txp, cur_rate,
                    (unsigned long)rx_count, (unsigned long)rx_drop,
                    (unsigned long)tx_count, (unsigned long)tx_fail, peerN);
      break;
    case '?':
      printHelp();
      break;
    default:
      Serial.println("E cmd");
      break;
  }
}

// ── setup ───────────────────────────────────────────────
void setup() {
  Serial.setRxBufferSize(2048);
  Serial.setTxBufferSize(4096);
  Serial.begin(115200);            // USB（CDC）なので速さの数字は関係ない
  Serial.setTxTimeoutMs(1);
  ledWrite(0, 0, 6);

  rxQ = xQueueCreate(32, sizeof(RxPkt));
  txQ = xQueueCreate(32, sizeof(TxRes));

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_ps(WIFI_PS_NONE);   // 省電力オフ（取りこぼしを減らす）
  esp_wifi_set_channel(cur_channel, WIFI_SECOND_CHAN_NONE);

  if (esp_now_init() != ESP_OK) {
    ledWrite(40, 0, 0);
    Serial.println("E espnow_init");
    return;
  }
  esp_now_register_recv_cb(onRecv);
  esp_now_register_send_cb(onSent);
  esp_wifi_set_max_tx_power((int8_t)(cur_txp * 4));
  setRate(cur_rate);

  wifi_promiscuous_filter_t f = { .filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT };
  esp_wifi_set_promiscuous_filter(&f);
  esp_wifi_set_promiscuous_rx_cb(promiscCb);
  esp_wifi_set_promiscuous(true);

  printHelp();
}

// ── loop ────────────────────────────────────────────────
void loop() {
  // 受けたもの → USB
  RxPkt p;
  static char out[16 + 18 + 6 + 2 * 250 + 4];
  while (xQueueReceive(rxQ, &p, 0) == pdTRUE) {
    int k = 0;
    out[k++] = 'R'; out[k++] = ' ';
    k += macToStr(p.mac, out + k);
    k += sprintf(out + k, " %d ", (int)lookupRssi(p.mac));
    for (int i = 0; i < p.len; i++) { out[k++] = HEXCH[p.data[i] >> 4]; out[k++] = HEXCH[p.data[i] & 15]; }
    out[k++] = '\n';
    Serial.write((const uint8_t*)out, k);
    ledFlash(0, 30, 0, 30);
  }

  // 送信の結果 → USB
  TxRes r;
  while (xQueueReceive(txQ, &r, 0) == pdTRUE) {
    char m[18];
    macToStr(r.mac, m);
    Serial.printf("T %s %d\n", m, r.ok ? 1 : 0);
  }

  // USB → 1行ずつ
  static char line[16 + 18 + 2 * 250 + 8];
  static int  ln = 0;
  static bool overflow = false;
  while (Serial.available()) {
    int c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (overflow) Serial.println("E long");
      else if (ln) { line[ln] = '\0'; handleLine(line); }
      ln = 0;
      overflow = false;
    } else if (ln < (int)sizeof(line) - 1) {
      line[ln++] = (char)c;
    } else {
      overflow = true;
    }
  }

  // 送る速さを5秒ごとにかけ直す
  static unsigned long last_rate = 0;
  if (millis() - last_rate > 5000) {
    last_rate = millis();
    esp_wifi_config_espnow_rate(WIFI_IF_STA, cur_rate_enum);
  }

  ledTask();
  delay(1);
}
