#!/usr/bin/env python3
"""Plots for the six step-2 scenarios. Reads data/ and writes PNG files."""

import csv
import os
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np

DATA = sys.argv[1] if len(sys.argv) > 1 else "data"
OUT = sys.argv[2] if len(sys.argv) > 2 else "/opt/cursor/artifacts"


def rows(name):
    path = os.path.join(DATA, name)
    with open(path) as f:
        return [r for r in csv.DictReader(f) if str(r.get("step", "")).isdigit()]


def save(fig, name):
    path = os.path.join(OUT, name)
    fig.tight_layout()
    fig.savefig(path, dpi=120)
    plt.close(fig)
    print(path)


def circle():
    r = rows("circle_pit.csv")
    t = np.array([int(x["step"]) * 0.01 for x in r])
    ang = np.array([float(x["ang"]) for x in r])
    core = np.array([float(x["core"]) for x in r])
    ring = np.array([float(x["ring"]) for x in r])
    fig, ax = plt.subplots(1, 2, figsize=(8.2, 3.2))
    ax[0].plot(t, ang, color="#D1495B")
    ax[0].set_title("mosher angular momentum")
    ax[0].set_xlabel("time (s)")
    ax[1].plot(t, core, color="#2B3A67", label="core")
    ax[1].plot(t, ring, color="#2A9D8F", label="ring")
    ax[1].legend(frameon=False)
    ax[1].set_title("density")
    ax[1].set_xlabel("time (s)")
    save(fig, "circle_pit.png")
    late = ang[len(ang) // 2 :]
    print(f"circle late_mean={late.mean():.1f} late_cv={late.std() / (abs(late.mean()) + 1e-6):.3f} core_end={core[-1]:.6f} ring_end={ring[-1]:.6f}")


def doors():
    fig, ax = plt.subplots(1, 2, figsize=(8.2, 3.2))
    panics, imb = [], []
    for p, name in [(0.0, "doors_p0.csv"), (0.45, "doors_p045.csv"), (0.9, "doors_p09.csv")]:
        r = rows(name)
        if not r:
            continue
        a = int(r[-1]["door_a"])
        b = int(r[-1]["door_b"])
        share = a / (a + b) if a + b else 0.5
        panics.append(p)
        imb.append(abs(share - 0.5))
    ax[0].plot(panics, imb, "o-", color="#D1495B")
    ax[0].set_xlabel("panic")
    ax[0].set_ylabel("|door share − 0.5|")
    ax[0].set_title("herding unbalances the doors")
    speeds, times, clogs = [], [], []
    for v, name in [(22, "doors_v22.csv"), (45, "doors_v45.csv"), (80, "doors_v80.csv"), (140, "doors_v140.csv")]:
        r = rows(name)
        if not r:
            continue
        need = int(0.9 * 70)
        t = None
        for row in r:
            if int(row["exited"]) >= need:
                t = int(row["step"]) * 0.01
                break
        speeds.append(v)
        times.append(t if t is not None else int(r[-1]["step"]) * 0.01)
        clogs.append(int(r[-1]["clog"]))
    ax[1].plot(speeds, times, "o-", color="#2B3A67")
    ax[1].set_xlabel("desired speed v0")
    ax[1].set_ylabel("time to 90% out (s)")
    ax[1].set_title("evac time vs speed")
    save(fig, "two_doors.png")
    print("doors imbalance", list(zip(panics, imb)))
    print("doors evac", list(zip(speeds, times, clogs)))


def make_way():
    fig, ax = plt.subplots(figsize=(5.2, 3.2))
    ns, ts = [], []
    for n in (40, 80, 130):
        r = rows(f"make_way_n{n}.csv")
        if not r:
            continue
        tr = int(r[-1]["transit_step"])
        # transit_step column is the running value; last finite positive is the crossing
        for row in r:
            if int(row["transit_step"]) >= 0:
                tr = int(row["transit_step"])
                break
        ns.append(n)
        ts.append(tr * 0.01)
    ax.plot(ns, ts, "o-", color="#2A9D8F")
    ax.set_xlabel("crowd size")
    ax.set_ylabel("leader transit (s)")
    ax.set_title("transit time vs density")
    save(fig, "make_way.png")
    print("make_way", list(zip(ns, ts)))


def phantom():
    r = rows("phantom_jam.csv")
    bins = []
    peaks = []
    times = []
    for row in r:
        s = int(row["step"])
        times.append(s * 0.01)
        peaks.append(int(row["peak_bin"]))
        bins.append([int(row[f"b{i}"]) for i in range(40)])
    field = np.array(bins, dtype=float).T
    fig, ax = plt.subplots(figsize=(6.4, 3.6))
    im = ax.imshow(field, aspect="auto", origin="lower", cmap="YlOrBr",
                   extent=[times[0], times[-1], 0, 40])
    ax.set_xlabel("time (s)")
    ax.set_ylabel("station along the ring")
    ax.set_title("stop-and-go density")
    fig.colorbar(im, ax=ax, fraction=0.046, pad=0.04)
    xs = np.array(times)
    ys = np.array(peaks, dtype=float)
    mask = xs >= 2.0
    if mask.sum() > 5:
        coef = np.polyfit(xs[mask], ys[mask], 1)
        slope = coef[0]
        ax.plot(xs[mask], np.polyval(coef, xs[mask]), color="#2B3A67", lw=1.5)
    else:
        slope = 0.0
    bin_m = 2020.0 / 40.0
    print(f"phantom slope_bins_per_s={slope:.4f} wave_px_s={slope * bin_m:.2f}")
    save(fig, "phantom_jam.png")


def desire():
    fig, ax = plt.subplots(1, 2, figsize=(8.2, 3.4))
    path = os.path.join(DATA, "desire_trail.txt")
    grid = []
    with open(path) as f:
        w, h = map(int, f.readline().split())
        for line in f:
            grid.append([float(x) for x in line.split()])
    g = np.array(grid)
    im = ax[0].imshow(g, origin="lower", cmap="YlGn_r", vmin=0.1, vmax=1.0)
    ax[0].set_title("trail field (lower cost is darker)")
    ax[0].set_xticks([])
    ax[0].set_yticks([])
    fig.colorbar(im, ax=ax[0], fraction=0.046)
    seeds, flows = [], []
    for seed, name in [(7, "desire_s7.txt"), (11, "desire_s11.txt"), (21, "desire_s21.txt")]:
        with open(os.path.join(DATA, name)) as f:
            for line in f:
                if "flow_len=" in line:
                    flows.append(float(line.split("flow_len=")[1].split()[0]))
                    seeds.append(seed)
                    break
    ax[1].bar([str(s) for s in seeds], flows, color="#2A9D8F")
    ax[1].axhline(760, color="#2B3A67", ls="--", label="paved 760")
    ax[1].legend(frameon=False)
    ax[1].set_ylabel("flow path length (px)")
    ax[1].set_xlabel("seed")
    ax[1].set_title("shortcut vs pavement")
    save(fig, "desire_paths.png")
    print("desire flows", list(zip(seeds, flows)))


def herd():
    r = rows("herd.csv")
    t = [int(x["step"]) * 0.01 for x in r]
    rg = [float(x["rg"]) for x in r]
    fig, ax = plt.subplots(figsize=(5.2, 3.2))
    ax.plot(t, rg, color="#2B3A67")
    ax.set_xlabel("time (s)")
    ax.set_ylabel("radius of gyration (px)")
    ax.set_title("herd stays together through the turn")
    save(fig, "herd.png")
    print(f"herd rg_end={rg[-1]:.2f} rg_max={max(rg):.2f}")


if __name__ == "__main__":
    circle()
    doors()
    make_way()
    phantom()
    desire()
    herd()
