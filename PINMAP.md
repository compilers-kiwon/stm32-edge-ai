# STEVAL-MKI109D 핀맵

MCU 는 STM32H563ZIT6(LQFP144)다. [ST 공식 회로도](https://www.st.com/resource/en/schematic_pack/steval-mki109d-schematic.pdf)(Rev 1, 2024년 10월)에서 옮겼고, MCU 핀 번호는 CubeMX 의 핀 목록과 맞춰 봤다.

- 실물 보드에서는 PE14 를 Low 로 하면 LED1(D1)이 켜지는 것만 한 번 봤다(2026-12-28). 나머지 배선은 재 보지 않았다. 보드 리비전이 다르면 회로도부터 확인한다.
- 전원과 전류 측정 회로의 용도는 회로도의 신호 이름으로 적었다.

## 기본 핀

| 기능 | 핀 | 동작 |
|---|---|---|
| LED1(D1) / LED2(D2) / LED3(D3) | PE14 / PE13 / PE15 | Low 일 때 켜짐. 부트로더가 멈춘 이유를 표시할 때도 쓴다 |
| USB LED(D4) | PA8 | Low 일 때 켜짐 |
| INT1~INT4 LED | PD12 / PD13 / PD14 / PD15 | High 일 때 켜짐. 센서 인터럽트 선과 같은 선이다 |
| BT1 | PD11 | 누르면 High(외부 풀다운) |
| BT2 | PE0 | 누르면 High(외부 풀다운). BOOT0 과 같은 선이라 누른 채 리셋하면 DFU 로 들어간다 |
| BT3 | NRST | 리셋 |
| USB D- / D+ | PA11 / PA12 | PA10 이 1.5 kΩ 을 거쳐 D+ 에 이어져 있다. PA10 은 쓰지 않는다 |
| SWDIO / SWCLK | PA13 / PA14 | |
| JTDI / JTDO / JTNRST | PA15 / PB3 / PB4 | |
| HSE 16 MHz | PH0 / PH1 | 지금은 HSI 를 쓴다. HSE 로 바꾸면 `.ioc` 의 HSE 값(app 8 MHz, boot 25 MHz)도 16 MHz 로 고친다 |
| LSE 32.768 kHz | PC14 / PC15 | |
| EEPROM M24C64(I2C4) | SCL PG7, SDA PF15, /WC PB2 | |

`app.ioc` 에는 LED1~3, USB LED, BT1, BT2 가 들어 있다. 앱에서는 `main.h` 의 이름으로 쓴다.

```c
HAL_GPIO_WritePin(LED1_GPIO_Port, LED1_Pin, GPIO_PIN_RESET); /* 켜기 */
if (HAL_GPIO_ReadPin(BT1_GPIO_Port, BT1_Pin) == GPIO_PIN_SET) { } /* 눌림 */
```

## DIL24 센서 소켓

| 소켓 | 신호 | MCU 핀 |
|---|---|---|
| 1 | VDD_DUT | 전압 설정 PA4(DAC) |
| 2 | VDDIO_DUT | 전압 설정 PA5(DAC) |
| 3 | CS_x | PD6, PF9(SAI1_FS_B) |
| 4 | SC_x | PG13(SPI6_SCK), PF8(SAI1_SCK_B) |
| 5 | SD_x | PG14(SPI6_MOSI), PE2(SAI1_MCLK_A) |
| 6 | SDO_x | PG12(SPI6_MISO), PF6(SAI1_SD_B) |
| 7 | TEST_5 | PE6, PB1 |
| 8 | TEST_6 | PC13 |
| 9 | PWM_TEST | PE5 |
| 10 | TEST_Adapter_Connected | PE9 |
| 11 | TEST_3V6 | J11 로 이어짐 |
| 12 | LOCK_1V98 | PB0 |
| 13 | GND | |
| 14 / 15 / 16 / 17 | INT1 / INT2 / INT3 / INT4 | PD12 / PD13 / PD14 / PD15 |
| 18 | CS_A | PG6 |
| 19 | CS | PG10(SPI1_NSS) |
| 20 | SCL | PG11(SPI1_SCK), PB8(I2C1/I3C1_SCL) |
| 21 | SDA | PD7(SPI1_MOSI), PB9(I2C1/I3C1_SDA) |
| 22 | SDO | PG9(SPI1_MISO) |
| 23 | DEN | PG8 |
| 24 | GP | PG15 |

- 핀이 둘 적힌 곳은 두 핀이 같은 신호에 이어져 있다. 한쪽을 쓸 때 다른 쪽은 입력으로 둔다.
- 3~6번의 SAI1 핀은 레벨 시프터를 거친다. PD6 에는 SPI6_NSS 기능이 없어 CS 를 GPIO 로 움직인다.
- I2C 풀업은 PF7 을 Low 로 하면 켜진다(P-MOS).

레벨 시프터는 OE 가 Low 일 때 켜진다.

| 신호 | OE | 방향(DIR) |
|---|---|---|
| INT1, INT2 | PE12 | PD9 |
| INT3, INT4 | PE12 | PD8 |
| CS_A, DEN | PG3 | PG4 |
| GP | PG3 | PG5 |
| SAI1 MCLK_A | PG0 | PG1 |
| SAI1 FS_B | PG0 | 고정(MCU → 센서) |
| SAI1 SCK_B | PG2 | 고정(MCU → 센서) |
| SAI1 SD_B | PG2 | 고정(센서 → MCU) |

## 커넥터

| 커넥터 | 핀 |
|---|---|
| J6(디버그) | 3=3.3V, 4=SWDIO, 5·7·11=GND, 6=SWCLK, 8=JTDO, 10=JTDI, 12=JTNRST(PB4), 13=PA2(TX), 14=PA3(RX) |
| J7 홀수 | 1=5V, 3=PB15(MOSI), 5=PB14(MISO), 7=PB13(SCK), 9=PB12(CS), 11=CS2_RF, 13=PF14(ADC), 15=PF13(ADC), 17·19=전류 측정 출력 |
| J7 짝수 | 2=GND, 4=PA2(TX), 6=PA3(RX), 8=PD3(CTS), 10=PD4(RTS), 12=PC6, 14=PC7, 16=V_BAT, 18=PF1(I2C2_SCL), 20=PF0(I2C2_SDA) |
| J8(UART) | 1=PA3(MCU 의 RX), 2=PA2(MCU 의 TX), 3=GND |
| J9 | 1=3.3V, 2=GND, 3=PD3, 4=PB12(CS), 5=PB13(SCK), 6=PB14(MISO), 7=PB15(MOSI), 8=PD4 |

- J6 의 12번은 NRST 가 아니라 PB4(JTNRST)다. 회로도대로면 ST-Link 의 리셋 선이 MCU 를 리셋하지 못한다.
- J7 의 11번(CS2_RF)이 이어지는 MCU 핀은 회로도에서 찾지 못했다.
- J9 의 6·7번은 달려 있는 저항(R181, R182)을 따라간 결과다. 5·6번에는 I2C2_SCL2, I2C2_SDA2 라는 이름도 적혀 있고, I2C2_SDA2 는 PB12 쪽 선에도 적혀 있다. 6번이 PB12 와도 이어지는지는 회로도만으로 확정하지 못했으니 쓰기 전에 재 본다. I2C2 가 필요하면 배선이 분명한 J7 의 18·20번을 쓴다.

## 나머지 핀

| 기능 | 핀 |
|---|---|
| SD 카드 | D0~D3 = PC8~PC11, CLK = PC12, CMD = PD2, 감지 = PF10, 전원 = PE7, SD_Runs = PE10 |
| 전류·전압 측정(ADC) | ADC_I_A_(1) = PC0, ADC_I_B = PC1, ADC_V_A = PC2, ADC_log_I_A = PC3, ADC_V_B = PC4, REF_3.00V = PC5, ADC_I_A_(2) = PA6 |
| 측정값 필터(ADC) | FILTER_B = PA0, FILTER_A_(1) = PA1, FILTER_A_(2) = PA7 |
| 외부·USB 전압의 절반(ADC) | PF11, PF12 |
| A 채널 측정 범위 | 2x = PF5, 5x = PF4, 20x = PF3, 50x = PF2, 100x = PD0 |
| B 채널 측정 범위 | 2x = PB7, 5x = PB6, 20x = PB5, 100x = PD1 |
| 로그 측정 입력 선택 | LOG_In_Ctrl1 = PE3, LOG_In_Ctrl2 = PE4 |
| 전원 제어 | 5V_to_Ext = PD10, MUX_Power_ON = PD5 |
| 그 밖 | WiFi_Runs = PB10, GPI = PE8(J12), Cal = PE11(J10), UCPD1_DB1 = PA9(Tp5) |
