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

옵션: `--objects A,B` · `--collections A,B` · `--pivot object|feet|center` · `--forward=-Y|+Y` · `--scale <f>` · `--oneshot A,B` · `--actions A,B` (이 액션만 쿠킹, 기본은 전부) · `--palette-texture <png>`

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
`Assets/Player/kaname-madoka/author_locomotion.py`가 IK 컨트롤(`IK.Body`, `IK.Foot.*`, `IK.Hand.*` 등)에 절차적으로 키를 넣어 만듭니다.
Blender에서 `Madoka.blend`를 연 뒤 이 스크립트를 실행하고 저장하면 다시 생성됩니다. 이동 속도는 서버와 클라이언트가 공유하는 `game::MovementTuning::kMoveSpeed`(현재 6 m/s) 하나이고, `M_Run`은 딛고 있는 발이 정확히 이 속도로 뒤로 밀리도록 만들어집니다. 속도를 바꾸면 스크립트의 `RUN_SPEED`도 맞춰 다시 실행해야 발이 미끄러지지 않습니다.

던전 출구 계단을 오르는 `M_StairClimb`은 `Assets/Player/kaname-madoka/author_climb.py`가 만듭니다(헤드리스 실행 시 저장까지 함:
`blender -b --factory-startup Tools/Soulgem/Assets/Player/kaname-madoka/source/Madoka.blend --python Tools/Soulgem/Assets/Player/kaname-madoka/author_climb.py`).
`Upstair.blend`의 계단 치수(단 높이 0.3 m, 너비 0.4 m)에 맞춰 반 주기에 정확히 한 단을 오르고, 앞발은 다음 단, 뒷발은 아랫단에 놓입니다.
게임은 이 클립이 만들어진 속도(`game::StairClimbTuning::kClimbSpeed`, 약 0.87 m/s)로 Madoka를 계단 위로 옮기므로(`Common/Game/StairClimb.h`),
계단 치수나 `CLIMB_FRAMES`를 바꾸면 두 쪽을 함께 고쳐야 합니다.

## 두 번째 플레이어: Sayaka (`Assets/Player/sayaka-miki`)
원본은 Sketchfab glTF `sayaka-miki/source/sayaka_miki.glb`("Sayaka Miki - 3D Model", idgeyoga, **CC-BY-4.0** — 배포 시 크레딧 표기 필요)이고,
`author_import.py`가 이것을 쿠커용 `source/Sayaka.blend`로 변환합니다(.glb가 원본, .blend는 언제든 다시 생성 가능).
```
blender -b --factory-startup --python Tools/Soulgem/Assets/Player/sayaka-miki/author_import.py
blender -b --factory-startup --python-exit-code 1 --python Tools/Soulgem/Assets/Player/sayaka-miki/verify_import.py
```
이 export에는 그대로 쿠킹할 수 없는 문제가 세 가지 있어 스크립트가 고칩니다.
- **모든 클립 0번 프레임의 bind 리셋 키**: 실제 첫 포즈는 0.96프레임(1/25초)이라 그 앞의 키를 지우고 0부터 시작하게 당깁니다.
- **두 개의 레스트 포즈**: 스킨의 bind(IBM, T-포즈)와 노드 TRS(달리기 한 프레임)가 엉덩이에서 ~1000 유닛 어긋나고, 임포터는 그 차이를
  키 없는 정적 포즈 값으로 숨겨 둡니다. 위치 오프셋은 레스트 포즈로 옮기고(bind가 바닥에 섬), 회전은 모든 클립에 상수 키로 넣습니다.
  노드 레스트로 가져오면 메시를 한 번 스키닝한 뒤 다시 바인딩해 다중 본 정점(~3%)이 어긋나므로 쓰지 않습니다.
- **중첩된 FBX 단위 스케일**(빈 오브젝트 체인의 ×0.01, ×100): 쿠커는 스케일 없는 아마추어가 필요하므로 체인을 지우고 변환을 리그에 적용, 위치 키도 같은 비율로 조정합니다.

크기는 `S_Idle`로 서 있을 때 1.70 m, 발 중심이 원점이므로 `--pivot object --forward=-Y`(스케일 1)로 쿠킹합니다.
`verify_import.py`는 41개 클립 × 5포즈의 변형된 정점을 임포터 원본과 비교해 리그 재구성이 결과를 바꾸지 않았음을 확인합니다(키의 0.002% 이내).
본 59개, 클립 41개(`S_Idle`, `S_Walk`, `S_Dash`, `S_Attack01~05`, `S_Guard`, `S_Damage` …, 모두 제자리 동작), 뒤집힌 삼각형 0개(strict 통과).
재질 3개는 원래 텍스처 아틀라스(`sayaka-miki/textures/`)라 지금은 텍스처 평균색 한 가지씩만 나옵니다(런타임 텍스처 지원 전까지).

### Sayaka의 사브르 (`Assets/sabre`)
`sabre/author_sabre.py`가 헤드리스 Blender로 `sabre/source/Sabre.blend`(오브젝트 `Sabre` 하나)를 만듭니다. Sayaka.blend와 분리된 소품이라
Bow처럼 따로 쿠킹해(`--objects Sabre --pivot object --forward=-Y`) 손 소켓 본에 붙일 예정입니다(아직 CMake·엔진 연결 전).
원점은 칼을 쥐는 손 위치(가드에서 `HAND_GAP` 0.055 m 아래), 칼날은 +Z, 날은 -Y(엔진 +Z), 너클 보우는 날 쪽입니다.

| 부위 | 내용 |
|---|---|
| 칼날 | 0.78 m 외날, 등 쪽으로 6.5° 휨, 둥글게 올라가는 칼끝. 등~능선(시노기) 면은 짙은 강철, 능선~날 경사면은 밝은 강철 |
| 룬 | 가드 쪽 29% 구간, 양면에 청록 발광 글자 `CHCOCI` + 어두운 청록 발광 바탕. 각 면에서 왼쪽→오른쪽으로 읽힘 |
| 손잡이 | 금색 칼받이 + 렌즈형 가드, 등 쪽 가시(칼끝 쪽으로 기울어짐), 폼멜 쪽으로 휘는 뿔, 검은 타원 그립(0.30 m), 폼멜로 갈수록 벌어졌다가 꺾여 들어가는 금색 너클 보우, 금색 폼멜 |

모든 파트가 닫힌 입체라 strict 검사를 통과합니다(뒤집힌 삼각형 0개). 재질 6개(룬 2개는 Emission → 발광).
```
blender -b --factory-startup --python Tools/Soulgem/Assets/sabre/author_sabre.py -- --out Tools/Soulgem/Assets/sabre/source/Sabre.blend [--preview <png>]
```

## 활과 화살 (Frost Archer)
`Assets/bow/source/Bow.blend`는 Madoka와 분리된 소품 파일입니다. `Assets/bow/author_bow_model.py`가 활(`Bow`)과 화살(`Arrow`)을
미터 단위로 생성하고, CMake가 `--objects`로 각각 `Bow.sgm`, `Arrow.sgm`으로 쿠킹합니다. 게임에서는 Madoka의 소켓 본
(`Socket.Bow`, `Socket.Nock`)에 붙입니다. 소켓과 활 클립(`M_BowDraw`, `M_BowHold`, `M_BowRelease`)은
`Assets/Player/kaname-madoka/author_bow.py`가 만들고, 일회성 클립은 `--oneshot M_BowDraw,M_BowRelease`로 쿠킹합니다.
v2.1부터 본마다 `bindHead`(엔진 공간 bind 자세의 머리 위치)를 기록하므로, 소켓에 붙는 강체를 bind 자세 기준으로 배치할 수 있습니다.

## 보스: Walpurgis (`Assets/walp`)
`walp/source/walpurgis night.blend`는 재질 하나에 손으로 칠한 단색 텍스처(`walp/textures/walpurgis night.png`)를 쓰는 모델입니다.
런타임에는 아직 텍스처가 없으므로 `--palette-texture`가 쿠킹 시점에 텍스처를 팔레트로 줄이고(안티앨리어싱 경계색은 두 페인트 색을 잇는 선분 위에 있으므로 제외),
삼각형마다 UV 중심 + 꼭짓점 쪽 3점을 샘플링해 다수결로 색을 정한 뒤, 색마다 서브메시(`walpurgis night#k`) 하나로 묶습니다. 결과는 8색입니다.
톱니바퀴(`gear`)는 따로 쿠킹해(`WalpurgisGear.sgm`) 클라이언트가 수직축으로 돌리고, 몸체(`body`, `kain`)는 `WalpurgisBody.sgm`입니다.
둘 다 `--pivot object`로 Blender 원점을 공유하므로 배치 행렬 하나로 맞물립니다. `--scale 1.2`(약 10.4 m)는
`Common/Game/EnemyArchetype.h`의 Walpurgis 캡슐(반지름 3.2 m, 높이 10.4 m)과 맞춰져 있으니, 하나를 바꾸면 다른 쪽도 맞춰야 합니다.
※ 원본 몸체 메시에 뒤집힌 삼각형이 4개 있어 strict 검사(`SoulgemCookedWalpurgisGear`)는 톱니바퀴에만 겁니다.

### 보스 레이저 이펙트 (`Assets/fx/source/WalpLaser.blend`)
`Assets/fx/author_walp_laser.py`가 헤드리스 Blender로 생성합니다(Walpurgis 모델은 건드리지 않음). 네 파트를 따로 쿠킹합니다:
`LaserCharge`(스커트 테두리에 모이는 가시 오브), `LaserMarker`(지면 조준 링), `LaserBeam`(흰-파랑 코어 + 꼬인 파란 날개 기둥),
`LaserImpact`(착탄 스플래시 + 얼음 파편 왕관), `LaserWeakPoint`(발사 후 2초간 드러나는 빨간 약점 오브: 붉은 코어 + 진홍 껍질 조각 + 표적 고리). 모두 단위 크기(반지름 1, 빔 길이 1)로 만들고, 엔진(`WalpLaserEffects`)이
`Common/Game/BossLaser.h`의 발사 지점·빔 반지름에 맞춰 늘립니다. 전부 닫힌 입체라 strict 검사(`SoulgemCookedWalpLaser*`)를 겁니다.
```
blender -b --factory-startup --python Tools/Soulgem/Assets/fx/author_walp_laser.py -- --out Tools/Soulgem/Assets/fx/source/WalpLaser.blend
```

### Monster2 원거리 공격 (`Assets/fx/source/EnemyBolt.blend`)
`Assets/fx/author_enemy_bolt.py`가 만드는 노란 공 하나(`EnemyBolt`)입니다. 흰빛이 도는 노란 코어(반지름 0.6) + 짧은 호박색 가시 코로나 +
금색 적도 고리로 되어 있고, 단위 크기(가시 끝 반지름 1)로 만듭니다. 엔진(`EnemyBoltEffects`)은 코어를 `Common/Game/EnemyBolt.h`의
판정 반지름(`kRadius`)에 맞추고, 날아가는 동안 굴립니다. 닫힌 입체라 strict 검사(`SoulgemCookedEnemyBolt`)를 겁니다.
```
blender -b --factory-startup --python Tools/Soulgem/Assets/fx/author_enemy_bolt.py -- --out Tools/Soulgem/Assets/fx/source/EnemyBolt.blend
```

### 던전 퍼즐 소품: 토치, 계단, 차원문 (`Assets/dungeon`)
`author_torch.py` → `dungeon/source/Torch.blend`, `author_upstair.py` → `dungeon/source/Upstair.blend`,
`author_portal.py` → `dungeon/source/Portal.blend`. 상태에 따라 보이거나 색이 바뀌므로
맵 메시에 굽지 않고 파트별로 따로 쿠킹해 엔진(`Client/src/Gameplay/DungeonProps`)이 배치합니다. 모두 닫힌 입체라 strict 검사(`SoulgemCooked<파트>`)를 겁니다.

| 파트 | 내용 |
|---|---|
| `TorchStand` | 계단식 석재 받침 + 서리 결정, 얼음 룬 띠를 두른 팔각 기둥, 차가운 숯이 담긴 검은 철제 화로와 발톱 4개 (Principled) |
| `TorchFlame` | 파란 불꽃: 흰-파랑 코어 + 청록/심청 혀 7개 + 떠오르는 불꽃 조각 (발광). 원점 = 불꽃 바닥, 받침 위 `TorchTuning::kFlameBaseHeight`(1.30 m) |
| `Upstair` | 석재 계단 8단(단높이 0.3, 너비 3 m) + 디딤판, 경사 측벽, 서리 결정 기둥머리 |
| `UpstairGlow` | 계단 앞 연두색 출구 패드(셰브론 3개) (발광, 봉인 중 어둡게 → 해금 후 맥동) |
| `UpstairSeal` | 계단 입구를 막는 얼음 창살 + 가로띠 + 짙은 파랑 자물쇠 결정 (발광, 해금 시 번쩍이며 바닥으로 가라앉음) |
| `PortalFrame` | 차원문 틀: 석재 기둥 2개(개구부 2.2 m × 1.9 m, 깊이 0.45 m) + 짙은 상인방 + 서리 결정 쐐기돌 (Principled) |
| `PortalVeil` | 개구부를 채운 연두색 베일: 짙은 판 + 양면 밝은 패널 (발광). 계단 위에서는 패드와 같이 어둡게 → 맥동, 맵 차원문은 늘 맥동하고 걸어 나올 때 번쩍임 |

차원문은 예전 `Upstair` 상단 참의 아치 문을 떼어낸 독립 asset입니다. 같은 문이 두 곳에 섭니다: 계단 참 뒤쪽(`game::kStairPortalOffset`,
Madoka가 오르며 들어가는 문)과 Test 맵 스폰 5 m 뒤(`MapDefinition::portals`, `Common/Game/Portal.h`). 맵에 들어오면(게임 시작 포함)
클라이언트 `MapTransitionCutscene`이 암전이 밝아지는 동안 그 문에서 걸어 나오는 컷신을 재생합니다(레터박스, 정면 카메라 → 뒤로 회전 후 조작 복귀).
기둥 두 개는 맵 벽(`PortalPillars`)이라 서버·클라 모두 통과할 수 없고, 개구부로만 드나듭니다. `= PortalTuning` 숫자는 `Portal.h`와 함께 바꿔야 합니다.

화살이 토치에 닿으면 불이 붙는 판정은 `Common/Game/TorchPuzzle.h`(서버·클라 공용)이고, 서버는 `S2C_TorchLit`으로 결과와 전체 점화 마스크를 보냅니다.
배치(토치 위치, 계단 위치·방향·출구 패드)와 충돌 상자는 `Maps/DungeonTest2/author_rooms.py`가 레이아웃 헤더로 같이 생성합니다.
`= TorchTuning`, `= author_rooms` 표시가 붙은 숫자는 두 곳에 있으니 함께 바꿔야 합니다.
```
blender -b --factory-startup --python Tools/Soulgem/Assets/dungeon/author_torch.py -- --out Tools/Soulgem/Assets/dungeon/source/Torch.blend
blender -b --factory-startup --python Tools/Soulgem/Assets/dungeon/author_upstair.py -- --out Tools/Soulgem/Assets/dungeon/source/Upstair.blend
blender -b --factory-startup --python Tools/Soulgem/Assets/dungeon/author_portal.py -- --out Tools/Soulgem/Assets/dungeon/source/Portal.blend
```

## 몬스터: Monster1 (`Assets/monster1`)
`monster1/author_monster1.py`가 헤드리스 Blender로 `monster1/source/Monster1.blend`를 생성합니다. 종이 오림 스타일의 사역마로,
붉은 점박이 몸통, 파란 과녁 얼굴, 십자 간호모, 청록 날개, 황토색 다리를 갖습니다. 모든 파트는 닫힌 입체라 strict 검사(`SoulgemCookedMonster1`)를 겁니다.
본 9개(`Root`, `Body`, `Cap`, `Wing.L/R`, `Arm.L/R`, `Leg.L/R`)에 파트별 강체 스키닝을 쓰고, 클립은 `M1_Idle`(1.6초)과 `M1_Walk`(0.53초, 제자리 걸음)입니다.
`--pivot feet --forward=-Y`로 쿠킹하고, 크기는 Grunt 캡슐(반지름 0.45 m, 높이 1.6 m)에 맞췄습니다. 클라이언트에서는 Grunt가 이 모델로 그려지고,
`EnemyAnimations`가 적마다 이동 속도를 보고 Idle/Walk를 고릅니다.

원거리형 **Monster2**(`monster2/source/Monster2.blend`, Ranged)는 같은 스크립트의 `--variant 2`로 만듭니다. 형태·리그·동작은 같고
과녁의 파란 링이 노란색, 몸통(탬버린)이 초록색이며, 재질과 클립 이름만 `M2_` 접두어(`M2_Idle`, `M2_Walk`)를 씁니다.
```
blender -b --factory-startup --python Tools/Soulgem/Assets/monster1/author_monster1.py -- --out Tools/Soulgem/Assets/monster1/source/Monster1.blend
blender -b --factory-startup --python Tools/Soulgem/Assets/monster1/author_monster1.py -- --out Tools/Soulgem/Assets/monster2/source/Monster2.blend --variant 2
```

## 맵 (`Assets/Maps/<이름>`)
맵마다 폴더 하나: `Maps/<이름>/source/<이름>.blend` → `assets/<이름>.sgm`. 게임 쪽 데이터(적 스폰 표, 벽, 방)는
`Common/Game/Map.h`의 `game::MapId` 표에 있고 서버와 클라이언트가 같이 읽습니다. 렌더용 파일 이름은 `main.cpp`의 `kMapAssets`.

| 맵 | 내용 |
|---|---|
| `Test` | 기존 폐허 도시 아레나(구 `map-ruined-city/RuinedCity.blend`). 적 6 + Walpurgis 보스, 벽 없음. 기본 시작 맵 |
| `DungeonTest2` | `Test` 복제본 + T자로 붙은 밀폐된 방 4개(`DT_Rooms` 컬렉션), 적 없음. 가운데 `Start`(원점, 남쪽 벽에 출구 계단 → `Test`), 위·왼쪽·오른쪽 `North`/`West`/`East`에 퍼즐 토치 하나씩. 벽은 이동과 화살을 모두 막음 |

게임 중 숫자키 `1` = Test, `2` = DungeonTest2.

`DungeonTest2`의 방은 `Maps/DungeonTest2/author_rooms.py`가 만듭니다. 이 스크립트가 레이아웃의 유일한 원본으로,
`DungeonTest2.blend`의 `DT_Rooms`와 충돌용 C++ 표 `Common/include/Common/Game/Maps/DungeonTest2Layout.h`를 같은 숫자로 함께 생성합니다.
방을 바꾸려면 스크립트 상단 숫자를 고치고 다시 실행하세요(생성된 헤더는 직접 고치지 않음):
```
blender -b --factory-startup Maps/DungeonTest2/source/DungeonTest2.blend --python Maps/DungeonTest2/author_rooms.py
```
방은 `CELL`(14 m) 격자 위에 놓이고(`ROOMS` 표: 이름, 칸, 바닥색, 토치 여부), 두 방이 맞닿은 벽에는 `DOOR_WIDTH`(3 m) 문이
자동으로 뚫리며 바깥 벽은 막힙니다. 끝에 `-- --preview <png>`를 붙이면 토치·계단·시작 위치까지 그린 위에서 본 평면도를 렌더합니다.
