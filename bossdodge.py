import gymnasium as gym
import numpy as np  # 파일 맨 위에 추가

class BossDodgeEnv(gym.Env):
    def __init__(self):
        super(BossDodgeEnv, self).__init__()
        # 환경 초기화 코드 작성
        # 예: 상태 공간, 행동 공간 정의 등
        # 행동 번호는 AI가 게임에 보내는 입력값. MountainCar에서 env.step(2)
        self.action_space = gym.spaces.Discrete(4)      # 0: 대기, 1: 접근, 2: 후퇴, 3: 베기 시작
        self.observation_space = gym.spaces.MultiDiscrete([51, 2]) # 0~5까지의 거리 값으로 상태를 표현 , 0~1까지의 공격 준비 상태를 표현
        self.max_steps = 1000
        self.dodge_probability = 1.0

    def reset(self, seed=None, options=None):
        super().reset(seed=seed)
        # 환경 초기화 및 상태 반환
        # 예: 캐릭터 위치 초기화, 보스 위치 초기화 등
        self.boss_position = 3
        self.player_position = 6
        self.attack_ticks_left = 0  # 타격까지 남은 스텝. 0이면 준비 중인 공격이 없음
        self.step_count = 0

        distance = abs(self.boss_position - self.player_position)
        observation = np.array([distance, self.attack_ticks_left], dtype=np.int64)
        return observation, {}

    def step(self, action):
        # 행동에 따른 환경 상태 업데이트 및 보상 계산
        # 예: 캐릭터 이동, 보스 공격 등

        resolve_attack = False
        if(self.attack_ticks_left > 0):
            self.attack_ticks_left -= 1
            resolve_attack = self.attack_ticks_left == 0

        elif action == 1:  # 접근
            if(self.boss_position > self.player_position):
                self.boss_position = max(0, self.boss_position - 1)
            elif(self.boss_position < self.player_position):
                self.boss_position = min(50, self.boss_position + 1)
        elif action == 2:  # 후퇴
            if(self.boss_position > self.player_position):
                self.boss_position = min(50, self.boss_position + 1)
            elif(self.boss_position < self.player_position):
                self.boss_position = max(0, self.boss_position - 1)
        elif action == 3:  # 베기 시작, 다음 스텝 무시
            self.attack_ticks_left = 1  # 1 스텝 동안 공격 준비

        player_position_before_dodge = self.player_position
        distance_before_dodge = abs(self.boss_position - self.player_position)
        if resolve_attack and self.np_random.random() < self.dodge_probability:
            if self.player_position >= self.boss_position:
                self.player_position = min(50, self.player_position + 1)
            else:
                self.player_position = max(0, self.player_position - 1)

        distance = abs(self.boss_position - self.player_position)
        reward = 0.0
        hit = distance <= 1 and resolve_attack
        reward = 1.0 if hit else 0.0
        player_moved = self.player_position != player_position_before_dodge
        dodge_succeeded = player_moved and distance_before_dodge <= 1 and not hit

        observation = np.array([distance, self.attack_ticks_left], dtype=np.int64)
        self.step_count += 1
        truncated = self.step_count >= self.max_steps

        info = {
            "attack_resolved": resolve_attack,
            "hit": hit,
            "player_moved": player_moved,
            "dodge_succeeded": dodge_succeeded,
        }

        return observation, reward, hit, truncated, info

#   Q-값을 가져오는 함수
def get_q_value(q, observation, action):
    distance, attack_ticks_left = observation
    return q[distance, attack_ticks_left, action]

#   Q-값을 업데이트하는 함수
def update_q_value(q, observation, action, reward, next_observation=None):
    alpha = 0.1
    gamma = 0.99
    current_value = get_q_value(q, observation, action)

    if next_observation is None:
        target = reward
    else:
        next_distance, next_attack_ticks_left = next_observation
        best_next_value = np.max(q[next_distance, next_attack_ticks_left])
        target = reward + gamma * best_next_value

    distance, attack_ticks_left = observation
    q[distance, attack_ticks_left, action] = current_value + alpha * (target - current_value)


if __name__ == "__main__":
    env = BossDodgeEnv()
    # 6: 거리 상태 수, 2: 공격 준비 상태 수, 4: 행동 수
    q = np.zeros((51, 2, 4))
    rng = np.random.default_rng(42)
    epsilon = 1.0

    for episode in range(3000):
        observation, _ = env.reset(seed=42 if episode == 0 else None)

        while True:
            distance, attack_ticks_left = observation
            if rng.random() < epsilon:
                action = rng.integers(env.action_space.n)
            else:
                action = np.argmax(q[distance, attack_ticks_left])

            next_observation, reward, terminated, truncated, _ = env.step(action)
            if terminated or truncated:
                update_q_value(q, observation, action, reward)
                break

            update_q_value(q, observation, action, reward, next_observation)
            observation = next_observation

        epsilon = max(0.05, epsilon * 0.995)

    # 학습한 Q값으로 한 판 실행
    observation, _ = env.reset(seed=42)
    print("평가 시작 관측:", observation)
    action_names = {0: "대기", 1: "접근", 2: "후퇴", 3: "베기 시작"}

    while True:
        distance, attack_ticks_left = observation
        action = np.argmax(q[distance, attack_ticks_left])

        observation, reward, terminated, truncated, info = env.step(action)
        action_label = f"{action}({action_names[action]})"
        if info["attack_resolved"]:
            action_label += " [입력 무시, 공격 판정]"
            if info["dodge_succeeded"]:
                action_label += " | 회피 성공"
            elif info["player_moved"]:
                action_label += " | 플레이어 후퇴"
            action_label += " | 베기 명중" if info["hit"] else " | 베기 빗나감"
        print(
            f"{env.step_count}스텝 | 행동: {action_label} | "
            f"관측: {observation} | 보상: {reward} | "
            f"종료: {terminated} | 제한 종료: {truncated}"
        )

        if terminated or truncated:
            break

    env.close()
