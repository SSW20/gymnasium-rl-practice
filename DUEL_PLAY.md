# 플레이 가능한 보스전 (tk23 + Behavior Tree)

언리얼 에디터에서 `RL_UNREAL.uproject`를 열면 `Lvl_BossDuel` 맵이 시작 맵입니다. **Play**를 누르면 3인칭 플레이어와 보스가 나옵니다.
보스는 학습한 tk23 Q 테이블(`RL_UNREAL/DuelAI/tk23_opening.bin`, `tk23_defense.bin`)로 행동을 고르고, 그 흐름을 Behavior Tree가 제어합니다.

## 조작 (플레이어는 보스와 같은 행동 18가지를 씁니다)

| 입력 | 동작 |
|---|---|
| W A S D | 8방향 걷기 (락온 중에는 보스를 보며 옆걸음/뒷걸음) |
| Shift (누르고 있기) | 달리기 |
| Ctrl 또는 C (누르고 있기) | 앉아 걷기 / 앉기 |
| 마우스 | 시점 (락온을 끄면) |
| Tab / 마우스 휠 클릭 | 보스 락온 켜기/끄기 (기본 켜짐, 화면 위 표시와 보스 머리 위 빨간 마름모) |
| 왼쪽 클릭 | 약공격: Attack04→05→06→07 순환 (행동 8~11) |
| E | 강공격: SPAttack01~06 순환 (행동 12~17) |
| Q | 긴 콤보: Attack01_4 / 02_6 / 03_5 순환 (행동 20~22) |
| 1 2 3 | 콤보 시작기 Attack01_1 / 02_1 / 03_1 (행동 5~7) |
| R / F | 회피 반격 Dodge_Attack_B / F (행동 18, 19) |
| 오른쪽 클릭 (누르고 있기) | 가드 (가드 중 WASD는 가드 걸음). 맞기 직전에 누르면 패리 (플레이어는 0.3초 창) |
| Space | 회피 (A: 왼쪽, D: 오른쪽, 그 외: 뒤) |
| V | 1인칭 / 3인칭 전환 (`duel.FirstPerson`) |
| Enter | 다시 시작 |

다단 공격은 첫 타격 구간이 끝난 뒤에 가드나 회피로 끊을 수 있습니다. 보스의 콤보 끊기와 같은 규칙입니다.
체력과 자세(posture) 게이지는 화면에 나옵니다. 자세가 0이 되면 그로기(2초)입니다.

**스테미너** (체력·자세 아래 청록색 바, 보스도 있음): 공격·회피·달리기·가드로 막기에 씁니다. 쓰고 0.6초 쉬면 초당 30씩 찹니다(가드 중 절반, 공격 중엔 안 참). 바닥나면 1.4초 쉰 뒤에 찹니다.
- 10 미만이면 공격·회피가 안 나갑니다(바가 빨갛게 깜빡임). 달리다 바닥나면 30이 될 때까지 걷기만.
- 가드로 막을 때 10(SP 공격은 30)을 씁니다. 모자라면 가드가 깨져 그로기. 패리는 공짜.
- 보스는 스테미너가 모자라면 테이블이 공격·회피 대신 이동(대기·후퇴·옆걸음)을 고릅니다(보스 결정에 "catching breath" 표시).

## Behavior Tree 구조

`ADuelBossController::BuildTree()`가 코드로 만듭니다. 우선순위는 위에서 아래입니다.

```
Selector "Boss (tk23 Q-table policy)"
├─ [콤보 결정 지점]        → Chain: 콤보 유지 / 끊기 / 끊고 후퇴 / 끊고 좌우 이동   (opening 테이블, 행 0~4)
├─ [그로기 또는 몽타주 재생 중] → Wait 0.02초
├─ [다음 결정까지 대기 중]     → Hold: 접근/후퇴/좌우 이동 (260 cm/s), 결정 간격 0.28초
├─ [플레이어 공격이 곧 맞음]   → Defend: 가드/패리/뒤·좌·우 회피 (defense 테이블, 반응 지연 0.15초)
└─ (그 외)                  → Opening: 대기/접근/후퇴/좌우 이동/공격 18종 (opening 테이블)
```

- 조건(데코레이터)은 `UBTDecorator_DuelCondition`, 동작(태스크)은 `UBTTask_DuelAct` 하나씩입니다. 둘 다 컨트롤러에 질문만 하는 얇은 노드입니다.
- 상태 계산(거리 구간, 단계, 자세, 상대 습관, 직전 공격 그룹)은 학습 하니스(`BossDuel.cpp`)와 같습니다.
  그래서 테이블이 학습 때와 같은 상태 번호를 봅니다. 전투 규칙(강공격 1.3배, 콤보 램프와 상한 2.0, 같은 공격 반복 0.5배,
  가드 브레이크 3배, 회피 응징 4)도 `Duel/DuelRules.cpp`에서 그대로 적용합니다.
- 플레이어의 가드/회피를 보스가 "습관"으로 읽습니다. 보스 공격이 맞기 직전에 가드 중이면 가드, 회피 직후면 회피로 기록합니다.

## 파일

| 파일 | 역할 |
|---|---|
| `Source/RL_UNREAL/Duel/DuelGameMode.*` | 하늘/태양, 보스와 AI 컨트롤러 생성, 승패 처리, 4초 뒤 재시작 |
| `Source/RL_UNREAL/Duel/DuelBossController.*` | BT 생성, Q 테이블 조회, 상태 행 계산 |
| `Source/RL_UNREAL/Duel/DuelBTNodes.*` | BT 데코레이터와 태스크 |
| `Source/RL_UNREAL/Duel/DuelPlayerController.*` | 키보드/마우스 입력, 락온 카메라 |
| `Source/RL_UNREAL/Duel/DuelRules.*` | 학습 환경과 같은 전투 규칙 |
| `Source/RL_UNREAL/Duel/DuelCameraManager.*` | 1인칭 눈 위치(뷰를 만들 때 이번 프레임 루트모션·포즈 기준으로 계산) |
| `Source/RL_UNREAL/Duel/DuelFPArms.*` | 1인칭 팔: 몸 포즈를 복사한 팔 전용 메시(나만 보임)를 시야 앞에 배치하고 손·칼을 화면 안으로 당김(2단계) |
| `Source/RL_UNREAL/Duel/DuelHUD.*` | 체력/자세/스테미너 바, 보스의 마지막 결정, 조작 안내 |

## 옵션 (명령줄)

- `-BossTable=<경로 접두사>`: 다른 모델 사용. 예: `-BossTable=E:/EL/RL_UNREAL/Saved/Training/models/xk25` (`_opening.bin`, `_defense.bin`이 필요)
- `-BossDelta=0.5`: 비슷한 Q값 사이에서 섞어 고르기 (공격이 더 고르게 나옵니다. 0.6 이상은 승률이 떨어졌습니다)

## 콘솔 변수 (에디터 콘솔 `~`)

| 변수 | 기본값 | 뜻 |
|---|---|---|
| `duel.BossTempo` | 1 | 보스 공격 속도를 구간별로 (0이면 `-BossRate=`의 고정 배속, 기본 0.75) |
| `duel.BossWindupRate` / `SwingRate` / `RecoverRate` | 0.70 / 0.95 / 0.85 | 예비동작 / 타격 직전~타격 / 마지막 타격 이후 재생 속도 |
| `duel.BossSwingLead` | 0.12 | 타격 구간 몇 초 전부터 휘두름 속도로 바꿀지 |
| `duel.BossMinReact` | 0.5 | 보스 공격 시작부터 첫 타격까지 최소 시간(초). 빠른 시작기의 예비동작을 늘려 맞춤 |
| `duel.BossReachAssist` | 1 | 타격 직전 보스가 플레이어 쪽으로 붙고 방향을 트는 보정 (0이면 학습 때처럼 없음) |
| `duel.BossReach` / `BossAssistSpeed` / `BossAssistMax` / `BossAssistLead` / `BossTrackTurn` | 160 / 320 / 80 / 0.35 / 360 | 보정 목표 거리(cm), 속도(cm/s), 타격 구간당 최대 이동(cm), 시작 시점(타격 몇 초 전), 회전 속도(°/s) |
| `duel.BossTurnRate` / `duel.PlayerTurnRate` | 480 / 720 | 초당 회전 각도 (0이면 즉시 회전) |
| `duel.PlayerSnapSmooth` | 0.18 | 공격·가드·회피 시작 때 판정은 즉시 보스를 향하고, 몸(메시)은 이 시간(초) 동안 따라 돎 (0이면 몸도 즉시) |
| `duel.CamArm` / `CamHeight` / `CamSide` / `CamPitch` | 480 / 35 / 60 / -34 | 3인칭 카메라 |
| `duel.CamCloseFollow` | 1.5 | 락온 카메라가 두 캐릭터 80 cm 이내일 때 따라가는 속도 (160 cm 이상은 7). 관통 베기 때 카메라가 휙 도는 것 완화 |
| `duel.BossLocoAnim` / `duel.BossMoveSpeed` | 1 / 260 | 보스 접근·후퇴·옆걸음에 걷기 루프(루트모션, 학습 속도 260cm/s에 맞춘 1.47배) 사용 |
| `duel.BossGuardClips` | 1 | 보스도 가드 올림/내림 전환 클립 사용 (보스 생성 때 읽음) |
| `duel.ParryMode` | 1 | 1: 일반 패링은 공격을 끊지 않고 상대 체간만 깎음(다음 타격도 가드·재패링 가능). 체간을 0으로 만드는 패링만 deflect — 공격자는 deflect 실패 모션 전체(약 2초, 그동안 그로기), 방어자는 큰 패링(R2L_Up). 0: 예전처럼 매 패링마다 공격을 끊고 반동 |
| `duel.ParryMotionRate` / `ParryBlendIn` | 0.75 / 0.06 | 방어자 패링 모션 재생 속도(느릴수록 김)와 블렌드 인 (예전 1 / 0.25) |
| `duel.DeflectRate` | 0.9 | deflect 때 공격자 실패 모션 재생 속도 |
| `duel.DeflectParryStart` / `DeflectBlend` | 0.10 / 0.15 | deflect 때 방어자 큰 패링을 클립 0.10초 지점부터(휘두름이 칼 부딪힘 순간에 맞게), 공격자 공격→실패 모션 전환 시간 |
| `duel.ParryMotionLock` | 0.35 | 플레이어 패링 모션 중 공격·회피로 끊을 수 있게 되는 시점(초). 가드 재입력(재패링)은 언제든 |
| `duel.ParryRecoil` | 0.7 | (`ParryMode` 0일 때) 패리당한 쪽이 튕겨나는 반동 모션 유지 시간(초), 0이면 바로 멈춤 |
| `duel.DeathClips` | 1 | 사망 시 래그돌 대신 사망 모션(정면 피격: 뒤로, 등 뒤: 앞으로 쓰러짐) 후 누운 자세 유지 (생성 때 읽음) |
| `duel.GroggyStagger` / `duel.GroggyRootScale` | 1 / 0.15 | 체간 붕괴(그로기) 때 가드 붕괴 모션 재생, 뒤로 밀리는 거리 배율 (학습처럼 응징 사거리 유지) |
| `duel.HitStop` / `duel.ParryStop` | 0.06 / 0.08 | 공격이 맞는 순간 / 패리 순간 세계를 잠깐(실시간 초) 거의 멈춤 — 타격감 (0이면 끔) |
| `duel.VictorySheath` | 1 | 승자가 상대 사망 1초 뒤 칼을 거두는 동작 (Unarm_1) |
| `duel.CamDeathArm` / `CamDeathPitch` | 760 / -74 | 플레이어 사망 후 카메라가 올라가 쓰러진 몸을 내려다봄 |
| `duel.BladeBlocksPawn` | 0 | 손에 든 칼이 상대 캐릭터를 막지 않음 (1이면 칼에 밀려 캐릭터가 위로 튕겨 오름) |
| `duel.FlatKnockback` / `HitLaunch` / `HitShove` | 1 / 0 / 250 | 맞았을 때 뒤로만 밀리고 위로 뜨지 않음 |
| `duel.Preload` | 1 | 시작할 때 애니메이션과 이펙트(NS)를 비동기로 올리고 이펙트를 미리 컴파일한 뒤 싸움 시작 (첫 판 끊김 제거) |
| `duel.SPCooldown` | SPAttack01=6, 04=6, 05=5, 06=8 | 특수 공격 쿨타임(초, 공격 시작부터). 보스는 쿨타임 중인 공격을 빼고 Q값이 다음으로 높은 행동을 고름, 플레이어 E는 준비된 다음 SP로 넘어감. HUD에 SP1~6 슬롯 표시 (빈 문자열이면 끔) |
| `duel.DodgePunish` | 0 | 회피당한 공격자가 잃는 체간 (학습 규칙은 4, 단타는 절반). 0이면 구르기는 피하기만 하고 상대 체간을 깎지 않음 |
| `duel.DodgePunishLead` / `DodgePunishRange` | 0.6 / 350 | (`DodgePunish` > 0일 때) 실제로 피했을 때만: 공격 중 타격 구간이 열려 있거나 이 시간(초) 안에 열리고, 거리 이내이며, 타격 구간당 한 번 |
| `duel.InputBuffer` | 0.35 | 동작 중 누른 공격·회피를 이 시간(초) 동안 기억했다가 움직일 수 있게 되면 실행 |
| `duel.PlayerRecoveryCancel` | 0.35 | 플레이어 공격이 마지막 타격 후 이 시간(초)이 지나면 후딜(칼 거두기)을 공격·회피·가드·이동으로 끊을 수 있음 (-1이면 끔) |
| `duel.MotionArbiter` | 1 | 모든 모션(공격·회피·걷기·가드·패링·피격·그로기·사망)을 한 곳(DuelMotion)에서 재생: 우선순위(사망 > 그로기/deflect > 피격 > 패링·가드피격 > 공격·회피 > 가드 > 걷기)와 "무엇에서 무엇으로" 가는지에 따른 전환 시간. 0이면 예전처럼 각자 직접 재생 (생성 때 읽음) |
| `duel.MotionBlendScale` / `MotionEndBlend` / `HitHold` | 1 / 0.35 / 0.3 | 전환 시간 배율 / 공격 끝에서 기본 자세로 넘어가는 시간(초) / 피격 모션이 이 시간 안에는 다시 처음부터 재생되지 않음 |
| `duel.SettleSpeed` / `SettleMaxWait` | 250 / 0.35 | 전환 시점: 콤보 끊기·공격→공격 캔슬·후딜에서 걷기는 칼 쥔 손이 이 속도(cm/s) 아래로 느려질 때(휘두름이 끝났을 때) 시작, 타격 구간 중엔 안 끊고, 다음 타격 직전이나 이 시간(초)이 지나면 그냥 시작. 회피·가드·패링·피격은 즉시 |
| `duel.Inertialize` | 1 | 1: 전환을 크로스페이드 대신 관성 블렌드로 (듀얼 AnimBP의 Inertialization 노드 필요) |
| `duel.AnimBP` | 1 | 1: 번들 AnimBP 대신 사본 `/Game/DuelPlay/ABP_Duel_Katana` (관성 블렌드 노드 포함, 부모 `UDuelAnimInstance`) 사용 (생성 때 읽음) |
| `duel.BuildAnimBP` | (명령, 에디터) | 번들 AnimBP를 `/Game/DuelPlay`로 복제해 Inertialization 노드·이동 블렌드 리스트·8방향 블렌드스페이스를 넣음 |
| `duel.AnimLoco` / `LocoDirectionRate` | 0 / 540 | 1: 걷기·달리기·앉아 걷기를 몽타주 대신 AnimBP 블렌드스페이스로 (측정상 더 거칠어서 끔) / 방향 변화 속도(도/초) |
| `duel.DeflectPair` | 1 | deflect 때 플레이어(수비)가 번들의 짝 클립(`RAttack_DeflectL90` / `LAttack_DeflectR90`, 옆으로 비켜서며 90° 회전)을 공격자의 실패 클립과 같은 속도로 함께 재생. 0이면 R2L 패리 (생성 때 읽음) |
| `duel.DeflectRootScale` / `DeflectPass` | 1 / 1.2 | deflect 실패 클립의 이동량 배율(예전엔 그로기의 0.15가 걸려 보스가 제자리에 멈춰 있었음) / 이 시간(초) 동안 두 캡슐이 서로 통과해 짝 동작의 이동이 그대로 나옴 |
| `duel.DeflectSlowmo` / `DeflectSlowHold` / `DeflectSlowRamp` | 0.25 / 1.0 / 0.6 | deflect 순간 세계 속도 25%로 1초(실시간) 유지 후 0.6초에 걸쳐 원래 속도로 (칼이 튕겨 나가고 비켜서는 장면). 0 또는 1이면 끄고 패리 히트스톱 |
| `duel.CamDeflectArm` / `CamDeflectYaw` / `CamDeflectPitch` | 250 / 70 / -6 | deflect 연출 카메라: 슬로모션 동안 두 캐릭터의 중간을 보며 옆으로 70° 돌아 가까이(250 cm) 다가갔다가 슬로모션과 함께 원래 시점으로 복귀 (도는 동작이 먼저, 다가가기는 나중), 그동안 모션 블러 약하게 |
| `duel.LocoPhaseSync` | 1 | 걷기·달리기·가드 걷기 방향을 바꿀 때 새 루프를 처음 프레임이 아니라 이전 루프의 발 위상(정규화 시간)에서 시작 (발이 반대 발로 튀던 문제) |
| `duel.CutSlashFx` | 1 | 공격이 피격·가드피격·튕김·체간붕괴(디플렉트)·사망으로 끊기면 칼 궤적 이펙트 방출을 멈춤 (이미 그려진 궤적은 페이드아웃) |
| `duel.TurnSpring` | 9 | 상대를 향해 도는 회전을 임계감쇠 스프링으로 처리(rad/s). 회전이 부드럽게 가속·감속하며, 기존 회전속도 CVar는 최고속도로 쓰임. 0 = 예전 등속 회전 |
| `duel.RecoverTurnTime` | 0.3 | 공격의 마지막 타격 구간이 끝난 뒤 이 시간(몽타주 초)에 걸쳐 상대 쪽으로 도는 회전이 서서히 켜짐. 회피·패리·가드피격·피격은 클립의 45%→75% 구간에서 서서히 켜짐 (두 캐릭터 모두, 동작 위에 더해지는 회전) |
| `duel.PlayerReachAssist` | 1 | 플레이어 공격의 호밍: 각 타격 구간 직전(`duel.PlayerAssistLead` 0.3 몽타주 초)부터 보스 쪽으로 부드럽게 미끄러지며(최고 `duel.PlayerAssistSpeed` 300 cm/s, 구간당 최대 `duel.PlayerAssistMax` 90 cm, `duel.PlayerReach` 150 cm까지) 보스를 향해 회전. `duel.PlayerAssistRange` 380 cm보다 멀면 작동 안 함 |
| `duel.BossAssistSpeed` | 320 | 보스 공격 호밍의 최고 미끄러짐 속도(가속·감속이 들어가서 예전 등속 240과 비슷한 거리) |
| `duel.Clash` | 1 | 패리·가드 때 두 칼이 실제로 맞닿도록 양팔 IK로 칼을 가장 가까운 지점까지 붙이고, 불꽃도 그 접점에서 남 (AnimBP 재빌드 `duel.BuildAnimBP` 필요) |
| `duel.ClashIn` / `duel.ClashHold` / `duel.ClashHoldDeflect` / `duel.ClashOut` | 0.05 / 0.12 / 0.25 / 0.3 | 칼이 붙는 시간 / 붙어 있는 시간(가드·패리) / 디플렉트 때 붙어 있는 시간 / 떨어지는 시간 (실제 초) |
| `duel.ClashReach` | 45 | 칼을 붙이려고 손을 옮기는 최대 거리(cm, 한 사람당) |
| `duel.ClashShare` | 0.6 | 접점까지 거리 중 방어자가 움직이는 비율 (나머지는 공격자) |
| `duel.ClashTrack` | 30 | 칼이 붙어 있는 동안 리액션 동작을 따라가는 속도(1/게임초). 0 = 처음 한 번만 맞춤 |
| `duel.ClashBounce` | 18 | 패링/가드 후 칼이 떨어질 때 튕겨 나가는 거리(cm). 공격자 손이 이만큼, 방어자 손이 40% 반대로 밀렸다 돌아옴. 디플렉트에는 없음. 0 = 끔 |
| `duel.InertialOverlap` | 1 | 앞 관성 블렌드가 아직 진행 중일 때 새 동작이 오면 크로스페이드로 이어 붙임(관성 블렌드 두 개가 겹치면 2프레임 만에 자세가 튀었음). 0 = 항상 관성 블렌드 |
| `duel.HitBySwing` | 1 | 피격 리액션 방향을 공격자의 칼 궤적으로 정함(칼이 방어자 왼쪽으로 지나가면 오른쪽 피격, 반대면 왼쪽, 찌르기·내려베기는 정면). 0 = 공격자 위치 기준 |
| `duel.HitSwingSide` | 0.55 | 칼끝 속도 중 옆 방향 비율이 이 이상이어야 측면 피격 |
| `duel.BossTurnInPlace` | 1 | 보스가 서 있는 상태에서 플레이어와 각도가 크게 벌어지면 제자리 회전 애니메이션(Turn L/R 90·180)으로 발을 디디며 돎. 0 = 발 고정 회전 |
| `duel.BossTurnMin` | 50 | 제자리 회전 애니메이션을 쓰는 최소 각도(도) |
| `duel.BossTurnClipRate` | 1.3 | 회전 애니메이션 재생 속도 |
| `duel.BossTurnClipAssist` | 0.75 | 회전 애니메이션 위에 더하는 보정 회전(BossTurnRate 비율). 0이면 공격이 엇나감 |
| `duel.ParryImpactLead` | 0.08 | 패링 모션을 막는 자세 직전(이 초만큼 앞)부터 재생 → 칼이 실제로 교차하는 순간에 막는 자세가 맞음. 음수 = 처음부터(예전, 칼이 늦게 휘둘러 나옴) |
| `duel.ClashWaitMax` | 0.15 | 패링/가드 접촉 후 칼이 실제로 교차할 때까지 팔 IK·히트스톱을 기다리는 최대 시간. 0 = 접촉 즉시 |
| `duel.ParryHitStop` | 0.05 | 패링으로 칼이 맞닿는 순간 멈칫(실초) |
| `duel.GuardHitStop` | 0.03 | 가드 막는 순간 멈칫(실초) |
| `duel.MinSpacing` | 0 | 보스 공격의 전진(클립 루트모션)이 이 거리(cm)보다 가까이 못 들어오게 함. 지금은 공격 시 몸이 75cm까지 붙음. 100~125로 켜면 간격은 자연스러워지지만 학습된 보스가 공격을 덜 함(밸런스 변화) |
| `duel.PlayerMinSpacing` | 0 | 같은 것, 플레이어 공격용 |
| `duel.FirstPerson` | 0 | 1: 1인칭 (V로 전환). 시점만 바뀌고 판정·체간·보스 로직은 그대로. 목·머리는 숨기고 몸·팔·칼은 보임, 시야 회전은 락온/마우스만 따름(몸통 회전·스핀은 화면을 돌리지 않음), 모션 블러 끔, 디플렉트 카메라 연출 없음 |
| `duel.FPHeadFollow` / `FPSmooth` | 1.0 / 14 | 눈 위치가 머리 본을 따라가는 비율(0이면 캡슐 위 고정점) / 따라가는 속도. 0.6은 회피 때 카메라가 몸 안에 들어감(29% 프레임) |
| `duel.FPArmsHeadFollow` | 0.3 | 팔 모드에서 쓰는 머리 따라가기 비율(몸이 나에게 안 보이니 눈이 몸 안이어도 문제없음). 1.0 대비 회피 중 눈 흔들림 p95 510→145cm/s, 체간 붕괴 중 프레임당 눈 이동 5.1→0.7cm, 칼·손·보스 칼 노출은 같음 |
| `duel.FPForward` / `FPUp` | 12 / 4 | 눈을 머리 본에서 앞(시선 방향) / 위로 띄우는 거리(cm) |
| `duel.FPFov` / `FPAimHeight` | 105 / 30 | 1인칭 시야각 / 락온 시 보스 캡슐 중심 위 조준 높이(cm) |
| `duel.FPBackoff` / `FPBackoffRange` | 25 / 130 | 보스가 이 거리 안이면 눈을 최대 N cm 뒤로 뺌(팔 모드에서만; 팔은 눈 기준이라 같이 물러남). 패링 중 보스 칼 노출 36→48%, 보스 몸이 화면을 덮는 프레임 23→10%. 풀바디 1인칭(`FPArms` 0)에서는 몸의 팔이 눈에 붙어서 적용 안 함 |
| `duel.FPArms` | 1 | 1인칭 2단계: 몸 포즈를 매 프레임 복사한 팔 메시(나만 보임, 몸통·다리·머리는 0으로 축소)를 그리고, 원래 몸·칼은 나에게만 숨김(보스·그림자에는 보임). 판정은 여전히 원래 몸 몽타주 기준. 0이면 1단계 풀바디 |
| `duel.FPAlign` / `FPUpright` | 1 / 1 | 팔 복사본 가슴을 시선 방향(yaw)으로 돌리는 비율 / 클립의 기울기·롤까지 펴는 비율(0이면 회피 때 어깨 판이 화면을 가림) |
| `duel.FPAnchor` / `FPShoulderDown` / `FPShoulderBack` | 1 / 20 / 10 | 1: 양 쇄골 중점을 눈 아래 N cm, 뒤 N cm에 고정(0: 머리 기준, `FPHeadBack` 12 / `FPHeadDown` 4) |
| `duel.FPHandSide` / `FPHandLow` / `FPHandHigh` / `FPHandDepth` / `FPHandEase` | 0.8 / 0.8 / 0.9 / 30 / 16 | 손을 화면 폭·아래·위 비율 안, 눈앞 N cm 이상에 두도록 IK로 당김 / 당기기 속도 |
| `duel.FPIdleHandLow` | 0.4 | 몽타주 없이 서 있거나 이동할 때의 손 높이 하한(칼이 허리 아래로 처져 화면 밖이던 것). 대기 중 칼 노출 0→62%. `FPIdlePose 2`에선 스탠스 가중치만큼 빠짐(이 당김이 스탠스 손 위치를 화면 -0.4에 묶고 있었음) |
| `duel.FPIdlePose` | 3 | 몽타주 없이 서 있거나 이동할 때 팔의 1인칭 준비 자세. **3(기본): 칼을 화면 기준으로 배치**(`FPGripAim*`: 주먹이 화면 오른쪽 아래 끝, 칼은 세우고 칼끝이 살짝 왼쪽), 기본은 오른손 한 손(`FPGripOneHand`, 왼손은 화면 아래 밖), 두 손이면 왼손이 코등이 쪽 위, 오른손이 그 아래(`FPGripSwap`), 팔은 2관절 IK로 팔꿈치를 아래·바깥으로. 걷기·달리기·앉아 걷기·회피·피격·자세붕괴 동안에도 유지(`FPStanceHold`). 2: 이전 방식(가드 클립 포즈를 통째로 돌려 놓음 - 실제 플레이에서 손이 화면 오른쪽 아래 구석에 붙고 칼이 오른쪽으로 누워 망가져 보였음). 1: IK + 시선 기준 칼 방향(왼손이 손잡이에서 벗어남). 0: 원본 대기 클립(칼이 허리 뒤 화면 밖). 공격·패리 등 몽타주는 원본 포즈 그대로 |
| `duel.FPGripAimR` / `FPGripAimL` / `FPGripAimTop` / `FPGripAimBroken` | `38 20 -24 64 -30 0` / `44 -8 -22 60 -14 0` / `44 22 -6 28 -62 0` / `42 12 -28 -20 -15 0` | `FPIdlePose 3`의 스탠스별 "앞 오른쪽 위(cm, 눈 기준 손잡이 윗끝=코등이 쪽) 칼 위로° 칼 오른쪽° 칼 롤°" + 선택 7~9번째 "팔꿈치 극점 바깥 아래 앞(cm)". R(기본): 주먹이 화면 오른쪽 아래 끝, 칼은 세우고 칼끝이 살짝 왼쪽(사용자 레퍼런스 영상의 한 손 대기). 두 손(`FPGripOneHand 0`)으로 상대를 겨누려면 `42 16 -17 24 -12 0`. L: 손잡이 가운데 왼쪽 아래, 칼날 거의 세움. 상단: 손잡이 오른쪽 가슴 높이, 칼날 왼쪽 위로 가로질러(손을 눈 위로 올리면 팔뚝이 화면을 가림). 자세붕괴: 손 아래, 칼날 땅쪽 |
| `duel.FPGripOneHand` | 1 | 1(기본): 대기 자세에서 칼을 오른손 한 손으로 잡고(코등이 바로 아래) 왼손은 화면 아래 밖(`FPGripRestL`)으로 내림. 공격 몽타주가 시작되면 왼손이 손잡이로 돌아옴. 가드 중에는 자세 그대로 왼손만 합류(`FPGripGuardJoin`). 0: 두 손으로 잡음(`FPGripSwap`/`FPGripGap`/`FPGripWristL` 적용) |
| `duel.FPGripRestL` | `5 -28 -80` | 한 손 자세에서 왼손이 쉬는 곳(눈 기준 앞 오른쪽 위 cm), 화면 아래 밖 |
| `duel.FPGripRestSpeed` | 6 | 한 손 자세: 공격 등 몽타주가 끝나고 자세로 돌아올 때 왼손이 쉬는 곳으로 내려가는 속도(초당 비율, 6: 약 0.17초), 먼저 아래로 빠짐. 몽타주가 시작될 때는 자세 블렌드와 같이 손잡이로 돌아옴 |
| `duel.FPGripGuardJoin` | 8 | 한 손 자세에서 가드(우클릭 유지·막기 피격) 중: 칼과 오른손은 대기 자세 그대로 두고 왼손만 오른손 아래 손잡이로 합류(가드 클립 그립), 이 속도(초당 비율, 8: 0.125초)로. 0: 가드 클립 자세 그대로(칼이 크게 휘둘러진 뒤 왼쪽 아래에 눕고 손이 화면 밖) |
| `duel.FPGripSwap` | 1 | 1(기본): 대기 자세에서 왼손이 코등이 쪽 위, 오른손이 그 아래. 공격·가드 몽타주는 원본 클립 그대로(오른손 위)라 몽타주 시작·끝에 두 손이 손잡이를 따라 서로 지나감. 0: 가드 클립 그립 그대로(오른손 위) |
| `duel.FPGripPole` | `35 45 0` | 팔꿈치를 구부리는 방향: 어깨에서 바깥 35, 아래 45, 앞 0 cm 지점 쪽(스탠스별로 `FPGripAim*` 7~9번째 수로 덮어쓸 수 있음) |
| `duel.FPGripWristL` | 1 | 왼손목 꺾임을 펴는 비율(0~1): 주먹 가운데를 중심으로 손을 팔뚝 쪽으로 돌림(주먹은 손잡이 위에 남음). 상대 겨눔 자세에서 0: 91° 꺾이고 왼팔뚝이 화면을 가로지름, 0.6: 11°, 1(기본): 3° |
| `duel.FPGripGap` | 0 | `FPGripSwap 1`에서 왼주먹과 오른주먹 사이 간격(cm, 손가락 관절 기준). 0: 맞닿음, -3: 겹치기 직전, -5: 합쳐짐 |
| `duel.FPGripRoll` | 90 | 각 손이 손잡이를 감은 채 돌 수 있는 최대 각(°): 손목이 가장 곧은 각을 고름. 0: 돌리지 않음(손목 보정 `FPGripWristL`도 꺼짐) |
| `duel.FPGripFlip` | 0 | 1: 손을 손잡이 위아래로 뒤집는 후보도 고려(손목은 펴지지만 손이 손잡이 뒤로 숨음) |
| `duel.FPStance` | 0 | 준비 자세 스탠스(`FPIdlePose 2`): 0 오른쪽, 1 왼쪽, 2 상단. 스탠스마다 화면의 다른 영역을 씀(우하 / 좌하 / 위쪽 띠), 화면 가운데(보스 자리)는 비움. 지금은 보이는 자세만 바뀜(방향 판정 규칙은 2단계) |
| `duel.FPStanceR` / `FPStanceL` / `FPStanceTop` | DefenseR_Loop@0 / DefenseL_Loop@0 / DefenseR_Parry_Up_Execution@0.65 | 스탠스별 팔·손·그립을 가져올 클립 경로@초. 상단은 머리 위 막기(칼 수평, 왼손이 칼등을 받침 — 원본 자세 그대로라 상단만 왼손이 손잡이가 아니라 칼등에 있음). 공격 준비 프레임(Attack03_5@1.6)은 왼손이 칼을 놓아 탈락 |
| `duel.FPStanceAimR` / `AimL` / `AimTop` | `36 21 -15 30 30` / `36 -21 -15 30 -30` / `34 -16 12 0 85` | 스탠스별 "앞 오른쪽 위(cm, 눈 기준 오른손 위치) 칼 위로° 칼 오른쪽°". R: 손 화면 우하(0.45, -0.57), 칼은 오른쪽으로 눕혀 화면 오른쪽 가장자리로. L: 좌우 반대. 상단: 손 좌상, 칼 수평으로 화면 위쪽 띠를 가로지름 |
| `duel.FPStanceSpread` | 40 | 칼이 원하는 방향에서 벗어나도 되는 최대 각도(°). 이 안에서 칼 축 회전과 함께 탐색해 팔이 화면에 안 들어오게 함(20일 때 R 칼을 세우면 팔이 화면 위에서 내려왔음) |
| `duel.FPStanceClear` | 35 | 상완·팔꿈치·쇄골이 시야 안에서 눈에 이 거리(cm)보다 가까우면 큰 비용 |
| `duel.FPStanceShoulder` | 0.5 | 어깨가 몸의 원래 어깨 위치에서 30cm 벗어날 때의 비용(칼 방향 1 rad = 1 기준). 탐색 비용에는 이 밖에 어깨·상완·쇄골이 시야에 들어옴(개당 2), 팔꿈치가 오른손보다 위(1.5, 전완이 화면 위에서 내려오던 것)가 있음 |
| `duel.FPStanceSticky` | 0.5 | 탐색이 직전 프레임 선택(칼 방향·롤)에서 벗어날 때 비용(rad당). 비슷한 두 후보가 프레임마다 바뀌어 피격 중 칼이 떨리던 것(프레임당 16.7°→0.4°) |
| `duel.FPStanceBlend` | 0.2 | 스탠스 바꿀 때 블렌드 시간(초, 뼈마다 부모 기준으로 섞음) |
| `duel.FPStanceHold` | 1 | 1: 걷기·달리기·앉아 걷기(플레이어 이동도 몽타주로 재생됨)·회피·피격·자세붕괴 몽타주 동안에도 준비 자세를 유지(팔이 몽타주 포즈로 블렌드되며 그립이 30~70cm 벌어지던 것). 몸의 기울기·밀림은 아래 Carry로 실림. 0: 이전처럼 몽타주 포즈로 블렌드 |
| `duel.FPStanceBroken` / `FPStanceAimBroken` | DefenseR_Loop@0 / `34 9 -18 -20 15` | 자세붕괴(그로기) 동안의 "칼 떨군" 자세: 오른쪽 가드 그립 그대로, 손은 화면 아래 가장자리, 칼은 앞쪽 땅으로 내림. 가드 붕괴 클립(DefenseR_Broken)은 양손이 1m 벌어져서 안 씀 |
| `duel.FPStanceCarry` / `FPStanceCarryMax` / `FPStanceCarryDeg` | 0.5 / 10 / 10 | 유지 중 몸 가슴(spine_03)의 움직임(스탠스 때 위치 기준; 루트 이동은 제외)을 팔에 싣는 비율 / 최대 이동(cm) / 최대 회전(°). 회피의 기울기, 피격의 밀림 |
| `duel.FPStanceSpring` / `FPStanceDamp` | 150 / 0.45 | 실린 움직임이 따라가는 스프링 강성(1/s²) / 감쇠비(1 미만이면 피격 밀림이 살짝 튕겨 돌아옴) |
| `duel.FPWristClamp` | 1 | 1: 손 당김·IK가 손목을 원래(클립·스탠스) 각도에서 꺾는 양을 제한하고, 과한 비틀림은 전완으로 넘김(손의 방향은 그대로). 판정 칼에 스냅된 동안(공격 판정 창·접촉)은 건드리지 않음 — 히트·패리 정렬 유지. 두 손 잡기면 오른손만 제한하고 왼손을 그립에 다시 붙임 |
| `duel.FPWristSwing` / `FPWristTwist` | 35 / 20 | 손목이 원래 각도에서 꺾일 수 있는 최대(°) / 손목에 남기는 비틀림(°, 넘는 만큼 전완이 비틂) |
| `duel.FPIdleFwd` / `FPIdleRight` / `FPIdleUp` | 36 / 4 / -32 | 준비 자세에서 오른손 위치(눈 기준 앞/오른쪽/위, cm). 44/16일 때 왼손이 칼자루 그립 위치까지 팔이 닿지 않아(어깨에서 ~65cm) 11cm 떨어져 있었음 |
| `duel.FPIdleBladePitch` / `FPIdleBladeYaw` / `FPIdleBladeRoll` | 35 / -12 / 0 | 준비 자세의 칼날 방향(시선 기준 위로 N°, 오른쪽으로 N°(음수=가운데 쪽), 날 방향 회전) |
| `duel.FPIdleBlend` | 10 | 준비 자세로 들어가고 나오는 속도(몽타주가 시작되면 이 속도로 원본 포즈로 돌아감) |
| `duel.FPSnap` | 1 | 1: 판정이 일어나는 구간(몽타주의 AttackTrace 창)과 접촉(가드 유지, 패리·디플렉트 시작)에서 화면 칼을 진짜(판정) 칼에 붙임 — 손을 진짜 손으로 IK(폴=진짜 팔꿈치), 손이 팔 길이 밖이면 그만큼만 복사본 전체가 따라 나감. 이 동안 박힘 방지 밀기·휘두르기 기울이기는 (1−W)로 줄어듦. 0: 끔 |
| `duel.FPSnapLead` / `FPSnapOut` | 0.12 / 0.15 | 스냅 램프 인(AttackTrace 창 시작 전, 몽타주 시간, smoothstep) / 램프 아웃(창 끝난 뒤) |
| `duel.FPSnapContact` | 0.35 | 패리·디플렉트 몽타주 시작부터 이 시간(몽타주 초) 동안 스냅 유지. 가드 몽타주는 내내 유지 |
| `duel.FPSnapReach` | 53 | 복사본 팔이 닿는 거리(cm). 진짜 손이 이보다 멀면 차이만큼 복사본이 따라 나감 |
| `duel.FPSnapStretch` | 1.08 | 스냅 중 복사본 팔이 진짜 손에 닿도록 늘어날 수 있는 최대 배율(따라 나가기 전에 먼저 씀) |
| `duel.FPSnapHeadFollow` | 1.0 | 스냅 중 눈 **위치**가 머리를 따라가는 정도(평소 FPArmsHeadFollow 0.3). 찌르기·돌진에서 몸이 30~50cm 숙여 나가는데 눈이 남으면 보스가 실제보다 멀어 보이고 팔이 진짜 칼에 못 닿음. 시선 회전은 그대로(컨트롤 회전) |
| `duel.FPSnapBackoff` | 0.2 | 스냅 중 FPBackoff 배율(25→5cm) |
| `duel.FPSnapEyeSpeed` | 350 | 스냅 중 눈이 캡슐 기준으로 움직이는 최대 속도(cm/s, 대시+숙이기 겹침 대비) |
| `duel.FPBladeClear` | 28 | 칼날이 시야를 지날 때 눈앞 최소 거리(cm). 칼이 눈을 스치며 화면을 덮던 것 방지. 0=끔 |
| `duel.FPArmClear` / `FPArmPushMax` | 26 / 20 | 화면 앞쪽의 팔꿈치·위팔 중간·손·칼날이 눈에서 N cm 안이면 팔 복사본 전체를 시선 방향 앞으로 밀어냄(최대 N cm, 천천히 복귀). 디플렉트에서 팔뚝이 눈앞 13~17cm에 오던 것 방지. 0=끔 |
| `duel.FPSwingTilt` / `FPSwingTiltEase` | 24 / 8 | 몽타주 중 칼이 화면 밖(어깨 뒤·머리 위)으로 나가면 팔 복사본 전체를 어깨 기준으로 최대 N° 기울여 칼을 화면에 넣음(손이 빠지거나 팔이 눈에 붙는 각도는 제외). 공격 시나리오 칼 노출 62→79% |
| `duel.FPAlignMode` | 0 | 1이면 `FPChestToView` 0과 같음(시험용) |
| `duel.FPChestToView` | 1 | 복사본을 시선에 맞출 때 몸통 비틀림을 얼마나 지울지(1: 가슴 정면 — 칼이 잘 보이지만 실제 칼과 35~70° 어긋남 / 0: 비틀림 유지 — 실제와 가깝지만 덜 보이고 팔이 눈에 가까워짐) |
| `duel.FPHandMode` / `FPArmTilt` / `FPHandShiftMax` | 0 / 40 / 20 | 1: 손·칼을 화면에 넣을 때 먼저 팔 복사본 전체를 어깨 기준으로 최대 N° 돌리고(팔 모양 유지), 손 IK는 남은 N cm만 보정. 0: 손 IK로만 당김. 시험 중 |
| `duel.FPHandPull` | 1 | 0: 손 상자 당기기 끔(비교용) |
| `duel.FPSwingTiltLog` | 0 | 1: 기울이기 탐색 로그(DuelMetric fptilt) |
| `duel.FPTorso` / `FPCollapse` | 1 / head,thigh_l,thigh_r | 1: 팔 복사본의 몸통·목·머리·다리를 축소하고 쇄골부터 팔만 남김 / 0일 때 축소할 본 목록 |
| `duel.FPSlashFx` | 1 | 1: 공격 노티파이가 몸에 붙이는 슬래시 궤적·버스트(Niagara)를 팔 복사본의 같은 소켓으로 옮겨 보이는 칼을 따라가게 함(바닥 데칼은 몸 위치에 남김). 3인칭으로 돌아가면 다시 몸으로. 0이면 숨긴 몸의 칼에 남음 |
| `duel.Stamina` / `BossStamina` | 1 / 1 | 스테미너 켜기 (플레이어 / 보스도) |
| `duel.StaminaMax` / `StaminaMin` | 100 / 10 | 최대치 / 공격·회피를 시작하는 데 필요한 양 |
| `duel.StaminaAttack` | 14,12,22,14,20 | 공격 시작 비용: 콤보 시작기(1 2 3), 약공격, SP, 반격(R F), 긴 콤보(Q) |
| `duel.StaminaPerHit` | 5 | 다단 공격의 두 번째 타격부터 휘두를 때마다 (끊은 콤보는 휘두른 만큼만) |
| `duel.StaminaDodge` / `StaminaRun` / `StaminaGuard` | 18 / 12 / 10 | 회피 / 달리기(초당) / 가드로 막기 (SP 공격은 x3, 모자라면 가드 깨짐) |
| `duel.StaminaRegen` / `StaminaRest` / `StaminaEmptyRest` | 30 / 0.6 / 1.4 | 초당 회복 / 쓴 뒤 쉬는 시간 / 바닥났을 때 쉬는 시간 |
| `duel.FixedStep` / `SnapTransitions` / `SnapEvery` | 0 / 0 / 3 | 점검용: 고정 프레임(1/x 초)으로 진행, 모든 모션 전환마다 스크린샷 N장(캐릭터 위치 포함) — `Tools/duel_transitions.py` |
| `duel.DeflectAlign` / `DeflectAlignTime` | 1 / 0.12 | deflect 때 두 캐릭터가 이 시간(게임 초)에 걸쳐 번들 짝 동작의 상대 위치로 각자 절반씩 이동하고, 방어자는 방향도 맞춤. 짝 동작은 칼이 맞닿는 프레임(10.5/7)보다 0.12초 먼저 시작하므로 위치 맞춤이 접촉 순간 끝남 (시작 시점 기준: 앞 164/92 cm, 오른쪽 26/87 cm, 마주보기 180°) |
| `duel.HitEscape` | 0.25 | 플레이어 피격 모션(약 1초)이 이 시간(초) 지나면 회피·가드로 끊을 수 있음 — 콤보 다음 타격(0.5~1초 뒤)을 피할 수 있게 (-1이면 끔) |
| `duel.BossWindupRate` / `SwingRate` / `RecoverRate` | 0.95 / 1.0 / 1.0 | 보스 공격 재생 속도: 준비 / 휘두름 / 회수 (예전 0.70 / 0.95 / 0.85는 너무 느렸음) |
| `duel.BossMinReact` / `BossMinWindupRate` | 0.5 / 0.6 | 보스 공격 시작부터 첫 타격까지 최소 시간(초), 이를 위해 준비 동작을 늦출 때의 최저 속도 (예전 0.25는 슬로모션처럼 보였음) |
| `duel.DeflectMotionLock` | 0.7 | 플레이어 deflect 동작은 이 시간(초) 동안 공격·회피·가드로 끊기지 않음 |
| `duel.MinGap` | 75 | 두 캐릭터 사이 최소 거리 (cm) |
| `duel.AutoPlayer` | 0 | 1: 플레이어 자동 조작 (테스트) |
| `duel.Scenario` / `duel.ScenarioSlomo` | 0 / 0.25 | 애니메이션 점검 시나리오 1~6 (5: 패리, 6: 사망 — `duel.DeathWho` 0 보스 / 1 플레이어 / 2 등 뒤 피격, 7: 체간 붕괴)와 슬로모 배율 (`Tools/duel_scenario.py`) |
| `duel.God`, `duel.BossIdle`, `duel.BossCycle` | 0 | 테스트용: 무적 / 보스 정지 / 보스 공격 순서대로 |
| `duel.GodPosture` | 1 | `duel.God`일 때 체간도 채움 (0이면 체력만: 체간 붕괴·deflect 시험용) |
| `duel.DumpAttacks` | (명령) | DuelPlay 공격 몽타주 길이·블렌드·타격 구간을 로그로 출력 |

애니메이션 수정 기록은 `RL_UNREAL/DUEL_ANIM_LOG.md`에 있습니다. 보스와 플레이어 공격은 `/Game/DuelPlay`의 몽타주 사본을 씁니다
(학습용 원본 `/Game/CombatSandbox`는 그대로).

## 알려진 한계

- 전투 규칙은 학습 때와 같게 맞췄지만, 플레이어는 사람이라 보스가 학습 중 본 상대(표 기반 AI)와 다르게 움직입니다.
- 시작 거리는 260 cm입니다. 학습된 정책은 멀리(300 cm 초과) 있으면 접근하지 않고 기다리거나 옆으로 움직이는 경향이 있습니다.
- 에디터 Play 화면(조명, 카메라 거리)은 직접 확인하지 못했습니다. 헤드리스 실행에서 BT 결정, 피격, 그로기까지만 확인했습니다.
