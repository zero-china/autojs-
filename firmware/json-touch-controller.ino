/*
 * JSON 触摸指令接收器 (ESP32-S2 C++ 代码)
 *
 * 功能：
 * 1. 通过 USB 虚拟串口 (CDC) 接收来自外部脚本的 JSON 字符串。
 * 2. 使用 ArduinoJson 库解析 JSON。
 * 3. 将解析后的指令转换为 USB HID 鼠标动作。
 *
 * 依赖库：
 * - ArduinoJson
 * - Adafruit TinyUSB Library
 * (请通过 Arduino IDE 的 "库管理器" 安装)
 */

// 1. 引入所需库
#include <ArduinoJson.h>
#include <Adafruit_TinyUSB.h>

// --- 全局变量和对象 ---

// 为 JSON 解析分配内存
// 我们的 JSON 很小 (例如: {"t":1,"x":10000,"y":10000})，64字节足够了。
StaticJsonDocument<64> doc;

// USB HID 鼠标对象
Adafruit_USBD_HID usb_hid;

// USB CDC 虚拟串口对象
Adafruit_USBD_CDC usb_cdc;

// 用于记录上一次鼠标位置的全局变量
int last_x = 0;
int last_y = 0;

// --- Arduino 核心函数 ---

void setup() {
  // 2. 初始化 USB 设备
  // 设置自定义 VID/PID (可选，但推荐)
  TinyUSB_Device_SetID(0x239A, 0x80F7); // Adafruit Feather ESP32-S2
  TinyUSB_Device_Init(0);

  // 3. 初始化 HID 鼠标设备
  usb_hid.setPollInterval(2);
  // 使用绝对坐标鼠标报告描述符
  uint8_t report_desc[] = { TUD_HID_REPORT_DESC_MOUSE(HID_REPORT_ID(1)) };
  usb_hid.setReportDescriptor(report_desc, sizeof(report_desc));
  usb_hid.begin();

  // 4. 初始化 USB 虚拟串口 (CDC)
  usb_cdc.begin();

  // 等待 USB 枚举完成并挂载
  while (!TinyUSBDevice.mounted()) delay(1);

  usb_cdc.println("JSON触摸接收器已就绪。等待指令...");
}

void loop() {
  // 5. 检查 USB 串口是否有数据
  if (usb_cdc.available() > 0) {
    // 读取一行数据 (直到遇到 '\n' 换行符)
    String jsonString = usb_cdc.readStringUntil('\n');

    // 尝试解析并执行指令
    parseCommand(jsonString);
  }
}

// --- 指令解析与执行 ---

/**
 * @brief 解析来自 App 的 JSON 指令
 * @param cmd 收到的 JSON 字符串
 */
void parseCommand(String cmd) {
  // 6. 反序列化 JSON
  DeserializationError error = deserializeJson(doc, cmd);

  // 检查解析是否出错
  if (error) {
    usb_cdc.print("deserializeJson() failed: ");
    usb_cdc.println(error.c_str());
    return;
  }

  // 7. 提取 JSON 中的数据
  // {"t": type, "x": x, "y": y}
  int type = doc["t"].as<int>();
  int x = doc["x"].as<int>();
  int y = doc["y"].as<int>();

  // 8. 根据指令类型 (type) 执行相应动作
  switch (type) {
    case 1: // 按下 (Down)
      doTouchDown(x, y);
      break;
    case 2: // 移动 (Move)
      doTouchMove(x, y);
      break;
    case 0: // 抬起 (Up)
      doTouchUp();
      break;
    default:
      usb_cdc.print("未知的指令类型: ");
      usb_cdc.println(type);
      break;
  }
}

// --- 硬件抽象层 (USB HID 鼠标实现) ---

/**
 * @brief 模拟人性化的鼠标移动轨迹
 * @param start_x 起始X逻辑坐标 (0-10000)
 * @param start_y 起始Y逻辑坐标 (0-10000)
 * @param end_x   目标X逻辑坐标 (0-10000)
 * @param end_y   目标Y逻辑坐标 (0-10000)
 */
void humanizedMove(int start_x, int start_y, int end_x, int end_y) {
  // 生成随机控制点，使轨迹呈轻微弧线
  int ctrl_x = (start_x + end_x) / 2 + random(-100, 100);
  int ctrl_y = (start_y + end_y) / 2 + random(-100, 100);

  float t = 0.0;
  while (t < 1.0) {
    float mt = 1.0 - t;
    // 使用二阶贝塞尔曲线公式计算中间点
    float x = mt*mt*start_x + 2*mt*t*ctrl_x + t*t*end_x;
    float y = mt*mt*start_y + 2*mt*t*ctrl_y + t*t*end_y;

    // 将逻辑坐标 (0-10000) 映射到 USB HID 绝对坐标 (0-32767)
    int hid_x = map(x, 0, 10000, 0, 32767);
    int hid_y = map(y, 0, 10000, 0, 32767);

    usb_hid.mouseMove(0, hid_x, hid_y);

    t += 0.04; // 步长，可以调整以改变移动速度
    delay(4);  // 每次移动之间的微小延迟
  }

  // 确保最后一次移动精确到达终点
  int hid_x = map(end_x, 0, 10000, 0, 32767);
  int hid_y = map(end_y, 0, 10000, 0, 32767);
  usb_hid.mouseMove(0, hid_x, hid_y);

  // 更新最后的位置
  last_x = end_x;
  last_y = end_y;
}


/**
 * @brief 执行“按下”动作
 * @param x 逻辑坐标 (0-10000)
 * @param y 逻辑坐标 (0-10000)
 */
void doTouchDown(int x, int y) {
  usb_cdc.print("按下 (Down) -> x: ");
  usb_cdc.print(x);
  usb_cdc.print(", y: ");
  usb_cdc.println(y);

  // 首先移动到指定位置
  humanizedMove(last_x, last_y, x, y);

  // 然后按下鼠标左键
  usb_hid.mousePress(MOUSE_BUTTON_LEFT);
}

/**
 * @brief 执行“移动”动作
 * @param x 逻辑坐标 (0-10000)
 * @param y 逻辑坐标 (0-10000)
 */
void doTouchMove(int x, int y) {
  usb_cdc.print("移动 (Move) -> x: ");
  usb_cdc.print(x);
  usb_cdc.print(", y: ");
  usb_cdc.println(y);

  // 直接移动到指定位置
  humanizedMove(last_x, last_y, x, y);
}

/**
 * @brief 执行“抬起”动作
 */
void doTouchUp() {
  usb_cdc.println("抬起 (Up)");

  // 松开鼠标左键
  usb_hid.mouseRelease(MOUSE_BUTTON_LEFT);
}
