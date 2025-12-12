/*********************************************************************
  MAX32664C MSBL Flasher Host – SAMD21E (Adafruit QT Py)
  - All Software I2C (bit-banged) on SDA/SCL pins
  - Compatible with Maxim flash.py / api.py / msbl.py tools
  - Implements the same command API as BootloaderAPI.cpp:
      exit, bootldr, op_mode, sh_version, bootloader_version,
      page_size, num_pages, set_iv, set_auth, erase, flash
  - Uses SerialUSB at 9600 baud (as in api.py)
*********************************************************************/

#include <Arduino.h>

// ---------- PIN ASSIGNMENTS (ADJUST TO YOUR WIRING) ----------

// These were your earlier choices on the SAMD21E sketch:
#define RST_PIN    4   // MAX32664 RSTN
#define MFIO_PIN   5   // MAX32664 MFIO

// Use the SAMD21's default I2C pins for QT Py if available
#ifdef PIN_WIRE_SDA
  #define SH_SDA_PIN PIN_WIRE_SDA
  #define SH_SCL_PIN PIN_WIRE_SCL
#else
  // Fallback: set these to whatever physical pins go to the sensor hub SDA/SCL
  #define SH_SDA_PIN 16
  #define SH_SCL_PIN 17
#endif

#define SH_I2C_ADDR 0x55  // 7-bit address of MAX32664

// ---------- MAX32664 / BOOTLOADER DEFINES ----------

#define AES_NONCE_SIZE  11
#define AES_AUTH_SIZE   16
#define MAX_PAGE_SIZE   8192
#define CHECKBYTES_SIZE 16
#define PAGE_PAYLOAD    (MAX_PAGE_SIZE + CHECKBYTES_SIZE)

// Error codes (same as Bootloader.h)
typedef uint8_t sh_err_t;

enum {
  SH_SUCCESS                        = 0x00,
  SH_ERR_UNAVAIL_CMD                = 0x01,
  SH_ERR_UNAVAIL_FUNC               = 0x02,
  SH_ERR_DATA_FORMAT                = 0x03,
  SH_ERR_INPUT_VALUE                = 0x04,
  SH_ERR_BTLDR_TRY_AGAIN_OR_INVALID = 0x05,
  SH_ERR_BTLDR_GENERAL              = 0x80,
  SH_ERR_BTLDR_CHECKSUM             = 0x81
};

typedef uint8_t sh_opmode_t;
enum {
  APPLICATION_MODE = 0x00,
  RESET_MODE       = 0x02,
  BOOTLOADER_MODE  = 0x08
};

// ---------- SOFTWARE I2C (BIT-BANGED) ----------

static inline void sh_sda_release() {
  // Let external pull-up pull SDA high
  pinMode(SH_SDA_PIN, INPUT_PULLUP);
}

static inline void sh_scl_release() {
  pinMode(SH_SCL_PIN, INPUT_PULLUP);
}

static inline void sh_sda_low() {
  pinMode(SH_SDA_PIN, OUTPUT);
  digitalWrite(SH_SDA_PIN, LOW);
}

static inline void sh_scl_low() {
  pinMode(SH_SCL_PIN, OUTPUT);
  digitalWrite(SH_SCL_PIN, LOW);
}

static inline int sh_sda_read() {
  pinMode(SH_SDA_PIN, INPUT_PULLUP);
  return digitalRead(SH_SDA_PIN);
}

static inline void sh_i2c_delay() {
  // ~5 us per edge -> ~100 kHz bus
  delayMicroseconds(1);
}

void sh_i2c_init() {
  sh_sda_release();
  sh_scl_release();
  sh_i2c_delay();
}

void sh_i2c_start() {
  sh_sda_release();
  sh_scl_release();
  sh_i2c_delay();

  // SDA goes low while SCL high => START
  sh_sda_low();
  sh_i2c_delay();
  sh_scl_low();
}

void sh_i2c_stop() {
  // Ensure SDA low
  sh_sda_low();
  sh_i2c_delay();
  // Release SCL high
  sh_scl_release();
  sh_i2c_delay();
  // Release SDA high while SCL high => STOP
  sh_sda_release();
  sh_i2c_delay();
}

// Write one byte, read ACK (0 = ACK, 1 = NACK)
bool sh_i2c_write_byte(uint8_t b) {
  for (int i = 7; i >= 0; --i) {
    sh_scl_low();
    if (b & (1 << i)) {
      sh_sda_release();
    } else {
      sh_sda_low();
    }
    sh_i2c_delay();

    // Clock high
    sh_scl_release();
    sh_i2c_delay();

    // Clock low
    sh_scl_low();
  }

  // ACK bit from slave
  sh_sda_release();      // release SDA so slave can pull it low
  sh_i2c_delay();

  sh_scl_release();
  sh_i2c_delay();
  int ack = sh_sda_read(); // 0 = ACK, 1 = NACK
  sh_scl_low();
  sh_i2c_delay();

  return (ack == 0);
}

// Read one byte, sending ACK (true) or NACK (false) afterwards
uint8_t sh_i2c_read_byte(bool sendAck) {
  uint8_t b = 0;

  sh_sda_release(); // let slave drive SDA

  for (int i = 7; i >= 0; --i) {
    sh_scl_low();
    sh_i2c_delay();
    sh_scl_release();
    sh_i2c_delay();
    int bit = sh_sda_read();
    if (bit) b |= (1 << i);
    sh_scl_low();
  }

  // Send ACK/NACK
  if (sendAck) {
    sh_sda_low();     // ACK: SDA low
  } else {
    sh_sda_release(); // NACK: SDA high
  }
  sh_i2c_delay();
  sh_scl_release();
  sh_i2c_delay();
  sh_scl_low();
  sh_sda_release();
  sh_i2c_delay();

  return b;
}

// Small helper: write a short buffer in one transaction
bool sh_i2c_write_bytes(uint8_t addr7, const uint8_t *data, size_t len) {
  sh_i2c_start();
  if (!sh_i2c_write_byte((addr7 << 1) | 0)) {
    sh_i2c_stop();
    return false;
  }

  for (size_t i = 0; i < len; ++i) {
    if (!sh_i2c_write_byte(data[i])) {
      sh_i2c_stop();
      return false;
    }
  }

  sh_i2c_stop();
  return true;
}

// Small helper: read len bytes into buf
bool sh_i2c_read_bytes(uint8_t addr7, uint8_t *buf, size_t len) {
  sh_i2c_start();
  if (!sh_i2c_write_byte((addr7 << 1) | 1)) {
    sh_i2c_stop();
    return false;
  }

  for (size_t i = 0; i < len; ++i) {
    buf[i] = sh_i2c_read_byte(i < (len - 1)); // ACK all but last
  }

  sh_i2c_stop();
  return true;
}

// ---------- MAX32664 BOOTLOADER HELPERS ----------

sh_err_t sh_enter_bootloader() {
  // Hardware sequence
  digitalWrite(RST_PIN, LOW);
  digitalWrite(MFIO_PIN, LOW);
  delay(10);
  digitalWrite(RST_PIN, HIGH);
  delay(50);
  digitalWrite(MFIO_PIN, HIGH);

  // Software "enter bootloader" command
  uint8_t send[3] = { 0x01, 0x00, 0x08 };
  uint8_t recv = 0xFF;

  sh_i2c_write_bytes(SH_I2C_ADDR, send, 3);
  delay(2);
  sh_i2c_read_bytes(SH_I2C_ADDR, &recv, 1);

  return (sh_err_t)recv;
}

sh_err_t sh_exit_bootloader() {
  // Hardware reset to application mode
  digitalWrite(RST_PIN, LOW);
  digitalWrite(MFIO_PIN, HIGH);
  delay(10);
  digitalWrite(RST_PIN, HIGH);
  delay(50);
  // Sensor Hub needs ~1.5 s to fully init
  delay(1500);
  return SH_SUCCESS;
}

sh_err_t sh_reset_only() {
  digitalWrite(RST_PIN, LOW);
  delay(10);
  digitalWrite(RST_PIN, HIGH);
  return SH_SUCCESS;
}

sh_err_t sh_get_bootloader_version(uint8_t &maj, uint8_t &min, uint8_t &rev) {
  uint8_t send[2] = { 0x81, 0x00 };
  uint8_t recv[4] = {0};

  sh_i2c_write_bytes(SH_I2C_ADDR, send, 2);
  delay(2);
  sh_i2c_read_bytes(SH_I2C_ADDR, recv, 4);

  if (recv[0] != SH_SUCCESS) {
    return (sh_err_t)recv[0];
  }

  maj = recv[1];
  min = recv[2];
  rev = recv[3];
  return (sh_err_t)recv[0];
}

sh_err_t sh_get_page_size(int &outPageSize) {
  uint8_t send[2] = { 0x81, 0x01 };
  uint8_t recv[3] = {0};

  sh_i2c_write_bytes(SH_I2C_ADDR, send, 2);
  delay(2);
  sh_i2c_read_bytes(SH_I2C_ADDR, recv, 3);

  if (recv[0] != SH_SUCCESS) {
    return (sh_err_t)recv[0];
  }

  // As in Maxim code: status in recv[0], high byte in recv[1]
  outPageSize = ((int)recv[1] << 8) | recv[0];
  return (sh_err_t)recv[0];
}

sh_err_t sh_set_num_pages(int num_pages) {
  // Maxim code effectively sends 0x00, LSB; numPages is small so this works.
  uint8_t send[4] = { 0x80, 0x02, 0x00, (uint8_t)(num_pages & 0xFF) };
  uint8_t recv = 0xFF;

  sh_i2c_write_bytes(SH_I2C_ADDR, send, 4);
  delay(2);
  sh_i2c_read_bytes(SH_I2C_ADDR, &recv, 1);

  return (sh_err_t)recv;
}

sh_err_t sh_set_iv(uint8_t *iv_bytes) {
  uint8_t send[AES_NONCE_SIZE + 2];
  send[0] = 0x80;
  send[1] = 0x00;
  for (int i = 0; i < AES_NONCE_SIZE; ++i) {
    send[i + 2] = iv_bytes[i];
  }

  uint8_t recv = 0xFF;
  sh_i2c_write_bytes(SH_I2C_ADDR, send, AES_NONCE_SIZE + 2);
  delay(2);
  sh_i2c_read_bytes(SH_I2C_ADDR, &recv, 1);

  return (sh_err_t)recv;
}

sh_err_t sh_set_auth(uint8_t *auth_bytes) {
  uint8_t send[AES_AUTH_SIZE + 2];
  send[0] = 0x80;
  send[1] = 0x01;
  for (int i = 0; i < AES_AUTH_SIZE; ++i) {
    send[i + 2] = auth_bytes[i];
  }

  uint8_t recv = 0xFF;
  sh_i2c_write_bytes(SH_I2C_ADDR, send, AES_AUTH_SIZE + 2);
  delay(2);
  sh_i2c_read_bytes(SH_I2C_ADDR, &recv, 1);

  return (sh_err_t)recv;
}

sh_err_t sh_erase() {
  uint8_t send[2] = { 0x80, 0x03 };
  uint8_t recv = 0xFF;

  sh_i2c_write_bytes(SH_I2C_ADDR, send, 2);
  // Maxim uses ~3 s to be safe for 29 pages
  delay(3000);
  sh_i2c_read_bytes(SH_I2C_ADDR, &recv, 1);

  return (sh_err_t)recv;
}

sh_err_t sh_get_operating_mode(uint8_t &mode) {
  uint8_t send[2] = { 0x02, 0x00 };
  uint8_t recv[2] = {0};

  // 'C' variant MFIO wake pulses
  digitalWrite(MFIO_PIN, LOW);
  delayMicroseconds(300);
  sh_i2c_write_bytes(SH_I2C_ADDR, send, 2);
  digitalWrite(MFIO_PIN, HIGH);

  delay(2);

  digitalWrite(MFIO_PIN, LOW);
  delayMicroseconds(300);
  sh_i2c_read_bytes(SH_I2C_ADDR, recv, 2);
  digitalWrite(MFIO_PIN, HIGH);

  mode = recv[1];
  return (sh_err_t)recv[0];
}

sh_err_t sh_get_sh_version(uint8_t &maj, uint8_t &min, uint8_t &rev) {
  uint8_t send[2] = { 0xFF, 0x03 };
  uint8_t recv[4] = {0};

  // 'C' variant MFIO wake pulses
  digitalWrite(MFIO_PIN, LOW);
  delayMicroseconds(300);
  sh_i2c_write_bytes(SH_I2C_ADDR, send, 2);
  digitalWrite(MFIO_PIN, HIGH);

  delay(2);

  digitalWrite(MFIO_PIN, LOW);
  delayMicroseconds(300);
  sh_i2c_read_bytes(SH_I2C_ADDR, recv, 4);
  digitalWrite(MFIO_PIN, HIGH);

  if (recv[0] != SH_SUCCESS) {
    return (sh_err_t)recv[0];
  }

  maj = recv[1];
  min = recv[2];
  rev = recv[3];
  return (sh_err_t)recv[0];
}

sh_err_t sh_flash_page(const uint8_t *page) {
  // One continuous transaction: START + ADDR + 0x80 0x04 + 8192+16 bytes + STOP
  sh_i2c_start();

  if (!sh_i2c_write_byte((SH_I2C_ADDR << 1) | 0)) {
    sh_i2c_stop();
    return SH_ERR_BTLDR_GENERAL; // synthetic I2C failure
  }

  if (!sh_i2c_write_byte(0x80) || !sh_i2c_write_byte(0x04)) {
    sh_i2c_stop();
    return SH_ERR_BTLDR_GENERAL;
  }

  for (size_t i = 0; i < PAGE_PAYLOAD; ++i) {
    if (!sh_i2c_write_byte(page[i])) {
      sh_i2c_stop();
      return SH_ERR_BTLDR_GENERAL;
    }
  }

  sh_i2c_stop();

  // Bootloader decrypt + checksum
  delay(680);

  uint8_t status = 0xFF;
  if (!sh_i2c_read_bytes(SH_I2C_ADDR, &status, 1)) {
    return SH_ERR_BTLDR_GENERAL;
  }

  return (sh_err_t)status;
}

// ---------- HOST COMMAND PARSER (SerialUSB API) ----------

#define SERIAL_CMD_BUF 128

enum HostState {
  STATE_IDLE,
  STATE_RECV_PAGE
};

HostState hostState = STATE_IDLE;
char   cmdBuf[SERIAL_CMD_BUF];
size_t cmdLen = 0;

// Single page buffer for "flash"
uint8_t pageBuf[PAGE_PAYLOAD];
size_t  pageIndex = 0;

void sendResponse(const char *cmd, const char *ret, sh_err_t err, const char *msg) {
  SerialUSB.print("cmd=");
  SerialUSB.print(cmd);
  SerialUSB.print("$ret=");
  if (ret) SerialUSB.print(ret);
  SerialUSB.print("$err=");
  SerialUSB.print((int)err);
  SerialUSB.print("$msg=");
  if (msg) SerialUSB.print(msg);
  SerialUSB.print("\n");
}

bool parseHexByte(char hi, char lo, uint8_t &out) {
  auto hexVal = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    return -1;
  };
  int h = hexVal(hi);
  int l = hexVal(lo);
  if (h < 0 || l < 0) return false;
  out = (uint8_t)((h << 4) | l);
  return true;
}

void handleCommand(const char *line) {
  char tmp[SERIAL_CMD_BUF];
  strncpy(tmp, line, SERIAL_CMD_BUF);
  tmp[SERIAL_CMD_BUF - 1] = '\0';

  char *cmd = strtok(tmp, " ");
  char *arg = strtok(nullptr, ""); // remainder of line

  if (!cmd) return;

  sh_err_t err = SH_SUCCESS;
  char ret[64];   ret[0] = '\0';
  char msg[96];   msg[0] = '\0';

  // ----------------- "flash" (page follows) -----------------
  if (strcmp(cmd, "flash") == 0) {
    hostState = STATE_RECV_PAGE;
    pageIndex = 0;
    // Do NOT send response yet, flash.py expects it after page data
    return;
  }

  // ----------------- "bootldr" -----------------
  if (strcmp(cmd, "bootldr") == 0) {
    err = sh_enter_bootloader();
    strcpy(msg, (err == SH_SUCCESS) ? "Entered bootloader" : "Failed to enter bootloader");
    sendResponse(cmd, "", err, msg);
    return;
  }

  // ----------------- "exit" -----------------
  if (strcmp(cmd, "exit") == 0) {
    err = sh_exit_bootloader();
    strcpy(msg, "Reset to application mode");
    sendResponse(cmd, "", err, msg);
    return;
  }

  // ----------------- "reset" (optional) -----------------
  if (strcmp(cmd, "reset") == 0) {
    err = sh_reset_only();
    strcpy(msg, "Hardware reset only");
    sendResponse(cmd, "", err, msg);
    return;
  }

  // ----------------- "bootloader_version" -----------------
  if (strcmp(cmd, "bootloader_version") == 0) {
    uint8_t maj, min, rev;
    err = sh_get_bootloader_version(maj, min, rev);
    if (err == SH_SUCCESS) {
      snprintf(ret, sizeof(ret), "%u.%u.%u", maj, min, rev);
      strcpy(msg, "Bootloader version read");
    } else {
      strcpy(msg, "Failed to get bootloader version");
    }
    sendResponse(cmd, ret, err, msg);
    return;
  }

  // ----------------- "page_size" -----------------
  if (strcmp(cmd, "page_size") == 0) {
    int ps = 0;
    err = sh_get_page_size(ps);
    if (err == SH_SUCCESS) {
      snprintf(ret, sizeof(ret), "%d", ps);
      strcpy(msg, "Page size read");
    } else {
      strcpy(msg, "Failed to get page size");
    }
    sendResponse(cmd, ret, err, msg);
    return;
  }

  // ----------------- "num_pages <N>" -----------------
  if (strcmp(cmd, "num_pages") == 0) {
    int n = arg ? atoi(arg) : 0;
    err = sh_set_num_pages(n);
    snprintf(msg, sizeof(msg), "Set num_pages to %d", n);
    sendResponse(cmd, "", err, msg);
    return;
  }

  // ----------------- "set_iv <22 hex chars>" -----------------
  if (strcmp(cmd, "set_iv") == 0) {
    uint8_t iv[AES_NONCE_SIZE];
    if (!arg) {
      err = SH_ERR_INPUT_VALUE;
      strcpy(msg, "No IV hex string provided");
      sendResponse(cmd, "", err, msg);
      return;
    }
    size_t len = strlen(arg);
    if (len != AES_NONCE_SIZE * 2) {
      err = SH_ERR_INPUT_VALUE;
      strcpy(msg, "IV hex string wrong length");
      sendResponse(cmd, "", err, msg);
      return;
    }
    for (int i = 0; i < AES_NONCE_SIZE; ++i) {
      if (!parseHexByte(arg[2 * i], arg[2 * i + 1], iv[i])) {
        err = SH_ERR_INPUT_VALUE;
        strcpy(msg, "Invalid hex in IV");
        sendResponse(cmd, "", err, msg);
        return;
      }
    }
    err = sh_set_iv(iv);
    strcpy(msg, (err == SH_SUCCESS) ? "IV set" : "Failed to set IV");
    sendResponse(cmd, "", err, msg);
    return;
  }

  // ----------------- "set_auth <32 hex chars>" -----------------
  if (strcmp(cmd, "set_auth") == 0) {
    uint8_t auth[AES_AUTH_SIZE];
    if (!arg) {
      err = SH_ERR_INPUT_VALUE;
      strcpy(msg, "No auth hex string provided");
      sendResponse(cmd, "", err, msg);
      return;
    }
    size_t len = strlen(arg);
    if (len != AES_AUTH_SIZE * 2) {
      err = SH_ERR_INPUT_VALUE;
      strcpy(msg, "Auth hex string wrong length");
      sendResponse(cmd, "", err, msg);
      return;
    }
    for (int i = 0; i < AES_AUTH_SIZE; ++i) {
      if (!parseHexByte(arg[2 * i], arg[2 * i + 1], auth[i])) {
        err = SH_ERR_INPUT_VALUE;
        strcpy(msg, "Invalid hex in auth");
        sendResponse(cmd, "", err, msg);
        return;
      }
    }
    err = sh_set_auth(auth);
    strcpy(msg, (err == SH_SUCCESS) ? "Auth set" : "Failed to set auth");
    sendResponse(cmd, "", err, msg);
    return;
  }

  // ----------------- "erase" -----------------
  if (strcmp(cmd, "erase") == 0) {
    err = sh_erase();
    strcpy(msg, (err == SH_SUCCESS) ? "Erase complete" : "Erase failed");
    sendResponse(cmd, "", err, msg);
    return;
  }

  // ----------------- "op_mode" -----------------
  if (strcmp(cmd, "op_mode") == 0) {
    uint8_t mode = 0;
    err = sh_get_operating_mode(mode);
    if (err == SH_SUCCESS) {
      if (mode == APPLICATION_MODE) {
        strcpy(ret, "Application");
      } else if (mode == RESET_MODE) {
        strcpy(ret, "Reset");
      } else if (mode == BOOTLOADER_MODE) {
        strcpy(ret, "Bootloader");
      } else {
        snprintf(ret, sizeof(ret), "0x%02X", mode);
      }
      strcpy(msg, "Operating mode read");
    } else {
      strcpy(msg, "Failed to read operating mode");
    }
    sendResponse(cmd, ret, err, msg);
    return;
  }

  // ----------------- "sh_version" -----------------
  if (strcmp(cmd, "sh_version") == 0) {
    uint8_t maj, min, rev;
    err = sh_get_sh_version(maj, min, rev);
    if (err == SH_SUCCESS) {
      snprintf(ret, sizeof(ret), "%u.%u.%u", maj, min, rev);
      strcpy(msg, "Sensor Hub version read");
    } else {
      strcpy(msg, "Failed to read Sensor Hub version");
    }
    sendResponse(cmd, ret, err, msg);
    return;
  }

  // ----------------- Unknown command -----------------
  err = SH_ERR_INPUT_VALUE;
  strcpy(msg, "Unknown command");
  sendResponse(cmd, "", err, msg);
}

// ---------- ARDUINO SETUP / LOOP ----------

void setup() {
  pinMode(RST_PIN, OUTPUT);
  pinMode(MFIO_PIN, OUTPUT);
  digitalWrite(RST_PIN, HIGH);
  digitalWrite(MFIO_PIN, HIGH);

  // Default to released I2C lines
  pinMode(SH_SDA_PIN, INPUT_PULLUP);
  pinMode(SH_SCL_PIN, INPUT_PULLUP);
  sh_i2c_init();

  SerialUSB.begin(9600);
  while (!SerialUSB) {
    ; // wait for USB CDC
  }

  // Optional banner
  SerialUSB.println("MAX32664C SAMD21 Software-I2C MSBL flasher ready");
  SerialUSB.flush();
}

void loop() {
  // Handle either command mode or page receive mode
  if (hostState == STATE_IDLE) {
    while (SerialUSB.available()) {
      char c = (char)SerialUSB.read();
      if (c == '\r') continue;
      if (c == '\n') {
        if (cmdLen > 0) {
          cmdBuf[cmdLen] = '\0';
          handleCommand(cmdBuf);
          cmdLen = 0;
        }
      } else {
        if (cmdLen < (SERIAL_CMD_BUF - 1)) {
          cmdBuf[cmdLen++] = c;
        }
      }
    }
  } else if (hostState == STATE_RECV_PAGE) {
    // Receive raw page data (8192 + 16 bytes) following "flash\n"
    while (SerialUSB.available() && pageIndex < PAGE_PAYLOAD) {
      pageBuf[pageIndex++] = (uint8_t)SerialUSB.read();
    }

    if (pageIndex >= PAGE_PAYLOAD) {
      // We have a full page; flash it
      sh_err_t err = sh_flash_page(pageBuf);

      char msg[96];
      msg[0] = '\0';

      if (err == SH_SUCCESS) {
        strcpy(msg, "Successfully flashed page");
      } else {
        strcpy(msg, "Error flashing page");
      }

      // For "flash" we're not using ret for anything, leave it empty
      sendResponse("flash", "", err, msg);

      // Back to idle command mode
      hostState = STATE_IDLE;
      pageIndex = 0;
    }
  }
}
