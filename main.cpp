// Try to move login to network to below and logout each time (once an hour).
// Prob save power.
//
// Wi-Fi SSID, password, server URL and API key live in config.h
// (copy config.example.h; config.h is gitignored).

#include <Arduino.h>
#include <string.h>
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClientSecureBearSSL.h>
#include <Adafruit_Sensor.h>
#include <DHT.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include "config.h"

#ifndef SERVER_TLS_CA_PEM
#define SERVER_TLS_CA_PEM ""
#endif
#ifndef SERVER_TLS_FINGERPRINT
#define SERVER_TLS_FINGERPRINT ""
#endif

#ifdef FORCE_WDT_HANG
#warning FORCE_WDT_HANG stalls until the watchdog resets. Bench only. Disconnect the pump.
#endif
#ifdef ALLOW_INSECURE_TLS
#warning ALLOW_INSECURE_TLS skips server certificate checks. Do not ship this.
#endif

const char* ssid     = WIFI_SSID;
const char* password = WIFI_PASSWORD;
const char* serverName = SERVER_URL;
const char* apiKeyValue = API_KEY;

// How long setup() will wait for Wi-Fi before sleeping and retrying.
const unsigned long WIFI_CONNECT_TIMEOUT_MS = 30000UL;
// Deep-sleep interval before the next Wi-Fi attempt. Wake requires GPIO16
// (D0) wired to RST. PINOUT marks IO16 as Wake.
const uint64_t WIFI_RETRY_SLEEP_US = 60000000ULL;

// RTC user-memory record for the pump ON budget. Magic plus CRC so a blank
// or corrupt RTC slot is ignored. Survives deep sleep, restart and watchdog
// reset. A power loss clears it.
const uint32_t RELAY_RTC_MAGIC = 0x524C5931u; // 'RLY1'

// Hard cap on pump/solenoid ON time within one hourly window. Edit this
// before flashing if a watering cycle needs longer than 15 minutes.
const unsigned long RELAY_MAX_ON_MS = 15UL * 60UL * 1000UL;

// VARIABLES
const int valueCount = 120;   // How many values to collect. Should be every hour.
int valueTime = 29500;         // Time between value counts. currently 29.5 seconds.
// Every 1248 SQL rows is one year. I should make new table every year.
int moistureChange = 1015;    // The value between dry and wet that the relay swithces at
const int dry = 1024;         // When Capacitive Soil Moisture Sensor is Dry
const int wet = 940;          // Will need to recalibrate in soil

#define DHT11PIN 13   // Digital pin connected to the DHT sensor
#define DHTTYPE DHT11   // DHT 11
DHT dht(DHT11PIN, DHTTYPE); // Initialize DHT sensor.
float DHT11tval;
float DHT11hval;

int TZTpin = 5;       // LDR on IO5
int TZTval = 0;     // Set initial value (Maybe not needed)
int TZTshd = 0;     // Number of shade reads
int TZTfin = 0;     // Final minutes in shade (number of reads times 2)

int CSMSV2pin = 0;    // Capacitive moisture sensor on A0
int CSMSV2rel = 0;    // variable for relay on/off check
int CSMSV2pct = 0;    // Moisture as Percentage
int CSMSV2sum = 0;    // Sum of all the reads
int CSMSV2fin = 0;    // Average moisture reading for the hour

const int RELAY01pin = 14; // Pump/solenoid relay on IO14
// Active-low relay module: the flashed sketch drives IO14 LOW to run the
// pump and HIGH to stop it. The schematic only labels D5 and does not show
// an inverting driver, so OFF is HIGH. If the pump runs at boot, swap these.
const int RELAY_ON_LEVEL = LOW;
const int RELAY_OFF_LEVEL = HIGH;
int RELAY01val = 0;
int RELAY01num = 0; // Total number of relay on's.
int RELAY01tim = 0; // Total Operation time of Relay, hence water running time.
unsigned long relayOnAccumMs = 0;
unsigned long relayTickMs = 0;
bool relayMaxNotified = false;

struct RelayRtcState {
  uint32_t crc32;
  uint32_t magic;
  uint32_t accumMs;
};

uint32_t calculateCRC32(const uint8_t *data, size_t length) {
  uint32_t crc = 0xffffffff;
  while (length--) {
    uint8_t c = *data++;
    for (uint32_t i = 0x80; i > 0; i >>= 1) {
      bool bit = crc & 0x80000000;
      if (c & i) {
        bit = !bit;
      }
      crc <<= 1;
      if (bit) {
        crc ^= 0x04c11db7;
      }
    }
  }
  return crc;
}

uint32_t relayBudgetCrc(uint32_t magic, uint32_t accumMs) {
  uint8_t bytes[8];
  memcpy(bytes, &magic, 4);
  memcpy(bytes + 4, &accumMs, 4);
  return calculateCRC32(bytes, sizeof(bytes));
}

void persistRelayBudget() {
  RelayRtcState state;
  state.magic = RELAY_RTC_MAGIC;
  state.accumMs = (uint32_t)relayOnAccumMs;
  state.crc32 = relayBudgetCrc(state.magic, state.accumMs);
  ESP.rtcUserMemoryWrite(0, (uint32_t *)&state, sizeof(state));
}

void loadRelayBudget() {
  RelayRtcState state;
  relayOnAccumMs = 0;
  if (!ESP.rtcUserMemoryRead(0, (uint32_t *)&state, sizeof(state))) {
    return;
  }
  if (state.magic != RELAY_RTC_MAGIC) {
    return;
  }
  if (state.crc32 != relayBudgetCrc(state.magic, state.accumMs)) {
    return;
  }
  relayOnAccumMs = state.accumMs;
  relayMaxNotified = relayOnAccumMs >= RELAY_MAX_ON_MS;
}

const int DS18B20pin = 12; // Soil temperature probe on IO12
float DS18B20val = 0;
#define ONE_WIRE_BUS 12
OneWire oneWire(ONE_WIRE_BUS);
DallasTemperature SoilTempSensor(&oneWire);
DeviceAddress insideThermometer, outsideThermometer;

int sensorCount = 0; // The current count of sensor reads

void relayAccountTime();

void relayForceOff() {
  // Count the time since the last tick before clearing the ON flag.
  // Doing this afterwards drops that interval from the RTC budget.
  relayAccountTime();
  digitalWrite(RELAY01pin, RELAY_OFF_LEVEL);
  RELAY01val = 0;
  relayTickMs = millis();
}

void relayAccountTime() {
  unsigned long now = millis();
  unsigned long before = relayOnAccumMs;
  if (relayTickMs != 0 && RELAY01val == 1) {
    relayOnAccumMs += now - relayTickMs;
  }
  relayTickMs = now;
  if (relayOnAccumMs != before) {
    persistRelayBudget();
  }
}

// Total ON time is capped. The used budget is kept in RTC memory, so a
// reboot, watchdog reset, deep sleep, or a failed sensor read does not grant
// another 15 minutes. Only a finished hour (resetHourAccumulators) clears it.
void relayApply(bool wantOn) {
  relayAccountTime();
  if (wantOn && relayOnAccumMs < RELAY_MAX_ON_MS) {
    digitalWrite(RELAY01pin, RELAY_ON_LEVEL);
    RELAY01val = 1;
    return;
  }
  digitalWrite(RELAY01pin, RELAY_OFF_LEVEL);
  RELAY01val = 0;
  relayTickMs = millis();
}

void relayGuard() {
  relayAccountTime();
  if (RELAY01val == 1 && relayOnAccumMs >= RELAY_MAX_ON_MS) {
    relayForceOff();
    if (!relayMaxNotified) {
      Serial.println("Relay max on-time - Pump Forced OFF");
      relayMaxNotified = true;
    }
  }
}

// A blocking call cannot turn the pump off at the moment the budget runs
// out. If that call could cross the cap, stop before it starts.
void relayGuardForBlock(unsigned long blockMs) {
  relayAccountTime();
  if (RELAY01val == 1 && relayOnAccumMs + blockMs >= RELAY_MAX_ON_MS) {
    relayForceOff();
    if (!relayMaxNotified) {
      Serial.println("Relay max on-time - Pump Forced OFF");
      relayMaxNotified = true;
    }
  }
}

// Sample and report counters for one pass. The pump budget is separate and
// stays in RTC memory when a sensor read fails.
void resetSampleCounters() {
  sensorCount = 0;
  CSMSV2sum = 0;
  CSMSV2fin = 0;
  CSMSV2pct = 0;
  RELAY01num = 0;
  RELAY01tim = 0;
  TZTshd = 0;
  TZTfin = 0;
}

void resetHourAccumulators() {
  resetSampleCounters();
  relayOnAccumMs = 0;
  relayMaxNotified = false;
  relayTickMs = millis();
  persistRelayBudget();
}

// The software watchdog fires in about 3.2s if it is not fed. Slices here
// are 100ms. delay() yields, and ESP.wdtFeed() feeds the watchdog as well.
void waitBetweenSamples() {
  unsigned long start = millis();
  while ((millis() - start) < (unsigned long)valueTime) {
    relayGuard();
    ESP.wdtFeed();
    yield();
    unsigned long elapsed = millis() - start;
    if (elapsed >= (unsigned long)valueTime) {
      break;
    }
    unsigned long slice = (unsigned long)valueTime - elapsed;
    if (slice > 100) {
      slice = 100;
    }
    delay(slice);
  }
}

void setup() {

  // OFF before pinMode so an active-low input does not glitch the pump on.
  // A watchdog reset re-enters setup(), which is what makes a hang fail safe.
  digitalWrite(RELAY01pin, RELAY_OFF_LEVEL);
  pinMode(RELAY01pin, OUTPUT);
  digitalWrite(RELAY01pin, RELAY_OFF_LEVEL);
  RELAY01val = 0;
  // Keep whatever ON time was already used. millis() restarts on boot, so
  // the tick is rebased and the relay is OFF until a new sample asks for it.
  loadRelayBudget();
  relayTickMs = millis();

  // The core's software watchdog is about 3.2s. ESP.wdtEnable() does not
  // apply the timeout it is given. If the software watchdog is not fed, the
  // hardware watchdog resets the chip in about 6s, and setup() drives the
  // relay OFF again. Every wait below yields or feeds well inside 3.2s.
  ESP.wdtFeed();

  Serial.begin(115200);

#ifdef FORCE_WDT_HANG
  Serial.println("FORCE_WDT_HANG: relay is OFF; stalling until the watchdog resets");
  while (true) {
  }
#endif

  pinMode(TZTpin, INPUT);
  pinMode(DS18B20pin, INPUT);

  // DS18B20 Setup
  Serial.println(F("DS18B20 Soil Temp Sensor"));
  SoilTempSensor.begin();
  Serial.print(SoilTempSensor.getDeviceCount(), DEC);
  Serial.println(" devices.");
  if (!SoilTempSensor.getAddress(insideThermometer, 0)) Serial.println("Unable to find address for Device 0");
  Serial.print("Device 0 Address: ");
  for (uint8_t i = 0; i < 8; i++) {
    if (insideThermometer[i] < 16) Serial.print("0");
    Serial.print(insideThermometer[i], HEX);
  }
  SoilTempSensor.setResolution(insideThermometer, 9);
  Serial.print("Device 0 Resolution: ");
  Serial.print(SoilTempSensor.getResolution(insideThermometer), DEC);
  Serial.println(F("------------------------------------"));

  WiFi.begin(ssid, password);
  Serial.println("Connecting");
  unsigned long wifiStart = millis();
  while (WiFi.status() != WL_CONNECTED) {
    if (millis() - wifiStart >= WIFI_CONNECT_TIMEOUT_MS) {
      Serial.println();
      Serial.println("WiFi connect timeout; relay OFF, deep sleep");
      relayForceOff();
      persistRelayBudget();
      // ESP.deepSleep() does not return. Wake requires GPIO16 (D0) wired to
      // RST. Without that wire the chip stays asleep until power is cycled,
      // so there is no watering and no retry until then.
      ESP.deepSleep(WIFI_RETRY_SLEEP_US);
    }
    delay(500);
    yield();
    ESP.wdtFeed();
    Serial.print(".");
  }
  Serial.println("");
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("Connected to WiFi network with IP Address: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("WiFi unavailable; sensor loop will keep running");
  }

  dht.begin();
}

void printTemperature(DeviceAddress deviceAddress)
{
  DS18B20val = SoilTempSensor.getTempC(deviceAddress);
  if (DS18B20val == DEVICE_DISCONNECTED_C)
  {
    Serial.println("Error: Could not read temperature data");
    relayForceOff();
    return;
  }
  Serial.print("Soil Temp: ");
  Serial.print(DS18B20val);
  Serial.println("°C");
}

void loop() {

  // 120 slots. The previous array was declared [119], so the 120th store
  // wrote index 119 one past the end.
  int CSMSV2array[valueCount] = {};
  int CSMSV2index = 0;

  // Do not clear relayOnAccumMs here. A reboot must not start a new budget.
  relayTickMs = millis();

  while (sensorCount < valueCount) {
    waitBetweenSamples();

    //TZT on IO5
    TZTval = analogRead(TZTpin);
    Serial.print(TZTval, DEC); // light intensity
    if (TZTval > 1000) {
      TZTshd++;
      Serial.println(" - Shade");
      } else {
        Serial.println(" - Sunny"); }
    Serial.print("TZT Shade Count: ");// Calculate this to get minute of shade...
    Serial.println(TZTshd);

    // CSMSV2 on A0
    Serial.print("CSMSV2 Value: ");
    Serial.println(analogRead(CSMSV2pin));
    if (CSMSV2index < valueCount) {
      CSMSV2array[CSMSV2index] = analogRead(CSMSV2pin);
      CSMSV2index++;
    }
    CSMSV2rel = analogRead(CSMSV2pin); // A variable to work the relay

    // RELAY01 on IO14
    relayApply(CSMSV2rel > moistureChange);
    if (RELAY01val == 1) {
      RELAY01num++;
      Serial.println("Min Moisture - Pump Running");
    } else if (CSMSV2rel > moistureChange) {
      Serial.println("Relay max on-time - Pump Forced OFF");
    } else {
      Serial.println("Max Moisture - Pump Stopped");
    }
    Serial.print("Relay Switch Count: ");// Calculate this to get minute of operation...
    Serial.println(RELAY01num);

    Serial.println(F("------------------"));
    sensorCount++;
    ESP.wdtFeed();
  }

    // DS18B20 Hourly Reading
    SoilTempSensor.requestTemperatures();
    printTemperature(insideThermometer);

    // DHT11 Hourly Reading. One sample is checked and, if it is valid, posted.
    // Names in the old sketch stored humidity in DHT11tval; the POST columns
    // stay temperature then humidity, matching valueDHT11t / valueDHT11h.
    float dhtHumidity = dht.readHumidity();
    float dhtTemperature = dht.readTemperature();
    DHT11tval = dhtHumidity;
    DHT11hval = dhtTemperature;
    if (isnan(dhtHumidity) || isnan(dhtTemperature)) {
      Serial.println(F("Failed to read from DHT sensor!"));
      // Drop this pass's samples. sensorCount must return to 0 or the next
      // loop() skips sampling. The pump budget stays in RTC memory, so a
      // dead DHT11 cannot start a fresh 15 minutes.
      relayForceOff();
      resetSampleCounters();
      return;
    }
    Serial.print(F("Humidity: "));
    Serial.print(dhtHumidity);
    Serial.print(F("%  Temperature: "));
    Serial.print(dhtTemperature);
    Serial.println(F("°C "));

    // CSMSV2 Array to average results to percent for hour
    int samples = CSMSV2index;
    if (samples <= 0) {
      Serial.println(F("No moisture samples; skipping hour"));
      relayForceOff();
      resetSampleCounters();
      return;
    }
    for (int i = 0; i < samples; i++) {
      CSMSV2sum += CSMSV2array[i];
    }
    Serial.print("Sum of total elements of an array: ");
    Serial.println(CSMSV2sum);
    CSMSV2fin = CSMSV2sum / samples;
    Serial.print("Average of array: ");
    Serial.println(CSMSV2fin);
    CSMSV2pct = map(CSMSV2fin, wet, dry, 100, 0);
    if (CSMSV2pct < 0) {
      CSMSV2pct = 0;
    } else if (CSMSV2pct > 100) {
      CSMSV2pct = 100;
    }
    Serial.print(" - Soil Moisture: ");
    Serial.print(CSMSV2pct);
    Serial.println("%");

    //Relay minutes of operation per hour
    RELAY01tim = RELAY01num / 2; // Divide by 2 to get minutes from 30 seconds.
    Serial.print("Total relay minutes:");
    Serial.println(RELAY01tim);

    //TZT minutes of shade per hour
    TZTfin = TZTshd / 2; // Divide by 2 to get minutes from 30 seconds.
    Serial.print("Total minutes of shade:");
    Serial.println(TZTfin);

    relayGuard();
    ESP.wdtFeed();
    if (WiFi.status() == WL_CONNECTED) {
      BearSSL::WiFiClientSecure client;
      // Smaller TLS buffers keep the handshake inside the D1 mini's heap.
      client.setBufferSizes(1024, 512);
      bool tlsReady = false;
      if (strlen(SERVER_TLS_CA_PEM) > 0) {
        static BearSSL::X509List trustAnchors(SERVER_TLS_CA_PEM);
        if (trustAnchors.getCount() == 0) {
          Serial.println("TLS CA rejected; not posting");
          relayForceOff();
        } else {
          client.setTrustAnchors(&trustAnchors);
          tlsReady = true;
        }
      } else if (SERVER_TLS_FINGERPRINT[0] != '\0') {
        if (!client.setFingerprint(SERVER_TLS_FINGERPRINT)) {
          Serial.println("TLS fingerprint rejected; not posting");
          relayForceOff();
        } else {
          tlsReady = true;
        }
      }
#if defined(ALLOW_INSECURE_TLS)
      else {
        // Opt-in only. The POST is encrypted but the server is not checked,
        // so a network attacker can read the API key and forge readings.
        Serial.println("WARNING: ALLOW_INSECURE_TLS; server certificate is not checked");
        client.setInsecure();
        tlsReady = true;
      }
#else
      else {
        Serial.println("TLS not configured; refusing to post");
        relayForceOff();
      }
#endif

      if (tlsReady) {
        HTTPClient http;
        // Stay inside the ~3.2s software watchdog if a library call blocks.
        const uint16_t httpTimeoutMs = 2500;
        http.setTimeout(httpTimeoutMs);
        // POST does not return until the timeout. Stop first if that wait
        // would run the pump past the cap, then account the real duration.
        relayGuardForBlock(httpTimeoutMs);
        if (http.begin(client, serverName)) {
          http.addHeader("Content-Type", "application/x-www-form-urlencoded");
          String httpRequestData = String("api_key=") + apiKeyValue
            + "&valueDHT11t=" + String(dhtTemperature)
            + "&valueDHT11h=" + String(dhtHumidity)
            + "&valueTZT=" + String(TZTfin)
            + "&valueCSMSV2=" + String(CSMSV2pct)
            + "&valueDS18B20=" + String(DS18B20val)
            + "&valueRELAY01=" + String(RELAY01tim);
          Serial.print("POST DHT11t=");
          Serial.print(dhtTemperature);
          Serial.print(" DHT11h=");
          Serial.print(dhtHumidity);
          Serial.print(" TZT=");
          Serial.print(TZTfin);
          Serial.print(" CSMSV2=");
          Serial.print(CSMSV2pct);
          Serial.print(" DS18B20=");
          Serial.print(DS18B20val);
          Serial.print(" RELAY01=");
          Serial.println(RELAY01tim);
          int httpResponseCode = http.POST(httpRequestData);
          relayGuard();

          if (httpResponseCode > 0) {
            Serial.print("HTTP Response code: ");
            Serial.println(httpResponseCode);
            Serial.println(F("------------------"));
          }
          else {
            Serial.print("Error code: ");
            Serial.println(httpResponseCode);
            Serial.println(F("------------------"));
            relayForceOff();
          }
          http.end();
        } else {
          Serial.println("HTTP begin failed");
          relayForceOff();
        }
      }
    }
    else {
      Serial.println("WiFi Disconnected");
      relayForceOff();
    }
    relayGuard();
    resetHourAccumulators();
}
