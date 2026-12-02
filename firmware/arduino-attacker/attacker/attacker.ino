// E-IDS Arduino napadač / generator saobraćaja
// TX = pin 1 (hardverski Serial) -> STM32 PA10 (RX)
// GND zajednički sa STM32. Pin 1 odspoji dok uploaduješ sketch.

#define BAUD 115200          // MORA biti isti kao huart1.Init.BaudRate na STM32
#define PERIOD_MS 500

uint16_t seqNum = 0;
unsigned long lastSend = 0;
unsigned long modeStart = 0;
uint8_t mode = 0;            // 0 normalno, 1 replay, 2 los CRC, 3 flood
String lastBody = "";

uint16_t crc16(const char *s) {
  uint16_t crc = 0xFFFF;
  while (*s) {
    crc ^= (uint16_t)(*s++) << 8;
    for (uint8_t i = 0; i < 8; i++)
      crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : (crc << 1);
  }
  return crc;
}

void sendLine(const String &body, bool corruptCrc) {
  uint16_t c = crc16(body.c_str());
  if (corruptCrc) c ^= 0x00FF;
  char buf[8];
  snprintf(buf, sizeof(buf), "%04X", c);
  Serial.print(body);
  Serial.print(";CRC=");
  Serial.print(buf);
  Serial.print('\n');
}

String makeBody() {
  float v = 20.0 + (random(0, 100) / 10.0);   // 20.0 - 29.9
  return "ID=01;SEQ=" + String(seqNum) + ";TYPE=DATA;VALUE=" + String(v, 1);
}

void setup() {
  Serial.begin(BAUD);
  randomSeed(analogRead(A0));
  modeStart = millis();
}

void loop() {
  unsigned long now = millis();

  // svakih 10 s prelazi na sledeci mod
  if (now - modeStart > 10000) {
    mode = (mode + 1) % 4;
    modeStart = now;
  }

  unsigned long period = (mode == 3) ? 20 : PERIOD_MS;
  if (now - lastSend < period) return;
  lastSend = now;

  switch (mode) {
    case 0:  // normalna poruka, validan CRC, SEQ raste
      lastBody = makeBody();
      sendLine(lastBody, false);
      seqNum++;
      break;
    case 1:  // replay: ponovo salje staru poruku sa istim SEQ
      if (lastBody.length()) sendLine(lastBody, false);
      break;
    case 2:  // pokvaren CRC
      sendLine(makeBody(), true);
      seqNum++;
      break;
    case 3:  // flood: puno validnih poruka brzo
      sendLine(makeBody(), false);
      seqNum++;
      break;
  }
}