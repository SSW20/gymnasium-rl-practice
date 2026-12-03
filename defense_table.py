"""방어 판단 한 번에 읽는 NumPy 표. 거리 단위는 두 캐릭터의 좌표와 같다."""
import numpy as np

from fighter_state import relative_position_bins
from opening_table import DISTANCE_BANDS, SECTORS, movement_decision


DEFENSE_ACTIONS = ("wait", "hold_guard", "dodge_back", "dodge_left", "dodge_right")
VISIBLE_PHASES = ("windup", "swing")


def create_defense_table():
    return np.zeros((len(DISTANCE_BANDS), len(SECTORS), len(VISIBLE_PHASES),
                     2, len(DEFENSE_ACTIONS)), dtype=np.float32)


COMBO_STEPS = 3      # 이미 지나간 타격 수: 0, 1, 2 이상
TIME_BUCKETS = 3     # 명중까지 남은 시간: 임박, 보통, 여유. 정확한 프레임은 숨긴다.


def create_defense_table_v2():
    """Unreal -DefenseStateV2 용 표: 거리 × 콤보 단계 × 명중까지 시간 × 체간 낮음 × 행동."""
    return np.zeros((len(DISTANCE_BANDS), COMBO_STEPS, TIME_BUCKETS, 2, len(DEFENSE_ACTIONS)), dtype=np.float32)


def defense_state(boss, player, limits, visible_phase, guard_cost):
    """실제로 보이는 자세와 기준 가드 비용을 받는다. 명중 예정 프레임은 받지 않는다."""
    band, sector = relative_position_bins(boss, player, limits)
    if not np.isfinite(guard_cost) or guard_cost <= 0 or boss.posture <= 0:
        raise ValueError("체간과 기준 가드 비용은 양수여야 합니다.")
    return band, sector, VISIBLE_PHASES.index(visible_phase), int(boss.posture <= guard_cost)


def defense_action_mask(boss, player, visible_threat, enabled=DEFENSE_ACTIONS):
    """환경이 관측한 위협과 입력 가능 여부만 확인한다. 성공 여부는 숨긴다."""
    ready = movement_decision(boss, player, threat=visible_threat) == "defense"
    return np.array([ready and action in enabled for action in DEFENSE_ACTIONS])
