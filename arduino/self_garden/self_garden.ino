/*
  자아의 정원 - 아두이노 코드 (장화경 작성)
  웹 전시 화면과 맞추려고 바꾼 곳은 [추가] / [수정] 표시가 있는 두 군데뿐입니다.
  - 모래가 멈추면 0.3초 안에 is_pouring 0을 보내, 화면의 모래도 같이 멈추게 함
  - 그 뒤 1.2초 안정화 + 무게 측정이 끝나면 color_id(1~5)를 보냄 (그 전까지는 0)
*/
#include "HX711.h"

HX711 scale;

// ==========================================
// 1. 하드웨어 핀 번호 설정
// ==========================================
const int DT_PIN = 3;     // HX711 DT 핀
const int SCK_PIN = 2;    // HX711 SCK 핀
const int IR_PIN = 5;     // 적외선(IR) 센서 OUT 핀
const int DIAL_PIN = A0;  // 탄생월 가변저항 다이얼 가운데 핀

// ==========================================
// 2. 현장 튜닝 설정값 (보정 및 1스쿱=50g 반영)
// ==========================================
const bool INVERT_DIAL = false;            // 다이얼 회전 방향이 반대일 경우 true로 변경
const float CALIBRATION_FACTOR = -26.25;   // 200g 기준 보정 완료값
const float MIN_VALID_WEIGHT = 35.0;       // 1스쿱(50g) 최소 유효 기준값
const unsigned long POUR_END_DELAY = 1200; // 모래 낙하 종료 후 1.2초 안정화 대기
const unsigned long FLOW_END_MS = 300;     // [추가] 모래가 이만큼 안 보이면 웹에 '멈춤'(is_pouring 0)을 바로 알림

// ==========================================
// 3. 상태 및 데이터 관리 변수
// ==========================================
float baseWeight = 0.0;          // 직전까지 쌓여 있던 기준 무게
int lastColorId = 0;             // 방금 측정된 순수 모래 무게의 색상 등급 (0~5)
bool isPouring = false;          // 현재 모래가 떨어지는 중인지 여부
unsigned long lastSandTime = 0;  // 마지막으로 모래가 감지된 시각
unsigned long lastJsonTime = 0;  // 마지막으로 웹 JSON을 전송한 시각
int currentMonth = 1;            // 현재 선택된 탄생월 (1~12)

void setup() {
  Serial.begin(9600);
  scale.begin(DT_PIN, SCK_PIN);
  pinMode(IR_PIN, INPUT);

  scale.set_scale(CALIBRATION_FACTOR);
  delay(1000); // 업로드 및 USB 연결 직후 손 떼는 시간(1초) 진동 안정화 대기
  scale.tare(); // 빈 모래통이 올라간 상태를 영점(0g)으로 설정
  baseWeight = 0.0;
}

// 가변저항 값을 1~12월로 안정적으로 변환 (경계선 숫자 떨림 방지)
int readBirthMonth() {
  long sum = 0;
  for (int i = 0; i < 5; i++) {
    sum += analogRead(DIAL_PIN);
  }
  float avgVal = sum / 5.0;

  float normalizedVal = INVERT_DIAL ? (1023.0 - avgVal) : avgVal;
  float exactMonth = (normalizedVal / 1023.0) * 11.99 + 1.0;

  if (fabs(exactMonth - (currentMonth + 0.5)) > 0.65) {
    currentMonth = (int)exactMonth;
    if (currentMonth < 1) currentMonth = 1;
    if (currentMonth > 12) currentMonth = 12;
  }
  return currentMonth;
}

// 순수 추가 무게(g)를 1~5번 색상 코드로 변환 (1스쿱 = 50g 기준)
int calculateColorId(float weight) {
  if (weight >= 235.0) return 5;            // 5번 색상: 보라 (5스쿱 이상 / 약 250g+)
  if (weight >= 185.0) return 4;            // 4번 색상: 산호 (4스쿱 / 약 200g)
  if (weight >= 135.0) return 3;            // 3번 색상: 분홍 (3스쿱 / 약 150g)
  if (weight >= 85.0)  return 2;            // 2번 색상: 노랑 (2스쿱 / 약 100g)
  if (weight >= MIN_VALID_WEIGHT) return 1; // 1번 색상: 크림 (1스쿱 / 약 50g)
  return 0;                                 // 35g 미만 (대기 상태 또는 노이즈)
}

// 웹 브라우저(Web Serial API)로 순수 JSON 문자열 한 줄 송신
void sendJsonToWeb(int pouring, int colorId, int month) {
  Serial.print("{\"is_pouring\":");
  Serial.print(pouring);
  Serial.print(",\"color_id\":");
  Serial.print(colorId);
  Serial.print(",\"birth_month\":");
  Serial.print(month);
  Serial.println("}");
}

void loop() {
  // 모래를 붓는 도중에는 실수로 다이얼을 건드려도 탄생월이 바뀌지 않도록 잠금
  if (!isPouring) {
    readBirthMonth();
  }

  // 적외선 센서 초고속 감지 (0.01초 주기)
  bool sandDetected = (digitalRead(IR_PIN) == LOW);

  if (sandDetected) {
    lastSandTime = millis();
    if (!isPouring) {
      isPouring = true;
      lastColorId = 0; // 새 측정을 위해 이전 색상 초기화
    }
  }

  if (isPouring) {
    // 모래가 멈춘 뒤 1.2초가 지나면 순수 추가 무게 측정 및 색상 확정
    if (millis() - lastSandTime > POUR_END_DELAY) {
      float currentTotal = scale.get_units(10);
      float addedWeight = currentTotal - baseWeight;
      lastColorId = calculateColorId(addedWeight);

      baseWeight = currentTotal; // 다음 참여자를 위해 누적 총무게를 새 기준 영점으로 갱신
      isPouring = false;
    }

    // 0.05초 간격으로 전송 (웹 모래 비 영상 트리거)
    // [수정] 모래가 실제로 떨어지는 동안만 is_pouring 1, 멈춘 뒤 무게를 재기 전까지는 0 + 색 0
    //        → 손을 떼면 화면의 모래도 바로 멈추고, 웹은 색 번호(1~5)가 올 때까지 기다렸다가 꽃을 피움
    if (millis() - lastJsonTime >= 50) {
      bool flowing = (millis() - lastSandTime) < FLOW_END_MS;
      sendJsonToWeb(flowing ? 1 : 0, 0, currentMonth);
      lastJsonTime = millis();
    }
  } 
  else {
    // 0.1초 간격으로 대기 상태 점검 및 JSON 전송 (get_units(1)로 IR 감지 방해 최소화)
    if (millis() - lastJsonTime >= 100) {
      float checkWeight = scale.get_units(1);

      // 통을 비워 무게가 35g 이상 줄어들면 자동 영점 재설정
      if (checkWeight < baseWeight - 35.0) {
        baseWeight = checkWeight;
        lastColorId = 0;
      }

      sendJsonToWeb(0, lastColorId, currentMonth);
      lastJsonTime = millis();
    }
  }

  delay(10); // 적외선 센서가 떨어지는 모래를 놓치지 않도록 0.01초 단위 유지
}