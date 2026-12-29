#include "RadioTransport.h"
#include "Configuration.h"
#include "MessageStore.h"
#include "SerialConsole.h"

RadioTransport radioTransport;

RadioTransport::RadioTransport()
  : radio_(Configuration::PIN_CE, Configuration::PIN_CSN, Configuration::SPI_SPEED) {
}

const __FlashStringHelper* RadioTransport::begin() {
  if (!configuration.radioEnabled()) {
    return nullptr;
  }
  const uint64_t deviceID = configuration.deviceID();
  const rf24_pa_dbm_e power = (rf24_pa_dbm_e) configuration.power();
  const uint8_t channel = configuration.channel();

  serialConsole.print(F("Radio starting as device ID 0x"));
  for (int shift = 32; shift >= 0; shift -= 8) {
    byte octet = (deviceID >> shift) & 0xFF;
    if (octet < 0x10) {
      serialConsole.print('0');
    }
    serialConsole.print(octet, HEX);
  }
  serialConsole.println();

 // power 0=RF24_PA_MIN, 1=RF24_PA_LOW, 2=RF24_PA_HIGH, 3=RF24_PA_MAX

  serialConsole.print(F("Power set to ")); serialConsole.println(power);

  serialConsole.print(F("Channel set to "));
  serialConsole.println(channel);

  if (!radio_.begin()) {
    return F("Radio initialization failed; check radio connection");
  }

  if (!radio_.isChipConnected()) {
    return F("Radio not connected");
  }

  // Data rate: Can set to RF24_1MBPS, RF24_2MBPS, RF24_250KBPS (nRF24L01+ only)
  if (!radio_.setDataRate(RF24_1MBPS)) {
    return F("Radio data rate configuration failed");
  }
  
  radio_.setPALevel(power);
  radio_.setChannel(channel);

  // The radio link is one-way; disable hardware acknowledgments and retries.
  radio_.setAutoAck(false);
  radio_.setRetries(0, 0);

  if (configuration.transmitMode()) {
    radio_.openWritingPipe(deviceID); // Get NRF24L01 ready to transmit
    radio_.stopListening();
  } else { // recv mode
    radio_.openReadingPipe(1, deviceID); // Get NRF24L01 ready to receive
    radio_.startListening(); // Listen to see if information received
  }

  return nullptr;
}

void RadioTransport::clearCommBuffer(int tokenType) {
  commBuffer_[0] = tokenType;
  for (int k = 1; k < CHUNK_SIZE; k++) {
    commBuffer_[k] = 0;
  }
}

bool RadioTransport::writeRadioPacket() {
  if (!radio_.write(commBuffer_, COMM_BUFFER_SIZE)) {
    serialConsole.println(F("Radio TX failed"));
    return false;
  }
  return true;
}

void RadioTransport::transmitInteger(int tokenType, uint32_t value) {
  if (configuration.role() != Configuration::Role::MASTER) {
    return;
  }
  clearCommBuffer(tokenType);
  commBuffer_[1] = (value >> 24) & 0xFF;
  commBuffer_[2] = (value >> 16) & 0xFF;
  commBuffer_[3] = (value >> 8) & 0xFF;
  commBuffer_[4] = value & 0xFF;
  writeRadioPacket();
}

void RadioTransport::transmitMessage() {
  if (configuration.role() != Configuration::Role::MASTER) {
    return;
  }
  serialConsole.println(F("-- Transmitting message"));
  clearCommBuffer(TOKEN_MESSAGE);
  const byte* message = messageStore.message();
  const int message_len = messageStore.messageLength();
  // An empty committed message needs only the empty termination chunk.
  for (int j = 0; message_len > 0 && j <= message_len; j++) { // include terminating 0
    byte b = message[j];
    int dest = (j % CHUNK_SIZE) + 1;
    commBuffer_[dest] = b;
    if (0 == b || dest == CHUNK_SIZE) {
      if (!writeRadioPacket()) {
        return;
      }
      clearCommBuffer(TOKEN_MESSAGE);
      delay(100); // allow time for receiver to process packet before sending the next
    }
  }
  // Exact positive multiples of CHUNK_SIZE already sent an empty chunk.
  // Otherwise, send an empty chunk to signal end of transmission.
  if (message_len == 0 || message_len % CHUNK_SIZE != 0) {
    clearCommBuffer(TOKEN_MESSAGE);
    writeRadioPacket();
  }
}

uint32_t RadioTransport::decodeInteger() const {
  uint32_t value = commBuffer_[1];
  value = (value << 8) | commBuffer_[2];
  value = (value << 8) | commBuffer_[3];
  value = (value << 8) | commBuffer_[4];
  return value;
}

bool RadioTransport::available() {
  return configuration.role() == Configuration::Role::SLAVE &&
      (packetPending_ || radio_.available());
}

uint8_t RadioTransport::peekPacketType() {
  if (!packetPending_) {
    radio_.read(commBuffer_, COMM_BUFFER_SIZE);
    packetPending_ = true;
  }
  return commBuffer_[0];
}

uint8_t RadioTransport::takePacket() {
  uint8_t tokenType = peekPacketType();
  packetPending_ = false;
  return tokenType;
}

/*
 * Append commBuffer_ bytes to message buffer
 * 
 * @return number of bytes appended, or -1 for an invalid packet
 */
int RadioTransport::decodeCommBuffer() {
  if (commBuffer_[0] != TOKEN_MESSAGE) {
    serialConsole.print(F("Expected message packet; got packet of type: "));
    serialConsole.println(commBuffer_[0]);
    return -1;
  }
  int i;
  for (i = 0; i < CHUNK_SIZE && commBuffer_[i + 1] > 0; i++) {
  }
  if (!messageStore.appendStaged(commBuffer_ + 1, i)) {
    serialConsole.println(F("Invalid received message representation"));
    return -1;
  }
  return i;
}

bool RadioTransport::receiveMessage() {
  serialConsole.println(F("-- Receiving message"));
  // first block already in buffer
  messageStore.beginStaging(MessageStore::Stage::RADIO);
  int bytesAppended = decodeCommBuffer();
  while (bytesAppended > 0) {
    int messageRecvTimeout = 0;
    while (!radio_.available() && messageRecvTimeout < MAX_RECV_TIME) {
      // wait for next packet
      delay(10);
      messageRecvTimeout += 10;
    }
    if (messageRecvTimeout >= MAX_RECV_TIME) {
      serialConsole.println(F("Partial message timeout error"));
      messageStore.discardStaged();
      return false;
    }
    radio_.read(commBuffer_, COMM_BUFFER_SIZE);
    bytesAppended = decodeCommBuffer();
  }
  if (bytesAppended < 0 || !messageStore.commitStaged()) {
    messageStore.discardStaged();
    return false;
  }
  return true;
}
