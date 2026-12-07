// ThinkKira – GAT562 30S T9 Mesh-Handheld (GAT-IoT / Meshnology)
// nRF52840 + SX1262 (30 dBm), 1,3" OLED 128×64, T9-Tastatur (TCA8418), Steuerkreuz, L76K-GPS, BMP280, Buzzer.
// Pins aus GAT-IoT-MeshCore, Variante gat562_mesh_tracker_pro (Env …_T9). Am Gerät prüfen (siehe README).
// SPDX-License-Identifier: GPL-3.0-only
#ifndef _VARIANT_THINKKIRA_GAT562_
#define _VARIANT_THINKKIRA_GAT562_

#define RAK4630 // gleiche Pin-Welt und gleicher Bootloader wie RAK4631

#define VARIANT_MCK (64000000ul)
#define USE_LFXO

#include "WVariant.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PINS_COUNT (48)
#define NUM_DIGITAL_PINS (48)
#define NUM_ANALOG_INPUTS (6)
#define NUM_ANALOG_OUTPUTS (0)

// LEDs
#define PIN_LED1 (35) // grün
#define PIN_LED2 (36) // blau
#define LED_BLUE PIN_LED2
#define LED_GREEN PIN_LED1
#define LED_NOTIFICATION LED_BLUE
#define LED_STATE_ON 1

// Taste „Menü / Zurück“
#define PIN_BUTTON1 (9)
#define BUTTON_NEED_PULLUP

// Steuerkreuz (eigene GPIOs, gegen GND)
#define HAS_TRACKBALL 1
#define TB_UP (28)
#define TB_DOWN (4)
#define TB_LEFT (30)
#define TB_RIGHT (31)
#define TB_PRESS (26)
#define TB_DIRECTION FALLING
#define CANNED_MESSAGE_ADD_CONFIRMATION 1

// T9-Tastatur (TCA8418 an I²C 0x34, Matrix 5×3)
#define GAT562_T9_INT_PIN (20)
#define GAT562_T9_RST_PIN (19)
#define GAT562_DEL_PIN (21) // eigene Löschtaste

// Buzzer
#define PIN_BUZZER (33)

// Analog
#define PIN_A0 (5)
#define PIN_A1 (31)
#define PIN_A2 (28)
#define PIN_A3 (29)
#define PIN_A4 (30)
#define PIN_A5 (31)
#define PIN_A6 (0xff)
#define PIN_A7 (0xff)
static const uint8_t A0 = PIN_A0;
static const uint8_t A1 = PIN_A1;
static const uint8_t A2 = PIN_A2;
static const uint8_t A3 = PIN_A3;
static const uint8_t A4 = PIN_A4;
static const uint8_t A5 = PIN_A5;
static const uint8_t A6 = PIN_A6;
static const uint8_t A7 = PIN_A7;
#define ADC_RESOLUTION 14

#define PIN_AREF (2)
#define PIN_NFC1 (9)
#define PIN_NFC2 (10)
static const uint8_t AREF = PIN_AREF;

// Seriell: Serial1 = GPS
#define PIN_SERIAL1_RX (15)
#define PIN_SERIAL1_TX (16)
#define PIN_SERIAL2_RX (-1)
#define PIN_SERIAL2_TX (-1)

// SPI: LoRa
#define SPI_INTERFACES_COUNT 1
#define PIN_SPI_MISO (45)
#define PIN_SPI_MOSI (44)
#define PIN_SPI_SCK (43)
static const uint8_t SS = 42;
static const uint8_t MOSI = PIN_SPI_MOSI;
static const uint8_t MISO = PIN_SPI_MISO;
static const uint8_t SCK = PIN_SPI_SCK;

// I²C: OLED, Tastatur, BMP280
#define WIRE_INTERFACES_COUNT 1
#define PIN_WIRE_SDA (13)
#define PIN_WIRE_SCL (14)

// Display: 1,3" OLED 128×64 (SSD1306 oder SH1106, Meshtastic erkennt den Typ selbst)
#define HAS_SCREEN 0 // eigene Kira-Oberfläche (src/custom/KiraShell.cpp) statt Meshtastic-Bildschirm

// QSPI-Flash
#define PIN_QSPI_SCK 3
#define PIN_QSPI_CS 26
#define PIN_QSPI_IO0 30
#define PIN_QSPI_IO1 29
#define PIN_QSPI_IO2 28
#define PIN_QSPI_IO3 2
#define EXTERNAL_FLASH_DEVICES IS25LP080D
#define EXTERNAL_FLASH_USE_QSPI
// Das GAT562 30S hat keinen QSPI-Chip: CS/IO0/IO2 sind Steuerkreuz-Tasten. Nie ansprechen.
#define THINKKIRA_GAT_NO_QSPI 1

// LoRa SX1262 (30-dBm-Endstufe, DIO2 schaltet die Antenne, DIO3 versorgt den TCXO)
#define USE_SX1262
#define SX126X_CS (42)
#define SX126X_DIO1 (47)
#define SX126X_BUSY (46)
#define SX126X_RESET (38)
#define SX126X_POWER_EN (37)
#define SX126X_DIO2_AS_RF_SWITCH
#define SX126X_DIO3_TCXO_VOLTAGE 1.8
// Endstufe: SX1262 mit höchstens 22 dBm ansteuern, PA macht daraus bis 30 dBm
#define SX126X_MAX_POWER 22

#define NRF_APM

// GPS Quectel L76K
#define PIN_GPS_EN (34)
#define GPS_EN_ACTIVE 1
#define PIN_GPS_PPS (17)
#define GPS_BAUDRATE 9600
#define GPS_RX_PIN PIN_SERIAL1_RX
#define GPS_TX_PIN PIN_SERIAL1_TX
#define GPS_THREAD_INTERVAL 50

// Akku
#define BATTERY_PIN PIN_A0
#define BATTERY_SENSE_RESOLUTION_BITS 12
#define BATTERY_SENSE_RESOLUTION 4096.0
#undef AREF_VOLTAGE
#define AREF_VOLTAGE 3.0
#define VBAT_AR_INTERNAL AR_INTERNAL_3_0
#define ADC_MULTIPLIER (1.75 * 1.187) // aus GAT-Code: 3 V · 1,75 · 1,187

#ifdef __cplusplus
}
#endif

#endif
