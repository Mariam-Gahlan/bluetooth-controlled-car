// bluetooth_car.ino
// Bluetooth-controlled car: phone or MATLAB control, LCD status, two safety stops
// Board: Arduino Uno
// Libraries: SoftwareSerial and Wire (built in). No other library needed:
//            the LCD driver is included below.
//
// Commands (phone app, Serial Bluetooth Terminal, MATLAB or the USB Serial Monitor):
//   F = forward   B = backward   L = left   R = right   S = stop
//   G = forward-left   I = forward-right   H = back-left   J = back-right
//   0..9 = speed level (50 % ... 100 %)     q = full speed
// Phone app: "Arduino Bluetooth RC Car" (Play Store) sends exactly these letters.
//   #  = start sending data over Bluetooth (MATLAB)   !  = stop sending
// Safety: the car stops by itself if no command arrives for 1 s.

#include <SoftwareSerial.h>
#include <Wire.h>

// ---------------- pins ----------------
const int ENA = 5, IN1 = 4, IN2 = 7;   // left motor  (L298N channel A)
const int ENB = 6, IN3 = 8, IN4 = 9;   // right motor (L298N channel B)
const int BT_RX = 10, BT_TX = 11;      // HC-05 TXD -> D10,  D11 -> 1k/2k divider -> HC-05 RXD
const int TRIG = 12, ECHO = 13;        // HC-SR04 ultrasonic (optional)
const int BATT_PIN = A0;               // battery divider 20k / 10k (optional)
// LCD I2C adapter: SDA -> A4, SCL -> A5

// ---------------- LCD driver (no library needed) ----------------
// Small driver for a 16x2 HD44780 LCD with a PCF8574 I2C adapter.
// Adapter pins: P0 = RS, P1 = RW, P2 = EN, P3 = backlight, P4..P7 = LCD D4..D7
class LcdI2C : public Print {
public:
  LcdI2C(uint8_t addr, uint8_t cols, uint8_t rows) : _addr(addr), _cols(cols), _rows(rows) {}
  void setAddress(uint8_t addr) { _addr = addr; }
  void init() {
    Wire.begin();
    Wire.setWireTimeout(3000, true);   // never freeze if an I2C wire is loose
    delay(150);                        // LCD power-up time
    reinit();
  }
  void reinit() {                      // also brings the LCD back after a power dip
    expanderWrite(0);
    write4(0x30); delayMicroseconds(4500);   // HD44780 reset sequence
    write4(0x30); delayMicroseconds(4500);
    write4(0x30); delayMicroseconds(150);
    write4(0x20);                      // switch to 4-bit mode
    command(0x28);                     // 2 lines, 5x8 font
    command(0x0C);                     // display on, cursor off
    clear();
    command(0x06);                     // text goes left to right
  }
  void backlight()   { _bl = 0x08; expanderWrite(0); }
  void noBacklight() { _bl = 0x00; expanderWrite(0); }
  void clear()       { command(0x01); delay(2); }
  void setCursor(uint8_t col, uint8_t row) {
    static const uint8_t rowStart[4] = {0x00, 0x40, 0x14, 0x54};
    if (row >= _rows) row = _rows - 1;
    if (col >= _cols) col = _cols - 1;
    command(0x80 | (col + rowStart[row]));
  }
  size_t write(uint8_t c) override { send(c, 0x01); return 1; }   // used by lcd.print()
  using Print::write;
private:
  uint8_t _addr, _cols, _rows, _bl = 0x08;
  void command(uint8_t v) { send(v, 0x00); }
  void send(uint8_t v, uint8_t rs) { write4((v & 0xF0) | rs); write4(((v << 4) & 0xF0) | rs); }
  void write4(uint8_t v) {             // put 4 bits on D4..D7 and pulse EN
    expanderWrite(v);
    expanderWrite(v | 0x04); delayMicroseconds(1);
    expanderWrite(v & ~0x04); delayMicroseconds(50);
  }
  void expanderWrite(uint8_t d) {
    Wire.beginTransmission(_addr);
    Wire.write(d | _bl);
    Wire.endTransmission();
  }
};

// Find the LCD adapter on the I2C bus: PCF8574 uses 0x20..0x27, PCF8574A 0x38..0x3F.
// Returns 0 if nothing answers (check SDA -> A4, SCL -> A5, VCC, GND).
uint8_t findLcdAddress() {
  Wire.begin();
  Wire.setWireTimeout(3000, true);
  for (uint8_t a = 0x20; a <= 0x3F; a++) {
    if (a > 0x27 && a < 0x38) continue;
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) return a;
  }
  return 0;
}

// ---------------- settings (tune these for your car) ----------------
const unsigned long TIMEOUT_MS = 1000; // safety timeout: stop if no command for 1 s
const unsigned long TICK_MS    = 50;   // control loop period (20 times per second)
const int   RAMP_STEP   = 20;          // PWM increase per tick: 0 -> 255 in about 0.65 s
const bool  USE_SONAR   = true;        // false if the HC-SR04 is not fitted
const int   STOP_CM     = 20;          // obstacle distance that blocks forward motion
const bool  USE_BATTERY = true;        // false if the battery divider is not fitted
const float VCC         = 5.00;        // measure the Uno 5V pin with a multimeter, write it here
const float DIV_RATIO   = 3.0;         // (20k + 10k) / 10k
const int   LEFT_TRIM   = 100;         // %: lower the faster motor if the car drifts
const int   RIGHT_TRIM  = 100;         // %
const int   LEVEL_PCT[10] = {50, 56, 61, 67, 72, 78, 83, 89, 94, 100};  // digits 0..9
const bool  USB_TELEMETRY = false;     // true = data lines over USB (Serial Plotter or MATLAB)

// Letters the phone app sends for each button (write them in UPPER case).
// The LCD shows the last character received in its bottom-right corner, and the
// Serial Monitor prints "Phone sent: X". If your app sends other letters, put them here.
const char KEY_FWD = 'F', KEY_BACK = 'B', KEY_LEFT = 'L', KEY_RIGHT = 'R', KEY_STOP = 'S';
const char KEY_FL  = 'G', KEY_FR   = 'I', KEY_BL   = 'H', KEY_BR    = 'J';

SoftwareSerial bt(BT_RX, BT_TX);       // RX, TX
LcdI2C lcd(0x27, 16, 2);               // address is found automatically in setup()

// ---------------- state ----------------
char  cmd = 'S';                 // current direction: F B L R G I H J S
int   level = 5;                 // speed level 0..9 (5 = 78 %)
int   curL = 0, curR = 0;        // PWM applied to the motors (-255 ... +255)
unsigned long lastCmdMs  = 0;    // time of the last valid command
unsigned long lastTickMs = 0;    // time of the last control tick
bool  timeoutHit  = false;       // true after the 1 s safety stop
bool  blocked     = false;       // true while the ultrasonic sensor blocks forward motion
bool  btTelemetry = false;       // send data over Bluetooth (MATLAB sends '#')
long  distCm = 400;              // last distance reading (400 = nothing in range)
float battV  = 0.0;              // last battery voltage
char  lastRx = '-';              // last character received (shown on the LCD)

// left/right: -255 (full reverse) ... 0 (stop) ... +255 (full forward)
void setMotors(int left, int right) {
  left  = (long)left  * LEFT_TRIM  / 100;
  right = (long)right * RIGHT_TRIM / 100;
  digitalWrite(IN1, left > 0);  digitalWrite(IN2, left < 0);  analogWrite(ENA, abs(left));
  digitalWrite(IN3, right > 0); digitalWrite(IN4, right < 0); analogWrite(ENB, abs(right));
}

// distance in cm, 400 if no echo
long readCm() {
  digitalWrite(TRIG, LOW);  delayMicroseconds(2);
  digitalWrite(TRIG, HIGH); delayMicroseconds(10);
  digitalWrite(TRIG, LOW);
  long us = pulseIn(ECHO, HIGH, 25000);          // 25 ms timeout = about 4 m
  return (us == 0) ? 400 : us / 58;
}

// battery voltage through the 20k / 10k divider
float readBattery() {
  return analogRead(BATT_PIN) * VCC / 1023.0 * DIV_RATIO;
}

// move cur one step toward tgt (smooth acceleration)
int rampTo(int cur, int tgt) {
  if (cur < tgt) return min(cur + RAMP_STEP, tgt);
  if (cur > tgt) return max(cur - RAMP_STEP, tgt);
  return cur;
}

// one received byte -> command
void handleChar(char c) {
  if (c >= 32 && c < 127) lastRx = c;           // remember it for the LCD
  if (c >= '0' && c <= '9') { level = c - '0'; lastCmdMs = millis(); return; }
  if (c == 'q')             { level = 9;       lastCmdMs = millis(); return; }
  if (c == '#') { btTelemetry = true;  return; }
  if (c == '!') { btTelemetry = false; return; }
  char u = toupper(c);
  char d = 0;                                   // the direction this letter means
  if      (u == KEY_FWD)   d = 'F';
  else if (u == KEY_BACK)  d = 'B';
  else if (u == KEY_LEFT)  d = 'L';
  else if (u == KEY_RIGHT) d = 'R';
  else if (u == KEY_STOP)  d = 'S';
  else if (u == KEY_FL)    d = 'G';
  else if (u == KEY_FR)    d = 'I';
  else if (u == KEY_BL)    d = 'H';
  else if (u == KEY_BR)    d = 'J';
  if (d) {
    cmd = d;
    lastCmdMs = millis();
    timeoutHit = false;
  }
  // every other byte (\r, \n, the app's light/horn buttons W U V X, noise) is ignored
}

// LCD line 1: direction + level, line 2: speed % + battery + last character received
void updateLcd() {
  static unsigned long lastLcdMs = 0;
  static char prev1[17] = "", prev2[17] = "";
  static unsigned long lastInitMs = 0;
  if (millis() - lastLcdMs < 250) return;        // the I2C LCD is slow: 4 updates per second
  lastLcdMs = millis();
  if (millis() - lastInitMs > 5000) {            // every 5 s: set the LCD up again, in case a
    lastInitMs = millis();                       // voltage dip reset it (backlight on, no text)
    lcd.reinit();
    prev1[0] = '\0'; prev2[0] = '\0';           // and write both lines again
  }

  const char *dir;
  if (timeoutHit)   dir = "TIMEOUT";
  else if (blocked) dir = "BLOCKED";
  else {
    switch (cmd) {
      case 'F': dir = "FORWARD";  break;
      case 'B': dir = "BACKWARD"; break;
      case 'L': dir = "LEFT";     break;
      case 'R': dir = "RIGHT";    break;
      case 'G': dir = "FWD-LEFT";   break;
      case 'I': dir = "FWD-RIGHT";  break;
      case 'H': dir = "BACK-LEFT";  break;
      case 'J': dir = "BACK-RIGHT"; break;
      default:  dir = "STOP";
    }
  }
  int big = max(abs(curL), abs(curR));
  int pct = (long)big * 100 / 255;

  char line1[17], line2[17], v[8];
  snprintf(line1, sizeof(line1), "%-12sLv %d", dir, level);       // "FORWARD     Lv 5"
  if (USE_BATTERY) {
    dtostrf(battV, 4, 1, v);                                      // " 7.8" or "12.6"
    snprintf(line2, sizeof(line2), "Spd%4d%% %sV %c", pct, v, lastRx);  // "Spd  78%  7.8V F"
  } else {
    snprintf(line2, sizeof(line2), "Spd%4d%%       %c", pct, lastRx);   // "Spd  78%       F"
  }
  if (strcmp(line1, prev1) != 0) { lcd.setCursor(0, 0); lcd.print(line1); strcpy(prev1, line1); }
  if (strcmp(line2, prev2) != 0) { lcd.setCursor(0, 1); lcd.print(line2); strcpy(prev2, line2); }
}

// one CSV line: left %, right %, distance cm, battery V   e.g.  73,73,35,7.8
void sendData() {
  static byte n = 0;
  char line[32], v[8];
  dtostrf(battV, 1, 1, v);
  snprintf(line, sizeof(line), "%d,%d,%ld,%s",
           (int)((long)curL * 100 / 255), (int)((long)curR * 100 / 255), distCm, v);
  if (USB_TELEMETRY) Serial.println(line);                    // USB: every 50 ms
  if (btTelemetry && ++n >= 4) { n = 0; bt.println(line); }   // Bluetooth: every 200 ms
}

void setup() {
  int outs[] = {ENA, IN1, IN2, ENB, IN3, IN4, TRIG};
  for (int p : outs) pinMode(p, OUTPUT);
  pinMode(ECHO, INPUT);
  setMotors(0, 0);

  Serial.begin(9600);            // USB: Serial Monitor / Plotter / MATLAB over cable
  bt.begin(9600);                // HC-05 default baud rate
  Serial.println("Car started"); // seen again and again = the Uno keeps resetting (power)

  uint8_t addr = findLcdAddress();
  if (addr) { lcd.setAddress(addr); Serial.print("LCD found at 0x"); Serial.println(addr, HEX); }
  else      Serial.println("LCD NOT FOUND - check SDA->A4, SCL->A5, VCC, GND");
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0); lcd.print("Bluetooth Car");
  lcd.setCursor(0, 1); lcd.print("Ready");
  delay(1500);
  lcd.clear();
}

void loop() {
  // 1. SENSE - read every command byte that has arrived
  while (bt.available()) {
    char c = bt.read();
    static char prevBt = 0;
    if (c != prevBt && c >= 32 && c < 127) {             // show each new character once
      Serial.print("Phone sent: "); Serial.println(c);
    }
    prevBt = c;
    handleChar(c);
  }
  while (Serial.available()) handleChar(Serial.read());   // USB, for bench tests

  unsigned long now = millis();
  if (now - lastTickMs < TICK_MS) return;                  // the rest runs every 50 ms
  lastTickMs = now;

  // 2. DECIDE - safety timeout
  if (cmd != 'S' && now - lastCmdMs > TIMEOUT_MS) { cmd = 'S'; timeoutHit = true; }

  // 1. SENSE - distance and battery
  if (USE_SONAR)   distCm = readCm();
  if (USE_BATTERY) battV  = readBattery();

  // 2. DECIDE - target PWM of each wheel
  int pwm = (long)LEVEL_PCT[level] * 255 / 100;
  int tgtL = 0, tgtR = 0;
  switch (cmd) {
    case 'F': tgtL =  pwm; tgtR =  pwm; break;   // forward
    case 'B': tgtL = -pwm; tgtR = -pwm; break;   // backward
    case 'L': tgtL = -pwm; tgtR =  pwm; break;   // spin left
    case 'R': tgtL =  pwm; tgtR = -pwm; break;   // spin right
    case 'G': tgtL =  pwm / 2; tgtR =  pwm;     break;   // forward-left curve
    case 'I': tgtL =  pwm;     tgtR =  pwm / 2; break;   // forward-right curve
    case 'H': tgtL = -pwm / 2; tgtR = -pwm;     break;   // back-left curve
    case 'J': tgtL = -pwm;     tgtR = -pwm / 2; break;   // back-right curve
    default:  break;                             // 'S'
  }
  bool forward = (cmd == 'F' || cmd == 'G' || cmd == 'I');
  blocked = USE_SONAR && forward && distCm < STOP_CM;
  if (blocked) { tgtL = 0; tgtR = 0; }           // obstacle ahead: no forward motion

  // 3. ACT - stop at once, speed up smoothly
  if (tgtL == 0 && tgtR == 0) { curL = 0; curR = 0; }
  else { curL = rampTo(curL, tgtL); curR = rampTo(curR, tgtR); }
  setMotors(curL, curR);

  // 4. MONITOR
  updateLcd();
  sendData();
}
