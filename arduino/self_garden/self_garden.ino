/*
  자아의 정원 - 탄생월 다이얼 + 적외선 + 20kg 로드셀 → 웹 전시 화면
  ------------------------------------------------------------------
  핀 배치는 팀 코드(sketch_oct12a)와 같습니다.
    로드셀 HX711  DT=D3, SCK=D2
    적외선 센서   OUT=D5
    다이얼 가변저항 가운데 핀=A0

  USB 시리얼 9600으로 0.1초마다 지금 상태를 한 줄(JSON)씩 보냅니다. (Hk님 규격)
    {"is_pouring": 0, "color_id": 3, "birth_month": 5}

    birth_month  1~12  다이얼이 가리키는 탄생월
    is_pouring   0/1   적외선 센서에 모래가 지나가는 중이면 1
    color_id     0~5   방금 부은 모래의 색 번호 (1 크림 · 2 노랑 · 3 분홍 · 4 산호 · 5 보라)
                       붓는 동안과 무게를 재기 전에는 0, 1.2초 안정화 뒤 잰 값으로 바뀜.
                       너무 적게 부었으면 계속 0 → 웹은 꽃을 피우지 않음.
                       다음 사람이 붓기 시작하면 다시 0으로 돌아감.

  웹은 color_id가 0인 동안 최대 4초까지 기다렸다가 1~5가 오면 그 색으로 꽃을 피웁니다.
  붓는 도중 신호가 2초 넘게 끊기면 웹은 그 붓기를 취소합니다.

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
const float CALIBRATION_FACTOR = -26.25;        // 200g 기준 보정값 (화경님 코드)
const float MIN_VALID_WEIGHT = 35.0;          // 1스쿱(약 50g) 최소 기준. 이보다 적으면 color_id 0 (꽃 안 핌)
const float COLOR_EDGES[4] = {85, 135, 185, 235};  // 1스쿱=50g 기준 경계: 1스쿱 크림, 2스쿱 노랑, 3스쿱 분홍, 4스쿱 산호, 5스쿱 이상 보라
const unsigned long START_CONFIRM_MS = 50;    // 이만큼 이어서 감지되면 흐름 시작
const unsigned long END_QUIET_MS = 500;       // 이만큼 감지가 없으면 흐름 멈춤
const unsigned long SETTLE_MS = 1200;         // 멈춘 뒤 모래가 가라앉을 때까지 기다렸다가 무게를 잼
const unsigned long SEND_MS = 100;            // 상태 전송 간격
const int DIAL_HYSTERESIS = 18;               // 경계에서 떨림 방지 (0~1023 중)

// 3. 상태
float baseWeight = 0.0;        // 직전 관람객까지 쌓인 기준 무게
bool isPouring = false;
bool waitingWeight = false;    // 멈춘 뒤 무게를 잴 차례인지
unsigned long firstSeen = 0, lastSandTime = 0, stopTime = 0, lastSend = 0;
int currentMonth = 1;
int colorId = 0;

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
  float center = (currentMonth - 0.5) * seg;
  if (abs(raw - center) <= seg / 2 + DIAL_HYSTERESIS) return currentMonth;   // 아직 같은 칸
  return constrain((int)(raw / seg) + 1, 1, 12);
}

int colorOfGrams(float g) {
  if (g < MIN_VALID_WEIGHT) return 0;
  int c = 1;
  for (int i = 0; i < 4; i++) if (g >= COLOR_EDGES[i]) c++;
  return c;
}

void sendState() {
  Serial.print("{\"is_pouring\": ");
  Serial.print(isPouring ? 1 : 0);
  Serial.print(", \"color_id\": ");
  Serial.print(colorId);
  Serial.print(", \"birth_month\": ");
  Serial.print(currentMonth);
  Serial.println("}");
}

void setup() {
  Serial.begin(9600);
  pinMode(IR_PIN, INPUT);
  scale.begin(DT_PIN, SCK_PIN);
  scale.set_scale(CALIBRATION_FACTOR);
  scale.tare();
  baseWeight = scale.get_units(10);
  currentMonth = readBirthMonth();
}

void loop() {
  unsigned long now = millis();

  // 다이얼: 붓는 중·무게 재기 전에는 읽지 않음
  if (!isPouring && !waitingWeight) currentMonth = readBirthMonth();

  // 모래 흐름
  bool seen = sandDetected();
  if (!isPouring) {
    if (seen) {
      if (firstSeen == 0) firstSeen = now;
      if (now - firstSeen >= START_CONFIRM_MS) {
        isPouring = true; lastSandTime = now;
        waitingWeight = false; colorId = 0;        // 새 관람객: 이전 색은 지움
      }
    } else firstSeen = 0;
  } else {
    if (seen) lastSandTime = now;
    if (now - lastSandTime >= END_QUIET_MS) {
      isPouring = false; firstSeen = 0;
      waitingWeight = true; stopTime = now;        // 웹은 이때부터 1.2초 안정화
    }
  }

  // 멈춘 뒤 1.2초가 지나면 무게를 재고 색을 정함 (전송은 멈추지 않음)
  if (waitingWeight && now - stopTime >= SETTLE_MS && scale.is_ready()) {
    float total = scale.get_units(5);
    float added = total - baseWeight;
    if (added < 0) added = 0;
    colorId = colorOfGrams(added);
    baseWeight = total;                            // 다음 사람을 위한 새 기준 영점
    waitingWeight = false;
  }

  // 0.1초마다 상태 전송
  if (now - lastSend >= SEND_MS) { lastSend = now; sendState(); }
}
