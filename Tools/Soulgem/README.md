# Soulgem (가제) — 오프라인 에셋 쿠커

`.blend`를 엔진이 바로 GPU에 올릴 수 있는 바이너리(`.sgm`, Soulgem Mesh)로 **빌드 시점에** 변환합니다.
런타임은 Blender 포맷을 전혀 모르고, 파일 한 번 읽기 → 검증 → GPU 업로드만 합니다.

```text
Assets/Models/Player.blend
   │  blender -b --factory-startup Player.blend --python cook/soulgem_cook.py -- --out Player.sgm --pivot feet
   ▼
build/vs2026/assets/Player.sgm        (.blend 또는 쿠커 스크립트가 바뀔 때만 다시 쿠킹)
   │  POST_BUILD 복사
   ▼
bin/<Config>/assets/Madoka.sgm  ──▶  soulgem::LoadSgmFile ──▶ UploadMesh (DEFAULT heap)
```

## 구성
| 경로 | 역할 |
|---|---|
| `include/Soulgem/SgmFormat.h` | 바이너리 포맷 정의 v2.1 (헤더 128B, 스키닝 정점 32B, 서브메시 64B, 본 112B + bind 머리 위치, 클립 64B, 16바이트 정렬 섹션) |
| `include/Soulgem/SgmReader.h`, `src/SgmReader.cpp` | 검증 + 제로카피 리더 (오프셋 오버플로, 인덱스 범위, 서브메시 범위 검사) |
| `cook/soulgem_cook.py` | Blender 안에서 실행되는 쿠커 |
| `inspect/main.cpp` | `soulgem-inspect`: 내용 출력 + 삼각형 감김(winding) 검증 |
| `tests/SoulgemTests.cpp` | 손으로 만든 버퍼로 리더 검증 로직 테스트 |

## 쿠커가 하는 일
1. depsgraph를 평가해 모디파이어(Mirror, Bevel 등)를 Blender 화면과 똑같이 적용
2. 삼각형 분할, 코너 노멀 사용 (하드 엣지와 커스텀 노멀 유지)
3. 좌표계 변환: Blender(오른손, +Z 위, -Y 앞) → 엔진(왼손, +Y 위, +Z 앞), 감김 방향 반전
4. (위치, 노멀)이 같은 코너 병합, 재질별 서브메시 묶기, 정점 6만 5천 개 초과 시 u32 인덱스
5. 스키닝: 변형 본(`use_deform`)을 팔레트로 만들고, 정점마다 영향이 큰 본 4개를 골라 가중치를 u8로 양자화(합 255)
6. 클립: 모든 액션을 초당 30프레임으로 굽습니다. 본마다 부모 기준 위치 + 쿼터니언으로 저장하고, 수평 루트 모션은 제거합니다(이동은 게임 코드가 담당)
7. 임시 파일에 쓴 뒤 교체(원자적 쓰기), 원본 `.blend`의 CRC-32 기록

옵션: `--objects A,B` · `--pivot object|feet|center` · `--forward=-Y|+Y` · `--scale <f>`

## CMake에서 에셋 추가
```cmake
soulgem_cook(CLIENT_COOKED_ASSETS
    SOURCE ${PROJECT_SOURCE_DIR}/Assets/Models/Enemy.blend
    NAME Enemy
    OPTIONS --pivot feet --forward=-Y)
```
Blender는 `Program Files/Blender Foundation/Blender *` 중 가장 최신 버전을 자동으로 찾습니다
(`-DSOULGEM_BLENDER=<path>`로 지정 가능). 못 찾으면 쿠킹을 건너뛰고 클라이언트는 정육면체로 대체합니다.

## 검증
```
soulgem-inspect bin/Debug/assets/Madoka.sgm --strict
```
축 변환이 틀리면 화면에서 모델이 뒤집혀 보이기 전에, 여기서 "inverted" 삼각형으로 먼저 잡힙니다.
CTest `SoulgemCookedPlayer`가 실제 쿠킹 결과에 이 검사를 돌립니다.

## 다음 단계 (미구현)
텍스처(UV + SRV/디스크립터 힙), 여러 에셋을 묶는 팩 파일, 블렌딩 트리와 발 미끄럼 보정.
※ `kaname-madoka` 원본 액션(Idle/Run/Walk 등)은 이 아마추어에 없는 컨트롤 본(`BrazoControl_L`, `Cabeza` 등)을 키프레임합니다.
쿠커는 아마추어의 본을 하나도 움직이지 않는 액션을 경고와 함께 건너뜁니다. 실제 클립(`M_Idle`, `M_Walk`, `M_Run`)은
`Assets/kaname-madoka/author_locomotion.py`가 IK 컨트롤(`IK.Body`, `IK.Foot.*`, `IK.Hand.*` 등)에 절차적으로 키를 넣어 만듭니다.
Blender에서 `Madoka.blend`를 연 뒤 이 스크립트를 실행하고 저장하면 다시 생성됩니다. 이동 속도는 서버와 클라이언트가 공유하는 `game::MovementTuning::kMoveSpeed`(현재 6 m/s) 하나이고, `M_Run`은 딛고 있는 발이 정확히 이 속도로 뒤로 밀리도록 만들어집니다. 속도를 바꾸면 스크립트의 `RUN_SPEED`도 맞춰 다시 실행해야 발이 미끄러지지 않습니다.

## 활과 화살 (Frost Archer)
`Assets/bow/source/Bow.blend`는 Madoka와 분리된 소품 파일입니다. `Assets/bow/author_bow_model.py`가 활(`Bow`)과 화살(`Arrow`)을
미터 단위로 생성하고, CMake가 `--objects`로 각각 `Bow.sgm`, `Arrow.sgm`으로 쿠킹합니다. 게임에서는 Madoka의 소켓 본
(`Socket.Bow`, `Socket.Nock`)에 붙입니다. 소켓과 활 클립(`M_BowDraw`, `M_BowHold`, `M_BowRelease`)은
`Assets/kaname-madoka/author_bow.py`가 만들고, 일회성 클립은 `--oneshot M_BowDraw,M_BowRelease`로 쿠킹합니다.
v2.1부터 본마다 `bindHead`(엔진 공간 bind 자세의 머리 위치)를 기록하므로, 소켓에 붙는 강체를 bind 자세 기준으로 배치할 수 있습니다.
