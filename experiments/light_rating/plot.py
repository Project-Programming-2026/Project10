"""軽い推定方法の実験のグラフ（SVG）を作る。Python標準ライブラリだけを使う。
使い方：python3 plot.py
入力は runs/comparisons/light_rating/ の集計（results/・ep_probit/results/・ep_logistic/results/）、出力は同じ場所の figures/。
figures/ が既にあれば上書きせずに止まる。記録用のグラフを更新するときは、中身を確かめてから
experiments/light_rating/figures/ へ写す。
- 差は、同じ試行どうしの相対差の平均（%）。改善した試行の数とsdはツールチップに出す。
- 色は既定パレットの検証済みの順（青・橙・水色・黄）。生成モデルはプロビット＝青、ロジスティック＝橙＋斜線。
  線のグラフは手法ごとに色を変え、線の種類（実線・破線・点線など）でも区別する。
  白地とのコントラストが3:1未満の色があるため、すべての棒・線・点に名前か値のラベルを付ける。
"""
import csv
import math
import statistics as st
import sys
from collections import defaultdict
from html import escape
from pathlib import Path

BLUE, ORANGE, AQUA = "#257de0", "#f47230", "#00b894"
TEXT, TEXT2, GRID, AXIS = "#191919", "#666666", "#e5e5e5", "#999999"
FONT = "Hiragino Sans, 'Hiragino Kaku Gothic ProN', 'Noto Sans CJK JP', 'Yu Gothic', sans-serif"
CHECKPOINTS = list(range(10, 201, 10))

root = Path(__file__).resolve().parents[2] / "runs" / "comparisons" / "light_rating"
if (root / "figures").exists():
    sys.exit(f"既に存在するため上書きしません: {root / 'figures'}")


def read(name):
    return list(csv.DictReader(open(root / name, encoding="utf-8")))


# ---------- SVGの部品 ----------
class Svg:
    def __init__(self, width, height, title, subtitle):
        self.w, self.h = width, height
        self.parts = [f'<rect width="{width}" height="{height}" fill="#ffffff"/>']
        self.text(24, 34, title, size=18, weight="bold")
        self.text(24, 56, subtitle, size=13, color=TEXT2)

    def text(self, x, y, s, size=13, color=TEXT, anchor="start", weight="normal"):
        self.parts.append(f'<text x="{x:.1f}" y="{y:.1f}" font-size="{size}" fill="{color}" '
                          f'text-anchor="{anchor}" font-weight="{weight}">{escape(s)}</text>')

    def line(self, x1, y1, x2, y2, color=GRID, width=1, dash=None):
        d = f' stroke-dasharray="{dash}"' if dash else ""
        self.parts.append(f'<line x1="{x1:.1f}" y1="{y1:.1f}" x2="{x2:.1f}" y2="{y2:.1f}" stroke="{color}" '
                          f'stroke-width="{width}"{d}/>')

    def raw(self, s):
        self.parts.append(s)

    def save(self, name, desc):
        head = (f'<svg xmlns="http://www.w3.org/2000/svg" width="{self.w}" height="{self.h}" '
                f'viewBox="0 0 {self.w} {self.h}" font-family="{FONT}" role="img">'
                f'<title>{escape(desc)}</title>'
                '<defs><pattern id="hatch" width="6" height="6" patternUnits="userSpaceOnUse" '
                'patternTransform="rotate(45)"><rect width="6" height="6" fill="#ffffff" fill-opacity="0.55"/>'
                '<line x1="0" y1="0" x2="0" y2="6" stroke="#ffffff" stroke-width="2.5"/></pattern></defs>')
        (root / "figures").mkdir(exist_ok=True)
        (root / "figures" / name).write_text(head + "".join(self.parts) + "</svg>\n", encoding="utf-8")


def bar(svg, x0, x1, y, h, color, hatch, tip):
    """x0（基準）からx1までの横棒。データ側の端だけ4pxの角丸にする。"""
    left, right = min(x0, x1), max(x0, x1)
    w = max(right - left, 1)
    r = min(4, w / 2, h / 2)
    if x1 >= x0:
        d = (f"M{left:.1f},{y:.1f} H{right - r:.1f} Q{right:.1f},{y:.1f} {right:.1f},{y + r:.1f} "
             f"V{y + h - r:.1f} Q{right:.1f},{y + h:.1f} {right - r:.1f},{y + h:.1f} H{left:.1f} Z")
    else:
        d = (f"M{right:.1f},{y:.1f} H{left + r:.1f} Q{left:.1f},{y:.1f} {left:.1f},{y + r:.1f} "
             f"V{y + h - r:.1f} Q{left:.1f},{y + h:.1f} {left + r:.1f},{y + h:.1f} H{right:.1f} Z")
    svg.raw(f'<g><title>{escape(tip)}</title><path d="{d}" fill="{color}"/>'
            + (f'<path d="{d}" fill="url(#hatch)"/>' if hatch else "") + "</g>")


def legend(svg, x, y, items):
    """items: (色, 斜線か, 名前)。"""
    for color, hatch, name in items:
        svg.raw(f'<rect x="{x}" y="{y - 10}" width="14" height="12" rx="2" fill="{color}"/>')
        if hatch:
            svg.raw(f'<rect x="{x}" y="{y - 10}" width="14" height="12" rx="2" fill="url(#hatch)"/>')
        svg.text(x + 20, y, name, size=12)
        x += 36 + 13 * len(name)


def paired(values, base):
    """試行 -> 値 の2つの辞書から、baseに対する相対差（%）の要約。"""
    assert sorted(values) == sorted(base) and len(values) == 10, (len(values), len(base))
    d = [(values[t] / base[t] - 1) * 100 for t in sorted(values)]
    return {"mean": st.mean(d), "sd": st.stdev(d), "better": sum(v < 0 for v in d), "n": len(d)}


def by_trial(rows, key):
    """比較プログラムの出力（試行ごとの20時点平均）から、手法の指定 -> 試行 -> MSE。"""
    table = defaultdict(dict)
    for r in rows:
        table[key(r)][int(r["trial"])] = float(r["mse"])
    return table


def spec(r):
    return f'{r["method"]}:{r["window"]}:{r["width"]}:{r["sweeps"]}'


# ---------- 名前（記号や略語を使わず、中身が分かる名前にする） ----------
GLICKO, TUNED = "Glicko(c=0):0:350:0", "Glicko(c=5):0:250:0"
NAME = {GLICKO: "Glicko（初期設定）", TUNED: "Glicko（調整済み）",
        "LogitMAP:0:210:0": "全履歴推定（収束まで）",
        "LogitMAP:0:210:3": "全履歴推定（更新3回・全試合）",
        "LogitMAP:10:210:3": "全履歴推定・軽量版",
        "LogitEP:10:210:3": "軽量版＋期待値伝播",
        "ProbitMAP:10:1:3": "軽量版＋正規分布の勝率",
        "ProbitEP:10:1:3": "TrueSkill Through Time・軽量版"}
DETAIL = {GLICKO: "初期RD 350・rd_growth 0", TUNED: "初期RD 250・rd_growth 5",
          "LogitMAP:0:210:0": "毎回、全試合を答えが変わらなくなるまで解き直す",
          "LogitMAP:10:210:3": "毎回3回だけ更新し、直近10時点の試合だけ見直す",
          "LogitEP:10:210:3": "軽量版の推論を、期待値伝播に変える",
          "ProbitMAP:10:1:3": "軽量版の勝率の式を、TrueSkillの正規分布に変える",
          "ProbitEP:10:1:3": "期待値伝播と正規分布の勝率の両方を使う"}
# 目的はGlickoの改善なので、Glickoの勝率の式を使う手法と、TrueSkillの勝率の式を使う手法（参考）を分けて並べる。
GROUPS = [("Glickoそのもの", [GLICKO, TUNED]),
          ("Glickoの勝率の式のまま、計算の仕方を変えたもの", ["LogitMAP:0:210:0", "LogitMAP:10:210:3", "LogitEP:10:210:3"]),
          ("参考：TrueSkillの勝率の式を使うもの", ["ProbitMAP:10:1:3", "ProbitEP:10:1:3"])]


def label(svg, x, y, key):
    """2行のラベル：1行目に名前、2行目に中身。"""
    svg.text(x, y, NAME[key], size=13)
    svg.text(x, y + 16, DETAIL[key], size=11, color=TEXT2)


def grouped_rows(top, row, head, keep=lambda key: True):
    """(見出し, y)と(手法, y)を上から順に返す。最後に下端のyを返す。"""
    heads, items, y = [], [], top
    for title, keys in GROUPS:
        keys = [key for key in keys if keep(key)]
        heads.append((title, y + head - 10))
        y += head
        for key in keys:
            items.append((key, y))
            y += row
    return heads, items, y


# ---------- 図1：手法ごとのMSE（確認用の新しいシード10試行） ----------
confirm = {g: by_trial(read(f"ep_{g}/results/combined_confirmation.csv"), spec) for g in ("probit", "logistic")}
# 推定の計算時間：長い履歴の試行で、1本ずつ測った評価時点ごとの秒
timing = defaultdict(dict)
for r in read("results/scaling_curves.csv"):
    timing[spec(r)][int(r["matches_per_player"])] = float(r["seconds"])
heads, items, bottom = grouped_rows(104, 54, 34)
svg = Svg(1000, int(bottom) + 60, "手法ごとのMSE（調整にも選択にも使っていない新しいシード10試行）",
          "20時点の平均MSE。短いほど良い。括弧内は調整済みのGlickoとの差。組み方はスキルマッチで固定")
legend(svg, 24, 86, [(BLUE, False, "プロビットで生成（本実験の条件）"), (ORANGE, True, "ロジスティックで生成")])
X0, X1 = 360, 800
scale = lambda v: X0 + (X1 - X0) * v / 0.008
for v in (0, 0.002, 0.004, 0.006, 0.008):
    svg.line(scale(v), 104, scale(v), bottom, GRID if v else AXIS)
    svg.text(scale(v), bottom + 18, f"{v:.3f}", size=12, color=TEXT2, anchor="middle")
for title, y in heads:
    svg.text(24, y, title, size=12, color=TEXT2, weight="bold")
for key, y in items:
    label(svg, 24, y + 20, key)
    for j, (g, color, hatch) in enumerate([("probit", BLUE, False), ("logistic", ORANGE, True)]):
        value = st.mean(confirm[g][key].values())
        p = paired(confirm[g][key], confirm[g][TUNED])
        note = "基準" if key == TUNED else f"{p['mean']:+.1f}%"
        tip = (f"{NAME[key]}（{'プロビット' if g == 'probit' else 'ロジスティック'}）：{value:.7f}、調整済みのGlickoとの差 "
               f"{p['mean']:+.2f}%（sd {p['sd']:.2f}、改善 {p['better']}/{p['n']}）")
        bar(svg, scale(0), scale(value), y + 4 + j * 21, 18, color, hatch, tip)
        svg.text(scale(value) + 6, y + 18 + j * 21, f"{value:.5f}（{note}）", size=12)
svg.text(X1, bottom + 40, "20時点の平均MSE", size=12, color=TEXT2, anchor="end")
svg.save("methods.svg", "手法ごとの平均MSEと、調整済みのGlickoとの差（新しいシード10試行、プロビットとロジスティック）")

# ---------- 図2：評価時点ごとのGlickoに対するMSEの比（プロビット） ----------
curve = defaultdict(lambda: defaultdict(dict))  # 手法 -> 試行 -> 時点 -> MSE
for r in read("ep_probit/results/curves.csv"):
    curve[spec(r)][int(r["trial"])][int(r["matches_per_player"])] = float(r["mse"])
for r in read("results/mse.csv"):
    if r["phase"] == "growth_evaluation":
        curve["Glicko(c=5):0:250:0"][int(r["trial"])][int(r["matches_per_player"])] = float(r["mse"])
lines = [(TUNED, AQUA, None, 0), ("LogitMAP:10:210:3", BLUE, "8 4", -6),
         ("ProbitEP:10:1:3", ORANGE, "2 3", 10)]
svg = Svg(1000, 480, "評価時点ごとの、初期設定のGlickoに対するMSEの比（プロビットで生成）",
          "各人の試合数ごとに、同じ試行のGlicko（初期RD 350）との比を10試行で平均。1より下が良い")
legend(svg, 24, 86, [(c, False, NAME[k]) for k, c, _, _ in lines])
PX0, PX1, PY0, PY1 = 90, 660, 110, 420
ymin, ymax = 0.4, 1.05
sx = lambda v: PX0 + (PX1 - PX0) * (v - 10) / 190
sy = lambda v: PY1 - (PY1 - PY0) * (v - ymin) / (ymax - ymin)
for v in [0.4, 0.5, 0.6, 0.7, 0.8, 0.9, 1.0]:
    svg.line(PX0, sy(v), PX1, sy(v), AXIS if v == 1.0 else GRID, dash="4 3" if v == 1.0 else None)
    svg.text(PX0 - 8, sy(v) + 4, f"{v:.1f}", size=12, color=TEXT2, anchor="end")
svg.text(PX1 + 8, sy(1.0) + 4, NAME[GLICKO], size=12, color=TEXT2)
for v in [10, 50, 100, 150, 200]:
    svg.text(sx(v), PY1 + 20, str(v), size=12, color=TEXT2, anchor="middle")
svg.text((PX0 + PX1) / 2, PY1 + 42, "各人の試合数", size=12, color=TEXT2, anchor="middle")
for key, color, dash, shift in lines:
    ratio = {cp: st.mean(curve[key][t][cp] / curve[GLICKO][t][cp] for t in range(1, 11)) for cp in CHECKPOINTS}
    pts = " ".join(f"{sx(cp):.1f},{sy(ratio[cp]):.1f}" for cp in CHECKPOINTS)
    d = f' stroke-dasharray="{dash}"' if dash else ""
    svg.raw(f'<polyline points="{pts}" fill="none" stroke="{color}" stroke-width="2"{d}/>')
    for cp in CHECKPOINTS:
        svg.raw(f'<g><title>{escape(f"{NAME[key]}：{cp}試合時点で Glickoの{ratio[cp]:.3f}倍")}</title>'
                f'<circle cx="{sx(cp):.1f}" cy="{sy(ratio[cp]):.1f}" r="7" fill="#ffffff" fill-opacity="0"/>'
                f'<circle cx="{sx(cp):.1f}" cy="{sy(ratio[cp]):.1f}" r="2.5" fill="{color}"/></g>')
    svg.text(sx(200) + 8, sy(ratio[200]) + 4 + shift, f"{NAME[key]} {ratio[200]:.2f}", size=12)
svg.save("curves.svg", "評価時点ごとの、Glickoに対するMSEの比（調整済みのGlicko・全履歴推定の軽量版・TrueSkill Through Timeの軽量版、プロビット）")

# ---------- 図3：1試行の推定にかかる時間 ----------
heads, items, bottom = grouped_rows(84, 46, 34, lambda key: key in timing)
svg = Svg(1000, int(bottom) + 60, "1試行の推定にかかる時間（1,000人・各200試合・20時点、プロビット）",
          "長い履歴の試行の最初の200試合分（対数目盛、1本ずつ計測）。予測CSVの書き出しと評価は含まない。左ほど速い")
TX0, TX1, tmin, tmax = 380, 880, 0.001, 10
tx = lambda t: TX0 + (TX1 - TX0) * (math.log10(t) - math.log10(tmin)) / (math.log10(tmax) - math.log10(tmin))
for t, text in [(0.001, "0.001秒"), (0.01, "0.01秒"), (0.1, "0.1秒"), (1, "1秒"), (10, "10秒")]:
    svg.line(tx(t), 84, tx(t), bottom, GRID)
    svg.text(tx(t), bottom + 18, text, size=12, color=TEXT2, anchor="middle")
for title, y in heads:
    svg.text(24, y, title, size=12, color=TEXT2, weight="bold")
for key, y in items:
    label(svg, 24, y + 18, key)
    t = sum(v for m, v in timing[key].items() if m <= 200)
    svg.raw(f'<g><title>{escape(f"{NAME[key]}：{t:.4f}秒")}</title>'
            f'<circle cx="{tx(t):.1f}" cy="{y + 18:.1f}" r="10" fill="#ffffff" fill-opacity="0"/>'
            f'<circle cx="{tx(t):.1f}" cy="{y + 18:.1f}" r="5" fill="{BLUE}"/></g>')
    svg.text(tx(t) + 11, y + 22, f"{t:.3f}秒", size=12)
svg.save("time.svg", "手法ごとの、1試行の推定にかかる時間（プロビット）")

# ---------- 図4：1か所だけ変えたとき（並列の比較） ----------
parallel = {g: by_trial(read(f"ep_{g}/results/parallel.csv"), spec) for g in ("probit", "logistic")}
BASE = "LogitMAP:0:210:0"
factors = [("更新回数：収束まで → 3回", "LogitMAP:0:210:3"),
           ("固定ラグ：全試合 → 直近10時点", "LogitMAP:10:210:0"),
           ("推論：事後最頻値 → 期待値伝播（EP）", "LogitEP:0:210:0"),
           ("勝率モデル：ロジスティック → 正規分布", "ProbitMAP:0:1:0"),
           ("事前分布：RD 210 → 対数尤度で選んだRD 195", "LogitMAP:0:195:0")]
svg = Svg(1000, 430, "全履歴推定を1か所だけ変えたときのMSEの変化",
          "基準は変更前の全履歴推定（収束まで・全試合・事後最頻値・ロジスティック・RD 210）。評価用10試行の平均。左（負）が良い")
legend(svg, 24, 86, [(BLUE, False, "プロビットで生成（本実験の条件）"), (ORANGE, True, "ロジスティックで生成")])
FX0, FX1, FY0, FROW = 430, 920, 112, 54
lo, hi = -1.0, 2.25
fx = lambda v: FX0 + (FX1 - FX0) * (v - lo) / (hi - lo)
for v in [-1.0, -0.5, 0.0, 0.5, 1.0, 1.5, 2.0]:
    svg.line(fx(v), FY0 - 6, fx(v), FY0 + FROW * len(factors), AXIS if v == 0 else GRID)
    svg.text(fx(v), FY0 + FROW * len(factors) + 18, f"{v:+.1f}%" if v else "0", size=12, color=TEXT2, anchor="middle")
svg.text(fx(0) - 8, FY0 + FROW * len(factors) + 40, "← 良くなる", size=12, color=TEXT2, anchor="end")
svg.text(fx(0) + 8, FY0 + FROW * len(factors) + 40, "悪くなる →", size=12, color=TEXT2)
for i, (name, key) in enumerate(factors):
    y = FY0 + i * FROW
    svg.text(24, y + 26, name, size=13)
    for j, (g, color, hatch) in enumerate([("probit", BLUE, False), ("logistic", ORANGE, True)]):
        yy = y + 6 + j * 21
        if key not in parallel[g]:
            svg.text(fx(0) + 6, yy + 14, "（選ばれた値が210で基準と同じ）", size=12, color=TEXT2)
            continue
        p = paired(parallel[g][key], parallel[g][BASE])
        tip = (f"{name}（{'プロビット' if g == 'probit' else 'ロジスティック'}）：{p['mean']:+.2f}%"
               f"（sd {p['sd']:.2f}、改善 {p['better']}/{p['n']}）")
        bar(svg, fx(0), fx(p["mean"]), yy, 18, color, hatch, tip)
        label = f"{p['mean']:+.2f}%"
        if p["mean"] >= 0:
            svg.text(fx(p["mean"]) + 6, yy + 14, label, size=12)
        else:
            svg.text(fx(p["mean"]) - 6, yy + 14, label, size=12, anchor="end")
svg.save("parallel.svg", "全履歴推定を1か所だけ変えたときのMSEの変化（プロビットとロジスティック）")

# ---------- 図5：Glickoが劣る原因の切り分け（調整用5試行） ----------
diag = defaultdict(list)
for r in read("results/diagnose.csv"):
    for k in ("Glicko", "Iterated", "PeriodJoint", "WholeHistory", "TrueOpponent"):
        diag[(k, int(r["trial"]))].append(float(r[k]))
variants = [("Glicko", "Glicko（今）", False), ("Iterated", "更新の式を収束まで解く", False),
            ("PeriodJoint", "期間内の対戦を同時に推定", False), ("WholeHistory", "全履歴推定", False),
            ("TrueOpponent", "相手のレートだけ真の値にする（診断用）", True)]
svg = Svg(1000, 390, "Glickoが劣る原因の切り分け（調整用5試行、プロビットで生成）",
          "20時点の平均MSE。短いほど良い。斜線は真の値を使う診断用の条件で、推定方法としては使えない")
DX0, DX1, DY0, DROW = 400, 880, 90, 52
dmax = 0.006
dx = lambda v: DX0 + (DX1 - DX0) * v / dmax
for v in [0, 0.001, 0.002, 0.003, 0.004, 0.005, 0.006]:
    svg.line(dx(v), DY0 - 6, dx(v), DY0 + DROW * len(variants), AXIS if v == 0 else GRID)
    svg.text(dx(v), DY0 + DROW * len(variants) + 18, f"{v:.3f}", size=12, color=TEXT2, anchor="middle")
for i, (key, name, hatch) in enumerate(variants):
    trials = [st.mean(diag[(key, t)]) for t in range(1, 6)]
    assert all(len(diag[(key, t)]) == 20 for t in range(1, 6))
    value = st.mean(trials)
    y = DY0 + i * DROW
    svg.text(24, y + 24, name, size=13)
    bar(svg, dx(0), dx(value), y + 8, 24, BLUE, hatch, f"{name}：{value:.7f}")
    svg.text(dx(value) + 6, y + 25, f"{value:.7f}", size=12)
svg.text(DX1, DY0 + DROW * len(variants) + 40, "20時点の平均MSE", size=12, color=TEXT2, anchor="end")
svg.save("diagnose.svg", "Glickoを1か所ずつ変えた変種と全履歴推定の平均MSE（調整用5試行）")

# ---------- 図6：履歴の長さと1評価時点あたりの計算時間（計算量のオーダー） ----------
series = [(TUNED, BLUE, None, "1時点の計算は一定"),
          ("LogitMAP:0:210:0", ORANGE, "8 4", "試合数とともに急に増える"),
          ("LogitMAP:0:210:3", AQUA, "2 3", "試合数に比例して増える"),
          ("LogitMAP:10:210:3", "#f2a600", "12 3 2 3", "1時点の計算は一定")]
svg = Svg(1000, 500, "履歴の長さと、1評価時点あたりの推定時間（各人1,000試合の1試行）",
          "各人10試合ごとの評価時点で、推定し直すのにかかった時間（対数目盛、1本ずつ計測）。線が平らなら、履歴が伸びても1時点の計算は増えない")
legend(svg, 24, 86, [(c, False, NAME[k]) for k, c, _, _ in series])
GX0, GX1, GY0, GY1 = 90, 620, 116, 430
lo, hi = -4.4, 1.4
gx = lambda m: GX0 + (GX1 - GX0) * (m - 10) / 990
gy = lambda t: GY1 - (GY1 - GY0) * (math.log10(max(t, 1e-6)) - lo) / (hi - lo)
for e in range(-4, 2):
    svg.line(GX0, gy(10 ** e), GX1, gy(10 ** e), GRID)
    svg.text(GX0 - 8, gy(10 ** e) + 4, f"{10 ** e:g}秒", size=12, color=TEXT2, anchor="end")
for m in [10, 200, 400, 600, 800, 1000]:
    svg.text(gx(m), GY1 + 20, str(m), size=12, color=TEXT2, anchor="middle")
svg.text((GX0 + GX1) / 2, GY1 + 42, "各人の試合数", size=12, color=TEXT2, anchor="middle")
for key, color, dash, note in series:
    points = sorted(timing[key].items())
    assert len(points) == 100, (key, len(points))
    pts = " ".join(f"{gx(m):.1f},{gy(t):.1f}" for m, t in points)
    d = f' stroke-dasharray="{dash}"' if dash else ""
    svg.raw(f'<g><title>{escape(NAME[key] + "：1,000試合時点で" + f"{timing[key][1000]:.4f}秒")}</title>'
            f'<polyline points="{pts}" fill="none" stroke="{color}" stroke-width="2"{d}/></g>')
    last = timing[key][1000]
    svg.text(GX1 + 10, gy(last) + 4, f"{NAME[key]}：{last:.4f}秒", size=12)
    svg.text(GX1 + 10, gy(last) + 20, note, size=11, color=TEXT2)
svg.save("scaling.svg", "各人1,000試合までの、1評価時点あたりの推定時間（Glicko改良と全履歴推定の3つの設定）")

print("wrote", sorted(p.name for p in (root / "figures").glob("*.svg")))
