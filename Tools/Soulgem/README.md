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
bin/<Config>/assets/Player.sgm  ──▶  soulgem::LoadSgmFile ──▶ UploadMesh (DEFAULT heap)
```

## 구성
| 경로 | 역할 |
|---|---|
| `include/Soulgem/SgmFormat.h` | 바이너리 포맷 정의 (헤더 96B, 정점 24B, 서브메시 64B, 16바이트 정렬 섹션) |
| `include/Soulgem/SgmReader.h`, `src/SgmReader.cpp` | 검증 + 제로카피 리더 (오프셋 오버플로, 인덱스 범위, 서브메시 범위 검사) |
| `cook/soulgem_cook.py` | Blender 안에서 실행되는 쿠커 |
| `inspect/main.cpp` | `soulgem-inspect`: 내용 출력 + 삼각형 감김(winding) 검증 |
| `tests/SoulgemTests.cpp` | 손으로 만든 버퍼로 리더 검증 로직 테스트 |

## 쿠커가 하는 일
1. depsgraph를 평가해 모디파이어(Mirror, Bevel 등)를 Blender 화면과 똑같이 적용
2. 삼각형 분할, 코너 노멀 사용 (하드 엣지와 커스텀 노멀 유지)
3. 좌표계 변환: Blender(오른손, +Z 위, -Y 앞) → 엔진(왼손, +Y 위, +Z 앞), 감김 방향 반전
4. (위치, 노멀)이 같은 코너 병합, 재질별 서브메시 묶기, 정점 6만 5천 개 초과 시 u32 인덱스
5. 임시 파일에 쓴 뒤 교체(원자적 쓰기), 원본 `.blend`의 CRC-32 기록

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
soulgem-inspect bin/Debug/assets/Player.sgm --strict
```
축 변환이 틀리면 화면에서 모델이 뒤집혀 보이기 전에, 여기서 "inverted" 삼각형으로 먼저 잡힙니다.
CTest `SoulgemCookedPlayer`가 실제 쿠킹 결과에 이 검사를 돌립니다.

## 다음 단계 (미구현)
텍스처(UV + SRV/디스크립터 힙), 스켈레탈 메시와 애니메이션, 여러 에셋을 묶는 팩 파일.
