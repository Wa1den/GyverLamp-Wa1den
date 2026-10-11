// Будильник-рассвет: за время «Рассвет начинается за» до будильника лампа плавно разгорается тёплым светом
// до яркости из настроек; через минуту после будильника выполняется выбранное в «После рассвета».
// Проверка раз в 3 секунды (timeTimer); до синхронизации времени будильники не работают.

#define DAWN_END_FADE         (0U)                          // погаснуть за 30 секунд
#define DAWN_END_SUNSET       (1U)                          // погаснуть за время рассвета: рассвет в обратную сторону
#define DAWN_END_HOLD         (2U)                          // гореть до команды питания
#define DAWN_END_EFFECT       (3U)                          // включить лампу с последним эффектом
#define DAWN_FADE_MS          (30000UL)

#define DAWN_IDLE             (0U)
#define DAWN_RISE             (1U)                          // окно будильника, лампа разгорается
#define DAWN_SUNSET           (2U)                          // после окна: рассвет в обратную сторону
#define DAWN_FADE             (3U)                          // после окна: угасание за 30 секунд
#define DAWN_HOLD             (4U)                          // после окна: свет держится до команды питания

static CRGB dawnColor[6];
static uint8_t dawnCounter = 0;                                           // счётчик первых шагов рассвета
static uint8_t dawnPhase = DAWN_IDLE;
static uint32_t dawnEndStart = 0U;                                        // millis() начала угасания

static void dawnFill()
{
  for (uint16_t i = 0U; i < NUM_LEDS; i++)
    leds[i] = dawnColor[i % 6U];
}

// кадр рассвета: position 0-255 - от тусклого красного до тёплого света яркостью dawn_bri
static void dawnDraw(int32_t position)
{
  position = constrain(position, 0, 255);
  uint8_t maxBri = (uint8_t)db[kk::dawn_bri];
  for (uint8_t j = 5U; j > 0U; j--)
    if (dawnCounter >= j)
      dawnColor[j] = dawnColor[j - 1U];
  dawnColor[0] = CHSV(map(position, 0, 255, 10, 35),
                      map(position, 0, 255, 255, 170),
                      map(position, 0, 255, maxBri < 2U ? maxBri : 2U, maxBri));

  if (dawnCounter < 5U) dawnCounter++;

  dawnFill();
  FastLED.setBrightness(255);
  delay(1);
  ledsShow();
  dawnFlag = true;
}

// прекратить рассвет без вывода на ленту: команда питания, конец угасания
void dawnStop()
{
  dawnFlag = false;
  dawnPhase = DAWN_IDLE;
  for (uint8_t j = 0U; j < 6U; j++)
    dawnColor[j] = 0;
  dawnCounter = 0;
}

// погасить рассвет и вернуть лампу в состояние ONflag: эффект или выключена
static void dawnFinish()
{
  dawnStop();
  ledsClear();
  delay(2);
  ledsShow();
  changePower();
}

// окно будильника закончилось, рассвет горел - действие из «После рассвета»
static void dawnEnd()
{
  dawnEndStart = millis();
  switch ((uint8_t)db[kk::dawn_end])
  {
    case DAWN_END_SUNSET: dawnPhase = DAWN_SUNSET; break;
    case DAWN_END_HOLD:   dawnPhase = DAWN_HOLD;   break;
    case DAWN_END_EFFECT:
      if (!ONflag)
      {
        ONflag = true;
        updateSets();
      }
      dawnFinish();
      break;
    default:              dawnPhase = DAWN_FADE;   break;
  }
}

// угасание за 30 секунд идёт на каждом проходе loop: шагами раз в 3 секунды оно было бы видно
static void dawnTick()
{
  if (dawnPhase != DAWN_FADE)
  {
    return;
  }
  uint32_t elapsed = millis() - dawnEndStart;
  if (elapsed >= DAWN_FADE_MS)
  {
    dawnFinish();
    return;
  }
  uint8_t level = 255U - 255UL * elapsed / DAWN_FADE_MS;
  if (level != FastLED.getBrightness())
  {
    dawnFill();
    FastLED.setBrightness(level);
    ledsShow();
  }
}

void timeTick()
{
  clockTick();
  dawnTick();

  if (!timeTimer.isReady() || !timeSynched)
  {
    return;
  }

  time_t currentLocalTime = getCurrentLocalTime();

  uint8_t thisDay = dayOfWeek(currentLocalTime);
  if (thisDay == 1) thisDay = 8;                                      // в библиотеке Time воскресенье - это 1; приводим к диапазону [0..6], где воскресенье - это 6
  thisDay -= 2;
  thisTime = hour(currentLocalTime) * 60 + minute(currentLocalTime);
  uint32_t thisFullTime = hour(currentLocalTime) * 3600 + minute(currentLocalTime) * 60 + second(currentLocalTime);

  #ifdef PRINT_TIME
  #if (PRINT_TIME != 0U)
  printTime(thisTime, false, ONflag);                                 // проверка текущего времени и его вывод (если заказан и если текущее время соответстует заказанному расписанию вывода)
  #endif
  #endif

  // проверка рассвета
  if (alarms[thisDay].State &&                                                                                          // день будильника
      thisTime >= (uint16_t)constrain(alarms[thisDay].Time - pgm_read_byte(&dawnOffsets[dawnMode]), 0, (24 * 60)) &&    // позже начала
      thisTime < (alarms[thisDay].Time + DAWN_TIMEOUT))                                                                 // раньше конца + минута
  {
    if (!manualOff)                                                   // будильник не выключили кнопкой
    {
      // величина рассвета 0-255
      int32_t dawnPosition = 255 * ((float)(thisFullTime - (alarms[thisDay].Time - pgm_read_byte(&dawnOffsets[dawnMode])) * 60) / (pgm_read_byte(&dawnOffsets[dawnMode]) * 60));
      dawnPhase = DAWN_RISE;
      dawnDraw(dawnPosition);
    }

    #if defined(ALARM_PIN) && defined(ALARM_LEVEL)                    // установка сигнала в пин, управляющий будильником
    if (thisTime == alarms[thisDay].Time)                             // установка, только в минуту, на которую заведён будильник
    {
      digitalWrite(ALARM_PIN, manualOff ? !ALARM_LEVEL : ALARM_LEVEL);// установка сигнала в зависимости от того, был ли отключен будильник вручную
    }
    #endif

    #if defined(MOSFET_PIN) && defined(MOSFET_LEVEL)                  // установка сигнала в пин, управляющий MOSFET транзистором, матрица должна быть включена на время работы будильника
    digitalWrite(MOSFET_PIN, MOSFET_LEVEL);
    #endif
  }
  else
  {
    // не время будильника (ещё не начался или закончился по времени)
    if (dawnPhase == DAWN_RISE)
    {
      dawnEnd();
    }
    else if (dawnPhase == DAWN_SUNSET)
    {
      uint32_t duration = pgm_read_byte(&dawnOffsets[dawnMode]) * 60000UL;
      uint32_t elapsed = millis() - dawnEndStart;
      if (elapsed >= duration)
      {
        dawnFinish();
      }
      else
      {
        dawnDraw(255 - (int32_t)(255.0f * elapsed / duration));
      }
    }
    else if (dawnPhase == DAWN_HOLD)                                  // повтор кадра: яркость могли сменить с ползунка, а помеха - зажечь диоды
    {
      dawnFill();
      FastLED.setBrightness(255);
      ledsRefresh();
    }
    manualOff = false;

    #if defined(ALARM_PIN) && defined(ALARM_LEVEL)                    // установка сигнала в пин, управляющий будильником
    digitalWrite(ALARM_PIN, !ALARM_LEVEL);
    #endif

    #if defined(MOSFET_PIN) && defined(MOSFET_LEVEL)                  // установка сигнала в пин, управляющий MOSFET транзистором, соответственно состоянию вкл/выкл матрицы
    digitalWrite(MOSFET_PIN, ONflag || dawnFlag ? MOSFET_LEVEL : !MOSFET_LEVEL);
    #endif
  }
}
