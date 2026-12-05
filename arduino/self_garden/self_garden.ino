/*
  자아의 정원 - 탄생월 다이얼 + 적외선 + 20kg 로드셀 → 웹 전시 화면
  ------------------------------------------------------------------
  핀 배치는 팀 코드(sketch_oct12a)와 같습니다.
    로드셀 HX711  DT=D3, SCK=D2
    적외선 센서   OUT=D5
    다이얼 가변저항 가운데 핀=A0

  USB 시리얼 9600으로 한 줄씩 보냅니다.
    M,4       탄생월이 바뀔 때 (1~12)
    P,1       모래가 흐르기 시작
    P,0       모래 흐름이 멈춤 (화면은 이때부터 1.2초 동안 서서히 잦아듦)
    W,35.2    1.2초 안정화 뒤, 방금 부은 순수 모래 무게(g)

  웹 화면에 바로 연결해도 되고(센서 연결 버튼),
  터치디자이너를 거칠 때는 이 줄을 그대로 웹소켓으로 넘겨 주면 됩니다.

  필요한 라이브러리: "HX711 Arduino Library" (Bogdan Necula)
*/
#include "HX711.h"

HX711 scale;

// 1. 핀
const int DT_PIN = 3;
const int SCK_PIN = 2;
const int IR_PIN = 5;
const int DIAL_PIN = A0;
const bool IR_ACTIVE_LOW = true;      // 모래가 지나갈 때 LOW가 나오면 true

// 2. 조정값 (현장 테스트 후 수정)
const float CALIBRATION_FACTOR = -105.0;
const float MIN_VALID_WEIGHT = 30.0;          // 30g 미만은 진동·잡음으로 보고 무시 (웹에서도 한 번 더 거름)
const unsigned long START_CONFIRM_MS = 50;    // 이만큼 이어서 감지되면 흐름 시작
const unsigned long END_QUIET_MS = 500;       // 이만큼 감지가 없으면 흐름 멈춤
const unsigned long POUR_END_DELAY = 1200;    // 멈춘 뒤 모래가 가라앉을 때까지
const int DIAL_HYSTERESIS = 18;               // 경계에서 떨림 방지 (0~1023 중)

// 3. 상태
float baseWeight = 0.0;        // 직전 관람객까지 쌓인 기준 무게
bool isPouring = false;
unsigned long firstSeen = 0, lastSandTime = 0;
int currentMonth = 0;

bool sandDetected() {
  int v = digitalRead(IR_PIN);
  return IR_ACTIVE_LOW ? v == LOW : v == HIGH;
}

// 가변저항 → 1~12월 (평균 + 경계 떨림 방지)
int readBirthMonth() {
  long sum = 0;
  for (int i = 0; i < 8; i++) sum += analogRead(DIAL_PIN);
  int raw = sum / 8;
  const float seg = 1024.0 / 12.0;
  if (currentMonth >= 1) {
    float center = (currentMonth - 0.5) * seg;
    if (abs(raw - center) <= seg / 2 + DIAL_HYSTERESIS) return currentMonth;   // 아직 같은 칸
  }
  return constrain((int)(raw / seg) + 1, 1, 12);
}

void setup() {
  Serial.begin(9600);
  pinMode(IR_PIN, INPUT);
  scale.begin(DT_PIN, SCK_PIN);
  scale.set_scale(CALIBRATION_FACTOR);
  scale.tare();
  baseWeight = scale.get_units(10);
  currentMonth = readBirthMonth();
  Serial.print("M,"); Serial.println(currentMonth);
}

void loop() {
  unsigned long now = millis();

  // 다이얼: 붓는 중이 아닐 때만 읽음
  if (!isPouring) {
    int m = readBirthMonth();
    if (m != currentMonth) { currentMonth = m; Serial.print("M,"); Serial.println(m); }
  }

  bool seen = sandDetected();
  if (!isPouring) {
    if (seen) {
      if (firstSeen == 0) firstSeen = now;
      if (now - firstSeen >= START_CONFIRM_MS) { isPouring = true; lastSandTime = now; Serial.println("P,1"); }
    } else firstSeen = 0;
  } else {
    if (seen) lastSandTime = now;
    if (now - lastSandTime >= END_QUIET_MS) {
      Serial.println("P,0");                       // 화면은 바로 잦아들기 시작
      delay(POUR_END_DELAY);                       // 모래가 가라앉을 때까지 대기
      float total = scale.get_units(10);
      float added = total - baseWeight;
      if (added < 0) added = 0;
      Serial.print("W,"); Serial.println(added, 1);
      baseWeight = total;                          // 다음 사람을 위한 새 기준 영점
      isPouring = false; firstSeen = 0;
    }
  }
  delay(5);
}
