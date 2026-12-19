"""Train one duel policy while its companion table stays fixed."""

import argparse
from contextlib import ExitStack, closing
from pathlib import Path
import json
import math
import socket
import threading
import time

import numpy as np
from tensorboard.compat.proto.event_pb2 import Event
from tensorboard.compat.proto.summary_pb2 import Summary
from tensorboard.summary.writer.event_file_writer import EventFileWriter

from opening_table import choose_opening_action, create_opening_table


METRIC_NAMES = ("win_rate", "draw_rate", "damage_dealt", "damage_taken", "posture_lost", "parries")
STYLE_NAMES = ("single_strikes", "mixed_combos", "chasing_combos")
DEFENSE_NAMES = ("wait", "guard", "back_dodge", "left_dodge", "right_dodge")


class Worker:
    """State of one Unreal connection. The table and counters shared by all workers are guarded by one lock."""

    def __init__(self, index, options):
        self.index = index
        self.rng = np.random.default_rng(902 + options.seed + 7919 * index)
        self.phase = "play" if options.play else "baseline"
        self.before, self.during, self.after, self.mid_history = [], [], [], []
        self.mid_counts = None
        self.mid_index = 0
        self.totals = np.zeros(4)
        self.previous = 0
        self.learning_key = None
        self.defense_action = None
        self.defense_credit = np.zeros(3)
        self.accumulated = 0.0
        self.discount = 1.0
        self.finished = False


def run_duels(options):
    directory = options.run
    directory.mkdir(parents=True, exist_ok=False)
    opening = options.play or options.opening
    q_open = np.load(opening) if opening else create_opening_table()
    q_defense = np.load(options.defense)
    np.save(directory / "defense_q.npy", q_defense)
    if opening:
        np.save(directory / "opening_q.npy", q_open)
    # --mix: the mix-up table (Unreal -MixDecisions; 3 actions: normal, delay, feint). It learns together with the
    # opening table (one decision sequence: opening -> mix -> next opening ...) and stays fixed otherwise.
    q_mix = np.load(options.mix) if options.mix else None
    if q_mix is not None:
        np.save(directory / "mix_q.npy", q_mix)
    tables = {"open": q_open, "def": q_defense, "mix": q_mix}
    count = options.workers
    # Every worker is its own Unreal instance on port, port + 1, ... and runs the same round schedule at 1/count
    # of the length (scenario seeds are interleaved by Unreal with -ScenarioStride/-ScenarioOffset).
    per = {name: max(1, value // count) for name, value in (
        ("eval", options.eval_rounds), ("train", options.rounds), ("mid_rounds", options.mid_rounds))}
    per["mid_every"] = options.mid_every // count if options.mid_every else 0
    workers = [Worker(i, options) for i in range(count)]
    lock = threading.Lock()
    train_total = [0]
    stop_flag = [None]
    mid_pending = {}
    mid_blocks = []
    action_results = {mode: np.zeros((5, 4)) for mode in ("baseline", "train", "mid", "evaluation", "play")}
    alpha, gamma = options.alpha_start, 0.97
    main_kind = "def" if options.train_defense else "open"
    learned = {main_kind: tables[main_kind]}
    if q_mix is not None and not options.train_defense and not options.play:
        learned["mix"] = q_mix
    output_names = {"def": "defense_q.npy", "open": "opening_q.npy", "mix": "mix_q.npy"}
    learned_table = learned[main_kind]
    # Q표 칸(상태×행동)마다 학습 중 몇 번 골라졌는지 센다. 0인 칸은 한 번도 학습되지 않은 칸이다.
    all_visits = {kind: np.zeros(table.shape, dtype=np.int64) for kind, table in learned.items()}
    visits = all_visits[main_kind]
    # --optimistic: 칸이 정확히 0(=한 번도 학습 안 됨)이면 학습 중에만 높은 값을 줘서 안 가본 행동을 시도하게 한다.
    # 저장·탐색 없는 평가에서는 방문 없는 칸을 다시 0으로 본다.
    never = {kind: (table == 0) for kind, table in learned.items()} if options.optimistic else {}
    for kind, mask_zero in never.items():
        learned[kind][mask_zero] = options.optimistic
    never_learned = never.get(main_kind)
    mix_choices = {mode: np.zeros(3, dtype=np.int64) for mode in ("baseline", "train", "mid", "evaluation", "play")}

    def clean_table(kind=main_kind):
        table = learned[kind]
        if kind not in never:
            return table
        saved = table.copy()
        saved[never[kind] & (all_visits[kind] == 0)] = 0.0
        return saved
    collapse_share = options.collapse_share or (0.75 if options.train_defense else 0.5)
    # --diversity-bonus b: while training the opening table, choosing attack a adds b * -ln(p_a) to its reward, where
    # p_a is its recent share (exponentially decayed counts, Laplace smoothed). Frequent attacks pay less, rare ones more.
    recent = np.zeros(23)
    attack_ids = np.arange(5, 23)

    def merged(label):
        return [row for w in workers for row in getattr(w, label)]

    def write_summary(extra=None):
        summary = {}
        for label, name in (("baseline", "before"), ("train", "during"), ("evaluation", "after")):
            data = merged(name)
            if not data:
                continue
            summary[label] = {"rounds": len(data), **dict(zip(METRIC_NAMES, np.mean(data, axis=0).tolist()))}
            summary[label]["defense_actions"] = {
                name: dict(zip(("uses", "dealt_until_next_defense", "taken_until_next_defense", "parries"),
                               action_results[label][index].tolist()))
                for index, name in enumerate(DEFENSE_NAMES)
            }
            if (options.train_defense or options.styles) and count == 1:
                summary[label]["styles"] = {
                    name: {"rounds": len(data[index::3]),
                           **dict(zip(METRIC_NAMES, np.mean(data[index::3], axis=0).tolist()))}
                    for index, name in enumerate(STYLE_NAMES) if data[index::3]
                }
        summary["mid_evals"] = mid_blocks
        if q_mix is not None:
            summary["mix_choices"] = {mode: dict(zip(("normal", "delay", "feint"), counts.tolist()))
                                      for mode, counts in mix_choices.items() if counts.sum()}
        summary["workers"] = count
        summary["visits"] = {
            "visited_states": int((visits.sum(axis=-1) > 0).sum()),
            "total_states": int(visits.size // visits.shape[-1]),
            "per_action_total": visits.reshape(-1, visits.shape[-1]).sum(axis=0).tolist(),
        }
        if extra:
            summary.update(extra)
        (directory / "results.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")

    def save_all():
        for kind in learned:
            np.save(directory / output_names[kind], clean_table(kind))
            np.save(directory / output_names[kind].replace("_q.npy", "_visits.npy"), all_visits[kind])

    def handle(w, fields, writer):
        """Process one request of worker w under the lock; returns the reply line, or None to stop the worker."""
        # Unreal -LiveAdapt: a trailing "b=<action>:<value>,..." carries the game's live-learning values for this choice.
        adapt = fields[-1][2:] if fields and fields[-1][:2] == b"b=" else None
        if adapt is not None:
            fields = fields[:-1]
        decision = int(fields[0])
        row = tuple(map(int, fields[1:5]))
        mask = np.fromiter((bit == ord("1") for bit in fields[5]), dtype=bool)
        bias = None
        if adapt:
            bias = np.zeros(len(mask), dtype=np.float32)
            for item in adapt.split(b","):
                action, value = item.split(b":")
                bias[int(action)] = float(value)
        prior = int(fields[6])
        if prior != w.previous:
            raise RuntimeError(f"Expected outcome {w.previous}; got {prior}")
        dealt, received, posture = map(float, fields[7:10])
        result = int(fields[10])
        elapsed = float(fields[11]) if len(fields) > 11 else 0.30
        parries = int(fields[12]) if len(fields) > 12 else 0
        if options.opening_recovery_cost and len(fields) < 14:
            raise RuntimeError("Opening recovery cost requires Unreal -OpeningTiming")
        recovery = float(fields[13]) if len(fields) > 13 else 0.0
        terminal = result >= 0
        kind = {23: "open", 5: "def", 3: "mix"}[len(mask)]
        if kind == "mix" and q_mix is None:
            raise RuntimeError("Mix-up request without --mix table")
        is_opening = kind == "open"
        is_learning_turn = kind in learned
        w.totals += (dealt, received, posture, parries)
        if w.defense_action is not None:
            w.defense_credit += (dealt, received, parries)
            if terminal or kind == "def":
                action_results[w.phase][w.defense_action] += (1, *w.defense_credit)
                w.defense_action = None
        # Damage dealt or received between decisions of the trained table is attributed
        # to its outstanding action, including intervening choices of the fixed table.
        if w.learning_key is not None:
            reward = dealt - received - 0.15 * posture - 0.01
            if not options.train_defense:
                reward -= options.opening_recovery_cost * recovery
            if terminal:
                reward += 3 if result == 1 else -3 if result == 0 else -0.5
            w.accumulated += w.discount * reward
            w.discount *= (gamma ** (elapsed / 0.30)
                           if options.train_defense or options.opening_time_discount else gamma)
            if terminal or is_learning_turn:
                future = 0.0 if terminal else float(tables[kind][row][mask].max())
                step = alpha
                if options.alpha_final:
                    # 학습률을 학습 진행에 따라 alpha -> alpha_final 로 줄여 후반의 흔들림을 막는다.
                    step = alpha + (options.alpha_final - alpha) * min(1.0, train_total[0] / options.rounds)
                key_kind, key = w.learning_key
                learned[key_kind][key] += step * (w.accumulated + w.discount * future - learned[key_kind][key])
                w.learning_key = None

        if terminal:
            history = (w.before if w.phase == "baseline" else w.during if w.phase == "train"
                       else w.mid_history if w.phase == "mid" else w.after)
            history.append((int(result == 1), int(result == 2), *map(float, w.totals)))
            w.totals.fill(0)
            if w.phase == "train":
                train_total[0] += 1
            lists = {"baseline": merged("before"), "train": merged("during"), "mid": merged("mid_history"),
                     "evaluation": merged("after"), "play": merged("after")}
            all_history = lists[w.phase]
            averages = np.mean(all_history[-24:], axis=0)
            values = dict(zip(METRIC_NAMES, averages))
            writer.add_event(Event(wall_time=time.time(), step=len(all_history), summary=Summary(value=[
                Summary.Value(tag=f"{w.phase}/{key}", simple_value=float(value)) for key, value in values.items()])))
            writer.flush()
            seen_states = int((visits.sum(axis=-1) > 0).sum())
            if w.phase == "train":
                share = visits.reshape(-1, visits.shape[-1]).sum(axis=0) / max(visits.sum(), 1)
                writer.add_event(Event(wall_time=time.time(), step=len(all_history), summary=Summary(value=[
                    Summary.Value(tag="visits/visited_states", simple_value=float(seen_states)),
                    *[Summary.Value(tag=f"visits/action_share_{i}", simple_value=float(s))
                      for i, s in enumerate(share)]])))
                writer.flush()
            if len(all_history) == 1 or len(all_history) % 12 == 0:
                extra = f"  states={seen_states}/{visits.size // visits.shape[-1]}" if w.phase == "train" else ""
                print(f"{w.phase:<8} {len(all_history):4} rounds  win={averages[0]:.1%}  "
                      f"dealt={averages[2]:.2f}  taken={averages[3]:.2f}{extra}", flush=True)
            if w.phase == "baseline" and len(w.before) == per["eval"]:
                w.phase = "train"
                if options.train_defense:
                    w.rng = np.random.default_rng(1271 + options.seed + 7919 * w.index)
            elif w.phase == "train" and len(w.during) >= per["train"]:
                save_all()
                w.phase = "evaluation"
                if options.train_defense:
                    w.rng = np.random.default_rng(902 + options.seed + 7919 * w.index)
            elif w.phase == "train" and per["mid_every"] and len(w.during) % per["mid_every"] == 0:
                # 학습을 잠깐 멈추고 탐색 없이 고정 시나리오로 실력을 잰다.
                w.phase = "mid"
                w.mid_history.clear()
                w.mid_counts = np.zeros(learned_table.shape[-1], dtype=np.int64)
            elif w.phase == "mid" and len(w.mid_history) == per["mid_rounds"]:
                key = w.mid_index
                w.mid_index += 1
                mid_pending.setdefault(key, []).append((list(w.mid_history), w.mid_counts, len(w.during)))
                w.phase = "train"
                if len(mid_pending[key]) == count:
                    parts = mid_pending.pop(key)
                    data = np.array([row for part in parts for row in part[0]])
                    counts = sum(part[1] for part in parts)
                    decisions = int(counts.sum())
                    top = int(counts.argmax())
                    top_share = float(counts[top] / decisions) if decisions else 0.0
                    block = {
                        "after_train_rounds": sum(part[2] for part in parts),
                        "rounds": len(data),
                        **dict(zip(METRIC_NAMES, data.mean(axis=0).tolist())),
                        "decisions": decisions,
                        "top_action": top,
                        "top_action_share": top_share,
                        "action_counts": counts.tolist(),
                        "visited_states": seen_states,
                    }
                    mid_blocks.append(block)
                    writer.add_event(Event(wall_time=time.time(), step=block["after_train_rounds"], summary=Summary(value=[
                        Summary.Value(tag="mid/win_rate", simple_value=block["win_rate"]),
                        Summary.Value(tag="mid/damage_taken", simple_value=block["damage_taken"]),
                        Summary.Value(tag="mid/top_action_share", simple_value=top_share)])))
                    writer.flush()
                    print(f"MID @{block['after_train_rounds']:5} train rounds  win={block['win_rate']:.1%}  "
                          f"taken={block['damage_taken']:.2f}  top_action={top} share={top_share:.0%}  "
                          f"states={seen_states}", flush=True)
                    if options.target_win and block["win_rate"] >= options.target_win:
                        stop_flag[0] = ("reached_target", f"mid-evaluation win rate {block['win_rate']:.1%} reached the "
                                        f"target {options.target_win:.0%} after {block['after_train_rounds']} training rounds")
                    elif decisions >= 30 and top_share >= collapse_share:
                        stop_flag[0] = ("stopped", f"action {top} chosen in {top_share:.0%} of greedy decisions "
                                        f"(limit {collapse_share:.0%}) after {block['after_train_rounds']} training rounds")
                    if stop_flag[0]:
                        save_all()
                        write_summary({stop_flag[0][0]: stop_flag[0][1]})
                        print(("TARGET: " if stop_flag[0][0] == "reached_target" else "STOP: ") + stop_flag[0][1], flush=True)
            elif w.phase in ("evaluation", "play") and len(w.after) == per["eval"]:
                w.finished = True
                if all(other.finished for other in workers) and not stop_flag[0]:
                    write_summary()
                return None
            if stop_flag[0]:
                return None
            if w.phase == "train" and train_total[0] and train_total[0] % 24 == 0:
                for name in learned:
                    np.save(directory / output_names[name], clean_table(name))

        table = tables[kind]
        epsilon = (max(min(0.1, options.epsilon_start), options.epsilon_start * (1 - train_total[0] / options.rounds))
                   if w.phase == "train" and is_learning_turn else 0.0)
        values = table[row]
        if kind in never and w.phase != "train":
            values = values.copy()
            values[(never[kind] & (all_visits[kind] == 0))[row]] = 0.0
        if bias is not None:
            # the game adds what live learning found to the table's values (Q-learning targets stay the table's own)
            values = values + bias
        if options.near_delta and w.phase in ("play", "evaluation", "mid") and is_opening:
            # uniform choice among the allowed actions whose value is within delta of the best
            allowed = np.flatnonzero(mask)
            near = allowed[values[allowed] >= values[allowed].max() - options.near_delta]
            action = int(w.rng.choice(near))
        elif options.temperature and w.phase in ("play", "evaluation", "mid") and is_opening:
            # softmax sampling over the allowed actions: near-equal values mix, clear winners stay clear winners
            allowed = np.flatnonzero(mask)
            logits = values[allowed] / options.temperature
            weights = np.exp(logits - logits.max())
            action = int(w.rng.choice(allowed, p=weights / weights.sum()))
        else:
            action = choose_opening_action(values, mask, w.rng, epsilon)
        if action is None:
            raise RuntimeError("No allowed action")
        # 이동(번호 0~4)은 공격 사이에 여러 번 반복되므로 쏠림 판정에서 빼고 공격 선택만 센다.
        if kind == "mix":
            mix_choices[w.phase][action] += 1
        if w.phase == "mid" and is_learning_turn and kind != "mix" and (options.train_defense or action >= 5):
            w.mid_counts[action] += 1
        if w.phase == "train" and is_learning_turn:
            bonus = 0.0
            if options.diversity_bonus and is_opening and action >= 5:
                recent[:] *= options.diversity_decay
                recent[action] += 1.0
                share = (recent[action] + 1.0) / (recent[attack_ids].sum() + len(attack_ids))
                bonus = options.diversity_bonus * -math.log(share)
            w.learning_key, w.accumulated, w.discount = (kind, (*row, action)), bonus, 1.0
            all_visits[kind][(*row, action)] += 1
        if kind == "def":
            w.defense_action = action
            w.defense_credit.fill(0)
        w.previous = decision
        return f"{decision} {action}\n"

    def serve(w, server, writer):
        try:
            server.settimeout(180)  # an Unreal instance that exited early must not hang the whole run
            while True:
                try:
                    conn, _ = server.accept()
                except socket.timeout:
                    with lock:
                        w.finished = True
                        print(f"worker {w.index} timed out waiting for Unreal; treating it as finished", flush=True)
                        if all(other.finished for other in workers) and not stop_flag[0]:
                            write_summary()
                    return
                with conn, conn.makefile("rb") as stream:
                    conn.settimeout(3)
                    fields = stream.readline(1024).split()
                    with lock:
                        reply = handle(w, fields, writer)
                    conn.sendall((reply if reply is not None else f"{fields[0]} -1\n").encode("ascii"))
                    if reply is None:
                        return
        except BaseException as error:  # surface worker failures instead of hanging the other workers
            with lock:
                stop_flag[0] = stop_flag[0] or ("stopped", f"worker {w.index} failed: {error!r}")
            raise

    with closing(EventFileWriter(str(directory))) as writer, ExitStack() as stack:
        servers = [stack.enter_context(socket.create_server(("127.0.0.1", options.port + i))) for i in range(count)]
        print(f"Waiting for Unreal duel | {directory}", flush=True)
        threads = [threading.Thread(target=serve, args=(w, server, writer), daemon=True)
                   for w, server in zip(workers, servers)]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("run", type=Path)
    parser.add_argument("defense", type=Path)
    parser.add_argument("--rounds", type=int, default=240)
    parser.add_argument("--eval-rounds", type=int, default=24)
    parser.add_argument("--play", type=Path, help="Load a trained opening table for a playback run")
    parser.add_argument("--opening", type=Path, help="Saved opening table for a defense study")
    parser.add_argument("--mix", type=Path, help="Mix-up table (Unreal -MixDecisions); learned with the opening table")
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
    parser.add_argument("--temperature", type=float, default=0.0,
                        help="Opening decisions in play/evaluation sample from softmax(Q / T) instead of taking the maximum")
    parser.add_argument("--near-delta", type=float, default=0.0,
                        help="Opening decisions in play/evaluation pick uniformly among actions within this value of the best")
    parser.add_argument("--diversity-bonus", type=float, default=0.0,
                        help="Opening training: reward b * -ln(recent share) for choosing an attack (spreads the attacks)")
    parser.add_argument("--diversity-decay", type=float, default=0.998,
                        help="Per attack decision decay of the recent attack counts used by the diversity bonus")
    parser.add_argument("--workers", type=int, default=1,
                        help="Unreal instances on ports port..port+workers-1; round counts are split evenly")
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--seed", type=int, default=0, help="Offset for exploration and tie-breaking randomness")
    parser.add_argument("--styles", action="store_true", help="Report results per opponent style (3-way split)")
    parser.add_argument("--mid-every", type=int, default=0,
                        help="Run a mid evaluation after every N training rounds (must divide --rounds)")
    parser.add_argument("--mid-rounds", type=int, default=24, help="Rounds per mid evaluation (at most --eval-rounds)")
    parser.add_argument("--collapse-share", type=float, default=0.0,
                        help="Stop when one action exceeds this share of greedy decisions (0 = 0.5 opening / 0.75 defense)")
    args = parser.parse_args()
    if args.workers < 1 or any(value % args.workers for value in (args.rounds, args.eval_rounds, args.mid_every, args.mid_rounds)):
        parser.error("--workers must divide --rounds, --eval-rounds, --mid-every and --mid-rounds")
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
