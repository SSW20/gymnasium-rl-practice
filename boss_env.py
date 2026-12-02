import gymnasium as gym
import numpy as np

from fighter_state import FighterState
from opening_table import OPENING_ACTIONS, movement_decision, opening_action_mask, opening_state
from opening_turn import OpeningTurn


# 이 파일은 환경을 담당한다. 호출하는 쪽에서 행동을 고르고, 환경은 그 행동의 시작과 결과를 기록한다.
# 한 판에는 여러 번의 선택이 있다. reset은 판마다 한 번, begin_opening부터 finish_opening까지는 선택마다 반복한다.
# 아래 메서드는 게임을 진행하는 쪽에서 각각 호출한다. 정의된 순서대로 저절로 실행되지는 않는다.
class BossDodgeEnv(gym.Env):
    # 환경 생성 | 기존 4행동 실습에서 받을 입력·관측의 모양과 한 판의 제한을 설정한다.
    def __init__(self):
        super(BossDodgeEnv, self).__init__()
        # step()에서 쓰는 예전 1차원 실습의 네 행동. 공방 시작 표의 23개 행동은 begin_opening()으로 전달한다.
        self.action_space = gym.spaces.Discrete(4)      # 0: 대기, 1: 접근, 2: 후퇴, 3: 베기 시작
        self.observation_space = gym.spaces.MultiDiscrete([51, 2])  # 거리 0~50, 준비 스텝 0~1
        # 기존 실습의 제한 시간과 회피 시도 확률이다. 1.0이면 매 타격 판정 때 회피를 시도한다.
        self.max_steps = 1000
        self.dodge_probability = 1.0

    # 한 판 시작 | 이전 판의 기록을 비우고 보스와 플레이어를 시작 위치로 돌려놓는다.
    def reset(self, seed=None, options=None):
        # seed를 넘기면 같은 난수 조건으로 한 판을 시작한다. options는 Gymnasium 호출 형식에 맞춰 받는다.
        super().reset(seed=seed)
        self.attack_ticks_left = 0
        self.step_count = 0
        # opening_turn은 진행 중인 선택의 기록이다. 아직 선택 전이므로 None, 경과 시간도 0이다.
        self.opening_turn = None
        self.turn_frames = 0

        # 보스와 플레이어가 서로 마주 보게 배치한다. reset 결과는 (초기 관측 배열, 추가 정보 딕셔너리)다.
        self.boss = FighterState(position=(3, 0), facing=0, hp=100, action="idle")
        self.player = FighterState(position=(6, 0), facing=180, hp=100, action="idle")

        # 처음 두 위치 (3, 0), (6, 0)의 거리는 3이다. 기존 실습의 첫 관측은 [3, 0]이며 0은 준비 중인 공격이 없다는 뜻이다.
        distance = np.hypot(self.boss.position[0] - self.player.position[0], self.boss.position[1] - self.player.position[1])
        observation = np.array([distance, 0], dtype=np.int64)
        return observation, {}

    # 행동 시작 | 호출자가 표에서 고른 번호를 받는다. 예를 들어 Attack04를 골랐다면,
    # 아래에서 지금 쓸 수 있는지 검사하고 선택 당시의 상태와 Attack04 번호를 한 쌍으로 저장한다.
    def begin_opening(self, index, ranges, parry_damage, *, attacks, enabled_actions=OPENING_ACTIONS):
        # index는 선택한 행동 번호, ranges는 거리 경계 3개, parry_damage는 체간 위험을 나누는 기준이다.
        # attacks는 기술 이름을 키로 AttackData를 찾는 사전이고, enabled_actions는 이번에 허용할 행동 목록이다.
        mask = opening_action_mask(self.boss, self.player, enabled_actions=enabled_actions)
        # 이전 선택이 진행 중인지, 번호가 유효한지, 해당 행동의 마스크가 True인지 확인한다.
        if self.opening_turn is not None or not 0 <= index < len(mask) or not mask[index]:
            raise ValueError("현재 선택할 수 없는 공방 행동입니다.")
        
        # 행동을 시작하기 전에 행을 구한다. 나중에 거리가 달라져도 보상은 이 행의 행동 칸으로 돌아간다.
        row = opening_state(self.boss, self.player, ranges, parry_damage)
        move = OPENING_ACTIONS[index]
        # 번호 0~4는 대기·이동이다. 그 뒤의 공격 행동은 이름으로 기술 데이터를 찾아 시작한다.
        data = attacks[move] if index >= 5 else None
        self.boss.start(move, data)
        # 선택 당시의 행과 행동 번호를 저장한다. 반환된 기록의 record_hit()에 확정된 피해를 전달한다.
        self.opening_turn = OpeningTurn(row, index)
        self.turn_frames = 0
        return self.opening_turn

    # 동작 진행 | 한 프레임 지날 때마다 호출한다. 타격이나 패링이 확정된 프레임에는 호출자가
    # begin_opening이 돌려준 기록의 record_hit()에 결과를 전달한다. 그때 보상이 누적된다.
    def advance_frame(self):
        # 호출 한 번이 한 프레임이다. 두 캐릭터의 동작 시간과 보스가 이 선택에 쓴 시간을 각각 1씩 늘린다.
        self.boss.action_frame += 1
        self.player.action_frame += 1
        self.turn_frames += 1

    # 정상 종료 경로 | 동작의 종료 통지를 받으면 보스를 대기 상태로 돌린다. 선택 기록은 정산할 때까지 보관한다.
    def end_boss_move(self, expected_move):
        """완료된 몽타주의 이름을 확인해 취소된 공격의 늦은 완료 통지를 무시한다."""
        # expected_move는 끝났다고 알려 온 동작 이름이다. 현재 동작과 일치할 때만 idle로 돌아간다.
        if self.boss.action == expected_move and self.boss.posture > 0 and self.boss.hp > 0:
            self.boss.start("idle")

    # 그로기 경로 | 체간이 깨졌다면 회복 시점까지 같은 선택의 기록을 유지한다.
    # 회복할 때 새 체간 값을 받아 대기 상태로 돌아간다. 정상 종료라면 이 메서드를 거칠 필요가 없다.
    def recover_boss(self, restored_posture):
        # restored_posture는 회복 후 갖게 될 체간 값이다. 살아 있는 그로기 보스에게만 적용한다.
        if self.boss.action != "groggy" or self.boss.hp <= 0:
            raise ValueError("살아 있는 그로기 상태에서만 회복할 수 있습니다.")
        if not np.isfinite(restored_posture) or restored_posture <= 0:
            raise ValueError("회복 체간은 양수여야 합니다.")
        self.boss.posture = restored_posture
        self.boss.start("idle")

    # 선택 마무리 | 다음 판단이 가능하거나 전투가 끝나면 호출한다.
    # 처음 저장한 행·행동의 Q값 한 칸을 갱신하고 기록을 닫는다. 전투가 계속되면 다음 선택으로 간다.
    def finish_opening(self, q, *, next_best, followup_available=False):
        # q는 갱신할 표다. next_best에는 다음 판단에서 허용된 행동 중 최고 Q값을 전달한다.
        # followup_available=True는 환경에서 전용 후속 행동의 선택 기회가 열렸다는 뜻이다.
        terminal = min(self.boss.hp, self.player.hp) <= 0
        decision = movement_decision(self.boss, self.player)
        # 기록이 비어 있으면 시작하지 않았거나 이미 정산한 행동이므로 중복 갱신을 막는다.
        if self.opening_turn is None:
            raise ValueError("정산할 공방 시작 행동이 없습니다.")
        # 전투가 끝나거나 다음 선택 기회가 와야 이번 행동을 정산한다. 경직이 계속되는 동안에는 더 기다린다.
        if not terminal and decision is None and not (
                followup_available and self.boss.posture > 0 and self.boss.action != "groggy"):
            raise ValueError("다음 판단까지 기다려야 합니다.")
        # 전투가 끝났으면 미래 가치는 0이다. 정산 뒤 기록을 비워 다음 begin_opening을 받을 수 있게 한다.
        self.opening_turn.settle(q, next_best=0 if terminal else next_best,
                                 elapsed_frames=self.turn_frames)
        self.opening_turn = None

    # 기존 1차원 실습 전용 | reset 뒤에 step(action)을 반복하면 이 메서드 안에서 이동부터 보상까지 한 번에 계산한다.
    # 위의 23행동 공방 기록과 달리, 여기서 받는 번호는 대기·접근·후퇴·베기 네 가지다.
    def step(self, action):

        # action에 0~3을 받아 x축에서 한 스텝 진행한다. y좌표는 그대로 둔다.
        boss_x, boss_y = self.boss.position
        player_x, player_y = self.player.position
        # 지난 스텝에 베기를 시작했다면 이번에는 새 입력을 건너뛰고 타격을 판정한다.
        resolve_attack = False
        if(self.attack_ticks_left > 0):
            self.attack_ticks_left -= 1
            resolve_attack = self.attack_ticks_left == 0

        # 새 입력을 받는 스텝: 0이면 제자리, 1이면 접근, 2면 후퇴한다. 3이면 다음 스텝에 판정할 베기를 준비한다.
        elif action == 1:  # 접근
            if(boss_x > player_x):
                boss_x = max(0, boss_x - 1)
            elif(boss_x < player_x):
                boss_x = min(50, boss_x + 1)
        elif action == 2:  # 후퇴
            if(boss_x > player_x):
                boss_x = min(50, boss_x + 1)
            elif(boss_x < player_x):
                boss_x = max(0, boss_x - 1)
        elif action == 3:  # 베기 시작, 다음 스텝 무시
            self.attack_ticks_left = 1  # 1 스텝 동안 공격 준비

        # 회피 전 위치와 거리를 보관하고 판정 스텝에 플레이어를 한 칸 물린다. 위치 범위는 0~50이다.
        player_position_before_dodge = player_x
        distance_before_dodge = abs(boss_x - player_x)
        if resolve_attack and self.np_random.random() < self.dodge_probability:
            if player_x >= boss_x:
                player_x = min(50, player_x + 1)
            else:
                player_x = max(0, player_x - 1)

        self.boss.position = (boss_x, boss_y)
        self.player.position = (player_x, player_y)
        distance = abs(boss_x - player_x)
        reward = 0.0
        # 회피 후 거리가 1 이하이고 이번이 판정 스텝이면 명중이다. 명중 보상은 1, 나머지는 0이다.
        hit = distance <= 1 and resolve_attack
        reward = 1.0 if hit else 0.0
        player_moved = player_x != player_position_before_dodge
        dodge_succeeded = player_moved and distance_before_dodge <= 1 and not hit

        # 관측은 [거리, 남은 공격 준비 스텝]이다. 한 번 진행한 뒤 시간 제한에 닿았는지 확인한다.
        observation = np.array([distance, self.attack_ticks_left], dtype=np.int64)
        self.step_count += 1
        truncated = self.step_count >= self.max_steps

        # player_moved는 실제로 물러났는지, dodge_succeeded는 그 이동 때문에 맞을 공격을 피했는지 알려준다.
        info = {
            "attack_resolved": resolve_attack,
            "hit": hit,
            "player_moved": player_moved,
            "dodge_succeeded": dodge_succeeded,
        }

        # Gymnasium 반환 순서: 다음 관측, 보상, 명중으로 종료됐는지, 시간 초과인지, 판정 상세 정보.
        return observation, reward, hit, truncated, info
