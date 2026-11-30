from bisect import bisect, bisect_right
import gymnasium as gym
import numpy as np


env = gym.make("MountainCar-v0")
rng = np.random.default_rng(42)

bounds = (
    np.linspace(-1.2, 0.6, 19)[1:-1],    # 위치: 0.1 간격, 18구간
    np.linspace(-0.07, 0.07, 15)[1:-1],  # 속도: 0.01 간격, 14구간
)

def state_index(observation):
    pos, vel = observation
    pos_idx = bisect_right(bounds[0], pos)
    vel_idx = bisect_right(bounds[1], vel)
    return (pos_idx, vel_idx)

stateLen = tuple(len(b) + 1 for b in bounds)
q = np.zeros(stateLen + (3,))
alpha = 0.1
gamma = 0.99
epsilon = 1.0
terminatedCount = 0
terminatedSteps = 0

for episode in range(30000):
    observation, _ = env.reset(seed=42 if episode == 0 else None)
    state = state_index(observation)
    step_count = 0

    while True:
        if(rng.random() < epsilon):
            action = rng.integers(0, 3)
        else:
            action = np.argmax(q[state])

        observation, reward, terminated, truncated, _ = env.step(action)
        step_count += 1
        next_state = state_index(observation)

        if(terminated):
            futureValue = 0
        else:
            futureValue = np.max(q[next_state])

        target = reward + gamma * futureValue
        key = state + (action,)
        q[key] = q[key] + alpha * (target - q[key])

        if terminated or truncated:
            break

        state = next_state
    # terminatedCount += 1 if terminated else 0
    # terminatedSteps += step_count if terminated else 0
    # print(f"{episode + 1}판 | 스텝 수: {step_count} | 성공 여부 : {'성공 ' if terminated else '실패 '} | 성공률 : {terminatedCount / (episode + 1) * 100:.1f}% | 평균 스텝 수 : {terminatedSteps / terminatedCount if terminatedCount > 0 else 0:.1f}")

    epsilon = max(0.02, epsilon * 0.999)
env.close()

env = gym.make("MountainCar-v0", render_mode="human")
observation, _ = env.reset()
state = state_index(observation)
steps = 0
while True:
    action = np.argmax(q[state])
    observation, reward, terminated, truncated, _ = env.step(action)
    steps += 1
    if terminated or truncated:
            break
    state = state_index(observation)
print(f"최종 스텝 수: {steps}")