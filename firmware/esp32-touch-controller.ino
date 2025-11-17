#include <Adafruit_TinyUSB.h>
#include <Preferences.h>

// Debug mode switch - set to true to enable detailed debug output
#define DEBUG_MODE true

// Configuration version number, used for backward compatibility checks
#define CONFIG_VERSION 1

// Configuration storage key names
#define CONFIG_KEY_VERSION "config_version"
#define CONFIG_KEY_SCREEN_WIDTH "screen_width"
#define CONFIG_KEY_SCREEN_HEIGHT "screen_height"
#define CONFIG_KEY_USB_VID "usb_vid"
#define CONFIG_KEY_USB_PID "usb_pid"
#define CONFIG_KEY_MOUSE_SPEED "mouse_speed"
#define CONFIG_KEY_DEFAULT_FLAG "default_config"

// Mouse movement speed configuration structure
struct MouseSpeedConfig {
    float acceleration_factor;
    int move_delay_ms;
    int curve_points;
};

// System configuration structure
struct SystemConfig {
    int screen_width;
    int screen_height;
    uint16_t usb_vid;
    uint16_t usb_pid;
    MouseSpeedConfig mouse_speed;
};

// HID report descriptor, defines a standard absolute coordinate mouse
uint8_t const desc_hid_report[] = {
  TUD_HID_REPORT_DESC_MOUSE(HID_REPORT_ID(1))
};

// USB HID object
Adafruit_USBD_HID usb_hid;

// USB CDC serial object
Adafruit_USBD_CDC usb_cdc;

void setup() {
  // Set custom VID/PID
  TinyUSB_Device_SetID(0x046D, 0xC077);

  // Initialize USB device descriptor
  TinyUSB_Device_Init(0);

  // Initialize HID device
  usb_hid.setPollInterval(2);
  usb_hid.setReportDescriptor(desc_hid_report, sizeof(desc_hid_report));
  usb_hid.begin();

  // Initialize CDC serial port
  usb_cdc.begin();

  // Wait for USB enumeration to complete
  while( !TinyUSBDevice.mounted() ) delay(1);

  // Initialize configuration system
  loadConfig();

  // Initialize debug output
  initDebugOutput();
}

void loop() {
  if (usb_cdc.available()) {
    char cmd_buffer[64];
    int len = usb_cdc.read(cmd_buffer, sizeof(cmd_buffer));
    cmd_buffer[len] = 0;

    // Simply echo the received command for debugging
    usb_cdc.write(cmd_buffer, len);

    parseCommand(String(cmd_buffer));
  }
}

// Error code definitions
#define ERROR_INVALID_FORMAT 1
#define ERROR_INVALID_COMMAND 2
#define ERROR_INVALID_PARAMETERS 3
#define ERROR_COORDINATE_OUT_OF_RANGE 4
#define ERROR_SCREEN_SIZE_INVALID 5
#define ERROR_PARSE_FAILED 6

// Send error response to serial port
void sendErrorResponse(int errorCode, String details = "") {
  String errorResponse = "ERROR:" + String(errorCode);
  if (details.length() > 0) {
    errorResponse += ":" + details;
  }
  errorResponse += "\n";
  usb_cdc.write(errorResponse.c_str(), errorResponse.length());

  // Also output debug information
  #ifdef DEBUG_MODE
  usb_cdc.write("[DEBUG] Command parsing failed: ");
  usb_cdc.write(errorResponse.c_str(), errorResponse.length());
  #endif
}

// Validate if coordinates are within the valid range
bool validateCoordinates(int x, int y) {
  return (x >= 0 && x <= SCREEN_WIDTH && y >= 0 && y <= SCREEN_HEIGHT);
}

// Validate if the screen size is valid
bool validateScreenSize(int width, int height) {
  return (width > 0 && height > 0 && width <= 7680 && height <= 4320); // Maximum support for 8K resolution
}

// Parse and validate T command format
bool parseTouchCommand(String cmd, int& x, int& y) {
  // Check command format: T,x,y
  if (cmd.length() < 5) { // T,1,1 shortest format
    sendErrorResponse(ERROR_INVALID_FORMAT, "Touch command too short");
    return false;
  }

  int firstComma = cmd.indexOf(',');
  if (firstComma == -1 || firstComma != 1) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "Touch command missing comma at position 1");
    return false;
  }

  int secondComma = cmd.indexOf(',', firstComma + 1);
  if (secondComma == -1) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "Touch command has too few parameters");
    return false;
  }

  // Extract coordinate parameters
  String xStr = cmd.substring(2, secondComma);
  String yStr = cmd.substring(secondComma + 1);

  // Check if parameters are empty
  if (xStr.length() == 0 || yStr.length() == 0) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "Touch command missing coordinates");
    return false;
  }

  // Validate if parameters are valid numbers
  for (char c : xStr) {
    if (!isDigit(c) && c != '-') {
      sendErrorResponse(ERROR_INVALID_FORMAT, "Invalid X coordinate: " + xStr);
      return false;
    }
  }

  for (char c : yStr) {
    if (!isDigit(c) && c != '-') {
      sendErrorResponse(ERROR_INVALID_FORMAT, "Invalid Y coordinate: " + yStr);
      return false;
    }
  }

  bool xSuccess, ySuccess;
  x = safeStringToInt(xStr, xSuccess);
  y = safeStringToInt(yStr, ySuccess);

  if (!xSuccess || !ySuccess) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "Invalid coordinate format");
    return false;
  }

  // Validate coordinate range
  if (!validateCoordinates(x, y)) {
    sendErrorResponse(ERROR_COORDINATE_OUT_OF_RANGE, "X:" + String(x) + " Y:" + String(y));
    return false;
  }

  return true;
}

// Parse and validate S command format
bool parseScreenSizeCommand(String cmd, int& width, int& height) {
  // Check command format: S,w,h
  if (cmd.length() < 5) { // S,1,1 shortest format
    sendErrorResponse(ERROR_INVALID_FORMAT, "Screen size command too short");
    return false;
  }

  int firstComma = cmd.indexOf(',');
  if (firstComma == -1 || firstComma != 1) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "Screen size command missing comma at position 1");
    return false;
  }

  int secondComma = cmd.indexOf(',', firstComma + 1);
  if (secondComma == -1) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "Screen size command has too few parameters");
    return false;
  }

  // Extract screen size parameters
  String wStr = cmd.substring(2, secondComma);
  String hStr = cmd.substring(secondComma + 1);

  // Check if parameters are empty
  if (wStr.length() == 0 || hStr.length() == 0) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "Screen size command missing parameters");
    return false;
  }

  // Validate if parameters are valid numbers
  for (char c : wStr) {
    if (!isDigit(c)) {
      sendErrorResponse(ERROR_INVALID_FORMAT, "Invalid width: " + wStr);
      return false;
    }
  }

  for (char c : hStr) {
    if (!isDigit(c)) {
      sendErrorResponse(ERROR_INVALID_FORMAT, "Invalid height: " + hStr);
      return false;
    }
  }

  bool wSuccess, hSuccess;
  width = safeStringToInt(wStr, wSuccess);
  height = safeStringToInt(hStr, hSuccess);

  if (!wSuccess || !hSuccess) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "Invalid screen size format");
    return false;
  }

  // Validate screen size
  if (!validateScreenSize(width, height)) {
    sendErrorResponse(ERROR_SCREEN_SIZE_INVALID, "W:" + String(width) + " H:" + String(height));
    return false;
  }

  return true;
}

void parseCommand(String cmd) {
  // Send the received original command for debugging
  #ifdef DEBUG_MODE
  String debugInfo = "[DEBUG] Received command: " + cmd + "\n";
  usb_cdc.write(debugInfo.c_str(), debugInfo.length());
  #endif

  cmd.trim();

  // Check if the command is empty
  if (cmd.length() == 0) {
    sendErrorResponse(ERROR_INVALID_COMMAND, "Empty command");
    return;
  }

  // Validate command length (to prevent buffer overflow)
  if (cmd.length() > 32) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "Command too long");
    return;
  }

  try {
    if (cmd.startsWith("T")) {
      int x, y;
      if (parseTouchCommand(cmd, x, y)) {
        touch(x, y);
        #ifdef DEBUG_MODE
        String successInfo = "[DEBUG] Touch command executed: X=" + String(x) + " Y=" + String(y) + "\n";
        usb_cdc.write(successInfo.c_str(), successInfo.length());
        #endif
      }
    } else if (cmd.startsWith("S")) {
      int w, h;
      if (parseScreenSizeCommand(cmd, w, h)) {
        setScreenSize(w, h);
        #ifdef DEBUG_MODE
        String successInfo = "[DEBUG] Screen size set: W=" + String(w) + " H=" + String(h) + "\n";
        usb_cdc.write(successInfo.c_str(), successInfo.length());
        #endif
      }
    } else if (cmd == "D") {
      down();
      #ifdef DEBUG_MODE
      usb_cdc.write("[DEBUG] Mouse down command executed\n");
      #endif
    } else if (cmd == "U") {
      up();
      #ifdef DEBUG_MODE
      usb_cdc.write("[DEBUG] Mouse up command executed\n");
      #endif
    } else {
      sendErrorResponse(ERROR_INVALID_COMMAND, "Unknown command: " + cmd);
    }
  } catch (...) {
    sendErrorResponse(ERROR_PARSE_FAILED, "Exception during parsing");
  }
}

// Default screen resolution, can be updated via "S" command
int SCREEN_WIDTH = 1080;
int SCREEN_HEIGHT = 1920;

int last_x = 0;
int last_y = 0;

void setScreenSize(int width, int height) {
  SCREEN_WIDTH = width;
  SCREEN_HEIGHT = height;
}

void humanizedMove(int start_x, int start_y, int end_x, int end_y) {
  // Generate random control points
  int ctrl_x = (start_x + end_x) / 2 + random(-50, 50);
  int ctrl_y = (start_y + end_y) / 2 + random(-50, 50);

  float t = 0.0;
  while (t < 1.0) {
    float mt = 1.0 - t;
    float x = mt*mt*start_x + 2*mt*t*ctrl_x + t*t*end_x;
    float y = mt*mt*start_y + 2*mt*t*ctrl_y + t*t*end_y;

    int hid_x = map(x, 0, SCREEN_WIDTH, 0, 32767);
    int hid_y = map(y, 0, SCREEN_HEIGHT, 0, 32767);
    usb_hid.mouseMove(0, hid_x, hid_y);

    t += 0.02; // Step
    delay(5);  // Delay
  }

  // Ensure the last move reaches the destination
  int hid_x = map(end_x, 0, SCREEN_WIDTH, 0, 32767);
  int hid_y = map(end_y, 0, SCREEN_HEIGHT, 0, 32767);
  usb_hid.mouseMove(0, hid_x, hid_y);

  last_x = end_x;
  last_y = end_y;
}

void touch(int x, int y) {
  humanizedMove(last_x, last_y, x, y);
}

void down() {
  usb_hid.mousePress(MOUSE_BUTTON_LEFT);
}

void up() {
  usb_hid.mouseRelease(MOUSE_BUTTON_LEFT);
}

// Initialize debug output
void initDebugOutput() {
  if (DEBUG_MODE) {
    String debugHeader = "\n[DEBUG] ESP32 Touch Controller Debug Mode Enabled\n";
    debugHeader += "[DEBUG] Available commands:\n";
    debugHeader += "[DEBUG] T,x,y - Touch to coordinates\n";
    debugHeader += "[DEBUG] S,w,h - Set screen size\n";
    debugHeader += "[DEBUG] D - Mouse down\n";
    debugHeader += "[DEBUG] U - Mouse up\n";
    debugHeader += "[DEBUG] ----------------------------------------\n";
    debugHeader += "[DEBUG] Current screen size: " + String(SCREEN_WIDTH) + "x" + String(SCREEN_HEIGHT) + "\n";
    usb_cdc.write(debugHeader.c_str(), debugHeader.length());
  }
}

// Function to test error handling (optional, for debugging)
void testErrorHandling() {
  if (DEBUG_MODE) {
    usb_cdc.write("\n[DEBUG] Starting error handling tests...\n");

    // Test invalid command format
    parseCommand("INVALID");
    parseCommand("T");
    parseCommand("T,");
    parseCommand("T,1");
    parseCommand("T,1,");
    parseCommand("T,1,2,3");
    parseCommand("S");
    parseCommand("S,");
    parseCommand("S,1");
    parseCommand("S,1,");
    parseCommand("S,1,2,3");

    // Test invalid coordinates
    parseCommand("T,-1,1");
    parseCommand("T,1,-100");
    parseCommand("T,9999,9999");

    // Test invalid screen size
    parseCommand("S,0,1080");
    parseCommand("S,1920,0");
    parseCommand("S,-100,1080");
    parseCommand("S,8000,6000");

    // Test valid commands
    parseCommand("T,100,200");
    parseCommand("S,1920,1080");
    parseCommand("D");
    parseCommand("U");

    usb_cdc.write("[DEBUG] Error handling tests completed.\n");
  }
}

// Safe string to integer conversion function
int safeStringToInt(const String& str, bool& success) {
  success = true;

  // Check for empty string
  if (str.length() == 0) {
    success = false;
    return 0;
  }

  // Check if it is a valid number format
  int startIndex = 0;
  if (str[0] == '-') {
    if (str.length() == 1) {
      success = false;
      return 0;
    }
    startIndex = 1;
  }

  for (int i = startIndex; i < str.length(); i++) {
    if (!isDigit(str[i])) {
      success = false;
      return 0;
    }
  }

  // Check numerical range
  long value = str.toInt();
  if (value > 2147483647L || value < -2147483648L) {
    success = false;
    return 0;
  }

  return (int)value;
}

// Configuration management function declarations
void saveConfig();
bool loadConfig();
void resetConfig();
void listConfig();
bool validateConfig(const SystemConfig& config);
void sendConfigResponse(const String& operation, bool success, const String& details = "");

// Save configuration to Preferences
void saveConfig() {
  Preferences preferences;

  if (!preferences.begin("esp32_touch_config", false)) {
    sendConfigResponse("save", false, "Failed to open preferences");
    return;
  }

  // Save configuration version
  preferences.putInt(CONFIG_KEY_VERSION, CONFIG_VERSION);

  // Save screen configuration
  preferences.putInt(CONFIG_KEY_SCREEN_WIDTH, SCREEN_WIDTH);
  preferences.putInt(CONFIG_KEY_SCREEN_HEIGHT, SCREEN_HEIGHT);

  // Save USB configuration
  preferences.putUInt(CONFIG_KEY_USB_VID, TinyUSB_Device_GetVendorID());
  preferences.putUInt(CONFIG_KEY_USB_PID, TinyUSB_Device_GetProductID());

  // Save mouse speed configuration (using default values)
  preferences.putFloat("mouse_accel", 1.0f);
  preferences.putInt("mouse_delay", 5);
  preferences.putInt("curve_points", 50);

  // Mark configuration as saved
  preferences.putBool(CONFIG_KEY_DEFAULT_FLAG, false);

  preferences.end();

  sendConfigResponse("save", true, "Configuration saved successfully");

  #ifdef DEBUG_MODE
  String debugInfo = "[DEBUG] Configuration saved to non-volatile storage\n";
  usb_cdc.write(debugInfo.c_str(), debugInfo.length());
  #endif
}

// Load configuration from Preferences
bool loadConfig() {
  Preferences preferences;

  if (!preferences.begin("esp32_touch_config", true)) {
    #ifdef DEBUG_MODE
    String debugInfo = "[DEBUG] Failed to open preferences for reading, using defaults\n";
    usb_cdc.write(debugInfo.c_str(), debugInfo.length());
    #endif
    resetConfig();
    return false;
  }

  // Check configuration version
  int storedVersion = preferences.getInt(CONFIG_KEY_VERSION, -1);
  if (storedVersion != CONFIG_VERSION) {
    #ifdef DEBUG_MODE
    String debugInfo = "[DEBUG] Configuration version mismatch, using defaults\n";
    usb_cdc.write(debugInfo.c_str(), debugInfo.length());
    #endif
    preferences.end();
    resetConfig();
    return false;
  }

  // Create temporary configuration structure
  SystemConfig tempConfig;

  // Read screen configuration
  tempConfig.screen_width = preferences.getInt(CONFIG_KEY_SCREEN_WIDTH, 1080);
  tempConfig.screen_height = preferences.getInt(CONFIG_KEY_SCREEN_HEIGHT, 1920);

  // Read USB configuration
  tempConfig.usb_vid = preferences.getUInt(CONFIG_KEY_USB_VID, 0x046D);
  tempConfig.usb_pid = preferences.getUInt(CONFIG_KEY_USB_PID, 0xC077);

  // Read mouse speed configuration
  tempConfig.mouse_speed.acceleration_factor = preferences.getFloat("mouse_accel", 1.0f);
  tempConfig.mouse_speed.move_delay_ms = preferences.getInt("mouse_delay", 5);
  tempConfig.mouse_speed.curve_points = preferences.getInt("curve_points", 50);

  preferences.end();

  // Validate configuration
  if (!validateConfig(tempConfig)) {
    #ifdef DEBUG_MODE
    String debugInfo = "[DEBUG] Stored configuration is invalid, using defaults\n";
    usb_cdc.write(debugInfo.c_str(), debugInfo.length());
    #endif
    resetConfig();
    return false;
  }

  // Apply configuration
  SCREEN_WIDTH = tempConfig.screen_width;
  SCREEN_HEIGHT = tempConfig.screen_height;

  // Set USB VID/PID (Note: This needs to be called before USB initialization)
  // Since USB is already initialized in setup(), we can only record the configuration here
  #ifdef DEBUG_MODE
  String debugInfo = "[DEBUG] Configuration loaded: " + String(tempConfig.screen_width) + "x" + String(tempConfig.screen_height) +
                     ", USB:" + String(tempConfig.usb_vid, HEX) + ":" + String(tempConfig.usb_pid, HEX) + "\n";
  usb_cdc.write(debugInfo.c_str(), debugInfo.length());
  #endif

  return true;
}

// Restore default configuration
void resetConfig() {
  // Set default values
  SCREEN_WIDTH = 1080;
  SCREEN_HEIGHT = 1920;

  // Save default configuration
  saveConfig();

  #ifdef DEBUG_MODE
  String debugInfo = "[DEBUG] Configuration reset to defaults\n";
  usb_cdc.write(debugInfo.c_str(), debugInfo.length());
  #endif
}

// List current configuration
void listConfig() {
  String configList = "Current Configuration:\n";
  configList += "Screen Size: " + String(SCREEN_WIDTH) + "x" + String(SCREEN_HEIGHT) + "\n";
  configList += "USB VID: 0x" + String(TinyUSB_Device_GetVendorID(), HEX) + "\n";
  configList += "USB PID: 0x" + String(TinyUSB_Device_GetProductID(), HEX) + "\n";
  configList += "Mouse Speed: 1.0 (default)\n";
  configList += "Move Delay: 5ms\n";
  configList += "Curve Points: 50\n";
  configList += "-------------------\n";

  usb_cdc.write(configList.c_str(), configList.length());

  #ifdef DEBUG_MODE
  String debugInfo = "[DEBUG] Configuration listing sent\n";
  usb_cdc.write(debugInfo.c_str(), debugInfo.length());
  #endif
}

// Validate configuration parameters
bool validateConfig(const SystemConfig& config) {
  // Validate screen size
  if (!validateScreenSize(config.screen_width, config.screen_height)) {
    return false;
  }

  // Validate USB VID/PID
  if (config.usb_vid == 0 || config.usb_pid == 0) {
    return false;
  }

  // Validate mouse speed configuration
  if (config.mouse_speed.acceleration_factor <= 0 ||
      config.mouse_speed.move_delay_ms < 0 ||
      config.mouse_speed.curve_points <= 0) {
    return false;
  }

  return true;
}

// Send configuration operation response
void sendConfigResponse(const String& operation, bool success, const String& details) {
  String response = "CONFIG_" + operation.toUpperCase() + ":" + (success ? "OK" : "FAIL");
  if (details.length() > 0) {
    response += ":" + details;
  }
  response += "\n";
  usb_cdc.write(response.c_str(), response.length());
}