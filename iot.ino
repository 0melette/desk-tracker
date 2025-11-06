#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <time.h>
#include "config.h"

// Pins

// I2C pins for LCD
#define SDA 21
#define SCL 22
// Ultrasonic sensor pins
#define trigPin 4  // trigger pin
#define echoPin 5  // echo pin
#define LED_PIN 2  // LED indicator (ON when user is away)

// Joystick pins (X, Y, Button)
// using ADC1 pins (32-39) because ADC2 pins don't work with WiFi on ESP32
int xyzPins[] = { 34, 35, 14 }; 

// SENSOR CONFIGURATION
#define MAX_DISTANCE 300    // Maximum measurable distance (cm)
#define SOUND_VELOCITY 340  // Speed of sound in air (m/s)
#define AWAY_THRESHOLD 60   // Distance threshold for presence detection (cm)

// Digital Signal Processing Parameters
#define MIN_VALID_DISTANCE 2    // Minimum physically valid reading (cm)
#define MAX_VALID_DISTANCE 400  // Maximum physically valid reading (cm)

// Presence Detection Parameters
#define GRACE_PERIOD 10000       // Time to wait before marking as "away" (10 seconds)
#define SESSION_TIMEOUT 60000    // Time to wait before ending session (60 seconds = 1 minute)

// Joystick Parameters
#define JOY_THRESHOLD 1000  // Threshold for joystick movement detection
#define DEBOUNCE_DELAY 300  // Debounce delay for joystick (ms)

// Focus Time Warning Parameters
#define WARNING_THRESHOLD 2700       // Focus time before warning (45 minutes = 2700 seconds)
#define WARNING_REPEAT_INTERVAL 600  // Repeat warning every 10 minutes (600 seconds)
#define LED_FLASH_INTERVAL 500       // LED flash speed (500ms = 2 Hz)

// WiFi & ThingSpeak
#define THINGSPEAK_SERVER "http://api.thingspeak.com/update"

#define NTP_SERVER "pool.ntp.org"
#define GMT_OFFSET_SEC (10 * 3600)         // AEST = GMT+10 (Sydney/Melbourne)
#define DAYLIGHT_SAVING_ENABLED 1          // Set to 1 for daylight saving (AEDT), 0 for standard time
#define DAYLIGHT_OFFSET_SEC (DAYLIGHT_SAVING_ENABLED ? 3600 : 0)

// Screen modes
enum ScreenMode {
  SCREEN_WELCOME,         // Startup screen
  SCREEN_ACTIVE_MODE,     // "ACTIVE!!!!" announcement
  SCREEN_INACTIVE_MODE,   // "INACTIVE" announcement
  SCREEN_TIME,            // Default: Time + greeting
  SCREEN_TAMAGOTCHI,      // Whale animation
  SCREEN_CONNECTIVITY,    // WiFi info
  SCREEN_SESSION,         // Session timer
  SCREEN_DEBUG,           // Distance sensor debug
  SCREEN_PROGRESS         // Progress bar
};

// Variables

// LCD Display
LiquidCrystal_I2C lcd(0x27, 16, 2);

// Custom Characters
byte wifiSymbol[8] = {
  B00100,
  B01010,
  B00100,
  B01110,
  B11111,
  B00100,
  B00000,
  B00000
};

byte noWifiSymbol[8] = {
  B10001,
  B01010,
  B00100,
  B01010,
  B10001,
  B00000,
  B00000,
  B00000
};

// Whale Body (left part)
byte whaleBody[8] = {
  B00111,
  B01111,
  B11111,
  B11111,
  B11111,
  B11111,
  B01111,
  B00111
};

// Whale Tail (right part)
byte whaleTail[8] = {
  B11000,
  B11100,
  B01110,
  B00110,
  B00110,
  B01110,
  B11100,
  B11000
};

byte progressFull[8] = {
  B11111,
  B11111,
  B11111,
  B11111,
  B11111,
  B11111,
  B11111,
  B11111
};

byte progressEmpty[8] = {
  B11111,
  B10001,
  B10001,
  B10001,
  B10001,
  B10001,
  B10001,
  B11111
};

byte sleepChar[8] = {
  B00000,
  B01100,
  B00110,
  B01100,
  B00110,
  B01100,
  B00000,
  B00000
};

// Ultrasonic Sensor
float timeOut = MAX_DISTANCE * 60;
float lastValidDistance = 0;  // For sanity filter fallback

// Presence Detection with Grace Period
bool isPresent = false;           // Current presence state
unsigned long lastSeenTime = 0;   // Last time user was detected (for grace period)

// Tracking Mode
bool trackingActive = true;           // Whether tracking is active
unsigned long totalFocusTime = 0;     // Total focus time in seconds
unsigned long focusSessionStart = 0;  // Current session start time

// LCD Screen State
ScreenMode currentScreen = SCREEN_WELCOME;
ScreenMode defaultScreen = SCREEN_TIME;  // Default screen to return to
unsigned long screenChangeTime = 0;      // When screen was changed
unsigned long lastJoystickAction = 0;    // For debouncing
bool buttonPressed = false;              // Button state tracking
bool backlightOn = true;                 // Backlight state tracking

// Joystick center calibration
int joyCenterX = 2048;  // Will be calibrated on first read
int joyCenterY = 2048;
bool joyCalibrated = false;

// Animation
int animationFrame = 0;                 // Current animation frame
unsigned long lastAnimationUpdate = 0;  // Last animation update time
#define ANIMATION_SPEED 500             // Animation update interval (ms)

// ThingSpeak Upload
unsigned long lastUpload = 0;  // Last upload timestamp

// Focus Time Warning System
bool warningActive = false;               // Is warning currently flashing
unsigned long lastWarningAck = 0;         // When warning was last acknowledged
unsigned long lastLedToggle = 0;          // Last LED state change time
bool ledFlashState = false;               // Current LED state during flashing


// Setup
void setup() {
  Serial.begin(115200);

  pinMode(trigPin, OUTPUT);
  pinMode(echoPin, INPUT);

  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  pinMode(xyzPins[2], INPUT_PULLUP);

  Wire.begin(SDA, SCL);
  lcd.init();
  lcd.backlight();

  lcd.createChar(0, wifiSymbol);
  lcd.createChar(1, whaleBody);
  lcd.createChar(2, whaleTail);
  lcd.createChar(3, progressFull);
  lcd.createChar(4, progressEmpty);
  lcd.createChar(5, sleepChar);
  lcd.createChar(6, noWifiSymbol);

  showWelcomeScreen();
  delay(2000);

  connectWiFi();

  configTime(GMT_OFFSET_SEC, DAYLIGHT_OFFSET_SEC, NTP_SERVER);

  joyCenterX = analogRead(xyzPins[0]);
  joyCenterY = analogRead(xyzPins[1]);
  joyCalibrated = true;

  Serial.print("Joystick calibrated - Center X:");
  Serial.print(joyCenterX);
  Serial.print(" Y:");
  Serial.println(joyCenterY);

  currentScreen = SCREEN_TIME;
  defaultScreen = SCREEN_TIME;
  screenChangeTime = millis();
  focusSessionStart = millis();

  lcd.clear();
}


// Loop
void loop() {
  handleSerialCommands();

  handleJoystickInput();

  float distance = getFilteredDistance();

  if (trackingActive) {
    updatePresenceDetection(distance);

    if (isPresent) {
      totalFocusTime = (millis() - focusSessionStart) / 1000;
    }
  }

  updateFocusWarning();

  printDebugInfo(distance);

  updateScreen(distance);

  if (millis() - lastUpload > 15000) {
    uploadToThingSpeak(distance);
    lastUpload = millis();
  }

  delay(100);
}


// Joystick

void handleJoystickInput() {
  unsigned long currentTime = millis();

  // Debounce check
  if (currentTime - lastJoystickAction < DEBOUNCE_DELAY) {
    return;
  }

  // Read joystick values
  int xVal = analogRead(xyzPins[0]);
  int yVal = analogRead(xyzPins[1]);
  int zVal = digitalRead(xyzPins[2]);

  // Calculate deviation from center to detect any movement
  int xDiff = xVal - joyCenterX;
  int yDiff = yVal - joyCenterY;

  // Wake up backlight and acknowledge warning on joystick movement (only when tracking is active)
  // Button press is handled separately in toggleTrackingMode()
  if (trackingActive && (abs(xDiff) > JOY_THRESHOLD || abs(yDiff) > JOY_THRESHOLD)) {
    setBacklight(true);
    acknowledgeFocusWarning();  // Stop LED flashing if warning is active
  }

  // Handle button press (toggle active/inactive)
  if (zVal == LOW && !buttonPressed) {
    buttonPressed = true;
    toggleTrackingMode();
    lastJoystickAction = currentTime;
    return;
  } else if (zVal == HIGH) {
    buttonPressed = false;
  }

  // Handle directional input (including diagonals)
  bool moved = false;

  // Check for diagonal DOWN-RIGHT for Debug screen
  if (yDiff < -JOY_THRESHOLD && xDiff > JOY_THRESHOLD) {
    // Joystick DOWN+RIGHT (diagonal) - Debug screen
    if (currentScreen != SCREEN_DEBUG) {
      currentScreen = SCREEN_DEBUG;
      screenChangeTime = currentTime;
      lastJoystickAction = currentTime;
      lcd.clear();
      Serial.println("→ DEBUG Screen");
      moved = true;
    }
  }

  // Check for diagonal UP-LEFT for Connectivity
  if (yDiff > JOY_THRESHOLD && xDiff < -JOY_THRESHOLD) {
    // Joystick UP+LEFT (diagonal) - Connectivity screen
    if (currentScreen != SCREEN_CONNECTIVITY) {
      currentScreen = SCREEN_CONNECTIVITY;
      screenChangeTime = currentTime;
      lastJoystickAction = currentTime;
      lcd.clear();
      Serial.println("→ CONNECTIVITY Screen");
      moved = true;
    }
  }

  // Single direction controls (only if no diagonal detected)
  if (!moved) {
    if (yDiff < -JOY_THRESHOLD) {
      // Joystick DOWN - Tamagotchi whale screen
      if (currentScreen != SCREEN_TAMAGOTCHI) {
        currentScreen = SCREEN_TAMAGOTCHI;
        screenChangeTime = currentTime;
        lastJoystickAction = currentTime;
        lcd.clear();
        Serial.println("→ TAMAGOTCHI Screen (Whale)");
      }
    } else if (yDiff > JOY_THRESHOLD) {
      // Joystick UP - Time screen (greeting)
      if (currentScreen != SCREEN_TIME) {
        currentScreen = SCREEN_TIME;
        screenChangeTime = currentTime;
        lastJoystickAction = currentTime;
        lcd.clear();
        Serial.println("→ TIME Screen (Greeting)");
      }
    } else if (xDiff < -JOY_THRESHOLD) {
      // Joystick LEFT - Session timer
      if (currentScreen != SCREEN_SESSION) {
        currentScreen = SCREEN_SESSION;
        screenChangeTime = currentTime;
        lastJoystickAction = currentTime;
        lcd.clear();
        Serial.println("→ SESSION Screen");
      }
    } else if (xDiff > JOY_THRESHOLD) {
      // Joystick RIGHT - Progress bar
      if (currentScreen != SCREEN_PROGRESS) {
        currentScreen = SCREEN_PROGRESS;
        screenChangeTime = currentTime;
        lastJoystickAction = currentTime;
        lcd.clear();
        Serial.println("→ PROGRESS Screen");
      }
    }
  }
}


void toggleTrackingMode() {
  trackingActive = !trackingActive;

  // Reset session timer and progress bar on every toggle
  focusSessionStart = millis();
  totalFocusTime = 0;
  isPresent = false;

  // Reset focus warning system
  warningActive = false;
  lastWarningAck = 0;

  if (trackingActive) {
    // Switched to active mode
    currentScreen = SCREEN_ACTIVE_MODE;
    defaultScreen = SCREEN_TIME;  // Default to time screen when active
    setBacklight(true);  // Turn on backlight in active mode

    Serial.println("→ ACTIVE MODE (Session Reset)");
    screenChangeTime = millis();
  } else {
    // Switched to inactive mode
    currentScreen = SCREEN_INACTIVE_MODE;
    defaultScreen = SCREEN_TIME;  // Show time screen when inactive too
    setBacklight(false);  // Turn off backlight in inactive mode

    Serial.println("→ INACTIVE MODE (Session Reset)");
    screenChangeTime = millis();
  }

  lcd.clear();
}


// Screen functions

void updateScreen(float distance) {
  unsigned long currentTime = millis();

  // Check if we should return to default screen from temporary screens
  if ((currentScreen == SCREEN_ACTIVE_MODE || currentScreen == SCREEN_INACTIVE_MODE) && currentTime - screenChangeTime > 2000) {
    currentScreen = defaultScreen;
    lcd.clear();
  }

  // Display the appropriate screen
  switch (currentScreen) {
    case SCREEN_WELCOME:
      showWelcomeScreen();
      break;
    case SCREEN_ACTIVE_MODE:
      showActiveModeScreen();
      break;
    case SCREEN_INACTIVE_MODE:
      showInactiveModeScreen();
      break;
    case SCREEN_TIME:
      showTimeScreen();
      break;
    case SCREEN_TAMAGOTCHI:
      showTamagotchiScreen();
      break;
    case SCREEN_CONNECTIVITY:
      showConnectivityScreen();
      break;
    case SCREEN_SESSION:
      showSessionScreen();
      break;
    case SCREEN_DEBUG:
      showDebugScreen(distance);
      break;
    case SCREEN_PROGRESS:
      showProgressScreen();
      break;
  }

  // Always show WiFi icon (top-right corner)
  showWiFiIcon();
}


void showWelcomeScreen() {
  lcd.setCursor(0, 0);
  lcd.print("  Welcome to    ");
  lcd.setCursor(0, 1);
  lcd.print("Amy's Smart Desk");
}


void showActiveModeScreen() {
  lcd.setCursor(0, 0);
  lcd.print("  ACTIVE!!!!    ");
  lcd.setCursor(0, 1);
  lcd.print("                ");
}


void showInactiveModeScreen() {
  lcd.setCursor(0, 0);
  lcd.print("   INACTIVE     ");
  lcd.setCursor(0, 1);
  lcd.print("                ");
}


void showTimeScreen() {
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) {
    // If time not available, show fallback
    lcd.setCursor(0, 0);
    lcd.print("Good Day!      ");
    lcd.setCursor(0, 1);
    lcd.print("--:-- -- 0m0s  ");
    return;
  }

  // Get time-based greeting
  String greeting = getGreeting(timeinfo.tm_hour);

  // Row 1: Greeting
  lcd.setCursor(0, 0);
  lcd.print(greeting);
  for (int i = greeting.length(); i < 15; i++) {
    lcd.print(" ");
  }

  // Row 2: Time and session duration
  lcd.setCursor(0, 1);
  char timeStr[9];
  strftime(timeStr, sizeof(timeStr), "%l:%M %p", &timeinfo);
  lcd.print(timeStr);

  // Add session time or sleep icon
  if (trackingActive && isPresent) {
    lcd.print(" ");
    lcd.print(totalFocusTime / 60);
    lcd.print("m");
    lcd.print(totalFocusTime % 60);
    lcd.print("s");
  } else {
    lcd.print(" ");
    lcd.write(byte(5));  // Sleep icon
  }

  lcd.print("  ");
}


String getGreeting(int hour) {
  if (hour >= 5 && hour < 12) {
    return "Good Morning!";
  } else if (hour >= 12 && hour < 17) {
    return "Good Afternoon!";
  } else if (hour >= 17 && hour < 21) {
    return "Good Evening!";
  } else {
    return "Good Night!";
  }
}


void showTamagotchiScreen() {
  unsigned long currentTime = millis();

  if (currentTime - lastAnimationUpdate > ANIMATION_SPEED) {
    animationFrame = (animationFrame + 1) % 5;  // 5 positions across screen
    lastAnimationUpdate = currentTime;

    lcd.setCursor(0, 0);
    lcd.setCursor(0, 1);

    if (trackingActive && isPresent) {
      // Working whale - swims left and right with bubbles
      lcd.setCursor(0, 0);
      lcd.print("Locked in      ");

      lcd.setCursor(0, 1);
      lcd.print("                ");

      // Calculate whale position (leaves room for 2-char whale)
      int whalePos = animationFrame * 2;

      // Draw bubbles before whale (if moving right)
      if (animationFrame % 2 == 0 && whalePos > 0) {
        lcd.setCursor(whalePos - 1, 1);
        lcd.print("o");
      }

      // Draw whale (body + tail)
      lcd.setCursor(whalePos, 1);
      lcd.write(byte(1));  // Whale body
      lcd.write(byte(2));  // Whale tail

      // Draw bubbles after whale (if moving left)
      if (animationFrame % 2 == 1 && whalePos < 14) {
        lcd.setCursor(whalePos + 2, 1);
        lcd.print("o");
      }
    } else {
      // Sleeping whale
      lcd.setCursor(0, 0);
      lcd.write(byte(1));  // Whale body
      lcd.write(byte(2));  // Whale tail
      lcd.print(" z z z      ");

      lcd.setCursor(0, 1);
      lcd.write(byte(5));  // Sleep icon
      lcd.print("               ");
    }
  }
}


void showConnectivityScreen() {
  lcd.setCursor(0, 0);
  lcd.print("Connected to:  ");

  lcd.setCursor(0, 1);
  String ssidStr = String(WIFI_SSID);
  if (ssidStr.length() > 15) {
    ssidStr = ssidStr.substring(0, 15);
  }
  lcd.print(ssidStr);
  for (int i = ssidStr.length(); i < 15; i++) {
    lcd.print(" ");
  }
}


void showSessionScreen() {
  lcd.setCursor(0, 0);
  lcd.print("Session Time   ");

  lcd.setCursor(0, 1);
  if (trackingActive && isPresent) {
    int minutes = totalFocusTime / 60;
    int seconds = totalFocusTime % 60;
    lcd.print(minutes);
    lcd.print("m ");
    lcd.print(seconds);
    lcd.print("s           ");
  } else {
    lcd.print("Not active     ");
  }
}


void showDebugScreen(float distance) {
  lcd.setCursor(0, 0);
  lcd.print("Dist: ");
  lcd.print((int)distance);
  lcd.print(" cm     ");

  lcd.setCursor(0, 1);
  if (isPresent) {
    lcd.print("Here! T:");
    lcd.print(totalFocusTime);
  } else {
    lcd.print("Away           ");
  }
  lcd.print("     ");
}


void showProgressScreen() {
  int totalMinutes = 0;

  if (trackingActive) {
    totalMinutes = totalFocusTime / 60;
    if (totalMinutes > 30) totalMinutes = 30; 
  }

  lcd.setCursor(0, 0);
  for (int i = 0; i < 15; i++) {
    if (i < totalMinutes) {
      lcd.write(byte(3));
    } else {
      lcd.write(byte(4));
    }
  }
  lcd.print(" ");

  lcd.setCursor(0, 1);
  for (int i = 15; i < 30; i++) {
    if (i < totalMinutes) {
      lcd.write(byte(3));
    } else {
      lcd.write(byte(4));
    }
  }
  lcd.print(" ");
}


void showWiFiIcon() {
  lcd.setCursor(15, 0);
  if (WiFi.status() == WL_CONNECTED) {
    lcd.write(byte(0));  // WiFi symbol
  } else {
    lcd.write(byte(6));  // X symbol (no WiFi)
  }
}


void setBacklight(bool on) {
  if (on && !backlightOn) {
    lcd.backlight();
    backlightOn = true;
    Serial.println("Backlight ON");
  } else if (!on && backlightOn) {
    lcd.noBacklight();
    backlightOn = false;
    Serial.println("Backlight OFF");
  }
}


void updateFocusWarning() {
  // Only check warnings when tracking is active
  if (!trackingActive || !isPresent) {
    warningActive = false;
    digitalWrite(LED_PIN, !isPresent);  // Normal LED behavior (on when away)
    return;
  }

  // Check if we should trigger a warning
  unsigned long timeSinceLastAck = (totalFocusTime - lastWarningAck);

  if (totalFocusTime >= WARNING_THRESHOLD && timeSinceLastAck >= WARNING_REPEAT_INTERVAL) {
    // Start warning if not already active
    if (!warningActive) {
      warningActive = true;
      Serial.print("Focus time warning! You've been working for ");
      Serial.print(totalFocusTime / 60);
      Serial.println(" minutes. Take a break!");
    }
  }

  // Handle LED flashing when warning is active
  if (warningActive) {
    unsigned long currentTime = millis();

    // Flash LED at specified interval
    if (currentTime - lastLedToggle >= LED_FLASH_INTERVAL) {
      ledFlashState = !ledFlashState;
      digitalWrite(LED_PIN, ledFlashState);
      lastLedToggle = currentTime;
    }
  } else {
    // Normal operation - LED on when away, off when present
    digitalWrite(LED_PIN, !isPresent);
  }
}


void acknowledgeFocusWarning() {
  if (warningActive) {
    warningActive = false;
    lastWarningAck = totalFocusTime; 
    digitalWrite(LED_PIN, !isPresent);
  }
}


// Signal processing

float getFilteredDistance() {
  // Get raw sensor reading
  float rawDistance = getSonarRaw();

  //  SANITY FILTER 
  // Reject physically impossible or out-of-range readings
  if (rawDistance < MIN_VALID_DISTANCE || rawDistance > MAX_VALID_DISTANCE) {
    rawDistance = lastValidDistance;
  } else {
    lastValidDistance = rawDistance;
  }

  return rawDistance;
}


float getSonarRaw() {
  unsigned long pingTime;
  float distance;

  // trigger pulse
  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigPin, LOW);

  pingTime = pulseIn(echoPin, HIGH, timeOut);

  // calculate distance: time × velocity / 2 (round trip)
  distance = (float)pingTime * SOUND_VELOCITY / 2 / 10000;

  return distance;
}


// Presence detection
void updatePresenceDetection(float distance) {
  bool currentlyDetected = (distance < AWAY_THRESHOLD && distance > 2);

  if (currentlyDetected) {
    // User is detected
    lastSeenTime = millis();

    if (!isPresent) {
      isPresent = true;
      setBacklight(true);
      Serial.println("User present");
    }

  } else {
    unsigned long timeSinceLastSeen = millis() - lastSeenTime;

    if (isPresent && timeSinceLastSeen > GRACE_PERIOD) {
      isPresent = false;
      setBacklight(false);
      Serial.println("User away (grace period expired)");
    }

    // Check session timeout - reset session after timeout expires
    if (timeSinceLastSeen > SESSION_TIMEOUT) {
      if (totalFocusTime > 0) {
        // Reset session timer
        Serial.print("Session timed out - Was working for ");
        Serial.print(totalFocusTime / 60);
        Serial.print("m ");
        Serial.print(totalFocusTime % 60);
        Serial.println("s");

        focusSessionStart = millis();
        totalFocusTime = 0;
      }
    }
  }
}


// Output

void printDebugInfo(float distance) {
  // Read joystick values
  int xVal = analogRead(xyzPins[0]);
  int yVal = analogRead(xyzPins[1]);
  int zVal = digitalRead(xyzPins[2]);

  Serial.print("Distance: ");
  Serial.print(distance);
  Serial.print(" cm | ");
  Serial.print(trackingActive ? "ACTIVE" : "INACTIVE");
  Serial.print(" | ");
  Serial.print(isPresent ? "Here" : "Away");
  Serial.print(" | Session: ");
  Serial.print(totalFocusTime);
  Serial.print(" s | JOY X:");
  Serial.print(xVal);
  Serial.print(" Y:");
  Serial.print(yVal);
  Serial.print(" BTN:");
  Serial.println(zVal);
}


void handleSerialCommands() {
  if (Serial.available() > 0) {
    String command = Serial.readStringUntil('\n');
    command.trim();

    if (command.startsWith("time=")) {
      // Extract time value
      int timeValue = command.substring(5).toInt();
      totalFocusTime = timeValue;
      focusSessionStart = millis() - (timeValue * 1000);  // Adjust session start

      Serial.print("Debug: Focus time set to ");
      Serial.print(totalFocusTime / 60);
      Serial.print("m ");
      Serial.print(totalFocusTime % 60);
      Serial.println("s");

      // Clear any active warnings
      warningActive = false;
      lastWarningAck = 0;

    } else if (command == "reset") {
      // Reset focus time
      totalFocusTime = 0;
      focusSessionStart = millis();
      warningActive = false;
      lastWarningAck = 0;

      Serial.println("Debug: Focus time reset to 0");

    } else if (command == "help") {
      // Show help
      Serial.println("\nCommands: time=X (set focus time), reset, help");

    } else if (command.length() > 0) {
      Serial.print("Unknown command: ");
      Serial.println(command);
      Serial.println("Type 'help' for available commands");
    }
  }
}


// WiFi & cloud

void connectWiFi() {
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Connecting to WiFi");

  int attempts = 0;
  int maxAttempts = 20;  // 20 *  500ms = 10 seconds timeout

  while (WiFi.status() != WL_CONNECTED && attempts < maxAttempts) {
    delay(500);
    Serial.print(".");
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWiFi connected! IP: " + WiFi.localIP().toString());
  } else {
    Serial.println("\nWiFi connection failed - continuing without WiFi");
    Serial.println("(Device will work normally, just won't upload to ThingSpeak)");
  }
}


void uploadToThingSpeak(float distance) {
  if (WiFi.status() == WL_CONNECTED) {
    HTTPClient http;

    String url = String(THINGSPEAK_SERVER) + "?api_key=" + String(THINGSPEAK_API_KEY) + "&field1=" + String(distance, 1) + "&field2=" + String(totalFocusTime);

    http.begin(url);
    int code = http.GET();
    http.end();

    if (code == 200) {
      Serial.println("Data sent to ThingSpeak!");
    } else {
      Serial.print("Upload failed, code: ");
      Serial.println(code);
    }
  }
}
