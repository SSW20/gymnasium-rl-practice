import gymnasium as gym
import numpy as np  # 파일 맨 위에 추가

class BossDodgeEnv(gym.Env):
    def __init__(self):
        super(BossDodgeEnv, self).__init__()
        # 환경 초기화 코드 작성
        # 예: 상태 공간, 행동 공간 정의 등
        # 행동 번호는 AI가 게임에 보내는 입력값. MountainCar에서 env.step(2)
        self.action_space = gym.spaces.Discrete(4)      # 0: 대기, 1: 접근, 2: 후퇴, 3: 베기 시작
        self.observation_space = gym.spaces.MultiDiscrete([6, 2]) # 0~5까지의 거리 값으로 상태를 표현 , 0~1까지의 공격 준비 상태를 표현
        self.max_steps = 10

    def reset(self, seed=None, options=None):
        super().reset(seed=seed)
        # 환경 초기화 및 상태 반환
        # 예: 캐릭터 위치 초기화, 보스 위치 초기화 등
        self.boss_position = 0
        self.player_position = 3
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
                self.player_position = min(5, self.player_position + 1)
            if(self.boss_position < self.player_position):
                self.player_position = max(0, self.player_position - 1)
        elif action == 2:  # 후퇴
            if(self.boss_position > self.player_position):
                self.player_position = max(0, self.player_position - 1)
            if(self.boss_position < self.player_position):
                self.player_position = min(5, self.player_position + 1)
        elif action == 3:  # 베기 시작, 다음 스텝 무시
            self.attack_ticks_left = 1  # 1 스텝 동안 공격 준비

        distance = abs(self.boss_position - self.player_position)
        reward = 0.0
        hit = distance <= 1 and resolve_attack
        reward = 1.0 if hit else 0.0

        observation = np.array([distance, self.attack_ticks_left], dtype=np.int64)
        self.step_count += 1
        truncated = self.step_count >= self.max_steps
        return observation, reward, hit, truncated, {}

       

        

env = BossDodgeEnv()
print("환경이 성공적으로 초기화되었습니다.")

env.reset()

for _ in range(10):
    state, reward, terminated, truncated, info = env.step(0)
    print(env.step_count, terminated, truncated)

# state, _ = env.reset()
# print("시작 상태:", state)

# distance, reward, terminated, truncated, info = env.step(1)
# print("한 칸 접근한 뒤 거리:", distance)

# distance, reward, terminated, truncated, info = env.step(1)
# print("한 칸 접근한 뒤 거리:", distance)

# # distance, reward, terminated, truncated, info = env.step(2)
# # print("한 칸 후퇴한 뒤 거리:", distance)

# distance, reward, terminated, truncated, info = env.step(3)
# print("베기 공격 준비")

# distance, reward, terminated, truncated, info = env.step(0)
# print("공격 결과 점수:", reward)