from dataclasses import dataclass

import numpy as np


# 보스와 플레이어를 각각 이 형태로 저장한다. @dataclass는 필드를 받아 객체를 만드는 생성자를 자동으로 만든다.
@dataclass
class FighterState:
    position: tuple[float,float] # (x, y) 좌표
    facing: float # 바라보는 방향 (0~360도)
    hp: float # 체력
    action: str # 현재 행동 (예: "idle", "attack", "dodge" 등)
    action_frame: int = 0          # 동작 시작 후 지난 프레임
    posture: float = 100.0       # 체간은 보스가 공격을 계속 버틸 수 있는 양이다. 0이 되면 그로기에 들어간다.
    attack: "AttackData | None" = None  # action이 기술 이름이라면 attack은 그 기술의 판정 정보다. None은 판정 정보가 없다는 뜻이다.

    # @property 덕분에 player.phase처럼 읽으면 현재 프레임의 동작 단계가 계산된다.
    @property
    def phase(self):
        if self.attack is None:
            # 좌우 이동을 같은 관측 상태로 묶는다. 사전에 없는 행동은 원래 이름을 사용한다.
            return {"wait": "idle", "strafe_left": "strafe", "strafe_right": "strafe"}.get(self.action, self.action)
        # 다가올 타격 전이면 준비, 타격 구간 안이면 타격 중, 마지막 구간을 지난 뒤면 후딜이다.
        for start, end in self.attack.hit_windows:
            if self.action_frame < start:
                return "attack_startup"
            if self.action_frame <= end:
                return "attack_active"
        return "attack_recovery"

    # 새 동작을 시작하면 기술 정보도 교체하고 동작 시간을 0부터 센다.
    def start(self, move_id, attack=None):
        self.action, self.attack, self.action_frame = move_id, attack, 0


# 기술마다 정해 둔 판정 데이터다. frozen=True는 생성한 뒤 필드 값을 바꾸지 못하게 한다.
@dataclass(frozen=True)
class AttackData:
    # 현재 위치 기준 위협 거리와 정면 기준 좌우 반각. 타격 프레임 양 끝 포함.
    reach: float
    half_angle: float
    # 예: ((5, 7), (12, 14))는 5~7프레임과 12~14프레임에 타격 판정이 가능하다는 뜻이다.
    hit_windows: tuple[tuple[int, int], ...]

    # 객체를 만들자마자 거리와 각도, 타격 구간의 순서를 검사한다.
    def __post_init__(self):
        if not np.isfinite(self.reach) or self.reach < 0 or not 0 <= self.half_angle <= 180:    #각도 거리 검사
            raise ValueError("공격 범위를 확인하세요.")
        previous = -1
        if not self.hit_windows:
            raise ValueError("타격 구간이 필요합니다.")     # 타격 구간 유무 검사
        for start, end in self.hit_windows:
            if not previous < start <= end:
                raise ValueError("타격 구간은 겹치지 않게 시간순으로 지정하세요.") # 타격 구간 시간순 검사
            previous = end


# 보스가 지금 방어를 고려할 상황인지 추정한다. True가 나와도 실제 명중 여부는 따로 판정한다.
def incoming_threat(boss, player):
    if player.attack is None or player.phase not in ("attack_startup", "attack_active"):
        return False
    # 플레이어에서 보스로 향하는 방향을 구한 뒤, 플레이어 정면과 얼마나 벌어졌는지 계산한다.
    dx, dy = np.subtract(boss.position, player.position)

    # angle은 -180~180도 범위로, 0이 정면이다. np.arctan2는 y/x의 아크탄젠트로 각도를 구한다.
    angle = (np.degrees(np.arctan2(dy, dx)) - player.facing + 180) % 360 - 180
    
    # 거리와 각도가 공격 범위 안에 들어오면 True를 돌려준다. np.hypot는 직각삼각형 빗변 길이를 계산한다.
    return np.hypot(dx, dy) <= player.attack.reach and ((dx == 0 and dy == 0) or abs(angle) <= player.attack.half_angle)
