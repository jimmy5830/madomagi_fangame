# 활 (Frost Archer) 기획

상태: **9번 구현 순서 1~7 구현 완료** (12번 구현 기록 참고)
대상: `FrostArcher` 직업, Madoka 캐릭터
관련 코드: `Common/Game/CombatClass.h`, `Common/Combat/HitValidator.*`, `Common/Game/Projectile.*`, `Common/Game/EnemyPool.*`, `Client/src/Gameplay/PlayerClass.cpp`, `Client/src/Gameplay/BowRig.*`, `Client/src/Animation/Animator.*`, `Server/src/Game/Room/GameRoom.cpp`

---

## 1. 확정 사항

| # | 항목 | 결정 |
|---|---|---|
| 1 | 발사 시점 | **LMB를 뗄 때** 발사 (누르는 순간이 아님) |
| 2 | 화살 비행 | **직선 비행** (서버 스윕 판정과 연출이 일치) |
| 3 | 당김 강도 | **당장은 반영하지 않음.** 당기는 시간은 속도, 데미지, 사거리에 영향 없음 |
| 4 | 당기는 중 이동 | **달리기 불가.** 걷기는 허용 (Shift 입력 무시) |
| 5 | 판정 코드 위치 | `HitValidator`를 **Common으로 이동**. 오프라인 클라이언트와 서버가 같은 판정 코드 사용 |

설계 원칙 (변경 없음): 서버가 판정 권한을 가진다. 적 제거는 서버 `S2C_EnemyDespawn`을 받아야 실행된다. 화살의 연출은 클라이언트가 예측으로 진행한다.

---

## 2. 상태 흐름

```
        LMB 누름                 LMB 뗌
[Idle] ──────────▶ [Draw] ─────────────────▶ [Release] ──▶ [Recover] ──▶ [Idle]
  ▲                 │ 당김 완료 (약 0.4 s)        ▲                         │
  │                 ▼                            │                         │
  │              [Hold] ─────────── LMB 뗌 ──────┘                         │
  └──────────────────────────────────────────────────────────────────────────┘
```

- **Draw:** 시위를 당기는 연출 (`M_BowDraw`, 약 0.4 s)
- **Hold:** 완전히 당긴 상태 (`M_BowHold`, 반복)
- **Release:** 시위를 놓는 연출 (`M_BowRelease`, 약 0.2 s). **이 연출의 릴리즈 프레임에 화살을 발사**
- **Recover:** 회복 후 Idle
- 당김 완료 전에 LMB를 떼도 **발사한다.** 효과는 같고, 연출만 짧아진다. (결정 3에 따른 결과)
- **마우스가 캡처되지 않은 상태**에서 LMB를 누르면 캡처만 한다. 당기기는 시작하지 않는다. (기존 동작 유지)

### 쿨다운
- 기준: **발사(릴리즈) 시점부터 600 ms** (`FrostArcherTuning::kCooldownMs` 재사용)
- 당기는 시간은 쿨다운에 포함되지 않는다.

---

## 3. 조준과 캐릭터

- 발사 방향: 카메라 정면 `Forward(camera.yaw, camera.pitch)` (기존 `AttackContext.aimDirection`과 같음)
- 당기는 동안 캐릭터는 **카메라 yaw를 향하도록** 회전한다. 이동 방향과 무관하다.
- 당기는 중 이동은 걷기 속도(`MovementTuning::kWalkSpeed`)만 허용한다. 달리기는 입력을 무시한다.

---

## 4. 애니메이션

| 클립 | 길이 | 설명 |
|---|---|---|
| `M_BowDraw` | 약 0.4 s | 시위 쪽 손이 뺨 앵커까지 이동, 활 쪽 팔은 활을 고정 |
| `M_BowHold` | 반복 | 완전히 당긴 자세. 약간의 호흡 흔들림 |
| `M_BowRelease` | 약 0.2 s | 시위를 놓고 팔이 뒤로 빠지는 팔로우스루. **릴리즈 프레임에 발사 이벤트** |

### 레이어링 (선행 작업)
- 하체는 기존 `M_Idle` / `M_Walk` / `M_Run`을 그대로 쓴다.
- 상체는 **본 마스크**로 덮어쓴다. 대상: `SpineB`, `Neck`, `Head`, `IK.Hand.*`, `IK.Elbow.*` (구현 시 리그 본 이름 재확인)
- 현재 `Animator`는 클립 하나만 크로스페이드하므로 **레이어 블렌딩 추가가 필요하다.** 이것이 이번 기능의 선행 작업이다.

### 발사 이벤트
- 게임 로직의 발사 시점은 **입력 릴리즈 순간**이다.
- `M_BowRelease`의 릴리즈 프레임은 이 순간에 맞춰 재생을 시작한다. 연출이 입력보다 늦지 않도록 릴리즈 프레임에서 화살 객체를 바로 보이게 한다.

---

## 5. 활과 시위

- **활 모델:** 절차 생성 또는 Blender 모델링 중 선택 (미결정, 아래 10번 참고)
- **손에 붙이기:** 활을 쥔 손의 뼈 기준 오프셋으로 고정
- **시위:** 두 끝점(활 양 끝)과 시위 쪽 손 위치를 매 프레임 갱신하는 **동적 정점 버퍼**. 당기는 동안 시위가 손을 따라가고, 놓으면 원래 위치로 튕겨 돌아간다.
- **nock된 화살:** Draw 중에는 시위에 걸린 화살을 손 기준으로 보여 준다. 릴리즈 시점에 이 화살을 분리해 `Projectile`로 넘긴다.

---

## 6. 화살 (Projectile)

### 모델
두 부품으로 나눈다. 색이 달라서 `DrawItem`을 두 번 그린다. (셰이더는 `g_color` 하나만 받으므로 정점 색은 쓰지 않는다.)

| 부품 | 모양 | 색 | 크기 (m) |
|---|---|---|---|
| 화살촉 | 다이아몬드 | 파란색 `#2F7BFF` | 길이 약 0.12, 폭 약 0.06 |
| 샤프트 | 가늘고 긴 원기둥 | 흰색 `#F2F2F2` | 반지름 약 0.012, 전체 길이 약 0.7 (촉 포함) |

- 축: **+Z가 비행 방향** (렌더러 좌표계 및 yaw 규칙과 일치)
- 피벗: 샤프트 중심
- 생성: `Mesh.cpp`에 `GenerateDiamond()`, `GenerateCylinder()` 추가 (큐브/구와 같은 절차 생성 방식)

### 물리 상수 (기존 `FrostArcherTuning` 재사용)
- 속도 `kArrowSpeed` = 60 m/s
- 사거리 `kMaxRange` = 80 m (비행 시간 약 1.33 s)
- 판정 반지름 `kArrowRadius` = 0.1 m (연출 샤프트보다 큼, 맞는 느낌을 위한 여유)

### 비행과 종료
- **직선 비행** (결정 2). 중력 없음.
- 종료 조건 (추천, 확정 필요):
  - 적에게 명중: 서버 `impactPosition`에서 정지하고 소멸
  - 사거리 80 m 도달: 소멸
  - 지면(y ≤ 0) 도달: 소멸 (꽂힘 연출은 나중에)

### 풀
- `Projectile` 고정 풀 (추천: 32개). 힙 할당 없음, 서버 `EnemyPool`과 같은 규칙.
- 풀이 가득 차면 새 발사를 막는다. (추천, 확정 필요)

---

## 7. 판정과 네트워크

### 판정 코드 이동 (결정 5)
- `Server/src/Game/Combat/HitValidator.*` → `Common/include/Common/Combat/HitValidator.h` (+ `src/Combat/HitValidator.cpp`)
- 서버와 오프라인 클라이언트가 같은 `ValidateArrow`를 호출한다.
- 기존 서버 테스트(`TestArrowPicksEarliestTarget` 등)는 Common 테스트로 옮기거나 include 경로만 바꿔 그대로 유지한다.

### 패킷 흐름 (온라인, 네트워크 워커 이후)

```
클라이언트                          서버
 LMB 뗌 (릴리즈)
 Projectile 예측 발사 ──────────▶  C2S_FireArrow(inputSeq, clientTick, aimDirection)
                                    ValidateArrow(원점 = 발 + (0, 1.3, 0), 방향)
                                    명중 시 적에 Destroy(데미지 적용)
 ◀──────────────────────────────── S2C_ArrowHit(shooterId, targetId, impactPosition)
 화살을 impactPosition에서 정지
 ◀──────────────────────────────── S2C_EnemyDespawn(enemyId)   ← 적 제거는 이 패킷으로만
```

- 클라이언트는 **Despawn을 받기 전에는 적을 지우지 않는다.** 예측으로 빗나간 것처럼 보였던 화살이 서버에서 명중이면 적은 Despawn 패킷을 받을 때 사라진다.
- `S2C_ArrowHit`에 `timeOfImpact` 추가를 권장 (연출 종료 시점을 정확히 맞추기 위함).

### 오프라인 단계 (현재)
- 네트워크가 없으므로 `LocalEnemyWorld`가 릴리즈 시 `ValidateArrow`를 직접 호출한다.
- 명중하면 `EnemyPool::ApplyDamage`로 Destroy하고, 같은 방식으로 Despawn 처리한다.
- 네트워크 워커가 생기면 이 호출만 패킷 송수신으로 바꾼다.

### 원점 차이 (알려진 불일치)
- 서버 판정 원점: `발 위치 + (0, 1.3, 0)` (`CharacterBounds::kAttackHeight`)
- 클라이언트 연출 원점: 활 끝 (손 기준 오프셋)
- 차이는 약 0.3~0.5 m. 판정은 서버 원점 기준이고, 화살은 연출 원점에서 시작해 서버 원점 방향으로 맞춘다. 눈에 띄면 활 끝 위치를 서버 원점에 가깝게 조정한다.

---

## 8. 적 제거

- 현재: `EnemyPool::ApplyDamage(id, damage)`. 적용 데미지가 HP를 넘으면 `Killed` → Dead 상태 → Despawn 브로드캐스트.
- **화살 명중 시 적용 데미지는 "즉사" 값으로 지정한다.** 예: `damage = 65535` (또는 `maxHp` 이상 값)
- HP 기능이 들어오면 이 데미지 값만 `FrostArcherTuning::kDamage`로 바꾼다. 나머지 흐름은 그대로 유지된다.

---

## 9. 구현 순서 (추천)

1. `HitValidator`를 Common으로 옮기고 기존 테스트가 그대로 통과하는지 확인
2. `Projectile` 클래스, 고정 풀, 직선 비행, 두 부품 모델 생성
3. 오프라인 발사: 릴리즈 → 풀에 화살 → `LocalEnemyWorld`에서 `ValidateArrow` → 적 Destroy
4. **상체 레이어 블렌딩** (`Animator` 확장, 본 마스크)
5. 활리그 클립 저작: `M_BowDraw`, `M_BowHold`, `M_BowRelease` (기존 IK 저작 스크립트 방식 재사용)
6. 활 모델, 시위 동적 버퍼, nock 화살 연출
7. 서버: `C2S_FireArrow` 처리, `S2C_ArrowHit`에 `timeOfImpact` 추가

4번과 5번이 가장 큰 작업이다. 3번까지는 애니메이션 없이 먼저 검증할 수 있다.

---

## 10. 미결정 / 추천값 (확인 필요)

| 항목 | 추천값 |
|---|---|
| 최소 당김 시간 (너무 짧게 쏘는 연출) | 0.1 s 미만 릴리즈는 발사하되 Release 연출만 재생 |
| 당기는 중 취소 (Esc, 우클릭) | Esc는 캡처 해제와 함께 취소, 우클릭은 취소 없음 |
| 당기는 중 점프 | 불가 |
| 활을 쥐는 손 | 왼손에 활, 오른손에 시위 (확인 필요) |
| 활 모델링 방식 | 절차 생성 (코드) |
| 화살 풀 크기 | 32, 가득 차면 새 발사 무시 |
| 지면 충돌 연출 | 지금은 없음, 소멸만 |
| 관통 | 없음 (한 적만 명중) |
| 자기 화살 피격 | 발사자 제외 (구현 시 확인) |
| `S2C_ArrowHit`에 `timeOfImpact` 추가 | 추가 |

---

## 11. 이번 기획에서 제외한 것 (나중 단계)

- GPU 프로스트 파편 연출 (`FrostParticleCS`, `ExecuteIndirect`)
- 명중 시 얼음 화면 효과 (굴절, 비네트)
- HP와 데미지 계산
- 당김 강도에 따른 속도, 데미지 변화
- 관통, 지면 꽂힘, 체인 번개 연계

---

## 12. 구현 기록 (9번 순서 1~7)

| 단계 | 결과 |
|---|---|
| 1. 판정 코드 이동 | `HitValidator`는 `Common/Combat/` (`namespace combat`). 오프라인 클라이언트도 `EnemyPool::ApplyDamage`를 그대로 써야 해서 `EnemyPool`도 `Common/Game/`로 옮김 (`game::enemy`). 화살/베기/체인/풀 테스트는 `CommonTests`로 이동 |
| 2. Projectile | `Common/Game/Projectile.*`: 고정 풀 32개, 직선 비행, 종료(사거리, 지면, 명중). 명중은 0.25 s 동안 박힌 채로 남음. 경로 끝을 발사 시점에 정하고 명중은 경로를 줄이기만 함 (결정적, `CommonTests`로 검증) |
| 3. 오프라인 발사 | `FrostArcher` 상태 머신(Idle, Draw, Hold, Release, Recover)이 LMB를 뗄 때 `C2S_FireArrow`를 만든다. `LocalEnemyWorld::FireArrow`가 서버와 같은 `ValidateArrow`와 `ApplyDamage(kAppliedDamage = 65535)`를 실행하고 `S2C_ArrowHit`와 `S2C_EnemyDespawn` 경로로 결과를 돌려준다 |
| 4. 상체 레이어 | `Animator`에 상체 레이어 추가: `SetUpperBodyMask`(루트 본 + 자손), `PlayUpper`/`StopUpper`(레이어 가중치 페이드). 마스크 루트: `SpineB`, `IK.Hand.*`, `IK.Elbow.*` |
| 5. 활 클립 | `Player/kaname-madoka/author_bow.py`: `M_BowDraw`(0.4 s), `M_BowHold`(2 s 루프), `M_BowRelease`(0.2 s). IK 타깃을 반복 보정해서 두 소켓이 수평 조준선 위에 오도록 만든다 |
| 6. 활, 시위, nock 화살 | 활과 화살 모델은 `Tools/Soulgem/Assets/bow/source/Bow.blend`(`author_bow_model.py`)에 있고 `Bow.sgm`, `Arrow.sgm`으로 따로 쿠킹. Madoka 리그에는 소켓 본 `Socket.Bow`(왼손), `Socket.Nock`(오른손)만 추가. 시위는 렌더러의 동적 정점 버퍼(`Beam`)로 그리고, 놓으면 감쇠 스프링으로 떨린다 |
| 7. 서버 | `GameRoom::HandleFireArrow`: 클래스, 시퀀스 재전송, 쿨다운(36틱, 지터 여유 6틱)을 검사하고 서버 자신의 위치로 판정. `S2C_ArrowHit`에 `inputSeq`, `timeOfImpact`를 추가하고 Hit, Despawn 순서로 브로드캐스트 |

### 기획과 달라진 점
- **화살 모델:** `Mesh.cpp`의 절차 생성 대신 `Bow.blend`의 `Arrow` 오브젝트를 사용한다 (촉 `#2F7BFF`, 샤프트 `#F2F2F2`, 서브메시 2개라서 `DrawItem` 하나로 그린다). 모델이 없으면 가는 막대로 대체한다.
- **활 모델링:** 미결정 항목이던 "절차 생성 (코드)" 대신 Blender 스크립트로 절차 생성해 `Bow.blend`에 저장한다.
- **SGM v2.1:** `SgmBone`의 예약 필드에 `bindHead`(엔진 공간 bind 자세의 본 머리 위치)를 넣었다. 소켓에 붙는 강체가 bind 자세 기준 위치를 알아야 하기 때문이다. v2.0 파일은 0으로 읽힌다.
- **입력:** `Input::WasPressed`는 이벤트에서 래치한다. 한 프레임 안에 눌렀다 뗀 짧은 클릭도 발사된다.
- **S2C_ArrowHit:** `inputSeq` 필드를 추가했다. 클라이언트가 어느 예측 화살을 멈출지 알 수 있다.

### 남은 일
- 온라인 경로: 네트워크 워커가 생기면 `main.cpp`의 `SendAttack`에서 `LocalEnemyWorld::FireArrow` 호출을 송신 링으로 바꾸고, 받은 `S2C_ArrowHit`로 `ProjectilePool::SetImpact`를 호출한다.
- 조준: 화살은 카메라 정면(pitch 포함)으로 날아간다. 기본 pitch(-0.35)에서는 약 3.6 m 앞 지면에 떨어지므로 크로스헤어나 조준점 보정이 필요하다.
- 걷기 상태에서 활을 든 손의 방향은 이동 클립(`M_Idle`, `M_Walk`)의 손목 회전을 그대로 따른다.
