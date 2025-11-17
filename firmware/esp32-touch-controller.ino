#include <Adafruit_TinyUSB.h>
#include <Preferences.h>

// 调试模式开关 - 设置为true启用详细调试输出
#define DEBUG_MODE true

// 配置版本号，用于向后兼容性检查
#define CONFIG_VERSION 1

// 配置存储键名
#define CONFIG_KEY_VERSION "config_version"
#define CONFIG_KEY_SCREEN_WIDTH "screen_width"
#define CONFIG_KEY_SCREEN_HEIGHT "screen_height"
#define CONFIG_KEY_USB_VID "usb_vid"
#define CONFIG_KEY_USB_PID "usb_pid"
#define CONFIG_KEY_MOUSE_SPEED "mouse_speed"
#define CONFIG_KEY_DEFAULT_FLAG "default_config"

// 鼠标移动速度配置结构
struct MouseSpeedConfig {
    float acceleration_factor;
    int move_delay_ms;
    int curve_points;
};

// 系统配置结构
struct SystemConfig {
    int screen_width;
    int screen_height;
    uint16_t usb_vid;
    uint16_t usb_pid;
    MouseSpeedConfig mouse_speed;
};

// HID 报告描述符，定义了一个标准的绝对坐标鼠标
uint8_t const desc_hid_report[] = {
  TUD_HID_REPORT_DESC_MOUSE(HID_REPORT_ID(1))
};

// USB HID 对象
Adafruit_USBD_HID usb_hid;

// USB CDC 串口对象
Adafruit_USBD_CDC usb_cdc;

void setup() {
  // 设置自定义的 VID/PID
  TinyUSB_Device_SetID(0x046D, 0xC077);

  // 初始化 USB 设备描述符
  TinyUSB_Device_Init(0);

  // 初始化 HID 设备
  usb_hid.setPollInterval(2);
  usb_hid.setReportDescriptor(desc_hid_report, sizeof(desc_hid_report));
  usb_hid.begin();

  // 初始化 CDC 串口
  usb_cdc.begin();

  // 等待 USB 枚举完成
  while( !TinyUSBDevice.mounted() ) delay(1);

  // 初始化配置系统
  loadConfig();

  // 初始化调试输出
  initDebugOutput();
}

void loop() {
  if (usb_cdc.available()) {
    char cmd_buffer[64];
    int len = usb_cdc.read(cmd_buffer, sizeof(cmd_buffer));
    cmd_buffer[len] = 0;

    // 简单地回显收到的命令，用于调试
    usb_cdc.write(cmd_buffer, len);

    parseCommand(String(cmd_buffer));
  }
}

// 错误代码定义
#define ERROR_INVALID_FORMAT 1
#define ERROR_INVALID_COMMAND 2
#define ERROR_INVALID_PARAMETERS 3
#define ERROR_COORDINATE_OUT_OF_RANGE 4
#define ERROR_SCREEN_SIZE_INVALID 5
#define ERROR_PARSE_FAILED 6

// 发送错误响应到串口
void sendErrorResponse(int errorCode, String details = "") {
  String errorResponse = "ERROR:" + String(errorCode);
  if (details.length() > 0) {
    errorResponse += ":" + details;
  }
  errorResponse += "\n";
  usb_cdc.write(errorResponse.c_str(), errorResponse.length());

  // 同时输出调试信息
  #ifdef DEBUG_MODE
  usb_cdc.write("[DEBUG] 命令解析失败: ");
  usb_cdc.write(errorResponse.c_str(), errorResponse.length());
  #endif
}

// 验证坐标是否在有效范围内
bool validateCoordinates(int x, int y) {
  return (x >= 0 && x <= SCREEN_WIDTH && y >= 0 && y <= SCREEN_HEIGHT);
}

// 验证屏幕尺寸是否有效
bool validateScreenSize(int width, int height) {
  return (width > 0 && height > 0 && width <= 7680 && height <= 4320); // 最大支持8K分辨率
}

// 解析并验证T命令格式
bool parseTouchCommand(String cmd, int& x, int& y) {
  // 检查命令格式：T,x,y
  if (cmd.length() < 5) { // T,1,1 最短格式
    sendErrorResponse(ERROR_INVALID_FORMAT, "触摸命令太短");
    return false;
  }

  int firstComma = cmd.indexOf(',');
  if (firstComma == -1 || firstComma != 1) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "触摸命令在位置1缺少逗号");
    return false;
  }

  int secondComma = cmd.indexOf(',', firstComma + 1);
  if (secondComma == -1) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "触摸命令参数太少");
    return false;
  }

  // 提取坐标参数
  String xStr = cmd.substring(2, secondComma);
  String yStr = cmd.substring(secondComma + 1);

  // 检查参数是否为空
  if (xStr.length() == 0 || yStr.length() == 0) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "触摸命令缺少坐标");
    return false;
  }

  // 验证参数是否为有效数字
  for (char c : xStr) {
    if (!isDigit(c) && c != '-') {
      sendErrorResponse(ERROR_INVALID_FORMAT, "无效的X坐标: " + xStr);
      return false;
    }
  }

  for (char c : yStr) {
    if (!isDigit(c) && c != '-') {
      sendErrorResponse(ERROR_INVALID_FORMAT, "无效的Y坐标: " + yStr);
      return false;
    }
  }

  bool xSuccess, ySuccess;
  x = safeStringToInt(xStr, xSuccess);
  y = safeStringToInt(yStr, ySuccess);

  if (!xSuccess || !ySuccess) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "无效的坐标格式");
    return false;
  }

  // 验证坐标范围
  if (!validateCoordinates(x, y)) {
    sendErrorResponse(ERROR_COORDINATE_OUT_OF_RANGE, "X:" + String(x) + " Y:" + String(y));
    return false;
  }

  return true;
}

// 解析并验证S命令格式
bool parseScreenSizeCommand(String cmd, int& width, int& height) {
  // 检查命令格式：S,w,h
  if (cmd.length() < 5) { // S,1,1 最短格式
    sendErrorResponse(ERROR_INVALID_FORMAT, "屏幕尺寸命令太短");
    return false;
  }

  int firstComma = cmd.indexOf(',');
  if (firstComma == -1 || firstComma != 1) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "屏幕尺寸命令在位置1缺少逗号");
    return false;
  }

  int secondComma = cmd.indexOf(',', firstComma + 1);
  if (secondComma == -1) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "屏幕尺寸命令参数太少");
    return false;
  }

  // 提取屏幕尺寸参数
  String wStr = cmd.substring(2, secondComma);
  String hStr = cmd.substring(secondComma + 1);

  // 检查参数是否为空
  if (wStr.length() == 0 || hStr.length() == 0) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "屏幕尺寸命令缺少参数");
    return false;
  }

  // 验证参数是否为有效数字
  for (char c : wStr) {
    if (!isDigit(c)) {
      sendErrorResponse(ERROR_INVALID_FORMAT, "无效的宽度: " + wStr);
      return false;
    }
  }

  for (char c : hStr) {
    if (!isDigit(c)) {
      sendErrorResponse(ERROR_INVALID_FORMAT, "无效的高度: " + hStr);
      return false;
    }
  }

  bool wSuccess, hSuccess;
  width = safeStringToInt(wStr, wSuccess);
  height = safeStringToInt(hStr, hSuccess);

  if (!wSuccess || !hSuccess) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "无效的屏幕尺寸格式");
    return false;
  }

  // 验证屏幕尺寸
  if (!validateScreenSize(width, height)) {
    sendErrorResponse(ERROR_SCREEN_SIZE_INVALID, "W:" + String(width) + " H:" + String(height));
    return false;
  }

  return true;
}

void parseCommand(String cmd) {
  // 发送接收到的原始命令用于调试
  #ifdef DEBUG_MODE
  String debugInfo = "[DEBUG] 收到命令: " + cmd + "\n";
  usb_cdc.write(debugInfo.c_str(), debugInfo.length());
  #endif

  cmd.trim();

  // 检查命令是否为空
  if (cmd.length() == 0) {
    sendErrorResponse(ERROR_INVALID_COMMAND, "空命令");
    return;
  }

  // 验证命令长度（防止缓冲区溢出）
  if (cmd.length() > 32) {
    sendErrorResponse(ERROR_INVALID_FORMAT, "命令太长");
    return;
  }

  try {
    if (cmd.startsWith("T")) {
      int x, y;
      if (parseTouchCommand(cmd, x, y)) {
        touch(x, y);
        #ifdef DEBUG_MODE
        String successInfo = "[DEBUG] 触摸命令已执行: X=" + String(x) + " Y=" + String(y) + "\n";
        usb_cdc.write(successInfo.c_str(), successInfo.length());
        #endif
      }
    } else if (cmd.startsWith("S")) {
      int w, h;
      if (parseScreenSizeCommand(cmd, w, h)) {
        setScreenSize(w, h);
        #ifdef DEBUG_MODE
        String successInfo = "[DEBUG] 屏幕尺寸已设置: W=" + String(w) + " H=" + String(h) + "\n";
        usb_cdc.write(successInfo.c_str(), successInfo.length());
        #endif
      }
    } else if (cmd == "D") {
      down();
      #ifdef DEBUG_MODE
      usb_cdc.write("[DEBUG] 鼠标按下命令已执行\n");
      #endif
    } else if (cmd == "U") {
      up();
      #ifdef DEBUG_MODE
      usb_cdc.write("[DEBUG] 鼠标松开命令已执行\n");
      #endif
    } else {
      sendErrorResponse(ERROR_INVALID_COMMAND, "未知命令: " + cmd);
    }
  } catch (...) {
    sendErrorResponse(ERROR_PARSE_FAILED, "解析时发生异常");
  }
}

// 默认屏幕分辨率，可通过 "S" 命令更新
int SCREEN_WIDTH = 1080;
int SCREEN_HEIGHT = 1920;

int last_x = 0;
int last_y = 0;

void setScreenSize(int width, int height) {
  SCREEN_WIDTH = width;
  SCREEN_HEIGHT = height;
}

void humanizedMove(int start_x, int start_y, int end_x, int end_y) {
  // 生成随机控制点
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

    t += 0.02; // 步长
    delay(5);  // 延迟
  }

  // 确保最后一次移动到达终点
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

// 初始化调试输出
void initDebugOutput() {
  if (DEBUG_MODE) {
    String debugHeader = "\n[DEBUG] ESP32触摸控制器调试模式已启用\n";
    debugHeader += "[DEBUG] 可用命令:\n";
    debugHeader += "[DEBUG] T,x,y - 触摸到坐标\n";
    debugHeader += "[DEBUG] S,w,h - 设置屏幕尺寸\n";
    debugHeader += "[DEBUG] D - 鼠标按下\n";
    debugHeader += "[DEBUG] U - 鼠标松开\n";
    debugHeader += "[DEBUG] ----------------------------------------\n";
    debugHeader += "[DEBUG] 当前屏幕尺寸: " + String(SCREEN_WIDTH) + "x" + String(SCREEN_HEIGHT) + "\n";
    usb_cdc.write(debugHeader.c_str(), debugHeader.length());
  }
}

// 测试错误处理功能的函数（可选，用于调试）
void testErrorHandling() {
  if (DEBUG_MODE) {
    usb_cdc.write("\n[DEBUG] 开始错误处理测试...\n");

    // 测试无效命令格式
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

    // 测试无效坐标
    parseCommand("T,-1,1");
    parseCommand("T,1,-100");
    parseCommand("T,9999,9999");

    // 测试无效屏幕尺寸
    parseCommand("S,0,1080");
    parseCommand("S,1920,0");
    parseCommand("S,-100,1080");
    parseCommand("S,8000,6000");

    // 测试有效命令
    parseCommand("T,100,200");
    parseCommand("S,1920,1080");
    parseCommand("D");
    parseCommand("U");

    usb_cdc.write("[DEBUG] 错误处理测试完成。\n");
  }
}

// 安全的字符串到整数转换函数
int safeStringToInt(const String& str, bool& success) {
  success = true;

  // 检查空字符串
  if (str.length() == 0) {
    success = false;
    return 0;
  }

  // 检查是否为有效的数字格式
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

  // 检查数值范围
  long value = str.toInt();
  if (value > 2147483647L || value < -2147483648L) {
    success = false;
    return 0;
  }

  return (int)value;
}

// 配置管理函数声明
void saveConfig();
bool loadConfig();
void resetConfig();
void listConfig();
bool validateConfig(const SystemConfig& config);
void sendConfigResponse(const String& operation, bool success, const String& details = "");

// 保存配置到Preferences
void saveConfig() {
  Preferences preferences;

  if (!preferences.begin("esp32_touch_config", false)) {
    sendConfigResponse("save", false, "打开首选项失败");
    return;
  }

  // 保存配置版本
  preferences.putInt(CONFIG_KEY_VERSION, CONFIG_VERSION);

  // 保存屏幕配置
  preferences.putInt(CONFIG_KEY_SCREEN_WIDTH, SCREEN_WIDTH);
  preferences.putInt(CONFIG_KEY_SCREEN_HEIGHT, SCREEN_HEIGHT);

  // 保存USB配置
  preferences.putUInt(CONFIG_KEY_USB_VID, TinyUSB_Device_GetVendorID());
  preferences.putUInt(CONFIG_KEY_USB_PID, TinyUSB_Device_GetProductID());

  // 保存鼠标速度配置（使用默认值）
  preferences.putFloat("mouse_accel", 1.0f);
  preferences.putInt("mouse_delay", 5);
  preferences.putInt("curve_points", 50);

  // 标记配置已保存
  preferences.putBool(CONFIG_KEY_DEFAULT_FLAG, false);

  preferences.end();

  sendConfigResponse("save", true, "配置已成功保存");

  #ifdef DEBUG_MODE
  String debugInfo = "[DEBUG] 配置已保存到非易失性存储\n";
  usb_cdc.write(debugInfo.c_str(), debugInfo.length());
  #endif
}

// 从Preferences加载配置
bool loadConfig() {
  Preferences preferences;

  if (!preferences.begin("esp32_touch_config", true)) {
    #ifdef DEBUG_MODE
    String debugInfo = "[DEBUG] 打开首选项以供阅读失败，使用默认值\n";
    usb_cdc.write(debugInfo.c_str(), debugInfo.length());
    #endif
    resetConfig();
    return false;
  }

  // 检查配置版本
  int storedVersion = preferences.getInt(CONFIG_KEY_VERSION, -1);
  if (storedVersion != CONFIG_VERSION) {
    #ifdef DEBUG_MODE
    String debugInfo = "[DEBUG] 配置版本不匹配，使用默认值\n";
    usb_cdc.write(debugInfo.c_str(), debugInfo.length());
    #endif
    preferences.end();
    resetConfig();
    return false;
  }

  // 创建临时配置结构
  SystemConfig tempConfig;

  // 读取屏幕配置
  tempConfig.screen_width = preferences.getInt(CONFIG_KEY_SCREEN_WIDTH, 1080);
  tempConfig.screen_height = preferences.getInt(CONFIG_KEY_SCREEN_HEIGHT, 1920);

  // 读取USB配置
  tempConfig.usb_vid = preferences.getUInt(CONFIG_KEY_USB_VID, 0x046D);
  tempConfig.usb_pid = preferences.getUInt(CONFIG_KEY_USB_PID, 0xC077);

  // 读取鼠标速度配置
  tempConfig.mouse_speed.acceleration_factor = preferences.getFloat("mouse_accel", 1.0f);
  tempConfig.mouse_speed.move_delay_ms = preferences.getInt("mouse_delay", 5);
  tempConfig.mouse_speed.curve_points = preferences.getInt("curve_points", 50);

  preferences.end();

  // 验证配置
  if (!validateConfig(tempConfig)) {
    #ifdef DEBUG_MODE
    String debugInfo = "[DEBUG] 存储的配置无效，使用默认值\n";
    usb_cdc.write(debugInfo.c_str(), debugInfo.length());
    #endif
    resetConfig();
    return false;
  }

  // 应用配置
  SCREEN_WIDTH = tempConfig.screen_width;
  SCREEN_HEIGHT = tempConfig.screen_height;

  // 设置USB VID/PID（注意：这需要在USB初始化之前调用）
  // 由于USB已经在setup()中初始化，这里只能记录配置
  #ifdef DEBUG_MODE
  String debugInfo = "[DEBUG] 配置已加载: " + String(tempConfig.screen_width) + "x" + String(tempConfig.screen_height) +
                     ", USB:" + String(tempConfig.usb_vid, HEX) + ":" + String(tempConfig.usb_pid, HEX) + "\n";
  usb_cdc.write(debugInfo.c_str(), debugInfo.length());
  #endif

  return true;
}

// 恢复默认配置
void resetConfig() {
  // 设置默认值
  SCREEN_WIDTH = 1080;
  SCREEN_HEIGHT = 1920;

  // 保存默认配置
  saveConfig();

  #ifdef DEBUG_MODE
  String debugInfo = "[DEBUG] 配置已重置为默认值\n";
  usb_cdc.write(debugInfo.c_str(), debugInfo.length());
  #endif
}

// 列出当前配置
void listConfig() {
  String configList = "当前配置:\n";
  configList += "屏幕尺寸: " + String(SCREEN_WIDTH) + "x" + String(SCREEN_HEIGHT) + "\n";
  configList += "USB VID: 0x" + String(TinyUSB_Device_GetVendorID(), HEX) + "\n";
  configList += "USB PID: 0x" + String(TinyUSB_Device_GetProductID(), HEX) + "\n";
  configList += "鼠标速度: 1.0 (默认)\n";
  configList += "移动延迟: 5ms\n";
  configList += "曲线点数: 50\n";
  configList += "-------------------\n";

  usb_cdc.write(configList.c_str(), configList.length());

  #ifdef DEBUG_MODE
  String debugInfo = "[DEBUG] 配置列表已发送\n";
  usb_cdc.write(debugInfo.c_str(), debugInfo.length());
  #endif
}

// 验证配置参数
bool validateConfig(const SystemConfig& config) {
  // 验证屏幕尺寸
  if (!validateScreenSize(config.screen_width, config.screen_height)) {
    return false;
  }

  // 验证USB VID/PID
  if (config.usb_vid == 0 || config.usb_pid == 0) {
    return false;
  }

  // 验证鼠标速度配置
  if (config.mouse_speed.acceleration_factor <= 0 ||
      config.mouse_speed.move_delay_ms < 0 ||
      config.mouse_speed.curve_points <= 0) {
    return false;
  }

  return true;
}

// 发送配置操作响应
void sendConfigResponse(const String& operation, bool success, const String& details) {
  String response = "CONFIG_" + operation.toUpperCase() + ":" + (success ? "OK" : "FAIL");
  if (details.length() > 0) {
    response += ":" + details;
  }
  response += "\n";
  usb_cdc.write(response.c_str(), response.length());
}