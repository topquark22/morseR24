#pragma once

/**
 Send Morse code to GPIO pin.

 Send text to slave via optional nRF24L01 radio.

 @author topquark22
*/

// Apply follower packets in place; retain other packets for loop_RECV().
bool radioPlaybackInterrupted();

void loop_RECV();