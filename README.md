# STM32H563 펌웨어 템플릿

보드는 ST 의 STEVAL-MKI109D 다. 핀 배치는 [PINMAP.md](PINMAP.md) 에 있다.

MCUboot 부트로더와, USB 로 업데이트되는 앱의 뼈대다. 새 프로젝트는 여기서 시작해 앱에 기능을 얹는다. 지금 앱에는 숫자 손글씨(MNIST) 인식이 들어 있다. 라이브러리 없이 C 로 쓴 추론이다. 기본은 `INT8` 이고, 빌드할 때 `INT16` 이나 `FLOAT32` 를 고를 수 있다.

- 서명이 맞는 앱만 실행한다(ECDSA P-256).
- USB 시리얼로 새 앱을 받아 교체한다. Windows 에 드라이버가 필요 없다.
- 새 앱이 60초 안에 PC 와 통신해 확정되지 않으면 이전 앱으로 돌아간다. 앱이 멈춰도 마찬가지다.
- 앱이 폴트로 죽으면 레지스터와 RAM 을 남긴다. PC 에서 원인과 호출 경로를 본다.
- FreeRTOS 로 USB, 숫자 인식, LED 를 태스크로 나눴다. 기능을 더할 때는 태스크를 하나 더한다.
- 보드 없이 PC 에서 업데이트·되돌리기·전원 차단을 시험한다.

## 플래시 배치

| 주소 | 크기 | 내용 |
|---|---|---|
| `0x08000000` | 64 KB | 부트로더(MCUboot, swap using offset) |
| `0x08010000` | 960 KB | 슬롯 0: 실행하는 앱. 앞 1 KB 는 헤더이고 앱은 `0x08010400` 에서 시작한다 |
| `0x08100000` | 968 KB | 슬롯 1: 새 앱을 받는 자리 |
| `0x081F2000` | 56 KB | 크래시 덤프 |

앱은 헤더와 서명을 합쳐 952 KB 까지 들어간다. 옵션 바이트(TrustZone, 쓰기 보호, PRODUCT_STATE)는 쓰지 않는다.

## 폴더

```
firmware\build.py     부트로더·앱 빌드, 서명, 검사, PC 시험
firmware\update.py    USB 로 앱 보내기
firmware\msg.py       PC 와 보드가 주고받는 메시지. 보드 쪽은 app\User\msg.h
firmware\crash.py     USB 로 크래시 덤프 받기
firmware\log.py       USB 로 보드의 로그 보기
firmware\boot\        부트로더: boot.ioc 와 CubeMX 가 만든 코드. 직접 쓴 코드는 boot.c, flash_map.c, include\. 공개 키는 pubkey.c
firmware\app\         앱: app.ioc 와 CubeMX 가 만든 코드. 직접 쓴 코드는 User\, FreeRTOS 는 Middlewares\
firmware\nn.c, nn.h     추론 코드
firmware\model.h      학습한 가중치. train.py 가 만든다
firmware\test\        업데이트와 추론 PC 시험
firmware\mcuboot\     MCUboot v2.4.0 중 쓰는 폴더만. `swap_offset.c` 의 조건문 하나를 고쳤다("Local change" 주석)
firmware\tinyusb\     TinyUSB 0.21.0 원본 중 쓰는 폴더만
train\                모델 학습과 대조. 손글씨 폴더는 digits.py 가 읽는다
ui\                   학습과 판별을 하는 화면. start.cmd 로 연다
keys\dev.pem          서명용 개인 키. git 에 올리지 않는다
```

## 준비물

- Windows, STM32CubeIDE 2.1.0(`C:\ST\STM32CubeIDE_2.1.0`). CMake, Ninja, ARM GCC 를 여기 든 것으로 쓴다. 다른 버전이면 `build.py` 의 `IDE` 를 고친다.
- PC 시험용 `gcc`(MinGW)가 PATH 에 있어야 한다.
- 핀, 클럭, 태스크를 바꿀 때만 STM32CubeMX 6.19.0 과 STM32H5 패키지 1.6.0, 확장팩 X-CUBE-FREERTOS 1.6.0. 빌드에는 확장팩이 필요 없다.
- Python. `build.py` 는 imgtool 을, `update.py` 는 pyserial 을 쓴다. 둘 다 아래처럼 `.venv` 에 설치한다.

```powershell
python -m venv .venv
.venv\Scripts\python -m pip install -r requirements.txt
```

## 서명 키 만들기

저장소에는 개인 키가 없다. 새로 받았으면 키를 만들고, 부트로더에 넣을 공개 키도 바꾼다.

```powershell
mkdir keys
.venv\Scripts\imgtool keygen -k keys\dev.pem -t ecdsa-p256
.venv\Scripts\imgtool getpub -k keys\dev.pem -e lang-c -o firmware\boot\pubkey.c
```

키를 잃어버리거나 바꾸면 부트로더도 ST-Link 로 다시 구워야 한다. 보드의 부트로더는 자기 공개 키와 짝이 맞는 앱만 실행한다.

## 빌드

```powershell
.venv\Scripts\python -I firmware\build.py 0.1.0                  # INT8
.venv\Scripts\python -I firmware\build.py 0.1.0 INT16            # INT16 또는 FLOAT32
```

끝에 `통과` 가 나오면 `firmware\out\` 에 `boot.bin` 과 앱 `app_INT8_signed.bin` 이 있다. 숫자는 앱의 버전이다. 다른 자료형으로 만들었으면 아래 명령의 `INT8` 자리에 그 자료형을 적는다. `nn.c`, `infer.c`, `model.h` 를 고쳤으면 세 자료형을 하나씩 모두 빌드해 본다.

## CubeIDE 에서 열기

`File` → `Import...` → `General` → `Existing Projects into Workspace` 에서 `firmware\app`(앱)과 `firmware\boot`(부트로더) 폴더를 하나씩 가져온다. "Copy projects into workspace" 는 끈다(켜면 폴더 밖의 소스를 찾지 못한다).

- 앱은 Debug 와 Release 둘 다 INT8 이다. 다른 자료형은 `app` 프로젝트 속성의 `C/C++ Build` → `Settings` → `MCU/MPU GCC Compiler` → `Preprocessor` 에서 `INT8` 을 `INT16` 이나 `FLOAT32` 로 바꾼다.
- **CubeIDE 의 Run/Debug 로 굽지 않는다.** 앱은 서명이 없어 다음 리셋부터 부트로더가 띄우지 않고, 부트로더는 `build.py` 의 검사를 거치지 않은 것이다. 보드에 넣을 파일은 둘 다 `build.py` 로 만든다.

## 처음 굽기 (ST-Link)

`STM32_Programmer_CLI` 는 CubeIDE 의 `plugins\*cubeprogrammer*\tools\bin` 에 있다. 굽기 전에 ST-Link 일련번호와 디바이스 ID `0x484` 를 확인한다. 다른 보드가 함께 꽂혀 있을 수 있다. 옵션 바이트는 바꾸지 않는다.

```powershell
STM32_Programmer_CLI -c port=SWD mode=HOTPLUG sn=<ST-Link 일련번호>
STM32_Programmer_CLI -c port=SWD sn=<ST-Link 일련번호> -e [127 248]
STM32_Programmer_CLI -c port=SWD sn=<ST-Link 일련번호> -w firmware\out\boot.bin 0x08000000 -v -w firmware\out\app_INT8_signed.bin 0x08010000 -v -rst
```

둘째 줄은 슬롯 0 끝의 교체 기록과 슬롯 1 을 지운다. 예전 기록이 남아 있으면 MCUboot 가 뜻밖에 앱을 교체하거나 되돌릴 수 있다.

부트로더가 앱으로 넘어가지 못하면 멈추고 LED 로 이유를 보인다. 정상으로 켜지면 세 LED 는 꺼져 있다.

| 켜진 LED | 이유 |
|---|---|
| LED1 | 실행할 앱이 없다. 비어 있거나 서명이 맞지 않는다 |
| LED2 | 앱의 시작 주소가 이상하다. 확정 전 앱이면 60초 뒤 리셋되어 이전 앱으로 돌아간다 |
| LED1, LED2 | MCUboot 의 assert |
| LED3 | 폴트나 HAL 오류 |

## USB 로 업데이트

```powershell
.venv\Scripts\python firmware\update.py                               # 지금 앱의 버전
.venv\Scripts\python firmware\update.py firmware\out\app_INT8_signed.bin   # 보내고, 20초 지켜본 뒤 확정
```

새 앱이 20초 동안 계속 답해야 확정한다. 그 사이에 멈추거나 리셋되면 확정하지 않고, 보드는 이전 앱으로 돌아간다. 확정한 뒤에 멈추는 앱은 되돌아가지 않는다.

`--no-confirm` 을 붙이면 확정하지 않아 60초 뒤 이전 앱으로 돌아간다. 되돌리기를 시험할 때 쓴다.

## 크래시 덤프

앱이 폴트로 죽으면 레지스터와 RAM 을 리셋해도 남는 RAM 에 복사하고 리셋한다. 다시 뜬 앱이 그것을 플래시에 옮기므로 전원을 꺼도 남는다. FreeRTOS 의 assert, 힙 부족, 스택 넘침도 같다. 확정하지 않은 새 앱이 죽으면 이전 앱으로 돌아간 뒤 이전 앱이 저장한다.

```powershell
.venv\Scripts\python firmware\crash.py                 # 받아서 원인을 보여 주고, 보드의 덤프를 지운다
.venv\Scripts\python firmware\crash.py --test fault    # 일부러 죽여 본다: fault, assert, stack, heap
```

- 결과는 `firmware\out\crash\` 에 `.txt`(요약)와 `.core`(gdb 로 여는 파일)로 남는다. gdb 로 여는 명령은 요약 끝에 있다.
- 함수 이름과 줄 번호를 보려면 죽은 앱과 같은 빌드의 ELF 가 있어야 한다. `build.py` 가 빌드할 때마다 `firmware\out\elf\` 에 모아 둔다. 보드에 넣은 앱의 ELF 는 지우지 않는다.
- 덤프는 하나만 남는다. 읽지 않은 덤프가 있으면 그 뒤의 크래시는 저장하지 않는다.
- 요약에는 죽기 직전의 로그 20줄도 들어간다.
- 덤프는 56 KB 까지다. 넘치면 추론 버퍼의 뒷부분이 잘린다. FPU 와 주변장치의 레지스터, `malloc` 이 쓰는 힙은 남기지 않는다.
- 스택이 넘치면 CPU 가 pc 와 lr 을 쓰지 못할 때가 있다. 이때는 호출 경로 대신 스택에 남은 복귀 주소로 함수를 짐작해 보여 준다.
- `--test` 는 확정한 앱에서만 된다.
- 멈추기만 한 앱, `Error_Handler`, 워치독 리셋은 덤프를 남기지 않는다.

## 로그

보드 코드에서 `LOGI`(정보), `LOGW`(주의), `LOGE`(오류)로 한 줄을 남기면 RAM 에 모였다가 PC 로 온다. 쓰는 법은 [log.h](firmware/app/User/log.h) 에 있다.

```c
LOGI("update started: %u B", (unsigned)size);
```

```powershell
.venv\Scripts\python firmware\log.py          # 남아 있는 줄부터 생기는 대로 보여 준다. Ctrl+C 로 끝낸다
.venv\Scripts\python firmware\log.py --once   # 남아 있는 줄만 보여 준다
```

- 보드가 하는 일을 순서대로 따라갈 수 있게 아래를 남긴다.

  | 언제 | 로그 |
  |---|---|
  | 켜질 때 | 버전, 자료형, 확정 여부, 리셋 원인, 크래시 덤프 저장, 태스크마다 시작. 다른 원인으로 리셋해도 `pin` 이 함께 나온다 |
  | USB | 연결, 대기(케이블을 뽑거나 PC 가 잠듦), 깨어남, PC 가 포트를 열고 닫음 |
  | 메시지를 받을 때 | `rx INFO` 처럼 받은 종류. 같은 종류가 이어지면 첫 번째만 |
  | 추론 | 시작, 100장마다, 끝(장수, 걸린 시간, 한 장의 평균 사이클, 큐가 가득 찬 횟수). 그림이 0.5초 넘게 오지 않으면 끝으로 보고, 마지막 결과에서 1초쯤 뒤에 적는다. PC 가 포트를 닫아 버린 결과의 수 |
  | 업데이트 | 시작, 지우기 끝, 받기 끝, 실패한 이유, 확정. 성공하면 리셋하므로 앞의 셋은 사라진다 |
  | 태스크 멈춤 | 5초 넘게 멈춘 태스크의 이름, 다시 돌기 시작한 때 |

- 4 KB 에 줄 길이에 따라 40줄에서 150줄쯤 남는다. 가득 차면 오래된 줄부터 지우고, `log.py` 는 보내기 전에 지워진 줄 수를 알려 준다.
- 리셋하면 사라진다. 폴트나 assert 로 죽었을 때만 크래시 덤프에 남는다.
- 포트는 한 프로그램만 열 수 있다. 다른 도구가 도는 동안의 줄은 그 도구가 끝난 뒤에 본다. 판별이나 학습을 하면서 보려면 아래의 화면을 쓴다.

## 화면으로 학습하고 판별하기

손글씨 폴더를 골라, 그림을 보드로 보내 판별한 숫자를 그림과 나란히 보거나 모델을 학습한다. 그동안 PC 와 보드에서 생긴 일은 오른쪽 로그에 나온다.

### 열기

처음 한 번 패키지를 설치한다.

```powershell
.venv\Scripts\python -m pip install -r requirements.txt -r train\requirements.txt
```

`start.cmd` 를 두 번 클릭하면 브라우저에 화면이 열린다. 쓰는 동안 실행 창을 켜 두고, 끝낼 때는 그 창에서 Ctrl+C 를 누른다. 화면은 이 PC 에서만 열린다.

### 손글씨 폴더

아래 둘 중 하나가 있으면 되고, 둘 다 있어도 된다.

| 형식 | 폴더에 있을 것 |
|---|---|
| MNIST 파일 | `train-images-idx3-ubyte`, `train-labels-idx1-ubyte`, `t10k-images-idx3-ubyte`, `t10k-labels-idx1-ubyte`. `.gz` 도 된다. 받는 법은 아래 "모델 학습과 대조"에 있다 |
| 그림 | `0` ~ `9` 폴더에 든 PNG, JPG, BMP. 폴더 이름이 정답이다. 폴더에 바로 든 그림은 정답이 없어 판별만 한다 |

```
내 손글씨\          <- 이 폴더를 고른다
  0\  a.png  b.jpg
  1\  c.png
  ...
  9\  d.png
```

그림 한 장에는 숫자 하나만 있어야 한다. 바탕은 밝아도 어두워도 되지만 고른 것이 좋다. 그림자나 얼룩이 있으면 글씨를 잘못 자를 수 있다.

### 판별하기

![손글씨 100장을 판별한 화면. 그림마다 보드가 답한 숫자가 옆에 있다](ui/judge.png)

*화면의 손글씨는 [kensanata/numbers](https://github.com/kensanata/numbers)(CC0)에서 고른 100장이다.*

1. 보드를 USB 로 꽂는다. 오른쪽 위에 보드에 든 앱의 자료형과 버전이 나온다.
2. **폴더 선택**으로 폴더를 고른다. 고른 폴더는 다음에 열 때도 그대로다. 폴더 줄에 그림 장수가 나온다.
3. **판별** 을 누르고 그림과 장수를 고른 뒤 **판별 시작**을 누른다. 결과는 보드가 답하는 대로 늘어난다.
4. 왼쪽 그림은 보드로 보낸 28x28 그림이고, 오른쪽 큰 숫자가 보드의 답이다. 틀리면 빨간 칸에 정답이 함께 나온다.
5. **틀림**을 누르면 틀린 그림만 모아 본다. 정답이 없는 그림은 맞음과 틀림에 세지 않는다.

### 학습하기

![학습이 끝난 화면. 자료형별 정답률과 다음에 할 명령이 나온다](ui/train.png)

1. 폴더를 고르고 **학습** 을 누른 뒤 **학습 시작**을 누른다. 한 번 더 확인하고 시작한다.
2. 그 폴더의 그림으로 처음부터 다시 학습해 `firmware\model.h` 를 새로 쓴다. 도중에 실패하면 `model.h` 는 그대로다. MNIST 전체로 30초쯤 걸린다(PC 에 따라 다르다).
3. 끝나면 자료형별 정답률이 나온다. 보드의 모델은 아직 그대로다. 로그 칸의 **포트 놓기**를 누른 뒤, 화면에 나온 두 명령으로 펌웨어를 빌드하고 업데이트해야 바뀐다.

- 그림으로 학습하려면 숫자마다 10장 이상 있어야 한다. 10장에 1장은 시험용으로 뺀다.
- 그림이 적으면 정답률이 떨어진다. MNIST 파일을 같은 폴더에 두면 합쳐서 학습한다.

### 로그 보기

오른쪽 칸에 PC 와 보드의 로그가 받은 순서대로 함께 나온다. 창이 좁으면 맨 아래에 나온다.

- **PC**: 고른 폴더와 장수, 보드 연결과 포트, 판별(그림 읽기, 보내기 시작, 100장마다, 결과와 걸린 시간), 학습하는 동안의 출력, 오류.
- **보드**: 보드가 보낸 줄 그대로다. `[켜진 뒤 지난 초] 단계 글` 이고, 상태도 `ST_8` 처럼 번호로 나온다(이름은 `log.py` 가 보여 준다). 연결하면 보드에 남아 있던 줄부터 나온다.
- 주의는 갈색, 오류는 붉은색이다. 위의 **전체**, **PC**, **보드**로 거른다. 마지막 2,000줄까지 남고, 실행 창을 닫으면 사라진다.
- 로그를 받느라 화면이 보드의 포트를 계속 열어 둔다. `update.py`, `log.py`, `crash.py`, `check_board.py` 를 쓰려면 먼저 **포트 놓기**를 누르고, 다 쓴 뒤 **다시 연결**을 누른다. 놓은 채로 판별하면 그동안만 연다.
- 화면을 연 탭을 모두 닫으면 2초쯤 뒤 포트를 저절로 놓고, 다시 열면 연결한다. 실행 창은 그대로 남으므로 거기 적힌 주소로 다시 열 수 있다.

### 안 될 때

| 화면에 나온 것 | 할 일 |
|---|---|
| 보드 연결 안 됨 | 이유는 로그에 있다. 케이블을 확인하고 `log.py` 처럼 보드의 포트를 쓰는 프로그램을 닫는다. 1초마다 저절로 다시 연결한다 |
| 다른 도구에서 `could not open port` | 이 화면이 포트를 쓰고 있다. **포트 놓기**를 누르거나 탭을 닫는다 |
| 이 폴더에 손글씨가 없습니다 | `0` ~ `9` 폴더가 바로 들어 있는 폴더를 골랐는지 본다 |
| 학습할 그림이 없는 숫자가 있습니다 | 나온 숫자의 폴더에 그림을 넣는다 |
| 실행 창과 연결이 끊겼습니다 | `start.cmd` 를 다시 실행한다. 주소가 바뀌므로 새로 열린 화면을 쓴다 |

## 모델 학습과 대조

저장소에는 학습한 가중치(`firmware\model.h`)만 있고, 그림과 대조용 기준값은 없다. 펌웨어를 빌드하고 쓰는 데는 필요 없다. 대조하거나 다시 학습하려면 먼저 그림을 받는다.

```powershell
.venv\Scripts\python -m pip install -r train\requirements.txt
mkdir train\data
foreach ($f in 'train-images-idx3', 'train-labels-idx1', 't10k-images-idx3', 't10k-labels-idx1') { curl.exe -fo "train\data\$f-ubyte.gz" "https://ossci-datasets.s3.amazonaws.com/mnist/$f-ubyte.gz" }
```

```powershell
.venv\Scripts\python -I train\train.py            # 학습. model.h 와 기준값(train\out\ref.npz)을 새로 쓴다. 다른 폴더로 하려면 뒤에 적는다
.venv\Scripts\python -I train\check.py            # PC 에서 세 자료형을 시험 그림 10,000장으로 대조
.venv\Scripts\python train\check_board.py INT8    # 보드에 든 앱을 같은 그림으로 대조
.venv\Scripts\python firmware\test\check_queue.py   # 보드의 요청 큐 시험: 미리 보내기, 도중에 포트 닫기
.venv\Scripts\python -B train\test_digits.py        # 폴더 읽기와 그림 변환 시험
.venv\Scripts\python -B ui\test_ui.py               # 화면 서버를 가짜 보드로 시험
```

다시 학습하면 `model.h` 가 저장소의 것과 달라질 수 있다. 대조는 방금 학습한 모델과 한다.

## PC 와 보드의 통신

메시지마다 종류(1바이트), 길이(2바이트, 리틀엔디언), 값이 차례로 온다(TLV). 종류마다 값에 무엇이 드는지는 [msg.h](firmware/app/User/msg.h) 에 있다.

```
PC -> 보드   01 0000                         지금 앱은?
보드 -> PC   81 0700  00 00 09 0000 01 01    OK, 0.9.0, 확정, INT8
```

- 답의 종류는 요청에 `0x80` 을 더한 것이고, 답의 값은 상태로 시작한다(0 이 OK). 추론 결과(`0x86`)와 로그(`0x8B`)는 답이 아니라 생기는 대로 온다. 로그는 요청한 연결에만 보낸다.
- 모르는 종류는 길이만큼 건너뛴다. 새 항목은 값의 끝에 더한다.
- 0.8.1 까지의 앱은 글자 명령을 쓴다. `update.py` 는 두 방식을 모두 알아 서로 오갈 수 있고, 나머지 도구는 옛 앱이면 알려 주고 멈춘다.

## 태스크

| 태스크 | 우선순위 | 파일 | 하는 일 |
|---|---|---|---|
| `usbTask` | High | `usb.c`, `update.c`, `infer.c`, `log.c` | PC 의 메시지를 읽어 요청 큐에 넣고, 결과 큐의 답과 로그를 PC 로 보낸다. 업데이트도 받는다 |
| `ledTask` | Normal | `led.c` | D4 를 0.5초마다 바꾼다 |
| `inferTask` | Low | `infer_task.c` | 요청 큐에서 그림을 꺼내 추론하고, 결과를 결과 큐에 넣는다 |

- `usbTask` 는 USB 인터럽트나 새 결과, 새 로그가 깨울 때까지 잔다. TinyUSB 함수는 이 태스크에서만 부른다.
- 요청은 답을 기다리지 않고 16개까지 미리 보낼 수 있다. 큐가 가득 차면 `BUSY` 로 답하고, PC 는 10 ms 쉬었다 같은 그림을 다시 보낸다(`train\check_board.py`). 큐 길이는 `app.ioc` 에서 바꾸고, 늘리면 `configTOTAL_HEAP_SIZE` 도 요청 하나에 832 B 씩 늘린다. 30개를 넘기면, 답을 읽지 않는 PC 를 기다리다가 앱을 확정한 부팅에서 워치독에 걸릴 수 있다.
- `inferTask` 나 `ledTask` 가 5초 동안 돌지 않으면 `update.py` 가 버전 뒤에 `stalled` 를 보이고, 확정을 거절하고, 워치독을 갱신하지 않는다.
- 스택 넘침, 힙 부족, FreeRTOS 의 assert, 폴트는 크래시 덤프를 남기고 바로 리셋한다. 확정 전 앱이면 이전 앱으로 돌아간다.

## 내 기능 넣기

- 태스크를 더하는 순서:
  1. CubeMX 에서 `app.ioc` 를 열고 `Middleware and Software Packs` 의 `X-CUBE-FREERTOS` 에 태스크를 더한다. `Code Generation Option` 은 `As external` 로 하고 코드를 생성한다. 스택은 워드(4 B) 단위다.
  2. `firmware\app\User\` 에 파일을 만들어 태스크 함수를 쓴다. `led.c` 가 가장 짧은 예다.
  3. 멈춤을 감시하려면 `update.h` 의 `ALIVE_COUNT` 앞과 `alive.c` 의 `names` 에 이름을 하나씩 더하고, 태스크에서 5초 안에 한 번씩 `task_alive()` 를 부른다.
  4. 새 파일을 `firmware\app\CMakeLists.txt` 에 적는다. CubeMX 는 `cmake\stm32cubemx\CMakeLists.txt` 를 고치지 않으므로, HAL 드라이버를 새로 쓰면 그 `.c` 도 여기에 적는다.
- 태스크의 스택과 큐는 FreeRTOS 힙 32 KB 에서 나오고, 지금 약 11 KB 가 남는다. 모자라면 켜지자마자 리셋된다.
- `malloc` 과 실수(`%f`)를 찍는 `printf` 계열은 태스크 하나에서만 쓴다. 태스크끼리 막아 주는 잠금이 없다.
- 로그는 어느 태스크에서나 남길 수 있지만 그 태스크의 스택을 수백 바이트 쓴다. 스택이 1 KB 인 `ledTask` 에서 쓰려면 스택을 먼저 늘린다. 인터럽트에서는 쓰지 않는다.
- 인터럽트에서 FreeRTOS 함수를 부르려면 그 인터럽트의 우선순위 숫자를 5 이상으로 둔다.
- PC 와 주고받을 메시지는 `firmware\app\User\msg.h` 와 `firmware\msg.py` 에 같은 번호로 더하고(`build.py` 가 비교한다), `infer.c` 의 `app_command()` 에서 처리한다. 값은 `msg_read()` 로 읽고 `io_send()` 로 보낸다.
- LED 와 버튼은 `main.h` 의 `LED1_Pin`, `BT1_Pin` 같은 이름으로 쓴다. 쓰는 법과 나머지 핀은 [PINMAP.md](PINMAP.md) 에 있다.
- 새 파일은 `firmware\app\CMakeLists.txt` 에 적는다. CubeIDE 는 `User\` 에 넣은 파일을 알아서 빌드하고, `app` 폴더 밖의 파일은 프로젝트의 `shared` 에 링크로 더한다. 부트로더도 같은 관계지만, `firmware\boot\CMakeLists.txt` 는 CubeMX 가 만든 파일(`Core`, `Drivers`)을 폴더째로 읽으므로 그것은 적지 않아도 된다. 설정을 바꾸면 양쪽에 모두 적는다. CubeMX 가 만든 파일은 `USER CODE` 구역만 고친다.
- 제품으로 쓸 때는 `usb.c` 의 USB 번호 `CAFE:4001` 을 자기 번호로 바꾼다. 시험용 번호다. `update.py` 의 번호도 함께 바꾼다.

## 알아 둘 한계

- 버전 응답과 확정은 되는데 이미지를 받는 부분만 고장 난 앱은 확정된다. 이때는 ST-Link 가 필요하다.
- 칩의 읽기·쓰기 보호는 켜지 않았다. ST-Link 를 꽂을 수 있으면 부트로더도 바꿀 수 있다.

## 라이선스

직접 쓴 코드와 학습한 가중치(`model.h`)는 MIT 다([LICENSE](LICENSE)). 함께 넣은 다른 코드는 MIT 가 아니라 각자의 라이선스를 따른다.

| 경로 | 라이선스 |
|---|---|
| `firmware\mcuboot\` | Apache-2.0 |
| `firmware\mcuboot\ext\tinycrypt\` | BSD(폴더의 `LICENSE` 와 파일 머리말) |
| `firmware\tinyusb\` | MIT, Copyright (c) 2012-2026 hathach |
| `firmware\app\Drivers\CMSIS\`, `firmware\boot\Drivers\CMSIS\` | Apache-2.0 |
| `firmware\app\Drivers\STM32H5xx_HAL_Driver\`, `firmware\boot\Drivers\STM32H5xx_HAL_Driver\` | BSD-3-Clause |
| `firmware\app\Middlewares\Third_Party\FreeRTOS\`, `firmware\app\Core\Inc\FreeRTOSConfig.h` | MIT, Copyright (C) Amazon.com, Inc. |
| `firmware\app\Middlewares\Third_Party\FreeRTOS\Source\CMSIS_RTOS_V2\`, `firmware\app\Middlewares\Third_Party\CMSIS\` | Apache-2.0 |
| CubeMX 가 만든 나머지 `Core\`, 링커 스크립트, 시작 코드 | STMicroelectronics. 파일 머리말의 조건 |
