from bisect import bisect, bisect_right
import gymnasium as gym
import numpy as np

env = gym.make("CartPole-v1")
rng = np.random.default_rng(42)

bounds = (
    (-1.2, 0, 1.2),                                      # 카트 위치
    (-1.5, -0.5, 0.5, 1.5),                              # 카트 속도
    (-0.16, -0.11, -0.06, -0.02, 0.02, 0.06, 0.11, 0.16), # 막대기 각도
    (-1.5, -0.75, -0.3, 0, 0.3, 0.75, 1.5),               # 막대기 각속도
)

def state_index(observation):
    pos, vel, angle, angVel = observation
    pos_idx = bisect_right(bounds[0],pos)
    vel_idx = bisect_right(bounds[1],vel)
    angle_idx = bisect_right(bounds[2],angle)
    angVel_idx = bisect_right(bounds[3],angVel)

    return (pos_idx, vel_idx, angle_idx, angVel_idx)

state_len = tuple(len(b) + 1 for b in bounds)
q = np.zeros(state_len + (2,))
alpha = 0.05
gamma = 0.99
epsilon = 1.0
scores = []


for episode in range(5000):
    observation, _ = env.reset(seed=42 if episode == 0 else None)
    state = state_index(observation)
    total_reward = 0

    while True:
        if(rng.random() < epsilon):
            action = rng.integers(0, 2)
        else:
            action = np.argmax(q[state])

        observation, reward, terminated, truncated, _ = env.step(action)
        total_reward += reward
        next_state = state_index(observation)

        if(terminated or truncated):
            futureValue = 0
        else:
            futureValue = np.max(q[next_state])

        target = reward + gamma * futureValue
        key = state + (action,)
        q[key] = q[key] + alpha * (target - q[key])

        if terminated or truncated:
            break

        state = next_state

    scores.append(total_reward)
    if (episode + 1) % 500 == 0:
        print(f"{episode + 1}판 | 최근 500판 평균: {np.mean(scores[-500:]):.1f}")
    epsilon = max(0.02, epsilon * 0.999)
env.close()


