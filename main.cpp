// Try to move login to network to below and logout each time (once an hour).
// Prob save power.
//
// Wi-Fi SSID, password, server URL and API key live in config.h
// (copy config.example.h; config.h is gitignored).

#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClientSecureBearSSL.h>
#include <Adafruit_Sensor.h>
#include <DHT.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include "config.h"

const char* ssid     = WIFI_SSID;
const char* password = WIFI_PASSWORD;
const char* serverName = SERVER_URL;
const char* apiKeyValue = API_KEY;

// How long setup() will wait for Wi-Fi before sleeping and retrying.
const unsigned long WIFI_CONNECT_TIMEOUT_MS = 30000UL;
// Deep-sleep interval before the next Wi-Fi attempt. GPIO16 (D0) must be
// tied to RST for the timer to wake the module (PINOUT marks IO16 as Wake).
const uint64_t WIFI_RETRY_SLEEP_US = 60000000ULL;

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

const int DS18B20pin = 12; // Soil temperature probe on IO12
float DS18B20val = 0;
#define ONE_WIRE_BUS 12
OneWire oneWire(ONE_WIRE_BUS);
DallasTemperature SoilTempSensor(&oneWire);
DeviceAddress insideThermometer, outsideThermometer;

int sensorCount = 0; // The current count of sensor reads

void relayForceOff() {
  digitalWrite(RELAY01pin, RELAY_OFF_LEVEL);
  RELAY01val = 0;
  relayTickMs = millis();
}

void relayAccountTime() {
  unsigned long now = millis();
  if (relayTickMs != 0 && RELAY01val == 1) {
    relayOnAccumMs += now - relayTickMs;
  }
  relayTickMs = now;
}

// Total ON time this hour is capped. A dry reading cannot hold the solenoid
// on past RELAY_MAX_ON_MS; the next hour (loop entry) gets a fresh budget.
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

void resetHourAccumulators() {
  sensorCount = 0;
  CSMSV2sum = 0;
  CSMSV2fin = 0;
  CSMSV2pct = 0;
  RELAY01num = 0;
  RELAY01tim = 0;
  TZTshd = 0;
  TZTfin = 0;
}

// Feeds the software watchdog while waiting, and drops the relay if this
// hour's ON budget is spent. delay() also yields, so the soft WDT stays fed.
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

  // Software WDT is restarted here. The timeout argument is not applied by
  // this core; delay(), yield() and ESP.wdtFeed() keep it serviced. If they
  // stop, the hardware watchdog resets the chip and setup() forces the relay OFF.
  ESP.wdtEnable(WDTO_8S);
  ESP.wdtFeed();

  Serial.begin(115200);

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
      Serial.println("WiFi connect timeout; relay OFF, deep sleep, then retry");
      relayForceOff();
      ESP.deepSleep(WIFI_RETRY_SLEEP_US);
      // If GPIO16 is not tied to RST, execution continues instead of spinning.
      delay(1000);
      yield();
      ESP.wdtFeed();
      break;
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

  relayOnAccumMs = 0;
  relayMaxNotified = false;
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
      // Drop the hour. sensorCount must return to 0 or the next loop() skips
      // sampling and averages an empty array (and would divide by zero).
      relayForceOff();
      resetHourAccumulators();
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
      resetHourAccumulators();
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
    if (WiFi.status() == WL_CONNECTED) {
      BearSSL::WiFiClientSecure client;
      // Smaller TLS buffers keep the handshake inside the D1 mini's heap.
      client.setBufferSizes(1024, 512);
      bool tlsReady = false;
      if (SERVER_TLS_FINGERPRINT[0] != '\0') {
        if (!client.setFingerprint(SERVER_TLS_FINGERPRINT)) {
          Serial.println("TLS fingerprint rejected; not posting");
          relayForceOff();
        } else {
          tlsReady = true;
        }
      } else {
        // setInsecure() does not authenticate the server. The POST is still
        // encrypted, but anyone on the path can present their own certificate,
        // read the API key, and forge readings. Put the server certificate
        // SHA1 in SERVER_TLS_FINGERPRINT in config.h to close that.
        client.setInsecure();
        tlsReady = true;
      }

      if (tlsReady) {
        HTTPClient http;
        if (http.begin(client, serverName)) {
          http.addHeader("Content-Type", "application/x-www-form-urlencoded");
          String httpRequestData = String("api_key=") + apiKeyValue
            + "&valueDHT11t=" + String(dhtTemperature)
            + "&valueDHT11h=" + String(dhtHumidity)
            + "&valueTZT=" + String(TZTfin)
            + "&valueCSMSV2=" + String(CSMSV2pct)
            + "&valueDS18B20=" + String(DS18B20val)
            + "&valueRELAY01=" + String(RELAY01tim);
          Serial.print("httpRequestData: ");
          Serial.println(httpRequestData);
          int httpResponseCode = http.POST(httpRequestData);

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
