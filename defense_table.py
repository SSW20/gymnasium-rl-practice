"""방어 판단 한 번에 읽는 NumPy 표. 거리 단위는 두 캐릭터의 좌표와 같다."""
import numpy as np

from opening_table import DISTANCE_BANDS, SECTORS, movement_decision


DEFENSE_ACTIONS = ("wait", "hold_guard", "dodge_back", "dodge_left", "dodge_right")
VISIBLE_PHASES = ("windup", "swing")


def create_defense_table():
    return np.zeros((len(DISTANCE_BANDS), len(SECTORS), len(VISIBLE_PHASES),
                     2, len(DEFENSE_ACTIONS)), dtype=np.float32)


def defense_state(boss, player, limits, visible_phase, guard_cost):
    """실제로 보이는 자세와 기준 가드 비용을 받는다. 명중 예정 프레임은 받지 않는다."""
    limits = np.asarray(limits, dtype=float)
    if (limits.shape != (3,) or not np.isfinite(limits).all()
            or not 0 < limits[0] < limits[1] < limits[2]):
        raise ValueError("거리 경계 세 개를 양수로 오름차순 지정하세요.")
    if not np.isfinite(guard_cost) or guard_cost <= 0 or boss.posture <= 0:
        raise ValueError("체간과 기준 가드 비용은 양수여야 합니다.")
    dx, dy = np.subtract(player.position, boss.position)
    distance = np.hypot(dx, dy)
    angle = (np.degrees(np.arctan2(dy, dx)) - boss.facing + 180) % 360 - 180
    if distance == 0 or abs(angle) <= 45:
        sector = 0
    elif abs(angle) >= 135:
        sector = 3
    else:
        sector = 1 if angle > 0 else 2
    return (int(np.searchsorted(limits, distance)), sector,
            VISIBLE_PHASES.index(visible_phase), int(boss.posture <= guard_cost))


def defense_action_mask(boss, player, visible_threat, enabled=DEFENSE_ACTIONS):
    """환경이 관측한 위협과 입력 가능 여부만 확인한다. 성공 여부는 숨긴다."""
    ready = movement_decision(boss, player, threat=visible_threat) == "defense"
    return np.array([ready and action in enabled for action in DEFENSE_ACTIONS])
