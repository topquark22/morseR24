#include <SPI.h>
#include <RF24.h>
#include <printf.h>

// Same radio wiring and jumper settings as MorseR24.
#ifndef MORSER24_RADIO_CHANNEL_BASE
  #define MORSER24_RADIO_CHANNEL_BASE 40
#endif

#ifndef MORSER24_DEVICE_ID
  #define MORSER24_DEVICE_ID 0x600DFF2440ULL
#endif

RF24 radio(10, 9, 8000000); // CE, CSN, SPI speed

const uint32_t TEST_MAGIC = 0x54534554UL; // "TEST"
uint32_t packet[8] = {TEST_MAGIC}; // fixed 32-byte payload

unsigned long lastReport = 0;

void fail(const __FlashStringHelper* message) {
  Serial.println(message);
  while (true) {
    delay(1000);
  }
}

void setup() {
  Serial.begin(9600);
  printf_begin();
  Serial.println(F("MorseR24 radio test: CLIENT"));

  // A0/A1: power; A2/A3: channel; A4/A5: Device ID.
  for (uint8_t pin = A0; pin <= A5; pin++) {
    pinMode(pin, INPUT_PULLUP);
  }

  uint8_t power = 2 * digitalRead(A0) + digitalRead(A1);
  int channel = MORSER24_RADIO_CHANNEL_BASE + 10 * digitalRead(A2) + 20 * digitalRead(A3);
  uint64_t deviceID = MORSER24_DEVICE_ID + 2 * !digitalRead(A4) + !digitalRead(A5);

  Serial.print(F("Channel: "));
  Serial.println(channel);
  Serial.print(F("Device ID: 0x"));
  for (int shift = 32; shift >= 0; shift -= 8) {
    uint8_t octet = (deviceID >> shift) & 0xFF;
    if (octet < 0x10) {
      Serial.print('0');
    }
    Serial.print(octet, HEX);
  }
  Serial.println();
  Serial.print(F("Power: "));
  Serial.println(power);

  if (channel < 0 || channel > 125 || deviceID > 0xFFFFFFFFFFULL) {
    fail(F("Invalid radio configuration"));
  }
  if (!radio.begin()) {
    fail(F("FAIL: radio.begin()"));
  }
  Serial.println(F("PASS: radio.begin()"));
  if (!radio.isChipConnected()) {
    fail(F("FAIL: radio.isChipConnected()"));
  }
  Serial.println(F("PASS: radio.isChipConnected()"));
  if (!radio.setDataRate(RF24_1MBPS)) {
    fail(F("FAIL: setDataRate()"));
  }

  radio.setPALevel((rf24_pa_dbm_e) power);
  radio.setChannel(channel);
  radio.setAddressWidth(5);
  radio.setPayloadSize(sizeof(packet));
  radio.setCRCLength(RF24_CRC_16);
  radio.disableDynamicPayloads();
  radio.setAutoAck(false);
  radio.setRetries(0, 0);

  radio.openReadingPipe(1, deviceID);
  radio.startListening();
  radio.printDetails();
  Serial.println(F("READY"));
  lastReport = millis();
}

void loop() {
  if (radio.available()) {
    radio.read(packet, sizeof(packet));
    if (packet[0] == TEST_MAGIC) {
      Serial.print(F("RX #"));
      Serial.println(packet[1]);
      lastReport = millis();
    } else {
      Serial.println(F("Ignoring non-test payload"));
    }
  }

  if (millis() - lastReport >= 5000) {
    if (!radio.isChipConnected()) {
      fail(F("FAIL: radio disconnected"));
    }
    Serial.println(F("Waiting for test packets (SPI check OK)"));
    lastReport = millis();
  }
}
