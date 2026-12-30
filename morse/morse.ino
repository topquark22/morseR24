/**
 Send Morse code to GPIO pin.

 Send text to slave via optional nRF24L01 radio.

 @author topquark22
*/

#include "Application.h"

void setup() {
  application.begin();
}

void loop() {
  application.service();
}
