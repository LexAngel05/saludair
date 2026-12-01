// Continuity tester (build with `pio run -e continuity`), for teams without a
// multimeter: the onboard blue LED turns ON while GPIO27 (row 6, next to "D27")
// is connected to GND through whatever is being tested.
#ifdef CONTINUITY_TEST
#include <Arduino.h>

static const int PROBE_PIN = 27;
static const int LED_PIN = 2;

void setup() {
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);
  pinMode(PROBE_PIN, INPUT_PULLUP);
  Serial.println("#test: continuity tester ready (GPIO27 vs GND)");
}

void loop() {
  static int last = -1;
  int connected = digitalRead(PROBE_PIN) == LOW;
  digitalWrite(LED_PIN, connected ? HIGH : LOW);
  if (connected != last) {
    Serial.println(connected ? "#test: CONECTADO" : "#test: no conectado");
    last = connected;
  }
  delay(20);
}
#endif
