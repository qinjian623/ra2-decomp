#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Create one offline HTML file from a pair of linux.ai.demo JSONL logs."""
import argparse
from collections import Counter
import json
from pathlib import Path


def read(path):
    with path.open(encoding="utf-8") as f:
        return [json.loads(line) for line in f if line.strip()]


def require(ok, message):
    if not ok:
        raise ValueError(message)


def objects(units, *keys):
    return Counter(tuple(u[k] for k in keys) for u in units)


def collect(player_file, label_file):
    header, *steps = read(player_file)
    labels = read(label_file)
    require(len(steps) >= 2 and len(steps) == len(labels), "Decision count mismatch")
    require(header.get("mode") == labels[0].get("mode") and
            header["seed"] == labels[0].get("seed", header["seed"]), "Different games")
    source_seat = header.get("seat", labels[0]["state"]["seat"])
    geometry = header["geometry"]
    cells = geometry["cells"]
    require(geometry["width"] * geometry["height"] == len(cells), "Invalid map dimensions")
    index = {tuple(p): i for i, p in enumerate(cells) if p is not None}
    require(len(index) == sum(p is not None for p in cells), "Duplicate map coordinates")
    terrain = {i: [z, land] for i, z, land in labels[0]["state"]["terrain"]}
    require(set(terrain) == set(index.values()), "Incomplete label terrain")
    total = 0
    for i, (step, labels_row) in enumerate(zip(steps, labels)):
        obs, world = step["obs"], labels_row["state"]
        where = f"Mismatch at decision {i}"
        require(step["decision"] == labels_row["decision"] == i, where + " (index)")
        require(obs["frame"] == world["frame"], where + " (frame)")
        seat = world["seat"]
        require(seat == source_seat and seat in (0, 1), where + " (seat)")
        require(obs["credits"] == world["money"][seat], where + " (credits)")
        friends = (u for u in world["objects"] if u["owner"] == seat and not obs["defeated"])
        keys = ("x", "y", "hp", "mission", "kind")
        require(objects(friends, *keys) == objects(obs["own"], *keys), where + " (own units)")
        known = (u for u in world["objects"] if u["contact"])
        require(objects(known, "x", "y") == objects(obs["contacts"], "x", "y"), where + " (contacts)")
        mask = obs["sight"]
        require(len(mask) == len(cells) and all(s in ("012" if p else ".")
                for s, p in zip(mask, cells)), where + " (mask)")
        require(all(mask[index[u["x"], u["y"]]] == "2" for u in obs["contacts"]),
                where + " (hidden contact)")
        require({k: [z, land] for k, z, land in obs["terrain"]} ==
                {k: terrain[k] for k, s in enumerate(mask) if s in "12"}, where + " (terrain)")
        require(sorted(obs["ore"]) == sorted(o for o in world["ore"] if mask[o[0]] == "2"),
                where + " (ore)")
        if i == len(steps) - 1:
            require("actions" not in step and "info" not in step, where + " (missing final state)")
            continue
        require(obs["frame"] + step["info"]["advanced"] == steps[i+1]["obs"]["frame"],
                where + " (elapsed frames)")
        require(len(step["actions"]) == len(step["info"]["orders"]), where + " (receipts)")
        require(bool(step["terminated"] or step["truncated"]) == (i == len(steps)-2),
                where + " (episode boundary)")
        total += len(step["actions"])
    return dict(seed=header["seed"], game=header.get("mode"), geometry=geometry, steps=steps,
                labels=[r["state"] for r in labels], orders=total)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("player", type=Path)
    p.add_argument("labels", type=Path)
    p.add_argument("-o", "--out", type=Path, default=Path("match.html"))
    args = p.parse_args()
    data = collect(args.player, args.labels)
    payload = json.dumps(data, ensure_ascii=True, separators=(",", ":"), allow_nan=False)
    payload = payload.replace("<", r"\u003c").replace(">", r"\u003e").replace("&", r"\u0026")
    template = Path(__file__).with_name("replay.template.html").read_text(encoding="utf-8")
    require(template.count("@@REPLAY_DATA@@") == 1, "Invalid template")
    with args.out.open("x", encoding="utf-8") as output:
        output.write(template.replace("@@REPLAY_DATA@@", payload))
    print(f"{args.out}  seed={data['seed']}  decisions={len(data['steps'])-1}  "
          f"orders={data['orders']}  bytes={args.out.stat().st_size}")


if __name__ == "__main__":
    main()
