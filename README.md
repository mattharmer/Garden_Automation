# Garden automation (Hive Garden / Hive Biome)

An automated garden watering system I designed and built: soil moisture, temperature and light sensing, a pump/solenoid driven from a relay, and sensor readings posted to a small PHP endpoint.

**Matt Harmer** · Lake Macquarie, NSW · [LinkedIn](https://www.linkedin.com/in/matt-harmer-me/) · [GitHub](https://github.com/mattharmer/Garden_Automation)

This is a personal workshop build, also noted in the workspace as Hive Biome / Hive Garden. It is not a commercial product.

---

## Problem

I wanted a plot to water itself when the soil was dry, and to keep a simple record of moisture, temperature, humidity, light and how long the pump had run, without standing over it.

## What I built

An ESP8266 reads:

- a capacitive soil-moisture sensor (CSMS-V2)
- a DS18B20 soil temperature probe
- a DHT11 for air temperature and humidity
- an LDR (TZT) for light / shade

and switches a 5 V relay to run a pump when the soil reading crosses a threshold. The firmware averages readings over about an hour and POSTs them to `public_html/post-sensor.php`. A pinout for the board is in `PINOUT.txt`. There is also a KiCad project in `schematic/`, 3D-printed case parts in `design/`, and a small Pygame garden-bed sketch in `gardenplan/`.

Placeholders (`YOUR_WIFI_SSID`, `YOUR_DB_PASSWORD`, `YOUR_API_KEY`, and so on). Use a local config or environment values before you run it, and do not commit real secrets.

## Photos

| Image | What it shows |
| --- | --- |
| ![Controller case](images/controller-case-inside.jpg) | Electronics in the 3D-printed orange controller case |
| ![Bench setup](images/bench-setup.jpg) | Bench build: case, solar panel, cells, relay, pump wiring and sensors |

Part close-ups (buck converter, BMS board) are in `images/parts/`. Module reference photos and STLs are in `design/`.

## What's in this repository

| Path | What's there |
| --- | --- |
| `main.cpp` | ESP8266 firmware (Wi-Fi and API key are placeholders) |
| `post-sensor.php` | PHP endpoint, also kept at the repo root for compatibility, with database secrets replaced by placeholders |
| `public_html/` | The same PHP, plus a small light-value writer |
| `PINOUT.txt` | ESP8266 pin map from the workshop notes |
| `schematic/` | KiCad project (`autowater`) |
| `design/` | Case and cover models, module photos |
| `documents/` | Component list |
| `datasets/` | Plant-guide CSVs I collected for later use |
| `gardenplan/` | Early Pygame sketch of garden beds |
| `images/` | Photos of the build |

Workshop notes also list later ideas (a custom PCB, a second case, SSL, device login). Those are notes, not a claim that they were finished.

## Firmware limits

Built for the Wemos D1 mini with ESP8266 Arduino core 3.1.2 (`esp8266:esp8266:d1_mini`). That build used 60667 of 65536 bytes of IRAM, about 92%, almost all of it the Wi-Fi stack, BearSSL and the core. Do not add ISRs or `IRAM_ATTR` / `ICACHE_RAM_ATTR` functions without compiling again and checking that figure. A different core version can move it.

The pump on-time cap is 15 minutes of ON time. The amount already used is stored in RTC memory with a magic value and a CRC, so a reboot, a watchdog reset, deep sleep, or a failed DHT11 or moisture read does not hand out a fresh 15 minutes. A finished hour clears it. A power loss clears RTC memory. The software watchdog is about 3.2 seconds and the hardware watchdog about 6 seconds. `ESP.wdtEnable()` does not apply an 8 second timeout on this core.

Deep sleep does not return. Waking from it requires GPIO16 (D0) wired to RST. Without that wire the board stays asleep until power is cycled.

`public_html/.htaccess` denies `config*.php` and dotfiles when the site runs on Apache. nginx does not read that file; it needs an equivalent `location` rule.

BearSSL checks a certificate's not-before and not-after dates only when the clock is set. With no NTP sync those dates are not checked properly. Set the clock with `configTime()` and an NTP server, or call `setX509Time()` on the TLS client, before relying on a CA.

## Bench test the relay

Disconnect the pump and the solenoid before this. Use a meter or an LED on the relay input (IO14 / D5). The sketch treats the module as active-low, so OFF is HIGH. That matches the sketch that was flashed before, and it is not proven for every relay board. The Wemos relay shield is active-high. If the relay clicks on at any step below, swap `RELAY_ON_LEVEL` and `RELAY_OFF_LEVEL`, or add the pull-up, and do not connect water until the relay stays off.

1. Power up. The relay must stay OFF.
2. Press the reset button. The relay must stay OFF.
3. In `config.h`, uncomment `FORCE_WDT_HANG`, flash, and power up. The board should reset itself within a few seconds. The relay must stay OFF through the hang and after `setup()` runs again. Comment the define back out and flash the normal sketch before leaving the bench.
4. With GPIO16 (D0) wired to RST, use a wrong Wi-Fi SSID so setup times out. After about 30 seconds the board deep-sleeps. On wake the relay must still be OFF.

GPIO14 floats until `setup()` drives it, and deep sleep does not promise to hold the pin. If the module energises when the input floats, add a 10 kΩ pull-up from the relay IN pin to the module's logic supply (the same rail as its VCC). Add a cutoff that does not depend on this firmware: a float switch or a timer relay in series with the pump supply.

## What this shows

A complete loop from sensors and a relay through to a small server endpoint, with the case and the board mapped so someone else can follow it.
