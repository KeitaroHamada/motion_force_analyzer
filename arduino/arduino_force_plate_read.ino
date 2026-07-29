// arduino_force_plate_read.ino
// Arduino GIGA R1 WiFi 用
//
// 床反力計のアナログ出力電圧 (最大 ~600mV) を ADC で読み取り、
// シリアル経由で PC (MotionForceAnalyzer) に送信する。
//
// 接続:
//   * 床反力計のアナログ出力 → GIGA の A0 ピン
//   * 床反力計のGND          → GIGA の GND ピン
//
// GIGA の ADC:
//   * 入力範囲 0〜3.3V (デフォルト)
//   * 分解能 12bit (0〜4095)
//   * 1 LSB ≈ 0.806 mV
//
// 出力フォーマット (シリアル, 115200 bps):
//   "F<value>,<timestamp_ms>\n"

static const int  ADC_PIN     = A0;
static const int  ADC_BITS    = 12;
static const int  OVERSAMPLE  = 8;            // オーバーサンプリング回数
static const long SERIAL_BAUD = 115200;

static const unsigned long SAMPLE_INTERVAL_US = 1000;  // 1ms = 1000Hz

static unsigned long lastSampleTime_us = 0;

void setup() {
  Serial.begin(SERIAL_BAUD);
  analogReadResolution(ADC_BITS);
}

void loop() {
  unsigned long now_us = micros();
  if (now_us - lastSampleTime_us >= SAMPLE_INTERVAL_US) {
    lastSampleTime_us = now_us;

    long sum = 0;
    for (int i = 0; i < OVERSAMPLE; i++) {
      sum += analogRead(ADC_PIN);
    }
    int value = (int)(sum / OVERSAMPLE);

    unsigned long timestamp_ms = millis();

    Serial.print('F');
    Serial.print(value);
    Serial.print(',');
    Serial.println(timestamp_ms);
  }
}
