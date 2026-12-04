# 플레이 가능한 보스전 (tk23 + Behavior Tree)

언리얼 에디터에서 `RL_UNREAL.uproject`를 열면 `Lvl_BossDuel` 맵이 시작 맵입니다. **Play**를 누르면 3인칭 플레이어와 보스가 나옵니다.
보스는 학습한 tk23 Q 테이블(`RL_UNREAL/DuelAI/tk23_opening.bin`, `tk23_defense.bin`)로 행동을 고르고, 그 흐름을 Behavior Tree가 제어합니다.

## 조작 (플레이어는 보스와 같은 행동 18가지를 씁니다)

| 입력 | 동작 |
|---|---|
| W A S D | 이동 (카메라 기준) |
| 마우스 | 시점 (락온을 끄면) |
| Tab / 마우스 휠 클릭 | 보스 락온 켜기/끄기 (기본 켜짐) |
| 왼쪽 클릭 | 약공격: Attack04→05→06→07 순환 (행동 8~11) |
| E | 강공격: SPAttack01~06 순환 (행동 12~17) |
| Q | 긴 콤보: Attack01_4 / 02_6 / 03_5 순환 (행동 20~22) |
| 1 2 3 | 콤보 시작기 Attack01_1 / 02_1 / 03_1 (행동 5~7) |
| R / F | 회피 반격 Dodge_Attack_B / F (행동 18, 19) |
| 오른쪽 클릭 (누르고 있기) | 가드. 맞기 직전에 누르면 패리 (0.1초 창) |
| Space | 회피 (A: 왼쪽, D: 오른쪽, 그 외: 뒤) |
| Enter | 다시 시작 |

다단 공격은 첫 타격 구간이 끝난 뒤에 가드나 회피로 끊을 수 있습니다. 보스의 콤보 끊기와 같은 규칙입니다.
체력과 자세(posture) 게이지는 화면에 나옵니다. 자세가 0이 되면 그로기(2초)입니다.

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
| `Source/RL_UNREAL/Duel/DuelHUD.*` | 체력/자세 바, 보스의 마지막 결정, 조작 안내 |

## 옵션 (명령줄)

- `-BossTable=<경로 접두사>`: 다른 모델 사용. 예: `-BossTable=E:/EL/RL_UNREAL/Saved/Training/models/xk25` (`_opening.bin`, `_defense.bin`이 필요)
- `-BossDelta=0.5`: 비슷한 Q값 사이에서 섞어 고르기 (공격이 더 고르게 나옵니다. 0.6 이상은 승률이 떨어졌습니다)

## 알려진 한계

- 전투 규칙은 학습 때와 같게 맞췄지만, 플레이어는 사람이라 보스가 학습 중 본 상대(표 기반 AI)와 다르게 움직입니다.
- 시작 거리는 260 cm입니다. 학습된 정책은 멀리(300 cm 초과) 있으면 접근하지 않고 기다리거나 옆으로 움직이는 경향이 있습니다.
- 에디터 Play 화면(조명, 카메라 거리)은 직접 확인하지 못했습니다. 헤드리스 실행에서 BT 결정, 피격, 그로기까지만 확인했습니다.
