import numpy as np

from fighter_state import incoming_threat


# 각 목록의 순서가 Q-table에서 쓰는 번호다. 예를 들어 밀착은 거리 번호 0이다.
DISTANCE_BANDS = ("밀착", "기본 베기권", "전진 공격권", "접근 필요")
SECTORS = ("정면", "왼쪽", "오른쪽", "뒤")
PLAYER_STATES = ( "idle", "approach", "retreat", "strafe", "guard", "attack_startup","attack_active", "attack_recovery", "dodge", "hitstun",)
# 여기서 행동 하나가 표의 마지막 축 한 칸이다. 전체 콤보도 한 번의 선택이다.
OPENING_ACTIONS = (
    "wait", "approach", "retreat", "strafe_left", "strafe_right",
    "Attack01_1_ALL", "Attack02_1_ALL", "Attack03_1_ALL",
    "Attack04", "Attack05", "Attack06", "Attack07",
    "SPAttack01", "SPAttack02", "SPAttack03", "SPAttack04", "SPAttack05", "SPAttack06",
    "Dodge_Attack_B", "Dodge_Attack_F",
    # IDLE에서 시작하는 전체 콤보 몽타주. 첫 타 단독은 위의 _1_ALL이다.
    "Attack01_4_ALL", "Attack02_6_ALL", "Attack03_5_ALL",
)


# 거리 4 × 방향 4 × 플레이어 상태 10 × 보스 체간 2 × 시작 행동 23. 처음에는 모든 가치가 0이다.
def create_opening_table():
    return np.zeros((len(DISTANCE_BANDS), len(SECTORS), len(PLAYER_STATES), 2, len(OPENING_ACTIONS)), dtype=np.float32)

# opening이면 공방 시작 표, defense면 방어 판단, None이면 다음 선택까지 대기한다.
def movement_decision(boss, player, *, threat=None, interval=6):
    """위협은 환경에서 관측한 방어 가능한 공격. interval은 실습용 프레임 수."""
    if interval <= 0:
        raise ValueError("재판단 간격은 양수여야 합니다.")
    if min(boss.hp, player.hp, boss.posture) <= 0:
        return None
    if boss.action not in ("idle", "wait", "approach", "retreat", "strafe_left", "strafe_right"):
        return None
    if threat is None:
        threat = incoming_threat(boss, player)
    if threat:
        return "defense"
    if boss.action == "idle" or boss.action_frame >= interval:
        return "opening"
    return None


# 행동 23개 각각에 대해 지금 고를 수 있으면 True, 고를 수 없으면 False를 돌려준다.
def opening_action_mask(boss, player, *, decision="opening", enabled_actions=OPENING_ACTIONS, threat=None, interval=6):
    ready = decision == "opening" and movement_decision(boss, player, threat=threat, interval=interval) == "opening"
    enabled = set(enabled_actions)
    return np.array([ready and action in enabled for action in OPENING_ACTIONS], dtype=bool)

# 현재 상황에서 허용된 행동만 골라 그중 가장 높은 Q값을 찾는다.
def opening_best_value(values, mask):
    """선택 시점이 아니면 다음 결정까지 학습 갱신을 보류한다."""
    return float(np.max(values[mask])) if mask.any() else None

# epsilon 확률로 허용 행동을 무작위로 시도하고, 나머지는 최고값을 선택한다. 동점이면 무작위다.
def choose_opening_action(values, mask, rng, epsilon=0.0):
    allowed = np.flatnonzero(mask)
    if not allowed.size:
        return None
    if rng.random() < epsilon:
        return int(rng.choice(allowed))
    best = opening_best_value(values, mask)
    return int(rng.choice(allowed[values[allowed] == best]))


# 실제 위치와 상태를 표에서 쓸 네 개의 정수 번호로 바꾼다.
def opening_state(boss, player, distance_limits, parry_damage=1.0):
    """세 경계값은 좌표와 같은 단위. +X가 정면, +Y가 왼쪽이다."""

    # distance_limits는 보스와 플레이어 사이의 거리를 4개 구간으로 나누는 경계값 [예: 밀착 / 기본 베기권 / 전진 공격권 / 접근 필요. 0~1, 1~2, 2~4, 4 이상으로 나누려면 (1, 2, 4)로 지정한다.]
    # np.asarray는 입력을 NumPy 배열로 만든다. 
    limits = np.asarray(distance_limits, dtype=float)

    # shape (3,)은 원소 세 개짜리 1차원 배열이라는 뜻이다. NaN, 무한대, 0 이하, 중복·역순 경계는 X
    if (limits.shape != (3,) or not np.all(np.isfinite(limits))
            or not 0 < limits[0] < limits[1] < limits[2]):
        raise ValueError("거리 경계 세 개를 양수로 오름차순 지정해야 합니다.")

    # 거리와 방향 계산
    dx = boss.position[0] - player.position[0]
    dy = boss.position[1] - player.position[1]
    distance = np.hypot(dx, dy)

    # searchsorted는 정렬된 경계에 거리를 끼워 넣을 자리 번호를 준다. [1, 2, 4]에서 거리 3은 2번 자리다.
    # side="left"는 같은 값 앞에 넣는다는 뜻이다. 거리 2는 기존 2 바로 앞인 1번 자리다.
    band = int(np.searchsorted(limits, distance, side="left"))

    # 플레이어의 정면을 기준으로 보스가 몇 도 방향에 있는지 구한다.
    angle = (np.degrees(np.arctan2(dy, dx)) - player.facing + 180) % 360 - 180

    # 방향 번호는 정면 0, 왼쪽 1, 오른쪽 2, 뒤 3이다. 같은 좌표일 때는 정면으로 처리
    if distance == 0 or abs(angle) <= 45:
        sector = 0
    elif abs(angle) >= 135:
        sector = 3
    else:
        sector = 1 if angle > 0 else 2
    
    # parry_damage는 기준 패링 한 번의 체간 피해량이다. 체간 0인 보스는 그로기라 이 표를 조회할 수 없다.
    if boss.posture <= 0 or not np.isfinite(parry_damage) or parry_damage <= 0:
        raise ValueError("체간과 기준 패링 피해는 양수여야 합니다.")
    
    # 마지막 번호는 체간 여유 0, 패링 한 번에 체간이 소진될 위험 1이다.
    # 예: idle은 목록의 0번이고 체간이 충분하면 (2, 0, 0, 0)을 반환한다.
    # q_open[(2, 0, 0, 0)]으로 이 상황에서의 행동 가치 23개를 읽는다.
    return band, sector, PLAYER_STATES.index(player.phase), int(boss.posture <= parry_damage)
