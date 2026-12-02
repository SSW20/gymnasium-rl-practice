from dataclasses import dataclass

import numpy as np


# 선택 당시의 행과 행동 번호를 보관해 두고, 다음 판단까지 그 행동의 결과를 모은다.
@dataclass
class OpeningTurn:
    # 예: row=(2, 0, 0, 0)은 선택 당시의 거리·방향·플레이어 상태·보스 체간 번호다.
    row: tuple
    # 행동 번호는 OPENING_ACTIONS의 인덱스다. 상황이 변해도 원래 선택한 칸을 찾으려고 보관한다.
    action_index: int
    # reward는 이번 선택의 누적 점수, settled는 그 점수를 이미 학습에 썼는지 표시하는 값이다.
    reward: float = 0.0
    settled: bool = False

    # 명중이나 패링 결과가 확정될 때 호출한다. 남은 체력과 체간에서 실제로 줄어든 양만 센다.
    def record_hit(self, boss, player, *, dealt=0., received=0., posture_loss=0., posture_weight=1.):
        """확정된 판정 한 건당 한 번 호출. 그로기 중 받은 피해도 같은 선택에 쌓인다."""
        # boss와 player는 실제 상태 객체다. * 뒤의 값은 dealt=3처럼 이름을 붙여 넘긴다.
        # dealt는 보스가 준 피해, received는 받은 피해, posture_loss는 잃은 체간, posture_weight는 체간 1점의 벌점이다.
        amounts = (dealt, received, posture_loss, posture_weight)
        if self.settled or not all(np.isfinite(x) and x >= 0 for x in amounts):
            raise ValueError("피해 값이나 정산 상태를 확인하세요.")
        # 한쪽 체력이 0이면 전투 종료다. 그로기 중인 보스의 취소된 타격으로 플레이어에게 피해를 줄 수도 없다.
        if min(boss.hp, player.hp) <= 0 or (dealt and boss.action == "groggy"):
            raise ValueError("종료되거나 그로기로 취소된 타격입니다.")
        # 예: 체력이 2 남은 상대에게 피해 5가 들어와도 실제로 줄어든 2만 반영한다. 체간도 마찬가지다.
        dealt, received = min(player.hp, dealt), min(boss.hp, received)
        loss = min(boss.posture, posture_loss)
        player.hp -= dealt
        boss.hp -= received
        boss.posture -= loss
        # 예: 준 피해 3, 받은 피해 1, 체간 손실 0이면 누적 보상에 2를 더한다. Q-table 갱신은 settle에서 한다.
        self.reward += dealt - received - posture_weight * loss
        # 이번 사건으로 체간이 소진되면 보스 동작을 groggy로 바꾼다. 실제 피해를 입은 플레이어는 hitstun으로 바뀐다.
        if loss and boss.posture == 0:
            boss.start("groggy")
        if dealt:
            player.start("hitstun")

    # 결과를 다 모은 뒤 처음 선택한 행동의 Q값 한 칸을 한 번 갱신한다.
    def settle(self, q, *, next_best, elapsed_frames, alpha=0.1, gamma=0.99):
        """다음 결정 때 해당 표의 허용된 최댓값 전달. 실제 전투 종료 시 0."""
        # q는 수정할 NumPy 표, next_best는 다음 선택의 최고 가치, elapsed_frames는 선택 후 경과한 프레임 수다.
        if self.settled or next_best is None or elapsed_frames < 1:
            raise ValueError("다음 결정 또는 전투 종료에서 한 번만 정산하세요.")
        # 행 번호 네 개 뒤에 행동 번호를 붙이면 Q-table에서 수정할 한 칸이 정해진다.
        # 예: row=(2, 0, 0, 0), action_index=8이면 key=(2, 0, 0, 0, 8)이다.
        key = (*self.row, self.action_index)
        # 이번 보상에 다음 선택의 가치를 더한다. gamma를 경과 프레임 수만큼 곱해 미래 가치를 할인한다.
        target = self.reward + gamma ** elapsed_frames * next_best
        # 기존 값과 목표값 차이의 alpha 비율만큼 이동한다. settled는 같은 결과의 중복 갱신을 막는다.
        # 예: 기존 값 0, 목표 2, alpha=0.1이면 새 값은 0.2다. 반환값 없이 전달받은 q를 직접 수정한다.
        q[key] += alpha * (target - q[key])
        self.settled = True
