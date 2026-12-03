"""Train one duel policy while its companion table stays fixed."""

import argparse
from contextlib import closing
from pathlib import Path
import json
import socket
import time

import numpy as np
from tensorboard.compat.proto.event_pb2 import Event
from tensorboard.compat.proto.summary_pb2 import Summary
from tensorboard.summary.writer.event_file_writer import EventFileWriter

from opening_table import choose_opening_action, create_opening_table


METRIC_NAMES = ("win_rate", "draw_rate", "damage_dealt", "damage_taken", "posture_lost", "parries")
STYLE_NAMES = ("single_strikes", "mixed_combos", "chasing_combos")
DEFENSE_NAMES = ("wait", "guard", "back_dodge", "left_dodge", "right_dodge")


def run_duels(options):
    directory = options.run
    directory.mkdir(parents=True, exist_ok=False)
    opening = options.play or options.opening
    q_open = np.load(opening) if opening else create_opening_table()
    q_defense = np.load(options.defense)
    np.save(directory / "defense_q.npy", q_defense)
    if opening:
        np.save(directory / "opening_q.npy", q_open)
    rng = np.random.default_rng(902 + options.seed)
    before, during, after = [], [], []
    mid_history, mid_blocks = [], []
    totals = np.zeros(4)
    previous = 0
    learning_key = None
    defense_action = None
    defense_credit = np.zeros(3)
    action_results = {mode: np.zeros((5, 4)) for mode in ("baseline", "train", "mid", "evaluation", "play")}
    accumulated = 0.0
    discount = 1.0
    alpha, gamma = options.alpha_start, 0.97
    phase = "play" if options.play else "baseline"
    learned_table = q_defense if options.train_defense else q_open
    output_name = "defense_q.npy" if options.train_defense else "opening_q.npy"
    # Q표 칸(상태×행동)마다 학습 중 몇 번 골라졌는지 센다. 0인 칸은 한 번도 학습되지 않은 칸이다.
    visits = np.zeros(learned_table.shape, dtype=np.int64)
    # --optimistic:칸이 정확히 0(=한 번도 학습 안 됨)이면 학습 중에만 높은 값을 줘서 안 가본 행동을 시도하게 한다.
    # 저장·탐색 없는 평가에서는 방문 없는 칸을 다시 0으로 본다.
    never_learned = (learned_table == 0) if options.optimistic else None
    if options.optimistic:
        learned_table[never_learned] = options.optimistic

    def clean_table():
        if never_learned is None:
            return learned_table
        saved = learned_table.copy()
        saved[never_learned & (visits == 0)] = 0.0
        return saved
    visit_name = output_name.replace("_q.npy", "_visits.npy")
    # 중간 평가 중 학습 표가 고른 행동 횟수. 한 행동으로 쏠리는지 보는 데 쓴다.
    mid_counts = np.zeros(learned_table.shape[-1], dtype=np.int64)
    collapse_share = options.collapse_share or (0.75 if options.train_defense else 0.5)

    def write_summary(extra=None):
        summary = {}
        for label, data in (("baseline", before), ("train", during), ("evaluation", after)):
            if not data:
                continue
            summary[label] = {"rounds": len(data), **dict(zip(METRIC_NAMES, np.mean(data, axis=0).tolist()))}
            summary[label]["defense_actions"] = {
                name: dict(zip(("uses", "dealt_until_next_defense", "taken_until_next_defense", "parries"),
                               action_results[label][index].tolist()))
                for index, name in enumerate(DEFENSE_NAMES)
            }
            if options.train_defense or options.styles:
                summary[label]["styles"] = {
                    name: {"rounds": len(data[index::3]),
                           **dict(zip(METRIC_NAMES, np.mean(data[index::3], axis=0).tolist()))}
                    for index, name in enumerate(STYLE_NAMES) if data[index::3]
                }
        summary["mid_evals"] = mid_blocks
        summary["visits"] = {
            "visited_states": int((visits.sum(axis=-1) > 0).sum()),
            "total_states": int(visits.size // visits.shape[-1]),
            "per_action_total": visits.reshape(-1, visits.shape[-1]).sum(axis=0).tolist(),
        }
        if extra:
            summary.update(extra)
        (directory / "results.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")

    with closing(EventFileWriter(str(directory))) as writer, socket.create_server(("127.0.0.1", options.port)) as server:
        print(f"Waiting for Unreal duel | {directory}", flush=True)
        while True:
            conn, _ = server.accept()
            with conn, conn.makefile("rb") as stream:
                conn.settimeout(3)
                fields = stream.readline(160).split()
                decision = int(fields[0])
                row = tuple(map(int, fields[1:5]))
                mask = np.fromiter((bit == ord("1") for bit in fields[5]), dtype=bool)
                prior = int(fields[6])
                if prior != previous:
                    raise RuntimeError(f"Expected outcome {previous}; got {prior}")
                dealt, received, posture = map(float, fields[7:10])
                result = int(fields[10])
                elapsed = float(fields[11]) if len(fields) > 11 else 0.30
                parries = int(fields[12]) if len(fields) > 12 else 0
                if options.opening_recovery_cost and len(fields) < 14:
                    raise RuntimeError("Opening recovery cost requires Unreal -OpeningTiming")
                recovery = float(fields[13]) if len(fields) > 13 else 0.0
                terminal = result >= 0
                is_opening = len(mask) == 23
                is_learning_turn = not is_opening if options.train_defense else is_opening
                totals += (dealt, received, posture, parries)
                if defense_action is not None:
                    defense_credit += (dealt, received, parries)
                    if terminal or not is_opening:
                        action_results[phase][defense_action] += (1, *defense_credit)
                        defense_action = None
                # Damage dealt or received between decisions of the trained table is attributed
                # to its outstanding action, including intervening choices of the fixed table.
                if learning_key is not None:
                    reward = dealt - received - 0.15 * posture - 0.01
                    if not options.train_defense:
                        reward -= options.opening_recovery_cost * recovery
                    if terminal:
                        reward += 3 if result == 1 else -3 if result == 0 else -0.5
                    accumulated += discount * reward
                    discount *= (gamma ** (elapsed / 0.30)
                                 if options.train_defense or options.opening_time_discount else gamma)
                    if terminal or is_learning_turn:
                        future = 0.0 if terminal else float(learned_table[row][mask].max())
                        step = alpha
                        if options.alpha_final:
                            # 학습률을 학습 진행에 따라 alpha -> alpha_final 로 줄여 후반의 흔들림을 막는다.
                            step = alpha + (options.alpha_final - alpha) * min(1.0, len(during) / options.rounds)
                        learned_table[learning_key] += step * (accumulated + discount * future - learned_table[learning_key])
                        learning_key = None

                if terminal:
                    history = (before if phase == "baseline" else during if phase == "train"
                               else mid_history if phase == "mid" else after)
                    history.append((int(result == 1), int(result == 2), *map(float, totals)))
                    totals.fill(0)
                    averages = np.mean(history[-24:], axis=0)
                    values = dict(zip(METRIC_NAMES, averages))
                    writer.add_event(Event(wall_time=time.time(), step=len(history), summary=Summary(value=[
                        Summary.Value(tag=f"{phase}/{key}", simple_value=float(value)) for key, value in values.items()])))
                    writer.flush()
                    seen_states = int((visits.sum(axis=-1) > 0).sum())
                    if phase == "train":
                        share = visits.reshape(-1, visits.shape[-1]).sum(axis=0) / max(visits.sum(), 1)
                        writer.add_event(Event(wall_time=time.time(), step=len(history), summary=Summary(value=[
                            Summary.Value(tag="visits/visited_states", simple_value=float(seen_states)),
                            *[Summary.Value(tag=f"visits/action_share_{i}", simple_value=float(s))
                              for i, s in enumerate(share)]])))
                        writer.flush()
                    if len(history) == 1 or len(history) % 12 == 0:
                        extra = f"  states={seen_states}/{visits.size // visits.shape[-1]}" if phase == "train" else ""
                        print(f"{phase:<8} {len(history):4} rounds  win={averages[0]:.1%}  "
                              f"dealt={averages[2]:.2f}  taken={averages[3]:.2f}{extra}", flush=True)
                    if phase == "baseline" and len(before) == options.eval_rounds:
                        phase = "train"
                        if options.train_defense:
                            rng = np.random.default_rng(1271 + options.seed)
                    elif phase == "train" and len(during) >= options.rounds:
                        np.save(directory / output_name, clean_table())
                        np.save(directory / visit_name, visits)
                        phase = "evaluation"
                        if options.train_defense:
                            rng = np.random.default_rng(902 + options.seed)
                    elif (phase == "train" and options.mid_every and len(during) % options.mid_every == 0):
                        # 학습을 잠깐 멈추고 탐색 없이 고정 시나리오로 실력을 잰다.
                        phase = "mid"
                        mid_history.clear()
                        mid_counts.fill(0)
                    elif phase == "mid" and len(mid_history) == options.mid_rounds:
                        data = np.array(mid_history)
                        decisions = int(mid_counts.sum())
                        top = int(mid_counts.argmax())
                        top_share = float(mid_counts[top] / decisions) if decisions else 0.0
                        block = {
                            "after_train_rounds": len(during),
                            "rounds": len(mid_history),
                            **dict(zip(METRIC_NAMES, data.mean(axis=0).tolist())),
                            "decisions": decisions,
                            "top_action": top,
                            "top_action_share": top_share,
                            "action_counts": mid_counts.tolist(),
                            "visited_states": seen_states,
                        }
                        mid_blocks.append(block)
                        writer.add_event(Event(wall_time=time.time(), step=len(during), summary=Summary(value=[
                            Summary.Value(tag="mid/win_rate", simple_value=block["win_rate"]),
                            Summary.Value(tag="mid/damage_taken", simple_value=block["damage_taken"]),
                            Summary.Value(tag="mid/top_action_share", simple_value=top_share)])))
                        writer.flush()
                        print(f"MID @{len(during):5} train rounds  win={block['win_rate']:.1%}  "
                              f"taken={block['damage_taken']:.2f}  top_action={top} share={top_share:.0%}  "
                              f"states={seen_states}", flush=True)
                        if options.target_win and block["win_rate"] >= options.target_win:
                            reason = (f"mid-evaluation win rate {block['win_rate']:.1%} reached the "
                                      f"target {options.target_win:.0%} after {len(during)} training rounds")
                            np.save(directory / output_name, clean_table())
                            np.save(directory / visit_name, visits)
                            write_summary({"reached_target": reason})
                            print(f"TARGET: {reason}", flush=True)
                            conn.sendall(f"{decision} -1\n".encode("ascii"))
                            return
                        if decisions >= 30 and top_share >= collapse_share:
                            reason = (f"action {top} chosen in {top_share:.0%} of greedy decisions "
                                      f"(limit {collapse_share:.0%}) after {len(during)} training rounds")
                            np.save(directory / output_name, clean_table())
                            np.save(directory / visit_name, visits)
                            write_summary({"stopped": reason})
                            print(f"STOP: {reason}", flush=True)
                            conn.sendall(f"{decision} -1\n".encode("ascii"))
                            return
                        phase = "train"
                    elif phase in ("evaluation", "play") and len(after) == options.eval_rounds:
                        write_summary()
                        conn.sendall(f"{decision} -1\n".encode("ascii"))
                        return
                    if phase == "train" and len(during) and len(during) % 24 == 0:
                        np.save(directory / output_name, clean_table())

                table = q_open if is_opening else q_defense
                epsilon = (max(min(0.1, options.epsilon_start), options.epsilon_start * (1 - len(during) / options.rounds))
                           if phase == "train" and is_learning_turn else 0.0)
                values = table[row]
                if never_learned is not None and phase != "train" and table is learned_table:
                    values = values.copy()
                    values[(never_learned & (visits == 0))[row]] = 0.0
                action = choose_opening_action(values, mask, rng, epsilon)
                if action is None:
                    raise RuntimeError("No allowed action")
                # 이동(번호 0~4)은 공격 사이에 여러 번 반복되므로 쏠림 판정에서 빼고 공격 선택만 센다.
                if phase == "mid" and is_learning_turn and (options.train_defense or action >= 5):
                    mid_counts[action] += 1
                if phase == "train" and is_learning_turn:
                    learning_key, accumulated, discount = (*row, action), 0.0, 1.0
                    visits[learning_key] += 1
                if not is_opening:
                    defense_action = action
                    defense_credit.fill(0)
                previous = decision
                conn.sendall(f"{decision} {action}\n".encode("ascii"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("run", type=Path)
    parser.add_argument("defense", type=Path)
    parser.add_argument("--rounds", type=int, default=240)
    parser.add_argument("--eval-rounds", type=int, default=24)
    parser.add_argument("--play", type=Path, help="Load a trained opening table for a playback run")
    parser.add_argument("--opening", type=Path, help="Saved opening table for a defense study")
    parser.add_argument("--train-defense", action="store_true")
    parser.add_argument("--opening-time-discount", action="store_true",
                        help="Discount future opening value by actual Unreal seconds")
    parser.add_argument("--opening-recovery-cost", type=float, default=0.0,
                        help="Penalty per second after the final hit window (requires Unreal -OpeningTiming)")
    parser.add_argument("--alpha-start", type=float, default=0.15, help="Initial learning rate")
    parser.add_argument("--epsilon-start", type=float, default=0.65,
                        help="Initial exploration rate (decays linearly to 0.1 or this value if lower)")
    parser.add_argument("--target-win", type=float, default=0.0,
                        help="Stop and save when a mid evaluation reaches this win rate (0 = never)")
    parser.add_argument("--alpha-final", type=float, default=0.0,
                        help="Linearly decay the learning rate from 0.15 to this value over the training rounds")
    parser.add_argument("--optimistic", type=float, default=0.0,
                        help="Start never-learned (exactly zero) table entries at this value while training")
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--seed", type=int, default=0, help="Offset for exploration and tie-breaking randomness")
    parser.add_argument("--styles", action="store_true", help="Report results per opponent style (3-way split)")
    parser.add_argument("--mid-every", type=int, default=0,
                        help="Run a mid evaluation after every N training rounds (must divide --rounds)")
    parser.add_argument("--mid-rounds", type=int, default=24, help="Rounds per mid evaluation (at most --eval-rounds)")
    parser.add_argument("--collapse-share", type=float, default=0.0,
                        help="Stop when one action exceeds this share of greedy decisions (0 = 0.5 opening / 0.75 defense)")
    args = parser.parse_args()
    if args.rounds < 1 or args.eval_rounds < 1:
        parser.error("round counts must be positive")
    if args.train_defense and (not args.opening or args.play):
        parser.error("--train-defense requires --opening and cannot be combined with --play")
    if not np.isfinite(args.opening_recovery_cost) or args.opening_recovery_cost < 0:
        parser.error("--opening-recovery-cost must be finite and nonnegative")
    if (args.train_defense or args.play) and (args.opening_time_discount or args.opening_recovery_cost):
        parser.error("opening reward options require opening training")
    if args.mid_every:
        if args.rounds % args.mid_every or args.mid_rounds < 1 or args.mid_rounds > args.eval_rounds:
            parser.error("--mid-every must divide --rounds and 1 <= --mid-rounds <= --eval-rounds")
    run_duels(args)
