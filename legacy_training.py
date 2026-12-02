import numpy as np

from boss_env import BossDodgeEnv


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


def run_legacy_training():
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
