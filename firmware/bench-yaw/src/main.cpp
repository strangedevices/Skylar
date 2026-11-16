// Skylar bench test: what does the BSP report for yaw outside -128..128 deg?
// Serial commands (no newline needed):
//   h home   a read angles   s stop   t torque off   T torque on
//   l/r move yaw +90/-90     L/R move yaw +120/-120
//   c/C rotate yaw +300/-300 (velocity)   u/d pitch 70/20
//   p print angles 20 times at 100 ms (use during rotation)
#include <Arduino.h>
#include <M5StackChan.h>

static void report(const char* tag) {
  auto a = M5StackChan.Motion.getCurrentAngles();
  Serial.printf("%s yaw %d pitch %d (tenths of deg) moving %d\n", tag, a.x, a.y,
                (int)M5StackChan.Motion.isMoving());
}

void setup() {
  M5StackChan.begin();
  Serial.begin(115200);
  delay(300);
  auto& d = M5StackChan.Display();
  d.setRotation(0);
  d.fillScreen(TFT_BLACK);
  d.setTextSize(2);
  d.setCursor(8, 8);
  d.println("bench-yaw");
  d.println("serial driven");
  Serial.println("bench-yaw ready");
  report("boot");
}

void loop() {
  M5StackChan.update();
  static uint32_t last = 0;
  if (millis() - last >= 1000) { last = millis(); report("tick"); }
  while (Serial.available()) {
    char ch = (char)Serial.read();
    switch (ch) {
      case 'h': M5StackChan.Motion.goHome(300); Serial.println("home"); break;
      case 'a': report("read"); break;
      case 's': M5StackChan.Motion.stop(); Serial.println("stop"); break;
      case 't': M5StackChan.Motion.setTorqueEnabled(false); Serial.println("torque off"); break;
      case 'T': M5StackChan.Motion.setTorqueEnabled(true); Serial.println("torque on"); break;
      case 'l': M5StackChan.Motion.moveYaw(900, 300); Serial.println("yaw +90"); break;
      case 'r': M5StackChan.Motion.moveYaw(-900, 300); Serial.println("yaw -90"); break;
      case 'L': M5StackChan.Motion.moveYaw(1200, 300); Serial.println("yaw +120"); break;
      case 'R': M5StackChan.Motion.moveYaw(-1200, 300); Serial.println("yaw -120"); break;
      case 'c': M5StackChan.Motion.rotateYaw(300); Serial.println("rotate +300"); break;
      case 'C': M5StackChan.Motion.rotateYaw(-300); Serial.println("rotate -300"); break;
      case 'u': M5StackChan.Motion.movePitch(700, 300); Serial.println("pitch 70"); break;
      case 'd': M5StackChan.Motion.movePitch(200, 300); Serial.println("pitch 20"); break;
      case 'p':
        for (int i = 0; i < 20; ++i) { M5StackChan.update(); report("p"); delay(100); }
        break;
      default: break;
    }
  }
  delay(10);
}
