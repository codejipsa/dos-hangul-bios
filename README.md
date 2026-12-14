# HANBIOS - Hangul screen for DOS

[English](#english) | [한국어](#한국어)

---

## English

HANBIOS is a small resident (TSR) program that lets plain DOS show Korean
(Hangul) text. Load it once, and programs that print KS X 1001 (EUC-KR,
"wansung") text show real Hangul instead of broken symbols.

It also has a Korean keyboard: press **Shift+Space** to switch between
Hangul and English, and type with the standard 2-set (dubeolsik) layout.

It was made to bring back the Korean screens of old DOS programs. It was
tested with the classic file manager **MDIR III 3.10** (menus, status lines,
shareware notice and F12 menu all show in Korean) and with the mTCP Telnet
client, chatting in Korean on a BBS.

### How it works

- Programs keep writing to the text screen at `B800` as usual.
- The VGA card is really in 640x480 graphics mode (mode 12h). The `B800`
  window still works as text memory, and the picture is shown from another
  part of video memory, 400 lines tall (25 rows of 16 pixels).
- A timer hook redraws rows that changed: two-byte Hangul with a 16x16 font,
  everything else with the VGA ROM 8x16 font.
- INT 10h text functions (cursor, scroll, write character, TTY, string) are
  done by HANBIOS itself.
- Some old programs set VGA registers directly as if the card were in text
  mode. HANBIOS checks the registers on every timer tick and puts them back.
- Korean DOS programs draw box lines with the low control codes
  (`01`-`06`, `10`, `15`-`17`, `19`). HANBIOS draws those as lines.
- Fonts loaded with INT 10h AX=1100h/1110h are taken into its own font.
- Korean input hooks INT 16h. Letters are put together into syllables
  (dubeolsik), and each finished syllable goes to the program as two
  KS X 1001 bytes. The syllable being typed is shown with reversed colors at
  the cursor, and a small `한` mark at the bottom right means Hangul mode.
  Backspace takes back one letter of the syllable being typed.

### Use

Copy `bin/HANBIOS.EXE` and `bin/HANFONT.BIN` to the same folder, then:

```
HANBIOS
```

You will see `한글 바이오스 켜짐! (HANBIOS)`. Press **Shift+Space** to type
Hangul. For example `dkssudgktpdy` gives `안녕하세요`. Run it once per boot (it can go in
`AUTOEXEC.BAT` / `FDAUTO.BAT`). To unload it, reboot.

For MDIR III, set **한글코드 (Hangul code)** to **완성형 (wansung)** in MSET.

### Limits

- VGA only, 80x25 text only.
- Shows KS X 1001 wansung (2,350 Hangul syllables and symbol rows A1-AC).
  Johab is not supported.
- Only syllables in the 2,350 set can be typed (others show a mark).
- The Korean 한/영 key is not used; use Shift+Space.
- English programs that draw boxes with line characters (for example DOOM
  SETUP) show broken Hangul, just like Hangul DOS did. Run `HANBIOS E` to
  switch to an English screen and `HANBIOS H` to go back (the old `ENG` and
  `HAN` commands).
- Programs that switch the card themselves (for example DOOM) can leave a
  broken screen on start or exit. Run `HANBIOS OFF` before them to let
  HANBIOS rest, and `HANBIOS ON` after them to get Hangul back. A batch file:

  ```
  @ECHO OFF
  C:\HANBIOS OFF
  CD \DOOMS
  DOOM.EXE %1 %2 %3
  CD \
  PAUSE
  C:\HANBIOS ON
  ```
- Uses about 140 KB of conventional memory (mostly the font).
- Tested on FreeDOS 1.4 in VMware Workstation. Real hardware is not tested yet.

### Build

1. Install [Open Watcom 2.0](https://github.com/open-watcom/open-watcom-v2).
2. `set WATCOM=C:\WATCOM` (your install folder)
3. Run `src\BUILD.BAT`. The result is `src\HANBIOS.EXE`.

### The font

`dosfont/HANFONT.BIN` is made from [GNU Unifont](https://unifoundry.com/unifont/)
by `dosfont/mkfont.py`:

```
python mkfont.py unifont-18.0.02.hex.gz .
```

Layout: KS X 1001 rows A1-AC (symbols) then B0-C8 (2,350 Hangul syllables),
94 characters per row, 32 bytes (16x16) per character, 111,296 bytes total.
`bin/HANFONT.BIN` is the same file.

### License

- **Code by codejipsa** (`src/*`, `dosfont/mkfont.py`): Apache License 2.0
  (see `LICENSE`).
- **Font data** (`HANFONT.BIN`) from GNU Unifont: GNU GPL v2 or later with
  the GNU font embedding exception, or SIL Open Font License 1.1.

MDIR is not included. It is shareware by its own authors.

---

## 한국어

HANBIOS는 도스에서 한글이 보이게 해 주는 작은 상주 프로그램입니다.
한 번 띄워 두면, 완성형(KS X 1001) 한글을 출력하는 도스 프로그램이
깨진 기호 대신 진짜 한글로 나옵니다.

한글 입력도 됩니다. **Shift+Space**로 한/영을 바꾸고, 두벌식 자판으로 칩니다.

옛날 도스 프로그램의 한글 화면을 다시 보려고 만들었습니다.
그 시절 국민 탐색기 **MDIR III 3.10**으로 시험했고(메뉴, 상태줄,
셰어웨어 안내창, F12 메뉴까지 모두 한글), mTCP 텔넷으로 PC통신 대화실에
접속해서 한글로 채팅도 해 봤습니다.

### 어떻게 돌아가나요

- 프로그램은 평소처럼 글자 화면(`B800`)에 글자를 씁니다.
- 실제 VGA 카드는 640x480 그림 모드(12h)로 바꿔 두고, 글자 화면 메모리를
  읽어서 한 줄씩 다시 그립니다. 한글은 16x16 글꼴, 나머지는 VGA 롬의
  8x16 글꼴로 그립니다.
- 커서, 스크롤, 글자 쓰기 같은 INT 10h 글자 기능은 HANBIOS가 직접 처리합니다.
- 옛 프로그램 중에는 VGA 레지스터를 직접 건드리는 것이 있습니다.
  HANBIOS는 타이머마다 확인해서 원래대로 되돌립니다.
- 한글 도스 프로그램은 낮은 제어 코드(`01`~`06`, `10`, `15`~`17`, `19`)로
  선을 그립니다. HANBIOS는 이 글자들을 선 모양으로 그립니다.
- 한글 입력은 INT 16h를 가로채서 합니다. 자모를 두벌식으로 모아 글자를
  만들고, 다 된 글자는 완성형 두 바이트로 프로그램에 넘깁니다. 치는 중인
  글자는 커서 자리에 색을 뒤집어 보여 주고, 한글 모드일 때는 오른쪽 아래에
  `한` 표시가 뜹니다. 백스페이스는 치는 중인 글자를 한 자모씩 지웁니다.

### 쓰는 법

`bin/HANBIOS.EXE`와 `bin/HANFONT.BIN`을 같은 폴더에 두고 실행합니다.

```
HANBIOS
```

`한글 바이오스 켜짐! (HANBIOS)`가 나오면 성공입니다. **Shift+Space**를 누르고
`dkssudgktpdy`를 치면 `안녕하세요`가 나옵니다. 부팅할 때마다
한 번 실행하면 됩니다(`AUTOEXEC.BAT`, `FDAUTO.BAT`에 넣어도 됩니다).
끄려면 재부팅하세요.

MDIR III는 MSET에서 **한글코드**를 **완성형**으로 맞춰 주세요.

### 한계

- VGA, 80x25 글자 화면만 됩니다.
- 완성형(한글 2,350자와 기호 A1~AC 줄)만 됩니다. 조합형은 안 됩니다.
- 완성형 2,350자에 있는 글자만 칠 수 있습니다(없는 글자는 표시만 됩니다).
- 키보드의 한/영 키는 쓰지 않습니다. Shift+Space를 쓰세요.
- 선 문자로 상자를 그리는 영문 프로그램(예: 둠 SETUP)은 그 시절 한글 도스처럼
  테두리가 "괴괴괴"로 보입니다. `HANBIOS E`로 영문 화면, `HANBIOS H`로 한글
  화면으로 돌아옵니다(그 시절 `ENG`, `HAN` 명령).
- 둠처럼 화면 카드를 직접 바꾸는 프로그램은 켜거나 끌 때 화면이 깨질 수
  있습니다. 실행 전에 `HANBIOS OFF`로 쉬게 하고, 끝난 뒤 `HANBIOS ON`으로
  한글 화면을 되찾습니다. 배치 파일 예는 위 영어 설명의 DOOM.BAT과 같습니다.
- 기본 메모리를 약 140KB 씁니다(대부분 글꼴).
- VMware Workstation의 FreeDOS 1.4에서 시험했습니다. 실제 옛날 PC에서는
  아직 시험하지 않았습니다.

### 빌드

1. [Open Watcom 2.0](https://github.com/open-watcom/open-watcom-v2)을 설치합니다.
2. `set WATCOM=C:\WATCOM` (설치한 폴더)
3. `src\BUILD.BAT`를 실행하면 `src\HANBIOS.EXE`가 만들어집니다.

### 라이선스

- **코드집사가 만든 코드**(`src/*`, `dosfont/mkfont.py`): 아파치 라이선스 2.0
  (`LICENSE` 참고)
- **글꼴 데이터**(`HANFONT.BIN`): GNU Unifont에서 만들었습니다. GNU GPL v2
  이상(글꼴 포함 예외 조항) 또는 SIL Open Font License 1.1.

MDIR은 들어 있지 않습니다. MDIR은 원래 만든 분들의 셰어웨어입니다.

실제로 도스에서 돌려 본 모습은 유튜브 [코드집사](https://www.youtube.com/@codejipsa) 쇼츠에 있어요.
